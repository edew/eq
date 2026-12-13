#!/usr/bin/env python3
"""Golden tests: run the engines headlessly and deterministically and compare
their output (every rendered frame's hash, console logs, sampled game state)
against recorded baselines in tests/golden/.

Suites:
    nq-demos   NetQuake plays demo1-3 (-fixedfps virtual clock)
    qw-maps    QuakeWorld: qwsv opens every map, a client joins and plays a
               few seconds (run under the eqsim simulator)
    qw-play    QuakeWorld: scripted multi-player scenarios
               (tests/golden/scenarios/qw-*.sim)

Everything renders through one shared Xvfb with Mesa's llvmpipe; runs are
bit-for-bit reproducible, so any difference is a behaviour change.

    tests/golden/run_golden.py                      check every suite
    tests/golden/run_golden.py --suites qw-maps     check one suite
    tests/golden/run_golden.py --update             re-record the baselines
    tests/golden/run_golden.py --bin-dir build-asan the same, on an ASan build
    tests/golden/run_golden.py --repeat 3           also require identical reruns

The baselines depend on the Mesa version (it rasterises the frames); the
GL_VERSION line in each recorded log says which one they were made with.
"""

import argparse
import concurrent.futures
import difflib
import glob
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GOLDEN = os.path.join(ROOT, "tests", "golden")

NQ_DEMOS = ["demo1", "demo2", "demo3"]
QW_MAPS = ["start", "e1m1", "e1m2", "e1m3", "e1m4", "e1m5", "e1m6", "e1m7", "e1m8",
           "e2m1", "e2m2", "e2m3", "e2m4", "e2m5", "e2m6", "e2m7",
           "e3m1", "e3m2", "e3m3", "e3m4", "e3m5", "e3m6", "e3m7",
           "e4m1", "e4m2", "e4m3", "e4m4", "e4m5", "e4m6", "e4m7", "e4m8",
           "end", "dm1", "dm2", "dm3", "dm4", "dm5", "dm6"]
SUITES = ["nq-demos", "qw-maps", "qw-play"]
FPS = 72
WIDTH, HEIGHT = 320, 240
PROBE_SAMPLE = 10  # keep every Nth probe line in baselines (all are in the trace)

# Text that legitimately differs between builds of identical behaviour.
VOLATILE = [
    (re.compile(r"^Exe: .*\n", re.M), ""),           # __DATE__/__TIME__ of host.c
    (re.compile(r"\(Build \d+\)"), "(Build N)"),     # QW build number from __DATE__
]

# One player opening a map: join, then walk, turn, jump, fire and strafe.
QW_MAP_SCENARIO = """\
run 7
process sv qwsv +deathmatch 1 +map {map}
process c1 qwcl @frames @start=0.2 +name golden +connect {{sv}}
expect c1 cl_state == 4 by 5
at 3.5 c1 key uparrow down
at 4.5 c1 key uparrow up
at 4.6 c1 mouse 250 0
at 5.0 c1 key space tap
at 5.4 c1 key ctrl tap
at 5.8 c1 key . down
at 6.5 c1 key . up
"""


def normalise(text):
    for pattern, replacement in VOLATILE:
        text = pattern.sub(replacement, text)
    return text


def start_xvfb():
    """Start a private Xvfb and return (process, display string)."""
    rfd, wfd = os.pipe()
    proc = subprocess.Popen(
        ["Xvfb", "-displayfd", str(wfd), "-screen", "0", "640x480x24",
         "-nolisten", "tcp", "-noreset"],
        pass_fds=(wfd,), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    os.close(wfd)
    data = b""
    with os.fdopen(rfd, "rb") as f:
        while not data.endswith(b"\n"):
            chunk = f.read(1)
            if not chunk:
                proc.kill()
                sys.exit("Xvfb failed to start")
            data += chunk
    return proc, ":" + data.decode().strip()


def engine_env(display, scratch):
    """A minimal, fixed environment: nothing from the caller's shell (locale,
    driver overrides, home directory) can leak into the run."""
    return {
        "PATH": "/usr/bin:/bin",
        "DISPLAY": display,
        "HOME": scratch,
        "XDG_CACHE_HOME": scratch,
        "LC_ALL": "C",
        "LIBGL_ALWAYS_SOFTWARE": "1",
        "GALLIUM_DRIVER": "llvmpipe",
        "__GLX_VENDOR_LIBRARY_NAME": "mesa",
        "MESA_SHADER_CACHE_DISABLE": "true",
        # Quake never frees its startup allocations; leaks are not bugs here.
        "ASAN_OPTIONS": "detect_leaks=0:abort_on_error=0:exitcode=99:"
                        "detect_stack_use_after_return=1:"
                        "strict_string_checks=1:check_initialization_order=1",
        "UBSAN_OPTIONS": "print_stacktrace=1:halt_on_error=1:exitcode=98",
    }


def make_basedir(path, data_dir):
    """A clean game tree: only the paks, so no user config.cfg, autoexec or
    mesh cache can influence the run."""
    gamedir = os.path.join(path, "id1")
    os.makedirs(gamedir)
    for pak in sorted(os.listdir(data_dir)):
        if pak.lower().endswith(".pak"):
            os.symlink(os.path.join(data_dir, pak), os.path.join(gamedir, pak))


class Outcome:
    """Result of one run of one case: output files by baseline name, and
    problems that fail the case whatever the baselines say."""

    def __init__(self):
        self.files = {}
        self.problems = []
        self.secs = 0.0
        self.summary = ""


# --------------------------------------------------------------------------
# nq-demos: glquake plays a demo with -fixedfps
# --------------------------------------------------------------------------

class NQDemoCase:
    suite = "nq-demos"

    def __init__(self, demo):
        self.name = demo
        self.golden_dir = os.path.join(GOLDEN, "nq")
        self.files = [demo + ".log", demo + ".frames"]

    def run(self, ctx, work, extra=()):
        out = Outcome()
        base = os.path.join(work, "base")
        make_basedir(base, ctx.data)
        frames_path = os.path.join(work, "frames.txt")
        cmd = ["setarch", "-R", os.path.join(ctx.bin_dir, "glquake.glx"),
               "-basedir", ".", "-nosound", "-nocdaudio", "-nomouse", "-nojoy",
               "-width", str(WIDTH), "-height", str(HEIGHT),
               "-fixedfps", str(FPS), "-framelog", frames_path, "-quitafterdemo",
               *extra, "+developer", "1", "+playdemo", self.name]
        start = time.monotonic()
        try:
            proc = subprocess.run(cmd, cwd=base, env=engine_env(ctx.display, work),
                                  stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, timeout=ctx.timeout)
            code, text = proc.returncode, proc.stdout
        except subprocess.TimeoutExpired as e:
            code, text = "timeout", e.stdout or b""
        out.secs = time.monotonic() - start
        log = normalise(text.decode("latin-1"))
        frames = ""
        if os.path.exists(frames_path):
            with open(frames_path) as f:
                frames = f.read()
        out.files = {self.name + ".log": log, self.name + ".frames": frames}
        nframes = frames.count("\n")
        out.summary = "%5d frames  exit %s" % (nframes, code)
        if code != 0:
            out.problems.append("exit status %s\n%s" % (code, tail(log, 30)))
        if not nframes:
            out.problems.append("no frames rendered")
        return out

    def dump_frame(self, ctx, frame, outdir):
        with tempfile.TemporaryDirectory(dir=ctx.out) as work:
            self.run(ctx, work, extra=("-framedump", outdir, str(frame), str(frame)))
        return os.path.join(outdir, "%06d.ppm" % frame)


# --------------------------------------------------------------------------
# qw-*: scenarios under the eqsim simulator
# --------------------------------------------------------------------------

class SimCase:
    def __init__(self, suite, name, scenario_text):
        self.suite = suite
        self.name = name
        self.scenario = scenario_text
        self.golden_dir = os.path.join(GOLDEN, suite, name)
        procs = re.findall(r"^process\s+(\S+)\s+(\S+)(.*)$", scenario_text, re.M)
        self.files = ["trace"]
        for pname, _program, rest in procs:
            self.files.append(pname + ".log")
            if "@frames" in rest:
                self.files += [pname + ".frames", pname + ".probe"]

    def run(self, ctx, work):
        out = Outcome()
        scenario_path = os.path.join(work, "scenario.sim")
        with open(scenario_path, "w") as f:
            f.write(self.scenario)
        simout = os.path.join(work, "out")
        cmd = [ctx.eqsim, "run", scenario_path, "--out", simout,
               "--bin-dir", ctx.bin_dir, "--data", ctx.data,
               "--qwprogs", ctx.qwprogs, "--display", ctx.display]
        start = time.monotonic()
        try:
            proc = subprocess.run(cmd, cwd=work, env=engine_env(ctx.display, work),
                                  stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, timeout=ctx.timeout)
            code, text = proc.returncode, proc.stdout.decode("latin-1")
        except subprocess.TimeoutExpired as e:
            code, text = "timeout", (e.stdout or b"").decode("latin-1")
        out.secs = time.monotonic() - start
        if code != 0:
            out.problems.append("eqsim exit status %s\n%s" % (code, tail(text, 40)))
        trace = re.search(r"^trace (\w+)", text, re.M)
        out.files["trace"] = (trace.group(1) + "\n") if trace else ""
        for name in self.files:
            if name == "trace":
                continue
            path = os.path.join(simout, name)
            content = ""
            if os.path.exists(path):
                with open(path, encoding="latin-1") as f:
                    content = f.read()
            if name.endswith(".log"):
                content = normalise(content)
            elif name.endswith(".probe"):
                lines = content.splitlines(keepends=True)
                content = "".join(l for i, l in enumerate(lines)
                                  if i % PROBE_SAMPLE == 0 or i == len(lines) - 1)
            out.files[name] = content
        nframes = sum(out.files[n].count("\n") for n in self.files if n.endswith(".frames"))
        out.summary = "%5d frames  trace %s" % (nframes, out.files["trace"].strip() or "-")
        return out

    def dump_frame(self, ctx, frame, outdir):
        return None


def tail(text, n):
    return "".join(text.splitlines(keepends=True)[-n:])


def make_cases(suites, only):
    cases = []
    if "nq-demos" in suites:
        cases += [NQDemoCase(d) for d in NQ_DEMOS]
    if "qw-maps" in suites:
        cases += [SimCase("qw-maps", m, QW_MAP_SCENARIO.format(map=m)) for m in QW_MAPS]
    if "qw-play" in suites:
        for path in sorted(glob.glob(os.path.join(GOLDEN, "scenarios", "qw-*.sim"))):
            name = os.path.splitext(os.path.basename(path))[0]
            with open(path) as f:
                cases.append(SimCase("qw-play", name, f.read()))
    if only:
        cases = [c for c in cases if c.name in only]
    return cases


# --------------------------------------------------------------------------

def first_line_mismatch(expected, actual):
    e, a = expected.splitlines(), actual.splitlines()
    for i, (x, y) in enumerate(zip(e, a)):
        if x != y:
            return i
    return None if len(e) == len(a) else min(len(e), len(a))


def check_case(ctx, case):
    """Returns a list of failure messages (empty on success)."""
    label = "%s/%s" % (case.suite, case.name)
    runs = []
    for r in range(ctx.repeat):
        work = tempfile.mkdtemp(dir=ctx.out, prefix=case.name + "-")
        runs.append(case.run(ctx, work))
        shutil.rmtree(work, ignore_errors=True)
    out = runs[0]
    print("  %-18s %5.1fs  %s" % (label, out.secs, out.summary), flush=True)

    failures = ["%s: %s" % (label, p) for p in out.problems]
    for i, other in enumerate(runs[1:], 2):
        for name in case.files:
            if other.files.get(name) != out.files.get(name):
                n = first_line_mismatch(out.files.get(name, ""), other.files.get(name, ""))
                failures.append("%s: run %d differs from run 1 in %s at line %s "
                                "(nondeterminism)" % (label, i, name, n))
                break

    if ctx.update:
        if not failures:
            os.makedirs(case.golden_dir, exist_ok=True)
            for name in case.files:
                with open(os.path.join(case.golden_dir, name), "w", encoding="latin-1") as f:
                    f.write(out.files.get(name, ""))
        return failures

    actual_dir = os.path.join(ctx.out, case.suite, case.name)
    for name in case.files:
        golden_path = os.path.join(case.golden_dir, name)
        if not os.path.exists(golden_path):
            failures.append("%s: no baseline %s (run with --update)"
                            % (label, os.path.relpath(golden_path, ROOT)))
            continue
        with open(golden_path, encoding="latin-1") as f:
            expected = f.read()
        actual = out.files.get(name, "")
        if expected == actual:
            continue
        os.makedirs(actual_dir, exist_ok=True)
        with open(os.path.join(actual_dir, name), "w", encoding="latin-1") as f:
            f.write(actual)
        if name == "trace":
            failures.append("%s: trace hash differs (golden %s, actual %s): some packet, "
                            "log line or probe changed" % (label, expected.strip(),
                                                           actual.strip()))
        elif name.endswith(".frames"):
            n = first_line_mismatch(expected, actual)
            e, a = expected.splitlines(), actual.splitlines()
            bad = sum(1 for x, y in zip(e, a) if x != y)
            msg = ("%s: %s differs: first at line %d, %d of %d differ (golden %d, actual %d)"
                   % (label, name, n, bad, min(len(e), len(a)), len(e), len(a)))
            if n < len(e) and n < len(a):
                msg += "\n    golden: %s\n    actual: %s" % (e[n], a[n])
            frame = int(a[n].split()[0]) if n < len(a) else None
            if ctx.dump and frame is not None:
                path = case.dump_frame(ctx, frame, actual_dir)
                if path:
                    msg += "\n    actual frame saved to %s" % path
            failures.append(msg)
        else:
            diff = list(difflib.unified_diff(
                expected.splitlines(keepends=True), actual.splitlines(keepends=True),
                "golden/" + name, "actual/" + name))
            shown = "".join(diff[:ctx.diff_lines])
            if len(diff) > ctx.diff_lines:
                shown += "... (%d more diff lines)\n" % (len(diff) - ctx.diff_lines)
            failures.append("%s: %s differs\n%s" % (label, name, shown))
    return failures


def main():
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--bin-dir", default=os.path.join(ROOT, "build"),
                   help="engine binaries (glquake.glx, glqwcl.glx, qwsv)")
    p.add_argument("--eqsim", default=os.path.join(ROOT, "build", "eqsim"))
    p.add_argument("--data", default=os.path.join(ROOT, "id1"),
                   help="directory holding pak0.pak (and pak1.pak)")
    p.add_argument("--qwprogs", default=os.path.join(ROOT, "qw-qc", "qwprogs.dat"))
    p.add_argument("--out", default=None,
                   help="where actual results of failing cases are written "
                        "(default <bin-dir>/golden-out)")
    p.add_argument("--suites", nargs="+", default=SUITES, choices=SUITES)
    p.add_argument("--cases", nargs="+", default=None, help="only these case names")
    p.add_argument("--update", action="store_true", help="re-record baselines")
    p.add_argument("--repeat", type=int, default=1,
                   help="run each case N times and require identical results")
    p.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    p.add_argument("--timeout", type=float, default=300)
    p.add_argument("--no-dump", dest="dump", action="store_false",
                   help="don't re-run to save the first differing frame")
    p.add_argument("--diff-lines", type=int, default=60)
    ctx = p.parse_args()

    ctx.bin_dir = os.path.abspath(ctx.bin_dir)
    ctx.data = os.path.abspath(ctx.data)
    ctx.qwprogs = os.path.abspath(ctx.qwprogs)
    ctx.eqsim = os.path.abspath(ctx.eqsim)
    ctx.out = os.path.abspath(ctx.out or os.path.join(ctx.bin_dir, "golden-out"))
    if not os.path.exists(os.path.join(ctx.data, "pak0.pak")):
        sys.exit("%s/pak0.pak not found (use --data)" % ctx.data)
    if shutil.which("Xvfb") is None:
        sys.exit("Xvfb not found (apt install xvfb)")
    needed = []
    if "nq-demos" in ctx.suites:
        needed.append(os.path.join(ctx.bin_dir, "glquake.glx"))
    if set(ctx.suites) & {"qw-maps", "qw-play"}:
        needed += [os.path.join(ctx.bin_dir, "glqwcl.glx"), os.path.join(ctx.bin_dir, "qwsv"),
                   ctx.eqsim]
    for path in needed:
        if not os.path.exists(path):
            sys.exit("%s not found; build it first" % path)
    shutil.rmtree(ctx.out, ignore_errors=True)
    os.makedirs(ctx.out)

    cases = make_cases(ctx.suites, ctx.cases)
    xvfb, ctx.display = start_xvfb()
    print("golden: %d cases, %s on %s%s" % (len(cases), os.path.relpath(ctx.bin_dir, ROOT),
                                            ctx.display,
                                            " (updating baselines)" if ctx.update else ""),
          flush=True)
    start = time.monotonic()
    try:
        with concurrent.futures.ThreadPoolExecutor(ctx.jobs) as pool:
            results = list(pool.map(lambda c: check_case(ctx, c), cases))
    finally:
        xvfb.terminate()
        xvfb.wait()

    failures = [f for r in results for f in r]
    for f in failures:
        print("FAIL " + f, file=sys.stderr)
    elapsed = time.monotonic() - start
    if failures:
        print("golden: %d failure(s) in %.0fs; actual results in %s"
              % (len(failures), elapsed, os.path.relpath(ctx.out, ROOT)), file=sys.stderr)
        return 1
    print("golden: %s in %.0fs" % ("baselines recorded" if ctx.update else "all cases match",
                                   elapsed))
    return 0


if __name__ == "__main__":
    sys.exit(main())
