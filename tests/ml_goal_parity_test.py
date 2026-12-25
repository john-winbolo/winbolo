#!/usr/bin/env python3
"""Learned goal-cost multiplier: the bot's logged features must be exactly
what the offline runner computes from the logged snapshot.

brains/GoalHunter/features.lua is run two ways: inside the game by
ml_goal.lua (C.ML_GOAL_MODE "log" or "term"), and offline by
tools/ml_goal_features.lua on snapshot lines from replays. A model trained on
the offline numbers is only worth anything in the game if both give the same
vector for the same snapshot. This test plays a short bots-only game in "log"
mode from a scratch copy of the brain (with made-up weights from
tools/ml_goal_dummy_weights.lua, so scores and multipliers are compared too),
then runs the runner with --check over every line each bot wrote, once per
Lua interpreter given.

    python3 tests/ml_goal_parity_test.py --exe <WinBoloDS> --lua <luajit> [--lua lua5.4]

--debug plays the recorded brain (-brain-debug) in place of the opt/ copy.
Exit 0 = every row of every line matched under every interpreter.
"""
import argparse
import glob
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BRAIN_SRC = os.path.join(ROOT, "brains", "GoalHunter")
RUNNER = os.path.join(ROOT, "tools", "ml_goal_features.lua")
DUMMY = os.path.join(ROOT, "tools", "ml_goal_dummy_weights.lua")


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--exe", required=True, help="WinBoloDS binary")
    ap.add_argument("--lua", action="append", required=True,
                    help="a Lua interpreter to run the offline runner with "
                         "(repeat for several)")
    ap.add_argument("--ticks", type=int, default=12000)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--port", type=int, default=0)
    ap.add_argument("--bots", type=int, default=4)
    ap.add_argument("--teams", default="2,2")
    ap.add_argument("--map", default=os.path.join(ROOT, "data", "maps", "DH-Oil Rig.map"))
    ap.add_argument("--debug", action="store_true",
                    help="play the recorded brain (-brain-debug), not opt/")
    ap.add_argument("--keep", action="store_true", help="keep the scratch folder")
    args = ap.parse_args()

    work = tempfile.mkdtemp(prefix="ml_goal_parity_")
    brain = os.path.join(work, "GoalHunter")
    shutil.copytree(BRAIN_SRC, brain,
                    ignore=shutil.ignore_patterns("ml_goal_log", "*.jsonl"))
    log_dir = os.path.join(brain, "ml_goal_log")
    os.makedirs(log_dir)
    weights = os.path.join(brain, "ml_weights.lua")
    with open(weights, "w") as f:
        subprocess.check_call([args.lua[0], DUMMY, "7", "4"], stdout=f)
    shutil.copy(weights, os.path.join(brain, "opt", "ml_weights.lua"))

    init = os.path.join(brain, "init.lua")
    cfg = "cfg=ML_GOAL_MODE=log;cfg=ML_GOAL_LOG_NAME=parity"
    argv = [
        args.exe, "-map", args.map,
        "-gametype", "tournament", "-ai", "yes", "-nolobby", "-quitonwin",
        "-notracker", "-nowinbolonet", "-dontsendlog", "-noinput",
        "-bots", str(args.bots), "-threads", str(args.bots), "-teams", args.teams,
        "-port", str(args.port), "-seed", str(args.seed), "-ticks", str(args.ticks),
        "-brain", init,
        "-bot-init", "0-%d=%s[%s]" % (args.bots - 1, init, cfg),
        "-brain-no-budget-kill", "-brain-lua-seed", "42", "-asap",
        "-bots-in-process", "-quiet",
    ]
    if args.debug:
        argv.append("-brain-debug")
    failures = []
    with open(os.path.join(work, "server.log"), "w") as log:
        rc = subprocess.call(argv, cwd=work, stdout=log, stderr=subprocess.STDOUT)
    if rc != 0:
        failures.append("server exited rc=%s (see %s)" % (rc, os.path.join(work, "server.log")))

    logs = sorted(glob.glob(os.path.join(log_dir, "parity_p*.jsonl")))
    if len(logs) != args.bots:
        failures.append("%d bot log(s) written, want %d" % (len(logs), args.bots))
    total = 0
    for path in logs:
        n = sum(1 for _ in open(path))
        total += n
        if n == 0:
            failures.append("%s is empty" % os.path.basename(path))
        for lua in args.lua:
            p = subprocess.run([lua, RUNNER, "--brain", brain, "--weights", weights,
                                "--check", path],
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            out = p.stdout.strip().splitlines()
            print("  %-16s %-20s %s" % (os.path.basename(path), os.path.basename(lua),
                                        out[-1] if out else "(no output)"))
            if p.returncode != 0:
                failures.append("%s under %s: %s" % (os.path.basename(path), lua,
                                                     "; ".join(out[:5])))

    print("ml_goal parity: %d ticks, %s brain, %d replan lines in %d files"
          % (args.ticks, "recorded" if args.debug else "production", total, len(logs)))
    if failures:
        print("PARITY BROKEN:")
        for f in failures:
            print("  - %s" % f)
        print("scratch folder kept: %s" % work)
        return 1
    if args.keep:
        print("scratch folder kept: %s" % work)
    else:
        shutil.rmtree(work, ignore_errors=True)
    print("PARITY OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
