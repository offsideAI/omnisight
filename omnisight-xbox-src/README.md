# Omnisight for Xbox Series X|S

A native C++20 / Direct3D 12 client for Omnisight: a live globe with imagery,
aircraft, satellites and earthquakes, driven entirely from a controller.

**Read [`../PLAN.md`](../PLAN.md) first.** It records every design decision,
what has been tested, and what has not: in particular, this code has been
built and tested on macOS (portable core, software renderer, cross-compiled
Windows build) but has **not yet been compiled against the Xbox GDK or run on
a console**.

## Build and test (macOS or Linux)

Needs CMake 3.21+, Ninja and a C++20 compiler. Optional: `glslang` (shader
check), `mingw-w64` (Windows cross-build), libcurl (live smoke test).

```sh
cmake --preset mac && cmake --build --preset mac
ctest --preset mac                 # unit tests, end-to-end scenarios, shader check
build/mac/tests/omnisight_live     # the real app against the real services; writes screenshots
build/mac/tests/omnisight_bench    # CPU cost of a frame under heavy load
```

End-to-end screenshots are written to `build/mac/test-output/`.

## Build for Windows

```sh
cmake --preset win-msvc  && cmake --build --preset win-msvc     # Visual Studio 2022
cmake --preset win-mingw && cmake --build --preset win-mingw    # cross-compile with MinGW-w64
```

Run `omnisight.exe` with an Xbox controller, or the keyboard: WASD move,
arrows look, Q/E zoom, Enter = A, Esc = B, L = layers, G = go to, Tab = menu,
V = style, `[` `]` = bumpers, F = follow, N = north, I/J/K/M = D-pad.

## Build for Xbox

```sh
cmake --preset xbox-scarlett && cmake --build --preset xbox-scarlett
```

Requires the Microsoft GDK with Xbox extensions. This configuration is
unverified; see "What to do next" in `PLAN.md`.

## Controls

| | |
| --- | --- |
| Left stick / right stick | Move / rotate and tilt |
| RT / LT, D-pad up / down | Zoom |
| A / B | Select, then fly to / clear |
| LB / RB | Step through what is on screen |
| Right stick click / left stick click | Follow / north up |
| X / Y / Menu / View | Layers / go to a place / settings / visual style |

![Whole Earth](docs/screenshots/03_globe_whole_earth.png)
![A selected flight](docs/screenshots/07_flight_selected_card.png)

(Screenshots come from the automated tests, which use synthetic imagery tiles.)
