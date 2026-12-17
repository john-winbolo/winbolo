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

# ── LOG CHECKS: parser and evaluator ────────────────────────────────────
P = run_gate.parse_log_check


def bad_line(text):
    try:
        P(text)
    except run_gate.LogCheckError:
        return True
    return False


def run1(text, logs):
    return run_gate.eval_log_check(P(text), run_gate.BotLogs(logs))[0]


check("parse: mode, id, bots, first, tick, main, until, joins, each, count, where",
      (lambda c: c["mode"] == "expect" and c["id"] == "x" and c["bots"] == [0, 2]
       and c["first"] and c["tick"] == (5, 9) and c["main"].pattern == "A (?P<a>\\d+)"
       and c["until"].pattern == "STOP" and [k for k, _ in c["steps"]] == ["with", "each"]
       and c["count"] == (None, ">=", 2) and c["where"] == "a > 1")(
          P("expect id=x bot=0,2 first tick=5..9 /A (?P<a>\\d+)/ until /STOP/ "
            "with /B/ each /C/ count>=2 where a > 1")))
check("parse: a slash in a regex is \\/", P("expect /a\\/b/")["main"].pattern == "a/b")
check("parse: a regex may hold spaces", P("forbid /a b c/")["main"].search("xa b c"))
check("parse: no id names the check by its line", P("forbid /Q/")["id"])
check("parse: bad mode refused", bad_line("maybe /x/"))
check("parse: unclosed regex refused", bad_line("expect /x"))
check("parse: bad regex refused", bad_line("expect /(/"))
check("parse: two main patterns refused", bad_line("expect /x/ /y/"))
check("parse: a join with no regex refused", bad_line("expect /x/ with"))
check("parse: where with a call outside the list refused",
      bad_line("expect /x/ where __import__('os')"))
check("parse: where with an attribute refused", bad_line("expect /x/ where a.b"))
check("parse: unknown word refused", bad_line("expect /x/ sometimes"))
check("parse: count with a bad operator refused", bad_line("expect /x/ count~3"))

L0 = ("===TICK 1===\nA 1\nB 7\n===TICK 2===\nA 2\nSTOP\n===TICK 3===\n"
      "A 3\nDUMP self=(10,10) | ty0#1@(12,10)info=0x1 ty0#2@(11,10)info=0x0\n")
L1 = "===TICK 1===\nB 1\n===TICK 2===\nZ p0\n"
LOGS = {0: [L0], 1: [L1]}

check("expect: a hit passes", run1("expect /A (?P<a>\\d+)/ where a == 2", LOGS))
check("expect: no hit fails", not run1("expect /A (?P<a>\\d+)/ where a == 9", LOGS))
check("expect: a group that reads as a number is a number",
      run1("expect /A (?P<a>\\d+)/ where a + 1 == 4", LOGS))
check("forbid: a hit fails", not run1("forbid /A 3/", LOGS))
check("forbid: no hit passes", run1("forbid /A 4/", LOGS))
check("every: one miss fails", not run1("every bot=0 /A (?P<a>\\d+)/ where a < 3", LOGS))
check("every: all hold passes", run1("every bot=0 /A (?P<a>\\d+)/ where a < 4", LOGS))
check("every: no main line passes", run1("every /NOPE/ where False", LOGS))
check("bot=: reads only that bot", not run1("expect bot=1 /A/", LOGS))
check("first: only the first line per bot", not run1("expect first /A (?P<a>\\d+)/ where a == 2", LOGS))
check("tick=a..b: only lines in the range", not run1("expect tick=2..3 /A 1/", LOGS)
      and run1("expect tick=2..3 /A 3/", LOGS))
check("tick from the ===TICK marker", run1("expect /A 2/ where tick == 2", LOGS))
check("until: lines at or after the stop tick are dropped",
      not run1("expect until /STOP/ /A 2/", LOGS) and run1("expect until /STOP/ /A 1/", LOGS))
check("until with no stop line: no limit", run1("expect until /NEVER/ /A 3/", LOGS))
check("with: same bot, same tick", run1("expect /A 1/ with /B (?P<b>\\d+)/ where b == 7", LOGS)
      and not run1("expect /A 2/ with /B/", LOGS))
check("withbot: same bot, any tick", run1("expect /A 3/ withbot /B (?P<b>\\d+)/ where b == 7", LOGS)
      and not run1("expect /A 3/ withbot /Z/", LOGS))
check("withany: any bot, jbot and jtick", run1(
    "expect bot=0 /A 3/ withany /Z p(?P<z>\\d+)/ where z == bot and jbot == 1 and jtick == 2", LOGS))
check("a name in two patterns must agree",
      not run1("expect /A (?P<n>\\d+)/ with /B (?P<n>\\d+)/", LOGS))
check("each: objects of one line", run1(
    "expect /DUMP self=\\((?P<sx>\\d+),(?P<sy>\\d+)\\)/ each "
    "/ty0#\\d+@\\((?P<x>\\d+),(?P<y>\\d+)\\)info=0x(?P<i>[0-9A-Fa-f]+)/ "
    "where hexint(i) & 1 and mdist(sx, sy, x, y) == 2", LOGS))
check("each: hostile bit filters the 0x0 tank", not run1(
    "expect /DUMP self=\\((?P<sx>\\d+),(?P<sy>\\d+)\\)/ each "
    "/ty0#\\d+@\\((?P<x>\\d+),(?P<y>\\d+)\\)info=0x(?P<i>[0-9A-Fa-f]+)/ "
    "where hexint(i) & 1 and mdist(sx, sy, x, y) == 1", LOGS))
check("dist is straight line", run1("expect /A 1/ where dist(0, 0, 3, 4) == 5", LOGS))
check("words splits on spaces", run1("expect /A 1/ where len(words('p1 p2')) == 2", LOGS))
check("count<op>n", run1("expect bot=0 /A/ count==3", LOGS) and not run1("expect bot=0 /A/ count<3", LOGS))
check("distinct(name)<op>n", run1("expect /(?:A|B) (?P<v>\\d+)/ distinct(v)==4", LOGS)
      and not run1("expect /(?:A|B) (?P<v>\\d+)/ distinct(v)==1", LOGS))
check("where error is a FAIL with a message, not an exception",
      (lambda r: r[0] is False or r[0] is True)(
          run_gate.run_log_checks([P("expect /A/ where nosuch > 1")],
                                  run_gate.BotLogs(LOGS))[0][1:]) and
      run_gate.run_log_checks([P("expect /A/ where nosuch > 1")],
                              run_gate.BotLogs(LOGS))[0][1] is False)

# sanity rows
R = run_gate.run_log_checks
check("no logs at all: log checks need -brain-debug",
      (lambda r: len(r) == 1 and not r[0][1] and "-brain-debug" in r[0][2])(
          R([P("expect bot=0 /A/")], run_gate.BotLogs({}))))
check("a named bot with no log: FAIL naming -brain-debug",
      any(not ok and "-brain-debug" in msg
          for _, ok, msg in R([P("expect bot=5 /A/")], run_gate.BotLogs(LOGS))))
check("a named bot with no ===TICK marker: FAIL",
      any(not ok and "TICK" in msg
          for _, ok, msg in R([P("expect bot=0 /A/")], run_gate.BotLogs({0: ["A 1\n"]}))))
check("a named bot with a Lua error: FAIL",
      any(not ok and "Lua error" in msg for _, ok, msg in R(
          [P("expect bot=0 /A/")],
          run_gate.BotLogs({0: ["===TICK 1===\nA 1\nfoo.lua:12: attempt to index nil\n"]}))))
check("clean logs, passing check: every row ok",
      all(ok for _, ok, _m in R([P("expect bot=0 /A/")], run_gate.BotLogs(LOGS))))

# the Job: a PASS turns into a FAIL on a failed check, and no session fails loudly
tmp = tempfile.mkdtemp(prefix="rg_test_")
try:
    j = make_job(tmp, "logchk", {"log": ["expect bot=0 /A 3/"]}, "g_logchk")
    j.check_logs()
    check("log checks, no session: FAIL, log checks need -brain-debug",
          j.verdict == "FAIL" and "log checks need -brain-debug" in j.why)
    add_session(tmp, "20261217_120000_1_g_logchk", {"print2_bot0.log": L0})
    j = make_job(tmp, "logchk", {"log": ["expect bot=0 /A 3/"]}, "g_logchk")
    j.check_logs()
    check("log checks hold: PASS stays", j.verdict == "PASS")
    j = make_job(tmp, "logchk", {"log": ["forbid bot=0 /A 3/"]}, "g_logchk")
    j.check_logs()
    check("a log check fails: PASS becomes FAIL", j.verdict == "FAIL" and j.why.startswith("log "))
    with open(j.log_path, encoding="utf-8") as fh:
        check("each check writes a [gate] log line", "[gate] log FAIL" in fh.read())
    j = make_job(tmp, "logchk", {"log": ["expect bot=0 /A 3/"]}, "g_logchk")
    j.verdict, j.why = "FAIL", "world said no"
    j.check_logs()
    check("a world FAIL stays a FAIL with its own reason", j.why == "world said no")
    check("log checks switch on -brain-debug", j.wants_print2())
finally:
    shutil.rmtree(tmp, ignore_errors=True)

# every arena's log lines parse
here = os.path.dirname(os.path.abspath(__file__))
for f in sorted(os.listdir(here)):
    if f.endswith(".scenario.lua"):
        name = f[:-len(".scenario.lua")]
        lines = run_gate.gate_options(name)["log"]
        if lines:
            try:
                [P(t) for t in lines]
                check("%s: %d log line(s) parse" % (name, len(lines)), True)
            except run_gate.LogCheckError as e:
                check("%s: log lines parse (%s)" % (name, e), False)

print("%d failed" % fails)
sys.exit(1 if fails else 0)
