# Rayleigh · FlightMap — X-Plane 12 Route Planning, Briefing & Performance Plugin

<p align="center">
  <img src="res/webmap/css/logo.png" alt="FlightMap · Rayleigh" width="480">
</p>

[中文](README.md) | **English**

A chart and flight-planning plugin for X-Plane 12 built on the official XPLM 4.4 SDK and the native CEF browser window.
It provides local-navdata route planning, SID/STAR/approach selection, fuel & load planning, LIDO-style RayleighBrief OFP, airport weather, takeoff and landing performance calculators, detailed airport maps with taxi route planning, live traffic, cross-device sync, and multi-format export.

Designed and developed by **RayleighC9**.

> Weather and computed results are for flight-simulation demonstration only; performance estimates may be inaccurate.

---

## Screenshots

### Flight Plan Page (Load Sheet / Route Preview / Altitude Profile)

![Flight Plan](docs/pic/Overview.png)

### Choose a Route and Compare Time and Fuel

![Suggested Routes](<docs/pic/Sugguest Route.png>)

### RayleighBrief OFP

![Briefing Preview](docs/pic/Briefing.png)

### Route Chart and Upper-Air Wind/Temperature (UAD)

![Route Chart](docs/pic/Map1.png)

![UAD Chart](docs/pic/Map2.png)

### Airport Weather and Runway Wind Components

![Airport Weather](docs/pic/AirportWeather.png)

### Takeoff Performance

![Takeoff Performance](docs/pic/TO.png)

### Landing Performance

![Landing Performance](docs/pic/LAD.png)

### Airport Map and Taxi Route (Live Traffic / Altitude Profile)

![Taxi Route and Traffic](docs/pic/Map3.png)

### Flight Plan Export

![Flight Plan Export](docs/pic/Export.png)

---

## Features

### Route Planning

- **Candidate routes** — auto planning compares ground routing, computes air distance with upper-level winds, and matches departure/arrival procedures to the recommended runway; supports eAIP route sources and local FlightMap routes.
- **Manual adjustment** — change runway, SID, STAR, approach procedure and transition fixes; missed approach and alternate route follow the selected arrival runway.
- **Import route** — paste I1100 route text or select a plan from X-Plane `Output/FMS plans`.
- **Alternate airport** — auto-recommended when left blank (150/250/400 NM search scored by weather, runway, approach and SIGMET), or choose manually.
- **Alternate route** — starts from the main route's missed approach and enumerates all alternate approaches to pick the shortest miss + approach routing, drawn as an orange dashed line.
- **IATA / ICAO** — airport inputs convert IATA codes to ICAO automatically (e.g. PVG→ZSPD, TFU→ZUTF).

### Time, Fuel & Load

- **Fuel & Load Planning** — covers **34 aircraft types** (A318/A319/A320/A321/A19N/A20N/A21N/A332/A333/A338/A339/A342/A343/A345/A346/A359/A35K/A388/B737/B738/B739/B37M/B38M/B39M/B744/B748/B772/B77L/B77W/B788/B789/B78X/BCS1/BCS3 etc.), with automatic passenger and cargo distribution.
- **Cost index & cruise optimization** — enter CI manually or back-calculate it from planned block time; automatic cruise planning accounts for aircraft type, weight, wind and temperature, and suggests step climbs (routes ≥ 1200 NM).
- **Time calculation** — air time, block time (including taxi-out/in), ETA, remaining distance and remaining time; next-day arrivals show `(+1)`.
- **Load sheet** — ZFW/TOW/LW, maximum payload, block fuel and fuel breakdown (trip, taxi, contingency, alternate, holding, extra, etc.) with limit warnings.
- **Navlog & wind information** — per-waypoint/leg AWY, FIX, FL (with TOC/TOD), waypoint wind, wind component, temperature deviation, used/remaining fuel; WIND INFORMATION table at CLIMB/TOC/waypoints/TOD/DESCENT across multiple levels.
- **Live upper-air winds & ISA** — decodes X-Plane real-weather GRIB2 (`Output/real weather`) for wind and temperature, sampled along the route for average wind, wind component and ISA deviation.

### RayleighBrief OFP

- **Local OFP generation** — LIDO-style briefing including summary, fuel, load and times, main/alternate navlogs, winds, simulated ATC FPL, takeoff/landing analysis (TLR) and weather reports.
- **Briefing Preview** — expand **ATC Flight Plan**, **Briefing Preview** and **Flight Maps** in the plan page; jump between sections and copy text.
- **Flight Maps** — route chart, SIG WX (SIGMET and locally composited weather), three upper-air wind/temperature charts (UAD, levels chosen around cruise altitude), vertical profile (terrain/MORA/wind barbs); carousel, touch switching and zoom.
- **PDF briefing** — with bookmarks to the route log, takeoff/landing analysis and charts.
- **Aircraft add-on compatibility** — local OFP XML/JSON; ToLiss, Calibra A330-200 and Zibo can request the OFP via local endpoints; on Windows a WinHTTP intercept can redirect `simbrief.com` requests to the plugin (toggle in Settings).
- **On-demand generation & cleanup** — FMS, PDF and image folders keep the 10 most recent plans; only the latest XML is kept.

### Airport Weather

- Reads local simulator weather (METAR/TAF) first, with optional TAF and SIGMET from aviationweather.gov.
- Runway strip shows wind components and runway length; steady wind uses `←` for headwind and `↓` for crosswind components.
- Expand departure, arrival and alternate airports to view planned weather and compare with current weather.

### Takeoff & Landing Performance

- **Takeoff** — automatic flap and thrust selection, FLEX / assumed temperature, V1/VR/V2, field-length limit weight, single-engine and stop distances, improved climb; supports OPT737, A320 family, FF777 local calibration and generic estimation.
- **Landing** — covers 40 aircraft types with flap, brake, reverser and VREF additive adjustments; shows LDA, factored distance, actual distance and distance margin.
- **OFP integration** — takeoff/landing analysis is computed with the briefing and written into the TLR section and comparison tables.

### Airport Map & Taxi

- **Taxi route planning** — click gates, taxiways and runways in travel order (gate→runway, runway→gate, gate→gate); Route Preview lists leg chips and remaining taxi distance.
- **Dynamic effects** — animated taxiway highlights, blinking hold-short markings, gate auto-detection, turn connection curves, runway textures; segments un-highlight as the aircraft passes them.
- **Detailed airport map** — generated from X-Plane `apt.dat` / CIFP data with apron, taxiway, runway and gate details; regenerate from Settings.
- **Offline base map** — OpenFreeMap vector tiles + MapLibre GL JS with bundled offline tiles and styles, optional higher-zoom downloads by area; falls back gracefully without WebGL.
- **Offline vector overlays** — airports, runways, taxiways and runway/taxiway/gate labels loaded in spatial tiles with LRU caching.
- **Live traffic** — reads X-Plane TCAS targets to show callsign, type, altitude, ground speed, vertical speed, distance and ground state, matched with top-view silhouette icons.
- **Flight history track** — records position, altitude, heading and groundspeed every second and draws a green dashed track; Beacon light turning on starts a new flight record.
- **Custom aircraft icon** — rotates with heading; Locate Route / Locate Aircraft controls.
- **Map controls** — fullscreen/restore, dark/light theme, English/中文 UI and phone/tablet responsive layout.

### Export & Cross-Device Sync

- **Flight Plan Export** — RayleighBrief OFP (PDF), standard XP12 FMS, XP12 FMS without SID/STAR, and Zibo `b738x.xml`.
- **File naming** — the two FMS formats share a filename (e.g. `VHHHZBAD01.fms`) under `Output/FMS plans/`.
- **Plan history** — `Edit Flight` keeps current data and returns to editing; `New Flight` clears current inputs and results.
- **Cross-device sync** — in-game plugin, local browser and LAN devices share plan inputs, generated results and editing state; phones/tablets can use the host's cached map base tiles.
- **Settings** — English/中文, HTTP port (default `15000`), tile download by country/region, regenerate detailed airport map, RayleighBrief intercept toggle, etc.

---

## Installation

Copy the `FlightMap/` directory into:

```text
X-Plane 12/Resources/plugins/
```

Requires **X-Plane 12.4.4+** (SDK 4.4.0r2). The window is rendered by X-Plane 12's built-in CEF browser content type; no separate CEF libraries are needed. The takeoff/landing UI and encrypted databases are deployed under the plugin's `res/` directory.

Access via: **Plugins → FlightMap → Show/Hide Map Window**

---

## Build

**Requirements**: Visual Studio 2022 or MinGW-w64, CMake 3.20+, X-Plane 12.4.4+; Node.js for tool scripts (some data generation also needs Python 3.10+).

The X-Plane SDK 4.4.0r2 is linked as a Git submodule to the official [X-Plane/xpsdk](https://github.com/X-Plane/xpsdk) repository at tag [`xpsdk_4.4.0-r2`](https://github.com/X-Plane/xpsdk/releases/tag/xpsdk_4.4.0-r2), fetched automatically on clone:

```bash
# Clone including the SDK submodule
git clone --recurse-submodules https://github.com/RayleighC9/FlightMap.git

# Or initialize/update the SDK in an existing clone
git submodule update --init --recursive
```

Build:

```bash
# One-click build
build.bat

# Or manually
cmake -B build_vs -G "Visual Studio 17 2022" -A x64 -DXPLM_SDK_DIR=SDK4.4.0r2
cmake --build build_vs --config Release
```

Output: `FlightMap/win_x64/flightmap.xpl` (also packages `res/webmap/`, `res/performance/` and runtime `tools/`).

---

## Data & Asset Generation

At runtime the plugin only reads bundled data. The following scripts regenerate assets from raw or local X-Plane data:

| Asset | Tool | Output |
| --- | --- | --- |
| Offline vector tiles | `tools/download_ofm_tiles.js` (also called by Settings) | `res/webmap/assets/tiles/{z}/{x}/{y}.pbf` |
| Airport/runway/taxiway/gate GeoJSON | `node tools/generate_aviation_geojson.js [apt.dat]` | `res/webmap/assets/geojson/` |
| GeoJSON spatial tiles & manifest | `node --max-old-space-size=4096 tools/tile_geojson.js` | `res/webmap/assets/geojson/tiled*/`, `tiles_manifest.json` |
| Aircraft fuel/performance tables (34 types) | `python tools/export_aerox_fuel.py` | `res/webmap/assets/fuel/` |
| eAIP route catalogue | `python tools/export_eaip_routes.py` | `res/webmap/assets/eaip-routes.json` |
| Live traffic aircraft icons | `python tools/export_traffic_icons.py` | `res/webmap/assets/traffic_icons/` |
| Encrypted performance databases | `node src/performance/pack.cjs` | `src/performance/db/aircraft.dat`, `runways.dat` |
| Raw airframe/engine tables | `python src/performance/build_data.py` | `src/performance/data/*.js` |
| FF777 local calibration cache (optional) | `node src/performance/build_ff777.cjs <sim B777 dir>` | `src/performance/data/ff777.local.js` (local use only, ignored) |

Notes:

- Fuel/performance export uses AeroX 0.11 data plus `tools/aircraft_limits.json` and `tools/ci_profiles.json`; raw AeroX and OPT_737 data must be placed under `thirdparty/`.
- `src/performance/pack.cjs` builds AES-256-GCM encrypted databases with the key in `src/performance/DataKey.h`; rebuilding the key requires rebuilding both databases and the plugin.
- `takeoff.html` / `takeoff.js` / `takeoff.css` are copied to `res/webmap/takeoff/`, and the databases to `res/performance/`, outside the web root.

---

## Project Structure

```
src/
├── core/        Plugin entry, lifecycle, logging, weather bridge, RayleighBrief intercept
├── nav/         Navigation data parsing, procedure legs & route planning, FMS export, GRIB2 & J2K decoding
├── browser/     XPLM 4.4 native browser window wrapper
├── bridge/      JS↔C++ bridge, embedded HTTP server, briefing store, map cache, XML→JSON
└── performance/ Takeoff/landing engine, encrypted databases (db/), raw data (data/) and local regression tests
res/webmap/      Frontend chart page (index.html + js/ + Leaflet/MapLibre + offline vector tiles + fuel/traffic/performance assets)
tools/           Runtime and dev tools (tile/airport map generation, fuel/eAIP/traffic icon/performance export)
test/            Desktop and Node regression tests
SDK4.4.0r2/      X-Plane SDK 4.4.0r2 (Git submodule → official xpsdk_4.4.0-r2)
docs/            Screenshots
```

---

## Architecture

The plugin runs an embedded HTTP server (default `127.0.0.1:15000`). The SDK 4.4 browser window (`xplm_WindowContentTypeBrowser`) loads the frontend and API over same-origin HTTP; a browser or LAN device can open the same address to share plans. Main endpoints:

- `/api/airport/<icao>` — airport CIFP data
- `/api/route`, `/api/route/resolve`, `/api/route/weather` — route generation, candidate resolution and route winds
- `/api/alternate_route` — shortest missed-approach to alternate airport routing
- `/api/weather` — ground/upper-air weather (altitude-aware, GRIB2 upper-air wind)
- `/api/traffic`, `/api/aircraft`, `/api/flight_history` — live traffic, aircraft position and flight history
- `/api/plan/state`, `/api/plan/preview`, `/api/plan/status`, `/api/settings` — shared plan and settings across devices
- `/api/briefing/snapshot`, `/api/briefing/route`, `/api/briefing/weather` — briefing data and on-demand generation
- `/api/export_fms`, `/api/export_zibo`, `/api/export_rayleighbrief`, `/api/export_pdf` — format exports
- `/api/rayleighbrief/ofp.xml`, `/api/rayleighbrief/ofp.json`, `/api/rayleighbrief/*` — local OFP / XPN / PDF / image services for add-ons
- `/api/takeoff/`, `/api/landing/` — takeoff and landing performance
- `/api/data/taf`, `/api/data/isigmet` — optional TAF / SIGMET queries (aviationweather.gov)
- `/api/fms_list`, `/api/fms_read` — list and read `.fms` files in `Output/FMS plans`
- `/api/tile_download`, `/api/generate_airport_geojson`, `/api/map_view`, `/api/mapcache` — map tiles and airport map assets

Exported `.fms` files drop internal SID/STAR/APP waypoints, keeping the departure airport, first direct fix (DRCT), enroute fixes and arrival airport, with `SID`/`STAR` and `DEPRWY`/`DESRWY` headers.

---

## License

This project is licensed under the **GNU General Public License v3.0 (GPL-3.0)** — see [LICENSE](LICENSE).

Third-party components & data:
- **X-Plane SDK 4.4.0r2** — BSD-style license, copyright Laminar Research / Sandy Barbour & Ben Supnik
- **NCEPLIBS-g2c** — the GRIB2 decoding code in `src/nav/grib2/` is adapted from the C implementation of [NCEPLIBS-g2c](https://github.com/NOAA-EMC/NCEPLIBS-g2c) by NOAA-EMC, licensed under LGPL-3.0; original copyright notices and license text are in `src/nav/grib2/LICENSE.md`
- **OpenJPEG 2.5.4** — the JPEG 2000 decoder in `src/nav/openjpeg/` is adapted from OpenJPEG under its BSD-2-Clause license and notices (see `src/nav/openjpeg/LICENSE.md`, `NOTICES.txt`)
- **AeroX 0.11** — fuel and performance data source, LGPL-3.0; **OPT_737** — runway and 737 speed tables, MIT
- **OpenFreeMap / OpenMapTiles / OpenStreetMap** — offline vector base tiles and styles, data © OpenStreetMap contributors (ODbL)
- **Leaflet** / **Leaflet.VectorGrid** / **MapLibre GL JS** / **Leaflet.MapLibre** — BSD-2-Clause / ISC / BSD-3-Clause
- **Natural Earth** — Public Domain

> This is a flight-simulation aid; performance and weather results are for simulation demonstration only. The FF777 local calibration cache contains add-on data and is local-use only, not distributed with the project.
