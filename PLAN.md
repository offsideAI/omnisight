# Omnisight — plan and decision record

This file records what is in this repository, every architectural decision
made for the Xbox port, how each piece was tested, and — just as important —
what has **not** been built or verified.

Last updated: 1 December 2026.

---

## 1. The repository

| Folder | What it is | State |
| --- | --- | --- |
| `omnisight-legacy-src/` | The original fork (God's Eye View), moved here unchanged with `git mv`. Reference only. | Staged, not committed |
| `omnisight-web-src/` | A copy of the legacy code rebranded to Omnisight. 18,344 unit tests, format, boundary and i18n checks and the production build all pass. | Untracked |
| `omnisight-xbox-src/` | **The Xbox Series X\|S port described in this document.** | Untracked |
| `PLAN.md` | This file. | Untracked |

Nothing has been committed; that is left to you.

---

## 2. Status of the Xbox port in one page

**What exists.** A native C++20 client: a WGS84 globe with streaming
satellite imagery, live aircraft, military aircraft, satellites with SGP4
orbits, earthquakes, three bundled infrastructure layers, city labels and
search, four visual styles, a controller-only interface with menus, an entity
card, follow mode, and an accessibility set (narration, text size to 200%,
high contrast, reduced motion, stick swap/invert, digital alternatives to
analogue input, adjustable safe area). About 9,900 lines of product code and
2,200 lines of tests.

**What was tested here, on macOS, and passes.**

| Check | Result |
| --- | --- |
| Unit tests (maths, geodesy, JSON, SGP4, input, camera, tiles, parsers, settings, atlas, menus, shader parity) | 37 cases, 0 failures |
| End-to-end scenarios (whole app, virtual controller, canned network, software renderer) | 15 scenarios, 0 failures |
| Same suites under AddressSanitizer + UndefinedBehaviorSanitizer | clean |
| Threaded scenario and live network run under ThreadSanitizer | clean, no data races |
| Live smoke test against the real services (Esri imagery, adsb.lol, CelesTrak, USGS) | passed |
| SGP4 cross-check against satellite.js (the web client's library), 264 states incl. deep space | worst difference under 1 mm |
| HLSL: all 12 shader entry points compiled with glslang's HLSL front end | pass |
| Windows build (Direct3D 12 renderer, WinHTTP, XInput, SAPI, entry point) cross-compiled with MinGW-w64 GCC 16, `-Wall -Wextra -Wpedantic -Wshadow` | compiles and links, no warnings |
| Frame CPU cost, 3,000 aircraft + 10,000 satellites at 4K | 0.83 ms median (Apple silicon) |

**What was NOT possible here, and is therefore unverified.** This machine is a
Mac. It has no Windows, no Xbox, no Microsoft GDK and no GPU that runs
Direct3D 12. So:

1. **Nothing has run on an Xbox, or on Direct3D 12 at all.** The D3D12
   renderer compiles and links; it has never drawn a frame.
2. **The Xbox-only code has never been compiled.** Everything inside
   `#if defined(_GAMING_XBOX)` — console device creation and `PresentX`,
   `XCurl`, `XSpeechSynthesizer` narration, the system keyboard
   (`XGameUiShowTextEntryAsync`), persistent storage, device detection,
   suspend/resume — was written from knowledge of the public GDK samples and
   documentation. The `GameInput` path is also uncompiled (MinGW ships no
   `GameInput.h`; the cross-compiled build uses the XInput fallback). Expect
   signature and naming fixes on first contact with the GDK.
3. **The shaders have not been through Microsoft's compilers** (dxc / fxc).
   glslang accepts them, which rules out syntax and type errors, not every
   difference between HLSL implementations.
4. **The Xbox CMake preset and `MicrosoftGame.config` are templates.**

Section 12 lists exactly what to do, in order, on a Windows PC with the GDK.

**It is not a complete port of the web app.** The web client is roughly
290,000 lines with 35 layers, voice control, photorealistic 3D tiles, CCTV,
a scene director and more. This port implements the core experience on a new
native foundation. Section 10 is the feature-by-feature parity table.

---

## 3. Platform decisions

### 3.1 Microsoft GDK, not UWP
**Decision.** Target Xbox Series X|S through the Microsoft Game Development
Kit (the `Gaming.Xbox.Scarlett.x64` platform).
**Why.** It is the only route to a fully native title with the whole GPU and
CPU: Direct3D 12 with the console extensions, GameInput, XCurl, XAudio2. UWP
apps on Xbox run in a constrained container (limited GPU share, memory caps,
D3D11-class feature set by default) — the opposite of "fully high-performance".
**Cost.** The console half of the GDK (GDKX) is only available to registered
Xbox developers (ID@Xbox or a managed partner). You need that access, and a
devkit, to build for and run on the console. **A retail console in Dev Mode
cannot run this build**: Dev Mode only runs UWP apps, so reaching it would
need a separate UWP host over the same portable core (not written).
**Rejected.** UWP/Dev Mode (performance ceiling); a web view or WebView2 host
around the existing web app (not native, poor controller support, and the
user asked for native APIs); Unity/Unreal (a 100 MB+ runtime for an app whose
core is a globe renderer and HTTP, and less control over streaming and
memory).

### 3.2 C++20
The GDK is a C/C++ SDK. C++20 without extensions (`CMAKE_CXX_EXTENSIONS OFF`),
standard library only in the core, no exceptions thrown by our own code, no
RTTI use. Builds with Apple Clang 21, GCC 16 (MinGW) and is written to build
with MSVC (`/W4 /permissive-`), which has not been run.

### 3.3 Direct3D 12
The console's native graphics API. One renderer serves Xbox and Windows; the
console-specific differences (device creation, no DXGI swap chain, frame
events, `PresentX`, suspend/resume of the command queue) are confined to
`#if defined(_GAMING_XBOX)` blocks in one file.

### 3.4 Windows desktop as the development host
The same executable builds for Windows 10/11 (x64) with a normal swap chain,
WinHTTP, XInput (or GameInput when the GDK is installed), SAPI narration and
a keyboard mapping (so it can be driven with no controller). This is where
the D3D12 renderer can first be run and debugged without a devkit.

### 3.5 Build system: CMake
One `CMakeLists.txt`, presets in `CMakePresets.json`: `mac`, `mac-asan`,
`mac-tsan`, `win-mingw`, `win-msvc`, `xbox-scarlett`. No dependency is
downloaded at build time; third-party code is vendored (section 9).

---

## 4. Architecture

```
            +-----------------------------------------------+
  hosts     | Xbox GDK | Windows | headless test host (mac)  |   src/platform/*
            +-----------------------------------------------+
                 |  GamepadState, clock, services (HTTP, narrator, keyboard, storage)
                 v
            +-----------------------------------------------+
  core      | App: input -> camera -> layers -> selection    |   src/core/*
  (portable)|      -> UI -> FrameScene                       |   no platform headers
            +-----------------------------------------------+
                 |  FrameScene (plain data, eye-relative, already culled)
                 v
            +----------------------+   +---------------------+
  renderers | Direct3D 12 (ships)  |   | software (tests)    |   src/render/*
            +----------------------+   +---------------------+
```

### 4.1 A portable core with no platform headers
**Decision.** All application logic lives in `src/core` and includes nothing
from Windows, the GDK or any graphics API. Hosts supply five small interfaces
(`IRenderer`, `IHttpClient`, `INarrator`, `ITextInput`, plus `DeviceProfile`
and `StoragePaths`) declared in `core/services.h` and `render/scene.h`.
**Why.** It is what makes the port testable at all without a console: the
whole app runs on a Mac in a test process, deterministically. It also keeps
the Xbox-specific surface small (about 600 lines) and reviewable.

### 4.2 The renderer contract: `FrameScene`
Each frame the app fills one `FrameScene`: globe tile draws, line strips,
sprites, a 2D triangle list for the UI, camera data and a visual style. It is
plain data, already culled and already relative to the eye. `render/scene.h`
fixes the six passes and their order:

1. background (space + atmosphere halo), 2. globe tiles (depth), 3. lines
(depth-tested), 4. sprites (no depth), 5. colour grade (visual style),
6. UI (never graded).

**Why.** Renderers stay dumb and interchangeable; everything decision-shaped
(what to draw, what is hidden by the Earth, where labels go) is in tested
portable code. Occlusion of entities is done analytically on the CPU, so the
two renderers cannot disagree about it.

### 4.3 Two renderers, one set of maths
`src/render/shading.h` holds the shading maths in C++ (atmosphere halo, rim
haze, the four visual styles). `shaders/common.hlsli` is a line-for-line
transcription. The software renderer calls the C++; D3D12 runs the HLSL.
`tests/unit/shader_parity.cpp` reads the HLSL as text and fails if a
constant, the thermal ramp or a struct layout drifts.
**Limit.** That test proves the constants match, not that the GPU output
matches pixel for pixel. A golden-image comparison between the two renderers
is the first thing to add once D3D12 can run (section 12).

### 4.4 Precision
World coordinates are ECEF metres in `double`. Positions handed to a renderer
are first made relative to the eye and only then narrowed to `float`
(relative-to-eye rendering), and each tile's vertices are stored relative to
the tile's own centre. This removes the jitter single precision causes at
ground level. Verified by `tile_mesh_lies_on_the_ellipsoid` (sub-metre at
every level) and by the street-level live screenshot.

### 4.5 Threads
- **Main thread**: input, camera, selection, UI, scene building, all GPU
  resource creation.
- **Job system** (`JobSystem`, 6 workers on console): JPEG decode, JSON and
  TLE parsing, SGP4 propagation of the whole catalogue, disk cache I/O.
- **HTTP threads**: owned by the host's HTTP client.
Results return to the main thread through `MainQueue`, drained at the start
of each `App::update`. Callbacks that can outlive their owner hold an
`AsyncScope` state and check it under a mutex. With zero workers everything
runs inline, which is how the tests are deterministic. Verified under
ThreadSanitizer with real worker and network threads.

### 4.6 Device profiles
`DeviceProfile` (in `core/services.h`) carries what a console can afford:

| | Series X | Series S |
| --- | --- | --- |
| Render size | 3840 x 2160 | 2560 x 1440 |
| Imagery tiles in memory | 1,536 | 768 |
| Concurrent tile fetches | 12 | 10 |
| Tile detail threshold (px of error) | 1.4 | 1.6 |
| Disk cache budget | 1 GB | 512 MB |

These are starting values chosen from the hardware's memory and resolution
targets; they have not been tuned on hardware.

---

## 5. Globe, data and rendering decisions

### 5.1 Globe model
WGS84 ellipsoid; imagery as a Web Mercator quadtree (the tile scheme the
imagery is served in). Per frame: walk from the root, refine a tile while its
texels would cover more than the profile's threshold of screen pixels, drop
tiles outside the frustum or below the horizon, cap at 700 tiles. A tile whose
image has not arrived borrows the matching part of its nearest loaded
ancestor, so there are never holes. Tile meshes are 16x16 grids (32x32 below
level 5, to keep the limb round) with skirts to hide cracks between levels.
The poles beyond 85.05° are closed with plain caps.

**No terrain.** The surface is the ellipsoid. Mountains are flat. This is the
largest visual gap from the web client (which has world terrain and Google
photorealistic 3D tiles). See 10.

### 5.2 Imagery source
Esri World Imagery, the web client's default base map, fetched directly:
keyless, global, to level 18. Attribution is drawn on the HUD at all times
and wraps instead of truncating. Tiles are cached on disk (trimmed to the
budget once per launch, oldest first) and in memory (LRU).
**Risk to resolve before shipping:** Esri's terms for use inside a published
commercial product may require an ArcGIS developer account or licence. The
URL template is one field in `GlobeConfig`.

### 5.3 Talking to data providers directly
The web client brokers every provider through its own server (the Vite
middleware), mainly to hide API keys. A console title cannot ship a Node
server, so this port calls **keyless public endpoints directly**:

| Layer | Source | Refresh | Notes |
| --- | --- | --- | --- |
| Flights | `api.adsb.lol/v2/lat/…/lon/…/dist/250` | 8 s, or 2.5 s after the view moves 150 km | Only when the view is within 3,000 km; dead-reckoned between reports |
| Military flights | `api.adsb.lol/v2/mil` | 30 s | Worldwide |
| Satellites | `celestrak.org … gp.php?GROUP=…&FORMAT=tle` | cached 3 h on disk | Stations + brightest by default; navigation/weather or all active (10,000+) optional |
| Earthquakes | USGS `all_day.geojson` | 5 min (1 min after a failure) | |
| Airports, datacenters, dams | bundled packs | — | Built from the web client's data by `tools/build_data.py` |
| Cities (labels, search, "Near …") | bundled pack (Wikidata, 31,827 cities) | — | |

Layers that need a key (vessels/AIS, traffic, FIRMS fires, Google 3D tiles,
voice) are **not** in this port; they need a hosted Omnisight backend, which
the legacy code does not have (it is the first flaw in the earlier review).
The `IHttpClient` interface and per-layer `apiBase` fields are where such a
backend would plug in.

### 5.4 Orbits
Vallado's SGP4/SDP4 (public domain C port), vendored. The accompanying TLE
parser was **not** used: it assumes `long` is 64 bits (it is 32 on Windows
and Xbox) and reads an uninitialised byte. `core/orbit.cpp` has its own
parser with checksum validation. The whole catalogue is propagated on a
worker once a second; between propagations the main thread coasts each
satellite along its velocity (the error over a second is a few metres).
Cross-checked against satellite.js to under a millimetre, including the
deep-space branch (GPS).

### 5.5 Colour and textures
Textures are 8-bit UNORM and blending is done in gamma space, in both
renderers, so they agree by construction. No HDR output. D3D12 adds a mip
chain and 8x anisotropic filtering for imagery (the software renderer is
bilinear only).

### 5.6 Text and icons
No DirectWrite/Direct2D on the console, so text is our own: JetBrains Mono
(OFL) rasterised with stb_truetype into one RGBA atlas that also holds the
icon set (drawn procedurally, 4x4 supersampled) and a white texel. One atlas
means the whole UI is one draw call. The atlas is rebaked when the text-size
setting or output resolution changes. Glyph coverage: ASCII, Latin-1, Latin
Extended-A, and a few symbols. **No CJK, Arabic, Hebrew or Cyrillic** — the
UI is English only (see 10).

### 5.7 UI toolkit
Hand-written, controller-first, about 500 lines: a `Menu` is a titled list of
rows (toggle, choice, slider, action, info); `MenuState` owns focus and
scrolling; `DrawList` emits quads in a virtual 1920x1080 space scaled to the
output. Rejected: XAML (not available to GDK titles), Dear ImGui (mouse-first,
no narration model, not designed for 10-foot UI).

### 5.8 Shaders
Six small HLSL files plus `common.hlsli`, written to compile as Shader Model
5.1 and 6.x. Build time: `dxc` when present (the GDK's Scarlett `dxc` for the
console — required, shaders cannot be compiled at run time there). With no
compiler on the build machine, a development Windows build embeds the HLSL
and compiles it at start-up with `D3DCompile`.

---

## 6. Controller scheme

Every function is reachable from a standard controller; nothing needs a
keyboard, a mouse, or a second input device.

| Input | Globe | Menus |
| --- | --- | --- |
| Left stick | Move across the globe | Move focus |
| Right stick | Rotate / tilt | — |
| RT / LT | Zoom in / out (analogue) | — |
| D-pad up / down | Zoom in steps | Move focus |
| D-pad left / right | Rotate in 30° steps | Change a value |
| A | Select what is under the reticle; again to fly to it | Activate (steps a choice forward) |
| B | Clear selection | Back |
| LB / RB | Previous / next thing on screen | — |
| Right stick click | Follow the selection | — |
| Left stick click | North up, look straight down | — |
| X | Layers | — |
| Y | Go to a place | — |
| View | Cycle visual style | — |
| Menu | Settings | Close |

Design choices: radial dead zone with rescale; a response curve that is
gentle near the centre; pan speed proportional to range; heading carried
along the great circle so "up" keeps meaning the same on screen near the
poles; tilt limited as the view pulls back; menu auto-repeat with a 0.38 s
delay; lists wrap; a button already held when a controller connects is never
treated as a press; a disconnect shows a prompt and ignores the dead pad.
Any controller can drive the app at any time (which is also what Xbox
Copilot needs).

---

## 7. Accessibility

Measured against the Xbox Accessibility Guidelines (XAG); the number in
brackets is the guideline.

| Need | What the port does | Tested by |
| --- | --- | --- |
| Screen narration [106] | Every menu row, value change, selection and toast is spoken through `INarrator` (XSpeechSynthesizer on console). On first run the offer of narration is spoken even though narration is off. | `first_run_welcome…`, `menu_focus_values_and_narration` |
| Text size [101] | 100–200% in five steps; body text is 28 px at 1080p at 100%. Descriptions wrap rather than truncate. | `layout_fits_every_resolution_and_text_size` |
| Contrast [102] | High-contrast theme: opaque black panels, white text, yellow 5 px focus. Defaults to the console's setting on first run. State is never shown by colour alone (ticks and words). | screenshot `02_…high_contrast` |
| Input [107] | Stick swap, tilt invert, camera speed 25–200%, D-pad alternatives to every analogue control, A as an alternative to left/right for choices, no holds, no timed inputs, no simultaneous presses. | `settings_menu_reaches_everything…` |
| Motion [117] | Reduce motion: camera cuts instead of flying, no pulsing, no scanline drift. | `camera_flights` |
| Screen fit [101] | Adjustable safe-area margin 0–10%; nothing is ever drawn off screen at 720p–4K, 100–200% text. | `layout_fits…` (8 combinations, every menu row) |
| Focus and navigation [112, 113] | One visible focus at all times, wraps, survives list refreshes, never lands on a row that vanished. | `menu_focus…` |
| Errors and feedback [115] | Toasts stay longer with larger text; errors are stated in words on the HUD and in the layer list. | `network_failures_degrade_gracefully` |

Gaps: no captions are needed (the app has no audio of its own); narration
uses the title's own speech engine rather than the system Narrator; button
remapping is left to the console's system-level remap; no colour-blind
palette switch (icons differ by shape as well as colour, which is the main
mitigation).

---

## 8. Layout of `omnisight-xbox-src/`

```
CMakeLists.txt, CMakePresets.json
cmake/mingw-w64-x86_64.cmake      cross-compile toolchain
assets/fonts, assets/data         packaged with the title
packaging/MicrosoftGame.config    template
shaders/*.hlsl, common.hlsli      six passes
src/core/                         portable application (no platform headers)
  math.h geo.* camera.*           maths, WGS84, orbit camera
  input.* menu.* draw2d.* atlas.* controller mapping, menus, 2D, fonts+icons
  globe.*                         imagery quadtree, loading, caches
  layers.* orbit.* json.*         data layers, SGP4, JSON
  app.* app_ui.cpp settings.*     the application, its screens, settings
  services.* fileio.* strings.* timeutil.*
src/render/scene.h                the renderer contract
src/render/shading.h              shading maths (mirrored in HLSL)
src/render/d3d12/                 Direct3D 12 renderer + shader loading
src/render/soft/                  CPU reference renderer (tests only)
src/platform/win/                 entry point, input, WinHTTP, narration, Xbox services
src/platform/common/http_curl.*   libcurl / XCurl client
src/platform/headless/            test host
tests/unit, tests/e2e             automated tests
tests/live, tests/bench           live smoke test, benchmark (run by hand)
tests/tools                       shader check, SGP4 reference generator
tools/build_data.py               builds assets/data from the web client's packs
third_party/                      stb, SGP4 (see third_party/README.md)
docs/screenshots/                 frames from the end-to-end tests
```

---

## 9. Third-party code and data

Listed with licences in `omnisight-xbox-src/third_party/README.md`: stb
(public domain/MIT), Vallado SGP4 (Unlicense), JetBrains Mono (OFL 1.1),
Wikidata (CC0), OurAirports (public domain), OpenStreetMap extracts (ODbL —
attribution shown in-app). The TeleGeography submarine-cable data in the web
client is non-commercial only and was deliberately **not** carried over.

---

## 10. Parity with the web client

| Web feature | Xbox port | Notes |
| --- | --- | --- |
| 3D globe, satellite imagery | Yes | Esri World Imagery to level 18 |
| World terrain | **No** | Ellipsoid only |
| Google photorealistic 3D tiles | **No** | Needs a key, a 3D Tiles/glTF/Draco pipeline, and a backend |
| Flights (live) | Yes | adsb.lol around the view |
| Military flights | Yes | |
| Satellites + orbits | Yes | SGP4, orbit ring, plumb line |
| Earthquakes | Yes | |
| Airports, datacenters, dams | Yes | Bundled |
| Submarine cables | **No** | Licence is non-commercial |
| Vessels (AIS), traffic, fires, weather, wind, air quality, transit, rail, CCTV, news, cyclones, launches, radio, SDR, wildlife, drone airspace, bike share, GNSS, shipwrecks, perimeters, ALPR, street level, recent imagery | **No** | Most need keys or a backend; each is a layer to port |
| Entity cards, follow | Yes | |
| Place search | Yes | Offline city gazetteer + system keyboard; no geocoder |
| Visual styles | Partly | Normal, night vision, thermal, noir. No anime / CRT bloom |
| Voice control (OpenAI / Gemini realtime) | **No** | Needs a key broker and microphone pipeline |
| Cockpit view, Director / scenes, Stories, share links, MCP server | **No** | |
| 13 UI languages | **No** | English only; the atlas has no non-Latin glyphs |
| Time scrubbing / history | **No** | Live only |

---

## 11. What the tests cover

**Unit (37).** WGS84 round trips and known points; haversine, bearings,
great-circle interpolation; Earth occlusion; ray/ellipsoid; Mercator tiles;
calendar; JSON (values, malformed input, deep nesting); TLE parsing and
checksums; SGP4 against satellite.js; ISS sanity; stick shaping; button
edges, reconnect, auto-repeat, accessibility swaps; camera view, input
directions, limits, poles, flights; ADS-B and USGS parsing; search folding
and the gazetteer; settings round trip and hostile input; atlas at every
size; icon silhouettes; UTF-8 safety; menu focus and narration; tile
selection at every altitude; tile mesh on the ellipsoid; disk-cache trimming;
shader parity (4).

**End to end (15).** First run and persistence across launches; navigation
with sticks, triggers and D-pad; typed search and fly-to; flight select /
card / dead reckoning / bumpers / follow / fly-to; layer menu and that
turning a layer off stops its requests; satellites, ISS orbit, follow;
earthquakes; total network failure; recovery after an outage; controller
disconnect/reconnect; visual styles (and that the HUD is never graded);
settings and help by controller; layout at four resolutions and two text
sizes; worker threads; resource release.

**Bugs these tests found during development** (all fixed): the globe
disappeared below about 200 km altitude (horizon culling used only fixed
sample points, which can all be over the horizon for a large tile seen from
low down); a `nan` in the settings file survived clamping; translucent UI
quads were blended twice along their diagonal; menu rows were hidden while
partly scrolled; the attribution line ran under the button hints.

**Not covered by any test:** the Direct3D 12 renderer, the Windows host, and
all Xbox-specific code (section 2).

---

## 12. What to do next, in order

On a Windows PC:

1. `cmake --preset win-msvc && cmake --build --preset win-msvc`. Fix whatever
   MSVC objects to (it has not been run). Run `omnisight.exe` with a
   controller, or the keyboard (WASD, arrows, Q/E, Enter, Esc, L, G, Tab).
2. With the D3D12 debug layer on (it is, in Debug), fix validation errors.
   Likely spots: resource states around the first frame, the per-instance
   input layouts, the root signature's visibility flags.
3. Install `dxc` and confirm the shaders compile with `-WX`.
4. Add a D3D12-vs-software golden-image test: both renderers draw the same
   `FrameScene`; compare.

With GDK + Xbox access (ID@Xbox):

5. `cmake --preset xbox-scarlett`. Reconcile the preset, library names and
   every `_GAMING_XBOX` block with the installed GDK. Files to review line by
   line: `src/render/d3d12/d3d12_renderer.cpp`, `src/platform/win/main.cpp`,
   `xbox_services.cpp`, `win_narrator.cpp`, `win_input.cpp`,
   `platform/common/http_curl.cpp`.
6. Fill in `packaging/MicrosoftGame.config`, add logo and splash images,
   package, deploy to a devkit.
7. Measure on Series S and X; tune `DeviceProfile`. Check memory, frame
   pacing and suspend/resume (the title must suspend within about a second).
8. Certification work not started: user sign-in and switching, network
   status handling (`XNetworkingGetConnectivityHint`), age rating, privacy
   statement for the third-party requests, store assets.

Product work, largest first: terrain; a hosted backend so keyed layers
(vessels, weather, fires, 3D tiles) can be added; localisation with a
multi-script font; time scrubbing; more layers from section 10.

---

## 13. How to build and test what is here

```sh
cd omnisight-xbox-src
cmake --preset mac && cmake --build --preset mac
ctest --preset mac                      # unit + end-to-end + shader check
build/mac/tests/omnisight_live          # real network; writes screenshots
build/mac/tests/omnisight_bench         # frame CPU cost
cmake --preset mac-asan && cmake --build --preset mac-asan && ctest --preset mac-asan
cmake --preset mac-tsan && cmake --build --preset mac-tsan && ctest --preset mac-tsan
cmake --preset win-mingw && cmake --build --preset win-mingw   # Windows .exe, cross-compiled
python3 tools/build_data.py             # rebuild assets/data from omnisight-web-src
```

Screenshots from the end-to-end run land in `build/mac/test-output/`; a few
are kept in `docs/screenshots/`.

Tools installed on this machine with Homebrew for this work: `cmake`,
`ninja`, `mingw-w64`, `glslang`. Node is available through
`eval "$(fnm env)"` (used for the web client's tests and to generate the
SGP4 reference file).
