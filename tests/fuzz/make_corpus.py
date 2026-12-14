#!/usr/bin/env python3
"""Build the seed corpora of the libFuzzer harnesses.

Seeds come from the game data (id1/pak0.pak: demos, models, gfx.wad,
progs.dat), from hand-written messages and commands, and from QuakeWorld
traffic and a .qwd demo recorded by eqsim on the stub-GL build. Output:
build-fuzz/corpus/<harness>/. The game data is not in the repository, so
the corpora are built, not committed.

  tests/fuzz/make_corpus.py [--data id1] [--out build-fuzz/corpus]
"""

import argparse
import glob
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

DEMO_SEED_BYTES = 64 * 1024


def read_pak(path):
    with open(path, "rb") as f:
        data = f.read()
    magic, ofs, length = struct.unpack_from("<4sii", data)
    assert magic == b"PACK", path
    files = {}
    for i in range(ofs, ofs + length, 64):
        name = data[i:i + 56].split(b"\0")[0].decode()
        pos, size = struct.unpack_from("<ii", data, i + 56)
        files[name] = data[pos:pos + size]
    return files


def make_pak(entries):
    body = b""
    directory = b""
    ofs = 12
    for name, data in entries:
        directory += name.encode().ljust(56, b"\0") + struct.pack("<ii", ofs + len(body), len(data))
        body += data
    return struct.pack("<4sii", b"PACK", 12 + len(body), len(directory)) + body + directory


def truncate_nq_demo(data, limit):
    """The track line, then whole messages up to limit bytes."""
    end = data.index(b"\n") + 1
    pos = end
    while pos + 16 <= len(data):
        (length,) = struct.unpack_from("<i", data, pos)
        nxt = pos + 16 + length
        if length < 0 or nxt > len(data) or nxt > limit:
            break
        pos = nxt
    return data[:pos]


def pcx(width, height, seed):
    """An 8-bit RLE PCX image with a 256-colour palette."""
    header = struct.pack("<BBBBhhhhhh", 10, 5, 1, 8, 0, 0, width - 1, height - 1, 72, 72)
    header += bytes(48) + bytes([0, 1]) + struct.pack("<hh", width, 1) + bytes(58)
    rows = b""
    for y in range(height):
        x = 0
        while x < width:
            colour = (x // 16 + y // 8 + seed) % 256
            run = min(16 - x % 16, width - x, 63)
            if run > 1 or colour >= 0xc0:
                rows += bytes([0xc0 | run, colour])
            else:
                rows += bytes([colour])
            x += run
    palette = bytes([12]) + bytes((i * 7 + seed) % 256 for i in range(768))
    return header + rows + palette


def nq_sv_messages():
    def msg(reliable, data):
        return bytes([1 if reliable else 0]) + struct.pack("<H", len(data)) + data

    def stringcmd(text):
        return b"\x04" + text.encode() + b"\0"

    def move(t, forward=0, side=0, buttons=0, impulse=0):
        return b"\x03" + struct.pack("<f", t) + bytes([0, 64, 0]) + struct.pack(
            "<hhh", forward, side, 0) + bytes([buttons, impulse])

    seeds = {
        "say": msg(1, stringcmd("say hello")),
        "cheats": msg(1, stringcmd("god")) + msg(1, stringcmd("give 9")) +
        msg(1, stringcmd("noclip")) + msg(1, stringcmd("fly")) + msg(1, stringcmd("notarget")),
        "name": msg(1, stringcmd("name fuzzer")) + msg(1, stringcmd("color 3 4")),
        "kill": msg(1, stringcmd("kill")) + msg(0, move(1.0, buttons=1)),
        "status": msg(1, stringcmd("status")) + msg(1, stringcmd("ping")),
        "move": b"".join(msg(0, move(1.0 + i * 0.05, 200, -50, i & 3, 10 if i == 3 else 0))
                         for i in range(8)),
        "prespawn": msg(1, stringcmd("prespawn")) + msg(1, stringcmd("spawn")) +
        msg(1, stringcmd("begin")),
        "nop": msg(0, b"\x01\x01") + msg(1, b"\x02"),
        "tell": msg(1, stringcmd("tell player hi")) + msg(1, stringcmd("say_team team")),
        "pause": msg(1, stringcmd("pause")) + msg(1, stringcmd("pause")),
    }
    return seeds


CMD_SEEDS = {
    "alias": "alias a \"echo hi; wait; echo there\"; a",
    "cvars": "sensitivity 9; volume 0.5; set foo bar; foo; cvarlist; gl_texturemode GL_NEAREST",
    "bind": "bind x \"+forward; +jump\"; unbindall; bind mouse1 +attack",
    "menu": "togglemenu; menu_main; menu_options; menu_keys; togglemenu",
    "console": "echo \"quoted ; text\" // comment\necho a b c",
    "messages": "messagemode; messagemode2; toggleconsole; clear",
    "parse": "echo {[()]}\"\\ ' ; echo",
    "viewsize": "viewsize 30; viewsize 120; sizeup; sizedown; centerview",
    "impulse": "+forward; -forward; +attack; -attack; impulse 10; +mlook",
    "path": "path; fov 10; fov 170; r_fullbright 1; gl_flashblend 0",
}


def run_eqsim(scenario, out, extra):
    eqsim = os.path.join(ROOT, "build", "eqsim")
    bins = os.path.join(ROOT, "build-stub")
    if not (os.path.exists(eqsim) and os.path.exists(os.path.join(bins, "qwsv"))):
        print("make_corpus: build/eqsim and build-stub/ needed for QW seeds; skipped",
              file=sys.stderr)
        return False
    path = os.path.join(out, "scenario.sim")
    with open(path, "w") as f:
        f.write(scenario)
    env = {k: v for k, v in os.environ.items() if k != "DISPLAY"}
    subprocess.run([eqsim, "run", path, "--bin-dir", bins, "--display", "", "--out",
                    os.path.join(out, "out")] + extra, check=True, env=env,
                   stdout=subprocess.DEVNULL, cwd=ROOT)
    return True


QW_SCENARIO = """\
run 10
process sv qwsv +deathmatch 1 +map start
process c1 qwcl @start=0.2 +name seed +connect {sv}
at 4.0 c1 console record fuzzseed
at 4.5 c1 key uparrow down
at 5.5 c1 key uparrow up
at 5.6 c1 mouse 250 0
at 6.0 c1 key space tap
at 6.5 c1 key ctrl tap
at 6.7 c1 console say hello
at 7.0 c1 console kill
at 8.0 c1 key . down
at 8.6 c1 key . up
at 9.5 c1 console stop
"""


def qw_seeds(corpus):
    work = tempfile.mkdtemp(prefix="eqcorpus-")
    try:
        if not run_eqsim(QW_SCENARIO, work, ["--dump-packets", os.path.join(work, "packets")]):
            return
        demo = os.path.join(work, "out", "c1", "qw", "fuzzseed.qwd")
        if os.path.exists(demo):
            with open(demo, "rb") as f:
                data = f.read()
            write(corpus, "qw_demo", "start.qwd", data)
            write(corpus, "qw_demo", "start-short.qwd", data[:len(data) // 4])
        else:
            print("make_corpus: no .qwd recorded", file=sys.stderr)
        packets = []
        for path in sorted(glob.glob(os.path.join(work, "packets", "to-qwsv", "*"))):
            with open(path, "rb") as f:
                data = f.read()
            # the harness fixes the challenge of source 0 at 1000
            data = re.sub(rb"^(\xff\xff\xff\xffconnect \d+ \d+ )-?\d+", rb"\g<1>1000", data)
            packets.append(data)
        def seq(ps):
            return b"".join(b"\0" + struct.pack("<H", len(p)) + p for p in ps)
        # the harness reads at most 64 packets: several windows of the session
        for start in range(0, min(len(packets), 400), 48):
            window = packets[start:start + 64] if start == 0 else packets[:12] + packets[start:start + 52]
            write(corpus, "qw_sv_packet", "session-%03d" % start, seq(window))
        oob = [b"\xff\xff\xff\xff" + t for t in
               (b"status\n", b"ping\n", b"log\n", b"getchallenge\n", b"rcon x status\n",
                b"connect 28 1 1000 \"\\name\\a\\team\\b\\topcolor\\4\"\n")]
        for i, p in enumerate(oob):
            write(corpus, "qw_sv_packet", "oob-%d" % i, seq([p]))
    finally:
        shutil.rmtree(work, ignore_errors=True)


def write(corpus, harness, name, data):
    d = os.path.join(corpus, harness)
    os.makedirs(d, exist_ok=True)
    with open(os.path.join(d, name.replace("/", "_")), "wb") as f:
        f.write(data)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--data", default=os.path.join(ROOT, "id1"))
    parser.add_argument("--out", default=os.path.join(ROOT, "build-fuzz", "corpus"))
    parser.add_argument("--no-qw", action="store_true", help="skip the eqsim-recorded QW seeds")
    args = parser.parse_args()

    files = read_pak(os.path.join(args.data, "pak0.pak"))
    pak1 = os.path.join(args.data, "pak1.pak")
    if os.path.exists(pak1):
        files.update(read_pak(pak1))
    corpus = args.out

    for name in ("demo1.dem", "demo2.dem", "demo3.dem"):
        data = files[name]
        write(corpus, "nq_demo", name, truncate_nq_demo(data, DEMO_SEED_BYTES))
        write(corpus, "nq_demo", "short-" + name, truncate_nq_demo(data, 8 * 1024))

    models = [n for n in files if n.endswith((".mdl", ".spr"))]
    models.sort(key=lambda n: len(files[n]))
    for name in models[:24] + [n for n in models if n.endswith(".spr")]:
        write(corpus, "nq_model", name, files[name])
    brushes = sorted((n for n in files if n.startswith("maps/b_")), key=lambda n: len(files[n]))
    for name in brushes[:6]:
        write(corpus, "nq_model", name, files[name])

    write(corpus, "nq_wad", "gfx.wad", files["gfx.wad"])
    write(corpus, "nq_progs", "progs.dat", files["progs.dat"])

    small = sorted((n for n in files if n.endswith((".lmp", ".cfg", ".rc"))), key=lambda n: len(files[n]))
    write(corpus, "nq_pak", "small.pak", make_pak([(n, files[n]) for n in small[:6]]))
    write(corpus, "nq_pak", "one.pak", make_pak([("gfx/fuzz.lmp", files[small[0]])]))
    write(corpus, "nq_pak", "empty.pak", make_pak([]))

    for name, data in nq_sv_messages().items():
        write(corpus, "nq_sv_message", name, data)
    for name, text in CMD_SEEDS.items():
        write(corpus, "nq_cmd", name, text.encode())

    write(corpus, "qw_skin", "base.pcx", pcx(296, 194, 0))
    write(corpus, "qw_skin", "small.pcx", pcx(32, 16, 7))

    if not args.no_qw:
        qw_seeds(corpus)

    for harness in sorted(os.listdir(corpus)):
        n = len(os.listdir(os.path.join(corpus, harness)))
        print("corpus %-14s %3d seeds" % (harness, n))


if __name__ == "__main__":
    main()
