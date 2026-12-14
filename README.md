# eq

A fork of id Software's Quake.

## Vision

A fork of Quake's GPL source code release that runs on Linux.

Ported to contempoary C++ in such a way that enables derterminsitic simulation testing and fuzzing.

## TigerStyle

See [TIGERSTYLE.md](./TIGERSTYLE.md).

## Building

The build uses the LLVM toolchain only (clang, lld, compiler-rt, libunwind,
libc++); GCC is not needed. The engine is still 32-bit i386 only (it assumes
32-bit pointers in places; there is no assembly), so the i386 C library and X11/GL development
libraries are required too. On Debian/Ubuntu:

```
sudo dpkg --add-architecture i386
sudo apt install clang lld libclang-rt-dev libc6-dev-i386 \
    libunwind-21-dev libc++-21-dev libc++abi-21-dev llvm-libunwind1:i386 \
    libx11-dev:i386 libxext-dev:i386 libgl-dev:i386
```

(`21` is the LLVM major version that `clang --version` reports. Only the
i386 libunwind *runtime* is listed: `libunwind-21-dev:i386` conflicts with the
amd64 package, so the Makefile links `libunwind.so.1` by name. The fuzz
harnesses also link the `libstdc++.so.6` runtime, because Ubuntu's libFuzzer is
built against it; it comes with the i386 Mesa driver.) Float
arithmetic is compiled to SSE2 rather than x87, so an SSE2 CPU is required.

Then run `make` (or `make RELEASE=1`). Binaries are written to `build/`:

| Binary              | Description                                   |
|---------------------|-----------------------------------------------|
| `glquake.glx`       | NetQuake: client with built-in server (OpenGL); `-dedicated` for headless |
| `qwsv`              | QuakeWorld dedicated server                   |
| `glqwcl.glx`        | QuakeWorld client (OpenGL)                    |

## Golden tests

`make test` runs three suites of deterministic tests and compares every
rendered frame, the full console log and the engine state against the
baselines in `tests/golden/`. Any difference fails: a changed pixel, a new
warning, an extra or missing frame, a changed packet.

- `nq-demos`: NetQuake plays demo1–3 (`tests/golden/nq/`).
- `qw-maps`: qwsv opens each of the 38 maps and a QuakeWorld client joins,
  walks, turns, jumps and fires (`tests/golden/qw-maps/`).
- `qw-play`: scripted multi-player QuakeWorld games
  (`tests/golden/scenarios/*.sim`, baselines in `tests/golden/qw-play/`).

`make test-asan` does the same with an AddressSanitizer build (`make ASAN=1`,
in `build-asan/`) against the same baselines.

Extra requirements: `xvfb` and the i386 Mesa GL driver
(`libgl1-mesa-dri:i386`). Frames are rendered by Mesa's llvmpipe at 320x240
inside a private Xvfb, so the baselines depend on the Mesa version. The
`GL_VERSION` line in each `.log` says which version they were recorded with.

The engine options that make runs reproducible can also be used by hand:

| Option                    | Effect                                              |
|---------------------------|-----------------------------------------------------|
| `-fixedfps N`             | virtual clock: each frame advances exactly 1/N s; X input is ignored |
| `-framelog FILE`          | one line per rendered frame: `frame host_framecount hash` |
| `-framedump DIR A B`      | save frames A..B as `DIR/NNNNNN.ppm`                 |
| `-quitafterdemo`          | exit when demo playback ends                          |

On a failure the runner prints the first differing frame and saves the
current build's version of it as a PPM in `build/golden-out/`. To see the
baseline's version of that frame, build the baseline commit and run
`tests/golden/run_golden.py --bin <that build>/glquake.glx`.

If a change to the output is intended, re-record with `make golden-update`
(it checks that two runs agree before writing) and commit the new baselines
along with the change.

## Simulator

`build/eqsim` (`sim/eqsim/`, C++20) runs the engines in lockstep under a
virtual clock and a virtual network, so a run is a pure function of its
scenario. An engine started with `-simfd N` hands its main loop to the
simulator (`sim/simulator_protocol.h`, engine side in `sim/simulator_link.cpp`): each frame the
simulator sends the time step, input events and inbound packets, and the
engine replies with its outbound packets, console output, a state probe and
the frame's hash. QuakeWorld servers and clients talk to each other only
through eqsim, which can add latency, jitter, loss, duplication, corruption
and truncation from a seeded PRNG.

A scenario file lists processes, scripted input and expectations:

```
seed 1
run 14
net latency 30 jitter 5
process sv qwsv +deathmatch 1 +map dm1
process alice qwcl @frames @start=0.2 +name alice +connect {sv}
at 3.0 alice key uparrow down
at 4.0 alice console say hello
expect alice cl_state == 4 by 5
```

`eqsim run FILE` writes each process's log, frame hashes and probes to
`--out DIR` and prints a trace hash over all of it. `--dump-packets DIR`
saves the traffic, `--wrap "/usr/bin/gdb -batch -ex run -ex bt --args"` runs
each engine under a debugger. `eqsim fuzz qw|nq` generates random scenarios
(maps, players, keys, mouse, console commands, network faults) and checks
for crashes, sanitizer reports, hangs, fatal errors, clients that fail to
connect on a clean network, and runs that are not deterministic. `eqsim gen
qw --seed N` prints the scenario a seed runs.

## Fuzzing

Bugs found by fuzzing are recorded, not fixed. Each kind of crash has a
signature (the error kind and the first three engine frames), and
`tests/fuzz/known/` lists the signatures found so far with an input that
reproduces each in `tests/fuzz/crashes/`. The fuzz targets fail only on a
signature that is not yet known.

- `make fuzz-build` builds the engines against a no-op GL, GLX and Xlib
  (`sim/stub_gl.cpp`; `make STUBGL=1`, plain and with ASan), the libFuzzer
  harnesses (`make FUZZ=1`, clang, in `build-fuzz/`) and their seed corpora
  (`tests/fuzz/make_corpus.py`, from the paks and from eqsim runs).
- `make fuzz-smoke` runs every harness for 30 s and 300 simulator cases.
- `make fuzz H=<harness> T=<seconds>` runs one harness on every core;
  `H=sim` runs the simulator fuzzer.
- `tests/fuzz/run_fuzz.py --record` adds new signatures to `known/`.

| Harness         | Input                         | Code under test                                   |
|-----------------|-------------------------------|---------------------------------------------------|
| `nq_demo`       | a .dem demo                   | NQ client message parser, entities, renderer       |
| `nq_sv_message` | client messages over loopback | NQ server: SV_ReadClientMessage, client commands   |
| `nq_cmd`        | console text                  | Cbuf, Cmd, aliases, cvars, most commands           |
| `nq_model`      | .mdl, .spr or .bsp            | model loaders, mesh building, texture upload        |
| `nq_wad`        | a WAD2 file                   | W_LoadWadFile, lump lookup                          |
| `nq_pak`        | a pack file                   | COM_LoadPackFile, reading files from it             |
| `nq_progs`      | progs.dat                     | PR_LoadProgs, spawning start.bsp, QuakeC execution  |
| `qw_demo`       | a .qwd demo                   | QW client message parser, prediction, renderer      |
| `qw_skin`       | a PCX skin                    | Skin_Cache                                          |
| `qw_sv_packet`  | UDP packets from 4 clients    | qwsv: connectionless commands, netchan, client messages |

Fatal errors (Sys_Error, Host_Error) are the engine rejecting an input, not
crashes: the harnesses catch them through `simulator_error_hook`.


## TODO

- **Smallest scope (TigerStyle rule 6) is partial.** About 350 declarations
  still sit at the top of their function. Moving them was not provably safe:
  they are live across loop iterations, set in one branch and read later, or
  reached by a jump.
- **Revisit `float_is_exactly`.** About 230 uses, mostly QuakeC float flags and
  cached-value comparisons; many could become integer or tolerance tests.
- **Lint suppressions.** Each `NOLINT` carries a one-line reason. Most keep id's
  original integer division, rounding and `rand()` sequence, which the goldens
  depend on, plus the printf-style variadic functions.
- **Known fuzz crashes are recorded, not fixed.** The original id bugs in
  model, WAD and demo loading that fuzzing found are listed in
  `tests/fuzz/known/`, with their inputs in `tests/fuzz/crashes/`; each also
  crashes the original build.
