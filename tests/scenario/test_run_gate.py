#!/usr/bin/env python3
"""Checks of run_gate.py's print2 reading, with no server and no game.

    python3 tests/scenario/test_run_gate.py

Exit 0 when every check passes.
"""
import os
import shutil
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import run_gate  # noqa: E402

fails = 0


def check(name, ok):
    global fails
    print(("ok   " if ok else "FAIL ") + name)
    if not ok:
        fails += 1


def make_job(tmp, name, opts, label):
    job = run_gate.Job(name, opts, "", "", tmp)
    job.build_dir = tmp
    job.label = label
    job.sessions_before = set()
    job.verdict = "PASS"
    open(job.log_path, "w").close()
    return job


def add_session(tmp, dirname, files):
    d = os.path.join(tmp, "debug_sessions", dirname)
    os.makedirs(d)
    for f, text in files.items():
        with open(os.path.join(d, f), "w", encoding="utf-8") as fh:
            fh.write(text)


# (b) (c) labels
L = run_gate.session_label
check("no caller label: g_<name>", L("blitz_safety_S1") == "g_blitz_safety_S1")
check("caller label keeps the arena name", L("blitz_safety_S1", "night") == "night_blitz_safety_S1")
check("two arenas, one caller label: two labels",
      L("blitz_safety_S1", "x") != L("blitz_safety_S4", "x"))
a = L("pilltake_v2_double_take_far_a")
b = L("pilltake_v2_double_take_far_b")
check("long label fits 23 chars", len(a) <= run_gate.LABEL_MAX and len(b) <= run_gate.LABEL_MAX)
check("long names with the same first 23 chars differ", a != b)
check("label keeps only [A-Za-z0-9_-]", L("a.b c", "x/y") == "xy_abc")

tmp = tempfile.mkdtemp(prefix="rg_test_")
try:
    # (a) print2_not= only, no session written: FAIL
    j = make_job(tmp, "only_not", {"print2_not": "BLITZ_GO\\s"}, "g_only_not")
    j.check_print2()
    check("print2_not= with no session: FAIL", j.verdict == "FAIL" and "no debug session" in j.why)

    # session of another arena whose label ends in ours: not read
    add_session(tmp, "20261208_120000_1_x_g_only_not", {"print2_bot0.log": "BLITZ_GO now\n"})
    j = make_job(tmp, "only_not", {"print2_not": "BLITZ_GO\\s"}, "g_only_not")
    check("other label with our label as a suffix is not ours", j.new_sessions() == [])

    # our own session, no unwanted line: PASS
    add_session(tmp, "20261208_120000_1_g_only_not", {"print2_bot0.log": "BLITZ_WAIT\n"})
    j = make_job(tmp, "only_not", {"print2_not": "BLITZ_GO\\s"}, "g_only_not")
    j.check_print2()
    check("print2_not= with a clean session: PASS", j.verdict == "PASS")

    # (d) .zst with no zstandard module: FAIL with a reason, no exception
    add_session(tmp, "20261208_120100_1_g_zst", {"print2_bot0.zst": "not really zstd"})
    j = make_job(tmp, "zst", {"print2": "BLITZ_GO"}, "g_zst")
    saved = sys.modules.get("zstandard", "absent")
    sys.modules["zstandard"] = None          # import now raises ImportError
    try:
        j.check_print2()
        check(".zst without zstandard: FAIL with reason",
              j.verdict == "FAIL" and "zstandard" in j.why)
    except Exception as e:  # noqa: BLE001
        check(".zst without zstandard: no exception (%r)" % e, False)
    finally:
        if saved == "absent":
            del sys.modules["zstandard"]
        else:
            sys.modules["zstandard"] = saved
finally:
    shutil.rmtree(tmp, ignore_errors=True)

print("%d failed" % fails)
sys.exit(1 if fails else 0)
