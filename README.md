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
