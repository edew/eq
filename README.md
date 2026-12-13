# eq

A fork of id Software's Quake.

## Vision

A fork of Quake's GPL source code release that runs on Linux.

Ported to contempoary C++ in such a way that enables derterminsitic simulation testing and fuzzing.

## TigerStyle

See [TIGERSTYLE.md](./TIGERSTYLE.md).

## Building

The engine is still 32-bit i386 only (it depends on the original x86 assembly),
so a multilib toolchain and i386 X11/GL development libraries are required.
On Debian/Ubuntu:

```
sudo dpkg --add-architecture i386
sudo apt install gcc-multilib libx11-dev:i386 libxext-dev:i386 libgl-dev:i386
```

Then run `make` (or `make RELEASE=1`). Binaries are written to `build/`:

| Binary              | Description                                   |
|---------------------|-----------------------------------------------|
| `glquake.glx`       | NetQuake: client with built-in server (OpenGL); `-dedicated` for headless |
| `qwsv`              | QuakeWorld dedicated server                   |
| `glqwcl.glx`        | QuakeWorld client (OpenGL)                    |

## Golden tests

`make test` plays demo1–3 headlessly and checks every rendered frame and the
full console log (with `developer 1`) against the baselines in
`tests/golden/nq/`. Any difference fails: a changed pixel, a new warning, an
extra or missing frame. `make test-asan` does the same with an
AddressSanitizer build (`make ASAN=1`, in `build-asan/`) against the same
baselines.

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
