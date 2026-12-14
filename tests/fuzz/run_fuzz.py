#!/usr/bin/env python3
"""Run the fuzzers and report crashes whose signature is not yet known.

The libFuzzer harnesses (build-fuzz/<harness>, make fuzz-build) run side by
side in fork mode, carrying on past crashes and timeouts. Each artifact is
then run again on its own to get its stack, and reduced to a signature:
the error kind plus the first three engine frames (as eqsim does). The
simulation fuzzer (eqsim fuzz qw|nq on build-stub-asan/) runs too.

Known signatures are in tests/fuzz/known/<harness>.txt (sim-qw.txt and
sim-nq.txt for eqsim), one per line: signature, a tab, a note. Bugs found
are recorded, not fixed: --record adds new signatures there and copies the
input to tests/fuzz/crashes/<harness>/. The exit status is 1 if anything
new was found and not recorded.

  tests/fuzz/run_fuzz.py [--time 30] [--harness H ...] [--sim 200] [--record]
"""

import argparse
import concurrent.futures
import hashlib
import os
import re
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
FUZZ_BUILD = os.path.join(ROOT, "build-fuzz")
KNOWN = os.path.join(ROOT, "tests", "fuzz", "known")
CRASHES = os.path.join(ROOT, "tests", "fuzz", "crashes")

HARNESSES = ["nq_demo", "nq_sv_message", "nq_cmd", "nq_model", "nq_wad", "nq_pak",
             "nq_progs", "qw_demo", "qw_skin", "qw_sv_packet"]

TIMEOUT_SECS = 10

# C++ frames carry a parameter list, "in f(char const*) /path/file.cpp:12:3":
# the signature keeps only the function name.
FRAME = re.compile(r"#\d+ 0x[0-9a-f]+ in ([^\s(]+)(?:\([^\n]*?\))? (\S+)")
SKIP_FUNCS = re.compile(r"^(__asan|__interceptor|__sanitizer|__ubsan|fuzzer::|std::|"
                        r"LLVMFuzzerTestOneInput$|fuzz_|nq_|qwcl_|simulator_|worker$|"
                        r"messages?_next$|packets_play$|frame_run$|"
                        r"memcpy$|memmove$|memset$|strcpy$|strcat$|strlen$|printf_common|"
                        r"vsnprintf$|sprintf$|abort$|raise$|_exit$|exit$|___interceptor|"
                        r"asan_thread_start$|start_thread$|clone3?$|pthread_)")


def signature(report):
    """Error kind and the first three engine frames of a sanitizer or
    libFuzzer report, or None if there is no error in it."""
    m = re.search(r"ERROR: (AddressSanitizer|UndefinedBehaviorSanitizer): ([\w-]+)"
                  r"|ERROR: (libFuzzer): (deadly signal|fuzz target exited|timeout|out-of-memory"
                  r"|malloc limit|[\w-]+)", report)
    if not m:
        m2 = re.search(r"runtime error: ([^\n]{0,60})", report)
        if not m2:
            return None
        kind = "ubsan:" + re.sub(r"\d+", "N", m2.group(1).split(" for ")[0]).replace(" ", "-")
        rest = report[m2.end():]
    else:
        kind = (m.group(2) or m.group(4)).replace(" ", "-")
        if m.group(3):
            kind = {"deadly-signal": "signal", "fuzz-target exited": "exit"}.get(kind, kind)
        if "out-of-memory" in kind or "malloc-limit" in kind:
            return "oom"
        rest = report[m.end():]
    frames = []
    for fm in FRAME.finditer(rest):
        fn, where = fm.group(1), fm.group(2)
        if SKIP_FUNCS.search(fn) or "/tests/fuzz/harness/" in where or "(" in where:
            continue
        where = os.path.basename(where).split(":")[0]
        frames.append("%s@%s" % (fn, where))
        if len(frames) == 3:
            break
    return " ".join(["crash:" + kind] + frames)


def load_known(name):
    path = os.path.join(KNOWN, name + ".txt")
    known = {}
    if os.path.exists(path):
        with open(path) as f:
            for line in f:
                line = line.rstrip("\n")
                if line and not line.startswith("#"):
                    sig, _, note = line.partition("\t")
                    known[sig] = note
    return known


def append_known(name, sig, note):
    os.makedirs(KNOWN, exist_ok=True)
    with open(os.path.join(KNOWN, name + ".txt"), "a") as f:
        f.write("%s\t%s\n" % (sig, note))


def env():
    e = dict(os.environ)
    e.pop("DISPLAY", None)
    e["ASAN_OPTIONS"] = "detect_leaks=0:allocator_may_return_null=1:handle_abort=1"
    return e


def run_harness(harness, seconds, jobs):
    """Fuzz one harness; returns its work directory."""
    binary = os.path.join(FUZZ_BUILD, harness)
    work = os.path.join(FUZZ_BUILD, "work", harness)
    corpus = os.path.join(work, "corpus")
    artifacts = os.path.join(work, "artifacts")
    seeds = os.path.join(FUZZ_BUILD, "corpus", harness)
    shutil.rmtree(artifacts, ignore_errors=True)
    os.makedirs(corpus, exist_ok=True)
    os.makedirs(artifacts, exist_ok=True)
    dirs = [corpus] + ([seeds] if os.path.isdir(seeds) else [])
    cmd = [binary, "-fork=%d" % jobs, "-ignore_crashes=1", "-ignore_timeouts=1",
           "-ignore_ooms=1", "-max_total_time=%d" % seconds, "-timeout=%d" % TIMEOUT_SECS,
           "-rss_limit_mb=2048", "-malloc_limit_mb=1024", "-print_final_stats=1",
           "-artifact_prefix=" + artifacts + "/"] + dirs
    with open(os.path.join(work, "fuzz.log"), "w") as log:
        subprocess.run(cmd, cwd=work, env=env(), stdout=log, stderr=subprocess.STDOUT,
                       timeout=seconds + 300)
    return work


def triage(harness, path):
    """Runs one artifact (then three times in one process, for crashes that
    need state an earlier input left); returns (signature, report)."""
    for repeat in (1, 3):
        sig, report = triage_once(harness, path, repeat)
        if not sig.startswith("flaky:"):
            break
    return sig, report


def triage_once(harness, path, repeat):
    binary = os.path.join(FUZZ_BUILD, harness)
    try:
        r = subprocess.run([binary, "-timeout=%d" % TIMEOUT_SECS, "-rss_limit_mb=2048",
                            "-malloc_limit_mb=1024"] + [path] * repeat, cwd=os.path.dirname(path),
                           env=env(), capture_output=True, text=True, errors="replace",
                           timeout=TIMEOUT_SECS * 6)
        report = r.stdout + r.stderr
    except subprocess.TimeoutExpired:
        return "crash:hang", ""
    sig = signature(report)
    if sig is None:
        kind = os.path.basename(path).split("-")[0]
        sig = "flaky:" + kind	# did not happen again on its own
    return sig, report


def report_new(harness, sig, data_path, record):
    digest = hashlib.sha1(open(data_path, "rb").read()).hexdigest()[:12]
    saved = os.path.join(CRASHES, harness, digest)
    note = "tests/fuzz/crashes/%s/%s" % (harness, digest)
    if record:
        os.makedirs(os.path.dirname(saved), exist_ok=True)
        shutil.copyfile(data_path, saved)
        append_known(harness, sig, note)
    return note


def fuzz_harnesses(harnesses, seconds, jobs, record):
    new = 0
    with concurrent.futures.ThreadPoolExecutor(len(harnesses)) as pool:
        works = dict(zip(harnesses, pool.map(lambda h: run_harness(h, seconds, jobs), harnesses)))
    for harness in harnesses:
        known = load_known(harness)
        artifacts = os.path.join(works[harness], "artifacts")
        files = sorted(os.listdir(artifacts))
        stats = open(os.path.join(works[harness], "fuzz.log"), errors="replace").read()
        execs = re.findall(r"^#(\d+)", stats, re.M)
        cov = re.findall(r"cov: (\d+)", stats)
        print("%-14s %8s execs  cov %5s  %d artifact(s)" % (
            harness, execs[-1] if execs else "?", cov[-1] if cov else "?", len(files)))
        seen = set()
        for name in files:
            path = os.path.join(artifacts, name)
            sig, _ = triage(harness, path)
            if sig in seen:
                continue
            seen.add(sig)
            if sig in known:
                print("  known %s" % sig)
                continue
            if sig.startswith("flaky:"):
                # did not happen again on its own: reported, not failed on
                print("  FLAKY %s (%s did not crash when rerun)" % (harness, path))
                continue
            known[sig] = ""
            new += 1
            note = report_new(harness, sig, path, record)
            print("  NEW   %s\n        input %s%s" % (sig, path, "  (recorded: %s)" % note if record else ""))
    return new


def fuzz_sim(count, record):
    eqsim = os.path.join(ROOT, "build", "eqsim")
    new = 0
    for target, n in (("qw", count), ("nq", max(1, count // 2))):
        out = os.path.join(FUZZ_BUILD, "work", "sim-" + target)
        shutil.rmtree(out, ignore_errors=True)
        cmd = [eqsim, "fuzz", target, "--bin-dir", "build-stub-asan", "--display", "",
               "--out", out, "--count", str(n), "--jobs", str(os.cpu_count() or 4),
               "--timeout", "60", "--known", os.path.join(KNOWN, "sim-%s.txt" % target)]
        if record:
            cmd.append("--record")
        r = subprocess.run(cmd, cwd=ROOT, env=env(), capture_output=True, text=True,
                           errors="replace")
        for line in r.stdout.splitlines():
            if line.startswith(("NEW", "known", "fuzz")):
                print("  " + line if not line.startswith("fuzz") else "sim-" + line[5:])
        m = re.search(r"(\d+) new signature", r.stdout)
        new += int(m.group(1)) if m else 1
    return new


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--time", type=int, default=30, help="seconds per harness")
    parser.add_argument("--jobs", type=int, default=1, help="libFuzzer fork jobs per harness")
    parser.add_argument("--harness", nargs="*", default=None,
                        help="harnesses to run (default: all); none: only --sim")
    parser.add_argument("--sim", type=int, default=0, help="eqsim fuzz cases (0: none)")
    parser.add_argument("--record", action="store_true",
                        help="add new signatures to tests/fuzz/known and save their inputs")
    args = parser.parse_args()

    harnesses = HARNESSES if args.harness is None else args.harness
    for h in harnesses:
        if h not in HARNESSES:
            sys.exit("run_fuzz: unknown harness %s (have: %s)" % (h, " ".join(HARNESSES)))
    new = 0
    if harnesses:
        new += fuzz_harnesses(harnesses, args.time, args.jobs, args.record)
    if args.sim:
        new += fuzz_sim(args.sim, args.record)
    if new and not args.record:
        print("run_fuzz: %d new signature(s); rerun with --record to record them" % new)
        return 1
    print("run_fuzz: %d new signature(s)%s" % (new, " recorded" if new else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
