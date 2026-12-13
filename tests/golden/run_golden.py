#!/usr/bin/env python3
"""Golden tests: play the shareware/registered demos headlessly and compare
every rendered frame and the console log against recorded baselines.

Each demo runs in its own process, in parallel, against one shared Xvfb with
Mesa's llvmpipe software rasteriser.  The engine runs with a virtual clock
(-fixedfps), so a run is bit-for-bit reproducible: any change in a frame hash
or in the console output is a behaviour change.

    tests/golden/run_golden.py                  check against the baselines
    tests/golden/run_golden.py --update         re-record the baselines
    tests/golden/run_golden.py --bin build-asan/glquake.glx
    tests/golden/run_golden.py --repeat 3       also check run-to-run stability

The baselines depend on the Mesa version (it rasterises the frames); the
GL_VERSION line in the recorded log says which one they were made with.
"""

import argparse
import concurrent.futures
import difflib
import os
import shutil
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DEFAULT_GOLDEN = os.path.join(ROOT, "tests", "golden", "nq")

DEMOS = ["demo1", "demo2", "demo3"]
FPS = 72
WIDTH, HEIGHT = 320, 240

# Lines that legitimately differ between builds of identical behaviour.
VOLATILE_PREFIXES = ("Exe: ",)  # __DATE__/__TIME__ of host.c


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
    env = {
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
    return env


def make_basedir(path, data_dir):
    """A clean game tree: only the paks, so no user config.cfg, autoexec or
    mesh cache can influence the run."""
    gamedir = os.path.join(path, "id1")
    os.makedirs(gamedir)
    for pak in sorted(os.listdir(data_dir)):
        if pak.lower().endswith(".pak"):
            os.symlink(os.path.join(data_dir, pak), os.path.join(gamedir, pak))


def run_demo(args, display, demo, workdir, extra=()):
    """Play one demo; returns (exit code, normalised log, frame lines, secs)."""
    base = os.path.join(workdir, "base")
    make_basedir(base, args.data)
    frames_path = os.path.join(workdir, "frames.txt")
    # setarch -R disables address-space randomisation, so even code that
    # reads uninitialised memory or orders things by pointer behaves the
    # same on every run.
    cmd = ["setarch", "-R", os.path.abspath(args.bin),
           "-basedir", ".", "-nosound", "-nocdaudio", "-nomouse", "-nojoy",
           "-width", str(WIDTH), "-height", str(HEIGHT),
           "-fixedfps", str(FPS), "-framelog", frames_path, "-quitafterdemo",
           *extra,
           "+developer", "1", "+playdemo", demo]
    start = time.monotonic()
    try:
        proc = subprocess.run(cmd, cwd=base, env=engine_env(display, workdir),
                              stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, timeout=args.timeout)
        code, out = proc.returncode, proc.stdout
    except subprocess.TimeoutExpired as e:
        code, out = "timeout", e.stdout or b""
    secs = time.monotonic() - start
    log = [line for line in out.decode("latin-1").splitlines(keepends=True)
           if not line.startswith(VOLATILE_PREFIXES)]
    frames = []
    if os.path.exists(frames_path):
        with open(frames_path) as f:
            frames = f.readlines()
    return code, "".join(log), frames, secs


def first_frame_mismatch(expected, actual):
    for i, (e, a) in enumerate(zip(expected, actual)):
        if e != a:
            return i
    if len(expected) != len(actual):
        return min(len(expected), len(actual))
    return None


def dump_frame(args, display, demo, frame, outdir):
    """Re-run the demo, saving frame `frame` as a PPM for inspection."""
    with tempfile.TemporaryDirectory(dir=args.out) as work:
        run_demo(args, display, demo, work,
                 extra=("-framedump", outdir, str(frame), str(frame)))
    return os.path.join(outdir, "%06d.ppm" % frame)


def check_demo(args, display, demo):
    """Returns a list of failure messages (empty on success)."""
    golden_log = os.path.join(args.golden, demo + ".log")
    golden_frames = os.path.join(args.golden, demo + ".frames")
    runs = []
    for r in range(args.repeat):
        with tempfile.TemporaryDirectory(dir=args.out) as work:
            runs.append(run_demo(args, display, demo, work))

    failures = []
    code, log, frames, secs = runs[0]
    print("  %-6s %5d frames  %5.1fs  exit %s" % (demo, len(frames), secs, code),
          flush=True)
    if code != 0:
        failures.append("%s: exit status %s\n%s" % (demo, code,
                        "".join(log.splitlines(keepends=True)[-30:])))
    if not frames:
        failures.append("%s: no frames rendered" % demo)

    for i, (c2, log2, frames2, _) in enumerate(runs[1:], 2):
        if log2 != log or frames2 != frames:
            n = first_frame_mismatch(frames, frames2)
            failures.append("%s: run %d differs from run 1 (nondeterminism; "
                            "first differing frame: %s, logs %s)"
                            % (demo, i, n, "equal" if log2 == log else "differ"))

    if args.update:
        if not failures:
            with open(golden_log, "w", encoding="latin-1") as f:
                f.write(log)
            with open(golden_frames, "w") as f:
                f.writelines(frames)
        return failures

    if not os.path.exists(golden_log) or not os.path.exists(golden_frames):
        return failures + ["%s: no baseline (run with --update)" % demo]

    with open(golden_log, encoding="latin-1") as f:
        expected_log = f.read()
    with open(golden_frames) as f:
        expected_frames = f.readlines()

    if log != expected_log:
        diff = list(difflib.unified_diff(
            expected_log.splitlines(keepends=True), log.splitlines(keepends=True),
            "golden/" + demo + ".log", "actual/" + demo + ".log"))
        shown = "".join(diff[:args.diff_lines])
        if len(diff) > args.diff_lines:
            shown += "... (%d more diff lines)\n" % (len(diff) - args.diff_lines)
        failures.append("%s: console log differs\n%s" % (demo, shown))
        actual_path = os.path.join(args.out, demo + ".log")
        with open(actual_path, "w", encoding="latin-1") as f:
            f.write(log)

    n = first_frame_mismatch(expected_frames, frames)
    if n is not None:
        bad = sum(1 for e, a in zip(expected_frames, frames) if e != a)
        msg = ("%s: frames differ: first at frame %d, %d of %d differ "
               "(golden %d frames, actual %d)"
               % (demo, n, bad, min(len(expected_frames), len(frames)),
                  len(expected_frames), len(frames)))
        if n < len(expected_frames) and n < len(frames):
            msg += "\n    golden: %s    actual: %s" % (expected_frames[n],
                                                      frames[n])
        if args.dump and n < len(frames):
            outdir = os.path.join(args.out, demo + "-frames")
            os.makedirs(outdir, exist_ok=True)
            msg += "\n    actual frame saved to %s" % dump_frame(
                args, display, demo, n, outdir)
        failures.append(msg)
        with open(os.path.join(args.out, demo + ".frames"), "w") as f:
            f.writelines(frames)
    return failures


def main():
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--bin", default=os.path.join(ROOT, "build", "glquake.glx"))
    p.add_argument("--data", default=os.path.join(ROOT, "id1"),
                   help="directory holding pak0.pak (and pak1.pak)")
    p.add_argument("--golden", default=DEFAULT_GOLDEN)
    p.add_argument("--out", default=os.path.join(ROOT, "build", "golden-out"),
                   help="where actual results of failing demos are written")
    p.add_argument("--demos", nargs="+", default=DEMOS)
    p.add_argument("--update", action="store_true", help="re-record baselines")
    p.add_argument("--repeat", type=int, default=1,
                   help="run each demo N times and require identical results")
    p.add_argument("--timeout", type=float, default=300)
    p.add_argument("--no-dump", dest="dump", action="store_false",
                   help="don't re-run to save the first differing frame")
    p.add_argument("--diff-lines", type=int, default=60)
    args = p.parse_args()

    if not os.path.exists(args.bin):
        sys.exit("%s not found; build it first" % args.bin)
    if not os.path.exists(os.path.join(args.data, "pak0.pak")):
        sys.exit("%s/pak0.pak not found (use --data)" % args.data)
    if shutil.which("Xvfb") is None:
        sys.exit("Xvfb not found (apt install xvfb)")
    os.makedirs(args.golden, exist_ok=True)
    shutil.rmtree(args.out, ignore_errors=True)
    os.makedirs(args.out)

    xvfb, display = start_xvfb()
    print("golden: %s on %s%s" % (os.path.relpath(args.bin, ROOT), display,
                                  " (updating baselines)" if args.update else ""),
          flush=True)
    try:
        with concurrent.futures.ThreadPoolExecutor(len(args.demos)) as pool:
            results = list(pool.map(lambda d: check_demo(args, display, d),
                                    args.demos))
    finally:
        xvfb.terminate()
        xvfb.wait()

    failures = [f for r in results for f in r]
    for f in failures:
        print("FAIL " + f, file=sys.stderr)
    if failures:
        print("golden: %d failure(s); actual results in %s"
              % (len(failures), os.path.relpath(args.out, ROOT)), file=sys.stderr)
        return 1
    print("golden: %s" % ("baselines recorded in " + os.path.relpath(args.golden, ROOT)
                          if args.update else "all demos match"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
