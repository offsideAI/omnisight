# Omnisight

A live 3D globe of the real world: aircraft, satellites, earthquakes, ships,
weather and more, drawn from public data sources.

## What is in this repo

| Folder | What it is | Status |
| --- | --- | --- |
| [`omnisight-web-src/`](omnisight-web-src/) | The browser app, rebranded to Omnisight. Vue 3, Pinia and Cesium, with a Node backend that runs inside the Vite dev server. | Working. This is the one to run. |
| [`omnisight-xbox-src/`](omnisight-xbox-src/) | A native client for Xbox Series X\|S. C++20 and Direct3D 12 on the Microsoft GDK, driven entirely by controller. | Built and tested on macOS only. Never run on Direct3D 12 or an Xbox. |
| [`omnisight-legacy-src/`](omnisight-legacy-src/) | The original gods-eye-view source, unchanged. | Reference only. |

[`PLAN.md`](PLAN.md) records the architectural decisions behind the Xbox
client, how it compares with the web app, what has and has not been verified,
and the next steps.

## Run the web app

Needs Node.js 24.14 or later (24.x or 26.x).

```bash
cd omnisight-web-src
npm ci
npm run dev
```

Open <http://localhost:4173>.

No API keys are needed to start. Keys switch on extra features such as 3D
terrain, ships, and AI voice and chat; add them from the **POWER UP** panel in
the app, or in `omnisight-web-src/.env` (see `.env.example`). The server binds
to localhost and is not built to be exposed to the internet. See
[`omnisight-web-src/README.md`](omnisight-web-src/README.md) for details.

## Build the Xbox client

The portable core and its tests build on macOS or Linux with CMake and Ninja:

```bash
cd omnisight-xbox-src
cmake --preset mac
cmake --build --preset mac
ctest --preset mac
```

The Windows desktop build (`win-msvc` preset) is the next step for getting the
Direct3D 12 renderer running. The console build needs the Microsoft GDK with
Xbox extensions, available through ID@Xbox, and a devkit. It does not run on a
retail console in Dev Mode, which only accepts UWP apps.

The Xbox client uses only keyless public data sources and is a subset of the
web app: no AI features, ships, weather or 3D terrain yet. See
[`omnisight-xbox-src/README.md`](omnisight-xbox-src/README.md).A


Omnisight is a fork of
[gods-eye-view](https://github.com/bilawalsidhu/gods-eye-view) by Bilawal
Sidhu, rebranded and being ported to new platforms. It is MIT-licensed; the
original copyright notice is kept in the `LICENSE` of the web and legacy
folders.
