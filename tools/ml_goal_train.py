#!/usr/bin/env python3
"""Train GoalHunter's learned goal-cost multiplier from the replay dataset.

The network scores one candidate goal at a time (brains/GoalHunter/features.lua
gives its 51 inputs, ml_model.lua runs it in the game). It is fitted so that,
over the candidates a human player had at a decision, a softmax of the scores
puts its weight on the one he chose.

Steps (each reads what the one before wrote under --cache):

  1. features: run tools/ml_goal_features.lua over every dataset row, so the
     training inputs are the numbers the game computes
       python3 tools/ml_goal_train.py extract --data ~/ml-replay-dataset \
           --cache CACHE --lua ~/build/_deps/luajit_src-src/src/luajit --workers 4

  2. fit, measure on the holdout games, write the weights file
       python3 tools/ml_goal_train.py train --cache CACHE --groups GROUP=1,GROUP=1 \
           --out tools/ml_weights_base.lua --report CACHE/base.json
     and the variant whose rows also hold drives to place or repair a pill
     (the dataset's decisions_drive / keep_drive files), with those two kinds
     trained instead of left out:
       python3 tools/ml_goal_train.py train --cache CACHE --groups GROUP=1,GROUP=1 \
           --variant drive --train-builder-kinds \
           --out tools/ml_weights_drive.lua --report CACHE/drive.json

  3. check that ml_model.lua gives the trainer's scores for the written file
       python3 tools/ml_goal_train.py verify --data ~/ml-replay-dataset \
           --weights tools/ml_weights_base.lua \
           --lua ~/build/_deps/luajit_src-src/src/luajit --rows 300

  4. readable checks of what the file learned
       python3 tools/ml_goal_train.py checks --cache CACHE \
           --weights tools/ml_weights_base.lua

The brain loads brains/GoalHunter/ml_weights.lua: copy the chosen file there,
then run brains/GoalHunter/strip.sh so opt/ carries it too.

The dataset is private: --cache must be outside every git tree.

Needs numpy and PyTorch (CPU). Train options worth knowing:
  --groups NAME=W,NAME=W               weight of each player group (the rows'
                                       "group" field); a group not named gets
                                       0. Default: every group at 1.
  --variant NAME                       read decisions_NAME / keep_NAME
  --train-builder-kinds                keep repair_pill and
                                       place_pill_strategic candidates in the
                                       sets (they must be labels in the data)
  --keep-weight 0.1 --keep-refuel 0.3  weight of the once-a-second "kept going"
                                       rows, and the extra factor on those
                                       whose goal is refuel_at_base
  --use-prev                           leave the two "previous goal" inputs in
  --kind-only                          baseline: only the kind one-hot inputs
  --hidden 32,16 --epochs 100 --seed 1

A written file lists the kinds it was not trained on (untrained_kinds): the
bot gives rows of those kinds a multiplier of exactly 1.
"""

import argparse
import gzip
import json
import os
import subprocess
import sys
import zlib
from concurrent.futures import ProcessPoolExecutor

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
RUNNER = os.path.join(HERE, "ml_goal_features.lua")

CLASSES = ["clean", "detour", "long", "overlap", "censored", "keep"]

# Candidate kinds that are builder jobs in the replays (the builder stream
# labels them, the tank-goal stream never does). They are taken out of every
# candidate set (unless --train-builder-kinds), so their one-hot inputs stay
# untrained, like the kinds the replays do not contain at all. The written
# file names every such kind in untrained_kinds, and the bot gives rows of
# those kinds a multiplier of exactly 1.
BUILDER_KINDS = ["repair_pill", "place_pill_strategic"]
# In the game the previous-goal inputs describe the goal the bot is on now;
# in the replays they describe the engagement that ended before the decision.
PREV_FEATURES = ["cand_is_prev_goal", "cand_is_prev_kind"]


def feature_names(lua):
    out = subprocess.run([lua, RUNNER, "--names"], check=True, capture_output=True, text=True)
    return out.stdout.split()


# ---- extract ------------------------------------------------------------------

def prepare_row(r):
    """The snapshot handed to the runner, as close to the bot's as a replay allows."""
    snap = {k: r[k] for k in ("tick", "player", "me", "game", "pills", "bases", "tanks",
                              "recent", "candidates")}
    # The bot's builders carry no slot, so its kill_lgm rows are placed by
    # their own square. Do the same here.
    snap["builders"] = [{"x": b["x"], "y": b["y"], "rel": b["rel"]} for b in r.get("builders", [])]
    return snap


def extract_shard(args):
    data, cache, lua, stream, split, shard, n_shards, every, chunk = args
    src = os.path.join(data, f"{stream}.{split}.jsonl.gz")
    tag = f"{stream}.{split}.{shard:02d}"
    tmp_in = os.path.join(cache, tag + ".in.jsonl")
    X, meta, lens, groups = [], [], [], []
    stats = {"rows": 0, "null_stock": 0, "null_friendly_base": 0}

    def flush(batch):
        if not batch:
            return
        with open(tmp_in, "w") as f:
            for r in batch:
                f.write(json.dumps(prepare_row(r)))
                f.write("\n")
        proc = subprocess.Popen([lua, RUNNER, tmp_in], stdout=subprocess.PIPE, text=True)
        for r, line in zip(batch, proc.stdout):
            rows = json.loads(line)["rows"]
            assert len(rows) == len(r["candidates"])
            X.append(np.asarray([c["features"] for c in rows], dtype=np.float32).reshape(len(rows), -1))
            lens.append(len(rows))
            lab = r["label"]
            me = r["me"]
            null_stock = me.get("armour") is None or me.get("shells") is None
            stats["rows"] += 1
            stats["null_stock"] += int(null_stock)
            stats["null_friendly_base"] += sum(
                1 for b in r["bases"] if b["rel"] != "enemy" and b.get("armour") is None)
            groups.append(r["group"])
            meta.append((0, CLASSES.index(lab["class"]), lab["weight"],
                         lab["cand"], zlib.crc32(r["game"]["key"].encode()), int(null_stock),
                         int(bool(lab.get("shielded"))), int(bool(lab.get("flee"))), r["tick"]))
        if proc.wait() != 0:
            raise RuntimeError("runner failed on " + tag)
        os.remove(tmp_in)

    batch, n = [], 0
    with gzip.open(src, "rt") as f:
        for line in f:
            i = n
            n += 1
            if i % every != 0 or (i // every) % n_shards != shard:
                continue
            batch.append(json.loads(line))
            if len(batch) >= chunk:
                flush(batch)
                batch = []
    flush(batch)
    meta = np.asarray(meta, dtype=np.float64).reshape(len(lens), 9)
    np.savez(os.path.join(cache, tag + ".npz"),
             X=np.concatenate(X) if X else np.zeros((0, 51), np.float32),
             lens=np.asarray(lens, np.int32), meta=meta, groups=np.asarray(groups, dtype=str))
    return tag, stats


def cmd_extract(a):
    os.makedirs(a.cache, exist_ok=True)
    names = feature_names(a.lua)
    with open(os.path.join(a.cache, "names.json"), "w") as f:
        json.dump(names, f)
    jobs = []
    for stream in a.streams.split(","):
        every = a.keep_every if stream.startswith("keep") else 1
        for split in ("train", "holdout"):
            if not os.path.exists(os.path.join(a.data, f"{stream}.{split}.jsonl.gz")):
                print("no", stream, split, "in", a.data)
                continue
            for s in range(a.shards):
                if not os.path.exists(os.path.join(a.cache, f"{stream}.{split}.{s:02d}.npz")):
                    jobs.append((a.data, a.cache, a.lua, stream, split, s, a.shards, every, 2000))
    with ProcessPoolExecutor(a.workers) as ex:
        for tag, stats in ex.map(extract_shard, jobs):
            print(tag, stats, flush=True)


# ---- data ---------------------------------------------------------------------

class Data:
    """Candidates of many rows, flat: X[c], and for each row its slice."""

    def __init__(self, X, lens, meta, groups, names, strip_kinds=BUILDER_KINDS):
        self.X, self.names = X, names
        self.group_name = groups
        self.lens = lens.astype(np.int64)
        self.start = np.concatenate([[0], np.cumsum(self.lens)[:-1]])
        self.seg = np.repeat(np.arange(len(lens)), self.lens)
        m = meta
        self.cls = m[:, 1].astype(np.int64)
        self.weight = m[:, 2].astype(np.float32)
        self.cand = m[:, 3].astype(np.int64)
        self.game = m[:, 4].astype(np.int64)
        self.null_stock = m[:, 5].astype(bool)
        self.shielded = m[:, 6].astype(bool)
        self.flee = m[:, 7].astype(bool)
        k0 = names.index("kind_refuel_at_base")
        self.kinds = [n[5:] for n in names if n.startswith("kind_")]
        self.kind = np.argmax(X[:, k0:k0 + len(self.kinds)], axis=1)
        self.dist = X[:, names.index("cand_dist")].astype(np.float64)
        # Candidates that take part: not the kinds left out of training.
        self.live = ~np.isin(self.kind, [self.kinds.index(k) for k in strip_kinds])
        self.chosen = np.where(self.cand >= 0, self.start + self.cand, -1)
        self.label_kind = np.where(self.cand >= 0, self.kind[np.maximum(self.chosen, 0)], -1)
        # A row counts when its chosen candidate is there and it is not censored.
        self.ok = (self.cand >= 0) & (self.weight > 0) & ~self.null_stock
        self.ok &= np.where(self.cand >= 0, self.live[np.maximum(self.chosen, 0)], False)
        # The nearest live candidate of each kind in each row ("what the bot
        # ranks": one row per kind).
        nk = len(self.kinds)
        key = self.seg * nk + self.kind
        d = np.where(self.live, self.dist, np.inf)
        order = np.lexsort((d, key))
        first = np.ones(len(order), bool)
        first[1:] = key[order][1:] != key[order][:-1]
        self.nearest = np.zeros(len(key), bool)
        self.nearest[order[first]] = True
        self.nearest &= self.live

    def rows(self, mask):
        return np.flatnonzero(mask)

    def set_groups(self, order):
        """Number the rows' groups by their place in `order`."""
        self.groups = list(order)
        self.group = np.asarray([self.groups.index(g) for g in self.group_name], np.int64)


def load(cache, stream, split, names, strip_kinds=BUILDER_KINDS, groups=None):
    Xs, ls, ms, gs = [], [], [], []
    s = 0
    while True:
        p = os.path.join(cache, f"{stream}.{split}.{s:02d}.npz")
        if not os.path.exists(p):
            break
        z = np.load(p)
        Xs.append(z["X"]); ls.append(z["lens"]); ms.append(z["meta"]); gs.append(z["groups"])
        s += 1
    if not Xs:
        raise SystemExit(f"no {stream}.{split} shards in {cache}: run extract first")
    d = Data(np.concatenate(Xs), np.concatenate(ls), np.concatenate(ms), np.concatenate(gs),
             names, strip_kinds)
    d.set_groups(groups if groups is not None else sorted(set(d.group_name.tolist())))
    return d


def cand_index(d, rows):
    """Flat candidate indices of `rows`, and each one's place in `rows`."""
    l = d.lens[rows]
    seg = np.repeat(np.arange(len(rows)), l)
    off = np.arange(l.sum()) - np.repeat(np.cumsum(l) - l, l)
    return np.repeat(d.start[rows], l) + off, seg


# ---- the network in numpy (float64), as ml_model.lua computes it -----------------

def forward64(layers, X):
    a = np.asarray(X, dtype=np.float64)
    for i, (W, b) in enumerate(layers):
        a = a @ W.T + b
        if i < len(layers) - 1:
            a = np.maximum(a, 0.0)
    return a[:, 0]


def write_weights(path, layers, n_in, comment, untrained):
    with open(path, "w") as f:
        for line in comment:
            f.write("-- " + line + "\n")
        f.write("return {\n  version = 1,\n  feature_version = 1,\n  n_in = %d,\n  layers = {\n" % n_in)
        for W, b in layers:
            f.write("    { w = {\n")
            for row in W:
                f.write("        {" + ",".join("%.17g" % v for v in row) + "},\n")
            f.write("      },\n      b = {" + ",".join("%.17g" % v for v in b) + "} },\n")
        f.write("  },\n  untrained_kinds = {" + ", ".join('"%s"' % k for k in untrained) + "},\n}\n")


def read_weights(path, lua=None):
    """Read a weights file written by write_weights (same layout only)."""
    import re
    text = "\n".join(l for l in open(path).read().splitlines() if not l.lstrip().startswith("--"))
    layers = []
    for part in text.split("{ w = {")[1:]:
        rows, bias = part.split("b = {", 1)
        W = [[float(v) for v in r.split(",")] for r in re.findall(r"\{([^{}]+)\}", rows)]
        b = [float(v) for v in bias.split("}", 1)[0].split(",")]
        layers.append((np.asarray(W, np.float64), np.asarray(b, np.float64)))
    return layers


def read_untrained(path):
    """A weights file's untrained_kinds list, or None when it has none."""
    import re
    m = re.search(r"untrained_kinds\s*=\s*\{([^}]*)\}", open(path).read())
    return re.findall(r'"([^"]+)"', m.group(1)) if m else None


def strip_kinds_of(path, kinds):
    """The candidate kinds a weights file leaves out, among the builder jobs."""
    u = read_untrained(path)
    return BUILDER_KINDS if u is None else [k for k in BUILDER_KINDS if k in u]


# ---- measures -----------------------------------------------------------------

def measure(d, score, rows):
    """Agreement with the human's choice over `rows` for one score per candidate.

    cand1/cand3: the chosen candidate is the top / in the top three of the
    full set. kind1/kind3: the same by kind (best score of each kind).
    bot1/bot3: by kind when each kind has only its nearest candidate, as the
    bot's pools do.
    """
    idx, seg = cand_index(d, rows)
    n, nk = len(rows), len(d.kinds)
    s = np.where(d.live[idx], score[idx], -np.inf)
    cs = score[d.chosen[rows]]
    above = np.zeros(n, np.int64)
    np.add.at(above, seg, s > cs[seg])
    full = np.full((n, nk), -np.inf)
    np.maximum.at(full, (seg, d.kind[idx]), s)
    bot = np.full((n, nk), -np.inf)
    near = d.nearest[idx]
    bot[seg[near], d.kind[idx][near]] = s[near]
    lk = d.label_kind[rows]
    ar = np.arange(n)
    k_above = (full > full[ar, lk][:, None]).sum(1)
    b_above = (bot > bot[ar, lk][:, None]).sum(1)
    return {"cand1": above == 0, "cand3": above < 3, "kind1": k_above == 0, "kind3": k_above < 3,
            "bot1": b_above == 0, "bot3": b_above < 3}


def table(d, scores, rows, title, out):
    """Print (and keep in `out`) agreement overall, by group and by label kind."""
    cuts = [("all", np.ones(len(rows), bool))]
    cuts += [("group " + g, d.group[rows] == i) for i, g in enumerate(d.groups)]
    cuts += [("label " + k, d.label_kind[rows] == i) for i, k in enumerate(d.kinds)]
    cuts = [(n, m) for n, m in cuts if m.any()]
    res = {name: measure(d, s, rows) for name, s in scores.items()}
    for metric in ("cand1", "cand3", "kind1", "kind3", "bot1", "bot3"):
        print(f"\n{title} -- {metric} (% of rows)")
        print("%-28s %7s " % ("", "rows") + " ".join("%11s" % n[:11] for n in scores))
        for cname, m in cuts:
            vals = [100.0 * res[n][metric][m].mean() for n in scores]
            print("%-28s %7d " % (cname, m.sum()) + " ".join("%11.1f" % v for v in vals))
            for n, v in zip(scores, vals):
                out.setdefault(title, {}).setdefault(metric, {}).setdefault(cname, {})[n] = round(v, 2)
                out[title][metric][cname]["rows"] = int(m.sum())


def baselines(d, kind_freq):
    """Scores for the simple rules, with the nearest candidate breaking ties."""
    nk = len(d.kinds)
    rank = np.empty(nk)
    rank[np.argsort(-kind_freq)] = np.arange(nk)
    tie = 1e-6 * rank[d.kind]
    prev = d.X[:, d.names.index("cand_is_prev_goal")] * 2.0 + d.X[:, d.names.index("cand_is_prev_kind")]
    return {
        "common_kind": kind_freq[d.kind] * 10.0 - d.dist,
        "nearest": -d.dist - tie,
        "prev_goal": prev * 10.0 - d.dist - tie,
    }


# ---- train --------------------------------------------------------------------

def cmd_train(a):
    import torch
    torch.manual_seed(a.seed)
    np.random.seed(a.seed)
    torch.set_num_threads(a.threads)
    names = json.load(open(os.path.join(a.cache, "names.json")))
    n_in = len(names)
    suffix = "_" + a.variant if a.variant else ""
    strip = [] if a.train_builder_kinds else BUILDER_KINDS
    dec = load(a.cache, "decisions" + suffix, "train", names, strip)
    GROUPS = dec.groups
    keep = load(a.cache, "keep" + suffix, "train", names, strip, GROUPS) if a.keep_weight > 0 else None
    hold = load(a.cache, "decisions" + suffix, "holdout", names, strip, GROUPS)
    hold_keep = load(a.cache, "keep" + suffix, "holdout", names, strip, GROUPS)
    kinds = dec.kinds
    if a.groups:
        gw = dict((k, float(v)) for k, v in (p.split("=") for p in a.groups.split(",")))
        unknown = [g for g in gw if g not in GROUPS]
        if unknown:
            raise SystemExit("no such group in the data: %s (have %s)" % (unknown, GROUPS))
    else:
        gw = {g: 1.0 for g in GROUPS}
    gw = np.asarray([gw.get(g, 0.0) for g in GROUPS], np.float32)
    # Kinds with no candidate left in the decisions used for fitting: their
    # one-hot inputs are never trained.
    seen = np.bincount(dec.kind[dec.live], minlength=len(kinds)) > 0
    untrained = [k for i, k in enumerate(kinds) if not seen[i]]
    print("untrained kinds:", untrained)
    refuel = kinds.index("refuel_at_base")

    in_mask = np.ones(n_in, np.float32)
    if not a.use_prev:
        for n in PREV_FEATURES:
            in_mask[names.index(n)] = 0
    if a.kind_only:
        in_mask[:] = [1.0 if n.startswith("kind_") else 0.0 for n in names]

    # One training set: (data, row ids, weight per row). A tenth of the train
    # games is held back to pick the epoch.
    sets, val_sets = [], []
    info = {}
    for name, d in (("decisions" + suffix, dec), ("keep" + suffix, keep)):
        if d is None:
            continue
        w = d.weight * gw[d.group]
        if name.startswith("keep"):
            w = np.full(len(d.lens), a.keep_weight, np.float32) * gw[d.group]
            w = np.where(d.label_kind == refuel, w * a.keep_refuel, w)
        use = d.ok & (w > 0)
        val = (d.game % 10) == 0
        sets.append((d, d.rows(use & ~val), w))
        val_sets.append((d, d.rows(use & val), w))
        info[name] = {
            "rows_fit": int((use & ~val).sum()), "rows_epoch_pick": int((use & val).sum()),
            "weight_fit": float(w[use & ~val].sum()),
            "dropped_no_candidate": int((d.cand < 0).sum() - (d.cls == CLASSES.index("censored")).sum()),
            "dropped_censored": int((d.cls == CLASSES.index("censored")).sum()),
            "dropped_null_stock": int(d.null_stock.sum()),
            "by_group": {g: {"rows": int((use & ~val & (d.group == i)).sum()),
                             "weight": float(w[use & ~val & (d.group == i)].sum())}
                         for i, g in enumerate(GROUPS)},
            "by_label": {k: {"rows": int((use & ~val & (d.label_kind == i)).sum()),
                             "weight": float(w[use & ~val & (d.label_kind == i)].sum())}
                         for i, k in enumerate(kinds) if (use & (d.label_kind == i)).any()},
        }
    print(json.dumps(info, indent=1))

    sizes = [n_in] + [int(h) for h in a.hidden.split(",") if h] + [1]
    mods = []
    for i in range(len(sizes) - 1):
        mods.append(torch.nn.Linear(sizes[i], sizes[i + 1]))
        if i < len(sizes) - 2:
            mods.append(torch.nn.ReLU())
    net = torch.nn.Sequential(*mods)
    n_params = sum(p.numel() for p in net.parameters())
    print("network", sizes, "weights", n_params)
    tmask = torch.from_numpy(in_mask)

    def batch_loss(d, rows, w):
        """Weighted cross-entropy of the chosen candidate, over the full set
        and over the one-per-kind set (the chosen one standing for its kind)."""
        idx, seg = cand_index(d, rows)
        live = d.live[idx]
        idx, seg = idx[live], seg[live]
        x = torch.from_numpy(d.X[idx]) * tmask
        z = net(x)[:, 0]
        segt = torch.from_numpy(seg)
        n = len(rows)
        chosen = d.chosen[rows]
        pos = np.flatnonzero(idx == chosen[seg])
        assert len(pos) == n
        zc = z[torch.from_numpy(pos)]

        def lse(sel):
            zz, ss = (z, segt) if sel is None else (z[sel], segt[sel])
            m = torch.full((n,), -1e30).scatter_reduce(0, ss, zz.detach(), "amax")
            e = torch.zeros(n).index_add(0, ss, torch.exp(zz - m[ss]))
            return m + torch.log(e)

        red = (d.nearest[idx] & (d.kind[idx] != d.label_kind[rows][seg])) | (idx == chosen[seg])
        wt = torch.from_numpy(w[rows])
        full = ((lse(None) - zc) * wt).sum()
        one = ((lse(torch.from_numpy(np.flatnonzero(red))) - zc) * wt).sum()
        return (1 - a.reduced_share) * full + a.reduced_share * one, wt.sum()

    def val_loss():
        tot, wsum = 0.0, 0.0
        with torch.no_grad():
            for d, rows, w in val_sets:
                for i in range(0, len(rows), 8192):
                    l, ws = batch_loss(d, rows[i:i + 8192], w)
                    tot += float(l); wsum += float(ws)
        return tot / max(wsum, 1e-9)

    opt = torch.optim.AdamW(net.parameters(), lr=a.lr, weight_decay=a.weight_decay)
    batches_per_epoch = sum((len(r) + a.batch - 1) // a.batch for _, r, _ in sets)
    sched = torch.optim.lr_scheduler.OneCycleLR(opt, max_lr=a.lr, total_steps=a.epochs * batches_per_epoch)
    rng = np.random.default_rng(a.seed)
    best, best_state, history = None, None, []
    for epoch in range(a.epochs):
        plan = []
        for si, (d, rows, w) in enumerate(sets):
            p = rng.permutation(rows)
            plan += [(si, p[i:i + a.batch]) for i in range(0, len(p), a.batch)]
        tot, wsum = 0.0, 0.0
        for bi in rng.permutation(len(plan)):
            si, rows = plan[bi]
            d, _, w = sets[si]
            loss, ws = batch_loss(d, rows, w)
            opt.zero_grad()
            # Per row, not per unit of weight: a batch of low-weight keep
            # rows must move the network less than a batch of decisions.
            (loss / len(rows)).backward()
            opt.step()
            sched.step()
            tot += float(loss.detach()); wsum += float(ws)
        v = val_loss()
        history.append({"epoch": epoch + 1, "fit_loss": tot / wsum, "pick_loss": v})
        print("epoch %2d  fit %.4f  pick %.4f" % (epoch + 1, tot / wsum, v), flush=True)
        if best is None or v < best:
            best = v
            best_state = {k: t.clone() for k, t in net.state_dict().items()}
    net.load_state_dict(best_state)

    # The file's numbers: float32 weights as doubles, masked inputs as exact 0.
    layers = []
    for m in net:
        if isinstance(m, torch.nn.Linear):
            layers.append((m.weight.detach().numpy().astype(np.float64),
                           m.bias.detach().numpy().astype(np.float64)))
    layers[0] = (layers[0][0] * in_mask.astype(np.float64)[None, :], layers[0][1])

    report = {"args": {k: v for k, v in vars(a).items() if k != "fn"}, "untrained_kinds": untrained,
              "groups": GROUPS, "network": sizes, "n_weights": n_params, "training": info,
              "history": history}
    kind_freq = np.bincount(dec.label_kind[dec.ok], minlength=len(kinds)).astype(np.float64)
    kind_freq /= kind_freq.sum()
    for title, d in (("holdout decisions" + suffix, hold), ("holdout keep" + suffix, hold_keep)):
        scores = {"model": forward64(layers, d.X)}
        scores.update(baselines(d, kind_freq))
        if a.compare:
            for spec in a.compare:
                label, path = spec.split("=", 1)
                scores[label] = forward64(read_weights(path, a.lua), d.X) - 1e-9 * d.dist
        table(d, scores, d.rows(d.ok), title, report)
    if a.out:
        write_weights(a.out, layers, n_in, [
            "GoalHunter learned goal-cost multiplier: weights for ml_model.lua.",
            "Written by tools/ml_goal_train.py (seed %d, network %s)." % (a.seed, "-".join(map(str, sizes))),
            "Regenerate it there; do not edit by hand.",
        ], untrained)
        print("wrote", a.out, os.path.getsize(a.out), "bytes")
    if a.report:
        with open(a.report, "w") as f:
            json.dump(report, f, indent=1)


# ---- verify -------------------------------------------------------------------

def cmd_verify(a):
    layers = read_weights(a.weights, a.lua)
    src = os.path.join(a.data, "decisions%s.holdout.jsonl.gz" % ("_" + a.variant if a.variant else ""))
    snaps = []
    with gzip.open(src, "rt") as f:
        for i, line in enumerate(f):
            if i % a.step == 0:
                snaps.append(prepare_row(json.loads(line)))
            if len(snaps) >= a.rows:
                break
    feed = "".join(json.dumps(s) + "\n" for s in snaps)
    worst, n = 0.0, 0
    for brain in a.brain or [None]:
        cmd = [a.lua, RUNNER, "--weights", a.weights] + (["--brain", brain] if brain else [])
        out = subprocess.run(cmd, input=feed, check=True, capture_output=True, text=True).stdout
        for line in out.splitlines():
            rows = json.loads(line)["rows"]
            if not rows:
                continue
            X = np.asarray([r["features"] for r in rows], np.float64)
            lua = np.asarray([r["logit"] for r in rows], np.float64)
            worst = max(worst, float(np.abs(forward64(layers, X) - lua).max()))
            n += len(rows)
    print("verify: %d snapshots, %d candidates, largest |trainer - Lua| logit difference %.3g"
          % (len(snaps), n, worst))
    if worst > 1e-9:
        raise SystemExit("logits differ")


# ---- checks -------------------------------------------------------------------

def cmd_checks(a):
    names = json.load(open(os.path.join(a.cache, "names.json")))
    layers = read_weights(a.weights, a.lua)
    suffix = "_" + a.variant if a.variant else ""
    d = load(a.cache, "decisions" + suffix, "holdout", names, strip_kinds_of(a.weights, None))
    rows = d.rows(d.ok)
    idx, seg = cand_index(d, rows)
    # The bot's view: one candidate per kind, and no heat_pill pool.
    keep = d.nearest[idx] & (d.kind[idx] != d.kinds.index("heat_pill"))
    idx, seg = idx[keep], seg[keep]
    n = len(rows)
    X0 = d.X[idx].astype(np.float64)
    kind = d.kind[idx]
    cnt = np.bincount(seg, minlength=n)

    def rel(X):
        z = forward64(layers, X)
        mean = np.bincount(seg, weights=z, minlength=n) / cnt
        return z - mean[seg]

    base = rel(X0)
    print("one candidate per kind, no heat_pill: %d decisions, %.1f candidates each" % (n, len(idx) / n))
    print("score minus the row's mean score (d of the multiplier formula), by kind:")
    print("%-22s %8s %7s %7s %7s %7s" % ("kind", "rows", "mean", "p10", "p50", "p90"))
    for i, k in enumerate(d.kinds):
        m = kind == i
        if m.any():
            q = np.percentile(base[m], [10, 50, 90])
            print("%-22s %8d %7.2f %7.2f %7.2f %7.2f" % (k, m.sum(), base[m].mean(), *q))
    q = np.percentile(np.abs(base), [50, 75, 90, 99])
    print("|d| over all: p50 %.2f  p75 %.2f  p90 %.2f  p99 %.2f" % tuple(q))
    for lam in (0.25, 0.5, 1.0):
        mult = np.where(base > 0, 1 / (1 + lam * base), 1 + lam * -base)
        print("lambda %.2f: %.1f%% of multipliers at the 1/3 or 3 limit"
              % (lam, 100 * ((mult <= 1 / 3) | (mult >= 3)).mean()))

    def sweep(feature, values, kinds, where=None, scope="all"):
        """Set one input to each value (for every candidate, or only the
        candidates of the kinds shown) and print the mean d of each kind."""
        c = names.index(feature)
        print("\n%s (%s)%s" % (feature, scope, " where " + where[0] if where else ""))
        print("%-10s " % "value" + " ".join("%16s" % k[:16] for k in kinds))
        for v in values:
            X = X0.copy()
            sel = np.ones(len(X), bool) if scope == "all" else np.isin(kind, [d.kinds.index(k) for k in kinds])
            X[sel, c] = v
            r = rel(X)
            line = []
            for k in kinds:
                m = kind == d.kinds.index(k)
                if where:
                    m &= where[1]
                line.append(r[m].mean() if m.any() else float("nan"))
            print("%-10.3f " % v + " ".join("%16.2f" % x for x in line))

    main = ["refuel_at_base", "attack_pill", "attack_base", "capture_pill", "capture_base", "attack_tank"]
    sweep("me_shells", [0, 0.125, 0.25, 0.5, 0.75, 1], main)
    sweep("me_armour", [0.125, 0.25, 0.5, 0.75, 1], main)
    sweep("me_mines", [0, 0.5, 1], main)
    sweep("hits_taken", [0, 0.25, 0.5, 1], main)
    sweep("me_pills_carried", [0, 0.25, 0.5, 1], main)
    sweep("target_armour", [1 / 15, 0.2, 0.4, 0.6, 0.8, 1], ["attack_pill"], scope="kind")
    sweep("target_hostile_pills_near", [0, 0.25, 0.5, 1], ["attack_pill", "attack_base", "capture_pill", "capture_base"], scope="kind")
    sweep("cand_dist", [0, 4 / 128, 8 / 128, 16 / 128, 32 / 128, 64 / 128], main + ["defend_pill"], scope="kind")
    sweep("target_enemy_tank_dist", [0, 0.125, 0.25, 0.5, 1], ["defend_pill", "reposition", "attack_tank", "refuel_at_base"], scope="kind")
    sweep("target_armour", [0, 10 / 90, 30 / 90, 60 / 90, 1], ["refuel_at_base", "attack_base"], scope="kind")
    sweep("game_time", [0, 0.1, 0.25, 0.5, 1], main)
    if d.live[d.kind == d.kinds.index("repair_pill")].any():
        jobs = ["place_pill_strategic", "repair_pill"]
        both = main[:3] + jobs
        sweep("me_pills_carried", [0.25, 0.5, 1], both)
        sweep("me_trees", [0.05, 0.25, 0.5, 1], both)
        sweep("me_shells", [0, 0.25, 0.5, 1], both)
        sweep("me_armour", [0.125, 0.5, 1], both)
        sweep("enemy_tank_dist", [0.1, 0.25, 0.5, 1], both)
        sweep("pills_friendly", [0, 0.25, 0.5, 0.75], both)
        sweep("target_armour", [1 / 15, 0.2, 0.4, 0.6, 0.8, 14 / 15], ["repair_pill"], scope="kind")
        sweep("cand_dist", [0, 4 / 128, 8 / 128, 16 / 128, 32 / 128], jobs, scope="kind")
        sweep("target_own_pill_hit", [0, 1], ["repair_pill"], scope="kind")

    # heat_pill is trained though the bot has no pool for it: how its score
    # moves, on the full one-per-kind set.
    idx2, seg2 = cand_index(d, rows)
    k2 = d.nearest[idx2]
    idx2, seg2 = idx2[k2], seg2[k2]
    X2 = d.X[idx2].astype(np.float64)
    heat = d.kind[idx2] == d.kinds.index("heat_pill")
    cnt2 = np.bincount(seg2, minlength=n)
    print("\nheat_pill (kept in the set): mean d of the heat_pill candidate")
    for feature, values in (("enemy_tank_seen", [0, 1]), ("enemy_tank_dist", [0.1, 0.25, 0.5, 1]),
                            ("target_enemy_tank_dist", [0.1, 0.25, 0.5, 1]), ("cand_dist", [0, 4 / 128, 8 / 128, 16 / 128, 32 / 128]),
                            ("target_armour", [0.2, 0.6, 1])):
        c = names.index(feature)
        out = []
        for v in values:
            X = X2.copy()
            if feature in ("enemy_tank_seen", "enemy_tank_dist"):
                X[:, c] = v
                if feature == "enemy_tank_dist":
                    X[:, names.index("enemy_tank_seen")] = 1
            else:
                X[heat, c] = v
            z = forward64(layers, X)
            dd = z - (np.bincount(seg2, weights=z, minlength=n) / cnt2)[seg2]
            out.append("%.3f: %.2f" % (v, dd[heat].mean()))
        print("  %-24s %s" % (feature, "   ".join(out)))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd", required=True)
    e = sub.add_parser("extract")
    e.add_argument("--data", required=True); e.add_argument("--cache", required=True)
    e.add_argument("--lua", default="luajit"); e.add_argument("--workers", type=int, default=4)
    e.add_argument("--shards", type=int, default=8)
    e.add_argument("--keep-every", type=int, default=3, help="use every Nth keep row")
    e.add_argument("--streams", default="decisions,keep,decisions_drive,keep_drive",
                   help="dataset files to read (those missing are skipped)")
    e.set_defaults(fn=cmd_extract)
    t = sub.add_parser("train")
    t.add_argument("--cache", required=True); t.add_argument("--out"); t.add_argument("--report")
    t.add_argument("--lua", default="luajit")
    t.add_argument("--groups", help="NAME=weight,... (default: every group in the data at 1)")
    t.add_argument("--variant", default="", help="read decisions_NAME / keep_NAME")
    t.add_argument("--train-builder-kinds", action="store_true",
                   help="keep repair_pill / place_pill_strategic candidates in the sets")
    t.add_argument("--keep-weight", type=float, default=0.1)
    t.add_argument("--keep-refuel", type=float, default=0.3)
    t.add_argument("--use-prev", action="store_true"); t.add_argument("--kind-only", action="store_true")
    t.add_argument("--reduced-share", type=float, default=0.5,
                   help="share of the loss taken on the one-candidate-per-kind set")
    t.add_argument("--hidden", default="32,16"); t.add_argument("--epochs", type=int, default=100)
    t.add_argument("--batch", type=int, default=1024); t.add_argument("--lr", type=float, default=3e-3)
    t.add_argument("--weight-decay", type=float, default=1e-4)
    t.add_argument("--seed", type=int, default=1); t.add_argument("--threads", type=int, default=4)
    t.add_argument("--compare", action="append", help="label=weights.lua: score another file too")
    t.set_defaults(fn=cmd_train)
    v = sub.add_parser("verify")
    v.add_argument("--data", required=True); v.add_argument("--weights", required=True)
    v.add_argument("--lua", default="luajit"); v.add_argument("--rows", type=int, default=300)
    v.add_argument("--step", type=int, default=97, help="take every Nth holdout row")
    v.add_argument("--variant", default="", help="take rows from decisions_NAME")
    v.add_argument("--brain", action="append", help="brain folder(s) to check (default: the source)")
    v.set_defaults(fn=cmd_verify)
    c = sub.add_parser("checks")
    c.add_argument("--cache", required=True); c.add_argument("--weights", required=True)
    c.add_argument("--lua", default="luajit"); c.add_argument("--variant", default="")
    c.set_defaults(fn=cmd_checks)
    a = p.parse_args()
    a.fn(a)


if __name__ == "__main__":
    main()
