#!/usr/bin/env python3
"""
WinBoloBotHost --quiet and --interactive.

WHAT RUNS
    WinBoloBotHost alone, a few times, on 127.0.0.1. Its only server is
    127.0.0.1:1, where nothing answers, so no bot ever runs. Each run has a
    free --listen port and its own --cachedir under --out. Every program is
    stopped by its process id.

CHECKS (one PASS/FAIL line each)
    1. interactive: with --interactive, "info" prints the expected labels on
                    stdout, "help" lists the commands, a line that is not a
                    command gets one answer line, and "quit" ends the host
                    within a few seconds with exit code 0 (as for Ctrl+C)
                    and the "[bothost] stopping" line on stderr. stdin stays
                    open, so the reader thread is still in its read.
    2. sigint:      with --interactive and stdin open, Ctrl+C (SIGINT) ends
                    the host within a few seconds with exit code 0.
    3. eof:         with --interactive and stdin closed at once, the host is
                    still running a few seconds later, used little CPU in
                    that time, and stops on SIGINT.
    4. quiet:       with --quiet, stderr is empty.
    5. quietlog:    with --quiet and WINBOLO_LOG='*=info', stderr is empty
                    (no "[bothost]" line and no line printed by SDL), and the
                    log file has the start and stop lines and the session end
                    line all the same. This run writes the
                    real log file of WinBoloBotHost (on macOS in
                    ~/Library/Application Support/WinBolo/WinBoloBotHost),
                    which rotates the files there.
    6. quieterror:  with --quiet and a --listen port that another host holds,
                    the "cannot listen" error is still on stderr and the exit
                    code is not 0.
    7. quietinfo:   with --quiet --interactive, "info" still prints on
                    stdout and stderr is empty.
    8. plain:       with neither option, stdout is empty and stderr has
                    only the expected start and stop lines. With --baseline
                    EXE (a WinBoloBotHost without these options) the two
                    stderr texts are compared, the listen port and cache
                    folder aside; a "wb_log: session end" line from the
                    baseline is left out.
    9. nostdin:     with --interactive and file descriptor 0 closed (not
                    /dev/null), the host says on stderr that it reads no
                    commands, prints no "Type help" line, runs on, and stops
                    on SIGINT. Not run on Windows.
   10. closedout:   with --interactive and stdout a pipe whose reader has
                    gone, "info" does not end the host, and "quit" then
                    stops it with exit code 0. Not run on Windows.

Usage: python3 tests/bothost_console_test.py [--build DIR] [--out DIR]
           [--baseline EXE]
Exit 0 when every check passes. The output stays in --out (default: a
folder bothost_console_<time> under the system temp folder).
"""
import argparse
import os
import re
import select
import signal
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent

INFO_LABELS = ("Bot Host:", "Running for:", "Listening on:", "Slots used:",
               "Slots free:", "Slots:", "Server:", "CPU of the bots:",
               "Free CPU:", "Keep CPU free:", "CPU per bot, measured:",
               "CPU per bot, full budget:", "Bot pool:", "Brain recordings:")


def find_exe(build_dir, name):
    for c in (build_dir / (name + ".exe"), build_dir / name,
              build_dir / "Release" / (name + ".exe")):
        if c.exists():
            return c
    return None


def free_udp_port():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


def read_text(path):
    try:
        return path.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return ""


class Host:
    """One WinBoloBotHost this test started, its stdout and stderr in
    files."""

    def __init__(self, exe, out, name, args, stdin=subprocess.PIPE, env=None,
                 port=None, stdout_pipe=False, preexec_fn=None):
        self.dir = out / name
        self.dir.mkdir(parents=True, exist_ok=True)
        self.port = port if port is not None else free_udp_port()
        self.out_path = self.dir / "stdout.txt"
        self.err_path = self.dir / "stderr.txt"
        self.cache = self.dir / "cache"
        cmd = [str(exe), "--servers", "127.0.0.1:1", "--listen",
               str(self.port), "--cachedir", str(self.cache)] + list(args)
        # stdout_pipe: stdout is a pipe this test reads (self.p.stdout) and
        # not the file.
        self.fo = None if stdout_pipe else open(self.out_path, "wb")
        self.fe = open(self.err_path, "wb")
        self.p = subprocess.Popen(
            cmd, cwd=str(self.dir), env=env, stdin=stdin,
            stdout=subprocess.PIPE if stdout_pipe else self.fo,
            stderr=self.fe, preexec_fn=preexec_fn)
        self.code = None
        self.rusage = None

    def stdout(self):
        return read_text(self.out_path)

    def stderr(self):
        return read_text(self.err_path)

    def send(self, text):
        """False when the host has ended and its stdin is gone."""
        try:
            self.p.stdin.write(text.encode("utf-8"))
            self.p.stdin.flush()
        except (BrokenPipeError, OSError):
            return False
        return True

    def running(self):
        return self.wait(0) is None

    def wait(self, timeout):
        """The exit code, or None while it runs after timeout seconds."""
        if self.code is not None:
            return self.code
        end = time.time() + timeout
        while True:
            if hasattr(os, "wait4"):
                pid, status, ru = os.wait4(self.p.pid, os.WNOHANG)
                if pid == self.p.pid:
                    self.rusage = ru
                    self.code = os.waitstatus_to_exitcode(status)
                    self.p.returncode = self.code
                    return self.code
            elif self.p.poll() is not None:
                self.code = self.p.returncode
                return self.code
            if time.time() >= end:
                return None
            time.sleep(0.05)

    def wait_out(self, text, timeout):
        end = time.time() + timeout
        while time.time() < end:
            if text in self.stdout():
                return True
            if not self.running():
                return text in self.stdout()
            time.sleep(0.05)
        return False

    def interrupt(self):
        if self.code is None:
            if os.name == "nt":
                self.p.terminate()
            else:
                self.p.send_signal(signal.SIGINT)

    def stop(self):
        """Stop this process (and only this one) by its process id."""
        if self.wait(0) is None:
            self.interrupt()
            if self.wait(10) is None:
                self.p.kill()
                self.wait(10)
        for f in (self.fo, self.fe, self.p.stdin, self.p.stdout):
            if f is None:
                continue
            try:
                f.close()
            except OSError:
                pass


def say(msg):
    print("  " + msg)


def lines_after(text, start):
    return [ln for ln in text[start:].splitlines() if ln.strip()]


def check_interactive(exe, out, hosts):
    h = Host(exe, out, "interactive", ["--interactive"])
    hosts.append(h)
    ok = h.wait_out("Type help for the list of commands", 15)
    h.send("info\n")
    ok = h.wait_out("Brain recordings:", 10) and ok
    text = h.stdout()
    missing = [lb for lb in INFO_LABELS
               if not re.search(r"^" + re.escape(lb) + " ", text, re.M)]
    if missing:
        say("info: labels missing: %s" % missing)
    if ("Server: 127.0.0.1:1, " not in text or
            ("Listening on: UDP port %d" % h.port) not in text):
        say("info: the server or the port is not shown")
        ok = False
    ok = ok and not missing

    start = len(h.stdout())
    h.send("HELP\r\n")
    got = h.wait_out("quit  ", 10)
    help_text = h.stdout()[start:]
    for word in ("info", "help", "quit"):
        if not re.search(r"^  %s " % word, help_text, re.M):
            say("help: %s is not listed" % word)
            got = False
    ok = ok and got

    start = len(h.stdout())
    h.send("  not-a-command  \n\n")
    got = h.wait_out("is not a command", 10)
    time.sleep(0.5)
    answer = lines_after(h.stdout(), start)
    if len(answer) != 1 or '"not-a-command" is not a command' not in answer[0]:
        say("bad command: answer %r" % answer)
        got = False
    ok = ok and got

    t0 = time.time()
    h.send("quit\n")
    code = h.wait(5)
    took = time.time() - t0
    stopping = "[bothost] stopping" in h.stderr()
    say("quit: exit code %s after %.1f s; stopping line on stderr: %s" %
        (code, took, stopping))
    print(text.rstrip())
    return ok and code == 0 and stopping


def check_sigint(exe, out, hosts):
    h = Host(exe, out, "sigint", ["--interactive"])
    hosts.append(h)
    ok = h.wait_out("Type help for the list of commands", 15)
    time.sleep(0.5)
    t0 = time.time()
    h.interrupt()
    code = h.wait(5)
    say("SIGINT with stdin open: exit code %s after %.1f s" %
        (code, time.time() - t0))
    return ok and code == 0


def check_eof(exe, out, hosts):
    h = Host(exe, out, "eof", ["--interactive"], stdin=subprocess.DEVNULL)
    hosts.append(h)
    time.sleep(4)
    alive = h.running()
    h.interrupt()
    code = h.wait(5)
    cpu = None
    if h.rusage is not None:
        cpu = h.rusage.ru_utime + h.rusage.ru_stime
    say("stdin closed: running after 4 s: %s; exit code %s on SIGINT; "
        "CPU time %s" % (alive, code,
                         "%.2f s" % cpu if cpu is not None else "not read"))
    # A reader thread that read the end of the input over and over would
    # take a whole core for the 4 s.
    return alive and code == 0 and (cpu is None or cpu < 2.0)


def check_quiet(exe, out, hosts):
    h = Host(exe, out, "quiet", ["--quiet"], stdin=subprocess.DEVNULL)
    hosts.append(h)
    time.sleep(2.5)
    h.interrupt()
    code = h.wait(5)
    err = h.stderr()
    bad = [ln for ln in err.splitlines() if ln.strip()]
    say("--quiet: exit code %s; lines on stderr: %d" % (code, len(bad)))
    for ln in bad[:5]:
        say("  " + ln)
    return code == 0 and not bad


def bothost_log_path():
    """Where WinBoloBotHost opens its log file (SDL's pref path)."""
    if sys.platform == "darwin":
        base = Path.home() / "Library" / "Application Support"
    elif os.name == "nt":
        base = Path(os.environ.get("APPDATA", str(Path.home())))
    else:
        base = Path(os.environ.get("XDG_DATA_HOME",
                                   str(Path.home() / ".local" / "share")))
    return base / "WinBolo" / "WinBoloBotHost" / "winbolo-bothost.log"


def check_quiet_log(exe, out, hosts):
    env = dict(os.environ)
    env["WINBOLO_LOG"] = "*=info"
    name = "console-test-%d" % os.getpid()
    h = Host(exe, out, "quietlog", ["--quiet", "--name", name],
             stdin=subprocess.DEVNULL, env=env)
    hosts.append(h)
    time.sleep(2.5)
    h.interrupt()
    code = h.wait(5)
    err = h.stderr()
    # Nothing at all: not the [bothost] lines, and not the lines SDL prints
    # with WINBOLO_LOG set (the session lines, the WB_LOG_* lines).
    bad = [ln for ln in err.splitlines() if ln.strip()]
    log = bothost_log_path()
    text = read_text(log) if log.exists() else ""
    has_start = ('[bothost] WinBoloBotHost "%s"' % name) in text
    has_stop = "[bothost] stopping" in text
    has_end = "wb_log: session end" in text
    say("--quiet with WINBOLO_LOG: exit code %s; lines on stderr: %d; log "
        "file %s: start line %s, stop line %s, session end %s" %
        (code, len(bad), log, has_start, has_stop, has_end))
    for ln in bad[:5]:
        say("  " + ln)
    return code == 0 and not bad and has_start and has_stop and has_end


def check_quiet_error(exe, out, hosts):
    first = Host(exe, out, "holder", [], stdin=subprocess.DEVNULL)
    hosts.append(first)
    time.sleep(1.5)
    h = Host(exe, out, "quieterror", ["--quiet"], stdin=subprocess.DEVNULL,
             port=first.port)
    hosts.append(h)
    code = h.wait(15)
    err = h.stderr()
    line = "Error: cannot listen on UDP port %d" % first.port
    say("--quiet on a port in use: exit code %s; error line on stderr: %s" %
        (code, line in err))
    return code not in (None, 0) and line in err


def check_quiet_info(exe, out, hosts):
    h = Host(exe, out, "quietinfo", ["--quiet", "--interactive"])
    hosts.append(h)
    h.wait_out("Type help for the list of commands", 15)
    h.send("info\n")
    ok = h.wait_out("Brain recordings:", 10)
    h.send("quit\n")
    code = h.wait(5)
    bad = [ln for ln in h.stderr().splitlines() if ln.strip()]
    say("--quiet --interactive: info on stdout: %s; exit code %s; lines on "
        "stderr: %d" % (ok, code, len(bad)))
    return ok and code == 0 and not bad


def plain_lines(h, err):
    """stderr with the run's own port and folder made the same."""
    text = err.replace(str(h.cache), "CACHE")
    text = re.sub(r"UDP port %d" % h.port, "UDP port PORT", text)
    # The date, time and process id of the macOS log prefix.
    text = re.sub(r"^\S+ \S+ WinBoloBotHost(\.\w+)?\[\d+:\d+\] ", "",
                  text, flags=re.M)
    # A --baseline build may print this line at exit with WINBOLO_LOG
    # unset; check_plain tests on its own that this build does not.
    return [ln for ln in text.splitlines() if ln != "wb_log: session end"]


def check_plain(exe, out, hosts, baseline):
    def run(path, name):
        h = Host(path, out, name, [], stdin=subprocess.DEVNULL)
        hosts.append(h)
        time.sleep(2.5)
        h.interrupt()
        code = h.wait(5)
        return h, code

    h, code = run(exe, "plain")
    got = plain_lines(h, h.stderr())
    stray = "wb_log:" in h.stderr()
    if stray:
        say("no option: a wb_log line is on stderr with WINBOLO_LOG unset")
    ok = code == 0 and h.stdout() == "" and not stray
    if baseline is not None:
        b, bcode = run(baseline, "plain_baseline")
        want = plain_lines(b, b.stderr())
        say("baseline %s: exit code %s" % (baseline, bcode))
    else:
        want = [
            '[bothost] WinBoloBotHost "Bot Host": N slots for 1 server, '
            'listening on UDP port PORT; with dynamic slots up to N, trying '
            'to keep 25% CPU free',
            "[bothost]   server 127.0.0.1:1",
            "[bothost] brain cache: CACHE",
            "[bothost] brain recordings: off (--record lets a -brain-debug "
            "server record the bots it has here)",
            "[bothost] stopping",
        ]
        got = [re.sub(r": \d+ slots for", ": N slots for", ln)
               for ln in got]
        got = [re.sub(r"up to \d+,", "up to N,", ln) for ln in got
               if ln.startswith("[bothost]")]
    same = got == want
    say("no option: exit code %s; stdout empty: %s; stderr the same as %s: "
        "%s" % (code, h.stdout() == "",
                "the baseline" if baseline else "the expected lines", same))
    if not same:
        for ln in got:
            say("  got:  " + ln)
        for ln in want:
            say("  want: " + ln)
    return ok and same


def check_no_stdin(exe, out, hosts):
    if os.name == "nt":
        say("not run on Windows")
        return True
    # stdin=None leaves fd 0 as this test's own; the child then closes it,
    # so the host starts with no fd 0 at all.
    h = Host(exe, out, "nostdin", ["--interactive"], stdin=None,
             preexec_fn=lambda: os.close(0))
    hosts.append(h)
    time.sleep(3)
    alive = h.running()
    h.interrupt()
    code = h.wait(5)
    told = "--interactive: stdin is closed" in h.stderr()
    prompt = "Type help" in h.stdout()
    say("fd 0 closed: running after 3 s: %s; said so on stderr: %s; "
        "\"Type help\" on stdout: %s; exit code %s on SIGINT" %
        (alive, told, prompt, code))
    return alive and told and not prompt and code == 0


def check_closed_stdout(exe, out, hosts):
    if os.name == "nt":
        say("not run on Windows")
        return True
    h = Host(exe, out, "closedout", ["--interactive"], stdout_pipe=True)
    hosts.append(h)
    # Wait for the first line, so the reader thread is up, then go away.
    ready, _, _ = select.select([h.p.stdout], [], [], 15)
    first = os.read(h.p.stdout.fileno(), 4096) if ready else b""
    h.p.stdout.close()
    h.send("info\n")
    time.sleep(0.5)
    h.send("info\n")
    time.sleep(1.5)
    alive = h.running()
    code_before = h.code
    if alive:
        h.send("quit\n")
    code = h.wait(5)
    say("stdout reader gone: first line read: %s; running after two info "
        "commands: %s%s; exit code %s on quit" %
        (b"Type help" in first, alive,
         "" if alive else " (ended with %s)" % code_before, code))
    return b"Type help" in first and alive and code == 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--build", type=Path, default=REPO / "linux-build")
    ap.add_argument("--out", type=Path, default=None)
    ap.add_argument("--baseline", type=Path, default=None)
    a = ap.parse_args()

    exe = find_exe(a.build.resolve(), "WinBoloBotHost")
    if exe is None:
        print("FAIL: WinBoloBotHost is not built in %s" % a.build)
        return 1
    if a.out is None:
        a.out = Path(tempfile.gettempdir()) / time.strftime(
            "bothost_console_%Y%m%d_%H%M%S")
    a.out = a.out.resolve()
    if a.baseline is not None:
        a.baseline = a.baseline.resolve()
    a.out.mkdir(parents=True, exist_ok=True)
    print("Bot Host console test: %s, output in %s" % (exe, a.out))

    checks = [
        ("interactive", lambda h: check_interactive(exe, a.out, h)),
        ("sigint", lambda h: check_sigint(exe, a.out, h)),
        ("eof", lambda h: check_eof(exe, a.out, h)),
        ("quiet", lambda h: check_quiet(exe, a.out, h)),
        ("quietlog", lambda h: check_quiet_log(exe, a.out, h)),
        ("quieterror", lambda h: check_quiet_error(exe, a.out, h)),
        ("quietinfo", lambda h: check_quiet_info(exe, a.out, h)),
        ("plain", lambda h: check_plain(exe, a.out, h, a.baseline)),
        ("nostdin", lambda h: check_no_stdin(exe, a.out, h)),
        ("closedout", lambda h: check_closed_stdout(exe, a.out, h)),
    ]
    results = []
    for name, fn in checks:
        print("%s:" % name)
        hosts = []
        try:
            ok = bool(fn(hosts))
        finally:
            for h in hosts:
                h.stop()
        results.append((name, ok))

    print()
    allok = True
    for name, ok in results:
        print("%s: %s" % ("PASS" if ok else "FAIL", name))
        allok = allok and ok
    print("output: %s" % a.out)
    return 0 if allok else 1


if __name__ == "__main__":
    sys.exit(main())
