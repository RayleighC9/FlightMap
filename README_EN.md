# Rayleigh · FlightMap — Map & FMS Plugin for X-Plane 12

<p align="center">
  <img src="res/webmap/css/logo.png" alt="FlightMap · Rayleigh" width="480">
</p>

A map plugin built on the official X-Plane 12 XPLM 4.4 SDK and the native CEF browser window.
It provides airport data lookup, SID/STAR/approach procedure selection, route planning, departure time and estimated arrival calculation, offline en-route and detailed airport maps, and one-click `.fms` export.

Designed and developed by **RayleighC9**.

---

## pic

### Main Interface (Dark / Light)

| Dark Theme | Light Theme |
| --- | --- |
| ![Main Dark](docs/pic/main-dark-en.png) | ![Main Light](docs/pic/main-light-en.png) |

### Airport, Weather Runway Selection & Procedures

![Departure SID](docs/pic/departure-sid.png)

### Waypoint Sequence, Route String & Leg Details

![Waypoints and Legs](docs/pic/waypoints-route-legs.png)

### Departure Time & Estimated Arrival

![Departure Time ETA](docs/pic/departure-time-eta.png)

### Route Preview Map

![Route Map](docs/pic/route-map.png)

### Detailed Airport Map (Runways / Taxiways / Gates)

![Airport Detailed Map](docs/pic/airport-detailed-map.png)

### I1100 Route Import & FMS File Loading

![I1100 Import](docs/pic/i1100-import.png)

### Settings

![Settings](docs/pic/settings.png)

---

## Features

- **Airport & Procedure Data** — Runways, SID/STAR/Approach procedures, transitions, and runway-specific procedure lists.
- **Weather-Aware Runway Selection** — Reads in-game weather via XPLM 4.4 API, displays wind direction/speed and headwind/tailwind/crosswind components, and auto-recommends the best runway.
- **Route Planning** — Expands selected SID/STAR/APP into full waypoint sequences, prefers airways via Dijkstra shortest path (DRCT fallback), supports high/low airways, CIFP `B` parallel-runway suffixes, and nearest-fix fallback when no STAR is available.
- **Departure Time / ETA Estimation** — Enter departure time or sync with simulator time, set cruise speed, and get estimated flight time, ETA, remaining distance and remaining time based on live aircraft position.
- **Waypoint & Leg Tables** — Full waypoint sequence with coordinates, leg distance, cumulative distance; separate leg-by-leg detail table.
- **Route String** — Generates a compact FMS-style route string with copy-to-clipboard.
- **FMS Export** — One-click XP12 `.fms` export into `Output/FMS plans`; strips internal SID/STAR/APP waypoints and keeps airports, first direct fix, enroute fixes and procedure headers.
- **FMS File Reader** — Lists and reads `.fms` files directly from X-Plane `Output/FMS plans`, then refreshes the table, route text, legs and map.
- **I1100 Import** — Paste full I1100 route text and parse waypoints locally.
- **Offline Moving Map** — Leaflet with offline dark tiles (world z1–z5, China z6–z10), higher-zoom tile downloader, optional `World_Dark_Gray_Reference` labels.
- **Offline Vector Overlays** — Airports, runways, populated places, borders, roads, coastline, water, parks, buildings, taxiways, runway/taxiway/gate labels.
- **Detailed Airport Map** — Generates airport layout GeoJSON from X-Plane `apt.dat` / CIFP data for apron, taxiway, runway and gate-level display.
- **Live Aircraft Position** — Custom aircraft icon with heading rotation; “Locate Route” and “Locate Aircraft” map controls.
- **Dark / Light Theme** — Cockpit dark theme by default, switchable to day mode with persistent preference.
- **Bilingual UI** — English / 中文, switchable in Settings.
- **Custom HTTP Port** — Configurable embedded HTTP server port (default `15000`).

---

## Installation

Copy the `FlightMap/` directory into:

```text
X-Plane 12/Resources/plugins/
```

---

## Build

**Requirements**: Visual Studio 2022 or MinGW-w64, CMake 3.20+, X-Plane 12.4.4+ (SDK 4.4.0r2 requires 12.4.4+)

```bash
# One-click build
build.bat

# Or manually
cmake -B build_vs -G "Visual Studio 17 2022" -A x64 -DXPLM_SDK_DIR=SDK4.4.0r2
cmake --build build_vs --config Release
```

Output: `FlightMap/win_x64/flightmap.xpl`

## Installation

Copy the `FlightMap/` directory into `X-Plane 12/Resources/plugins/`.

The window is rendered by X-Plane 12.4.4's built-in CEF webview (`xplm_WindowContentTypeBrowser`); no separate CEF libraries need to be deployed.

Access via: **Plugins → FlightMap → Show/Hide Map Window**

---

## Map Resources

Offline tiles are stored under `FlightMap/res/webmap/assets/tiles/{z}/{x}/{y}.png`.
Coverage: world z1–z5, China bbox (lon 73–135, lat 18–54) z6–z10.

Tile source: ArcGIS World Dark Gray Base
(`https://server.arcgisonline.com/ArcGIS/rest/services/Canvas/World_Dark_Gray_Base/MapServer/tile/{z}/{y}/{x}`).

To refresh/download missing tiles:

```bash
bash tools/download_tiles.sh
```

To download higher zoom (street/airport detail, z11+) plus the transparent `World_Dark_Gray_Reference` label overlay for a custom area:

```powershell
# Default example: Beijing area z11-z13 (Base + Reference)
powershell -ExecutionPolicy Bypass -File tools\download_tiles.ps1
# Custom area
powershell -ExecutionPolicy Bypass -File tools\download_tiles.ps1 -LonMin 120.8 -LonMax 122.2 -LatMin 30.6 -LatMax 31.8 -MinZoom 11 -MaxZoom 14
# Base tiles only
powershell -ExecutionPolicy Bypass -File tools\download_tiles.ps1 -BaseOnly
```

High-zoom base tiles go to `assets/tiles/{z}/{x}/{y}.png`; label overlay tiles go to `assets/tiles_ref/{z}/{x}/{y}.png`. The frontend overlays existing detail tiles and labels on top of the z10 base map (missing tiles are transparent).

Offline vector overlays (airports / runways / cities) are generated from X-Plane `apt.dat` into `assets/geojson/` and drawn on the map:

```bash
node tools/generate_aviation_geojson.js [path/to/apt.dat]
```

Note: offline tiles stop at z10, giving regional base detail and major roads; street-block detail requires higher zoom (z11+) tiles. GeoJSON overlays add vector airports, runways and city labels at any zoom.

Optional third-party GeoJSON (Natural Earth roads / populated places / borders) can be downloaded and clipped to the Asia region; any `roads.geojson` / `buildings.geojson` placed under `assets/geojson/` is loaded automatically:

```powershell
powershell -ExecutionPolicy Bypass -File tools\download_geojson.ps1
```

Files to download (from `PrinsFrank/natural-earth-vector-geojson-only`, `geojson/` directory):

| Download | Save as |
| --- | --- |
| `ne_10m_roads.geojson` | `assets/geojson/roads.geojson` |
| `ne_10m_populated_places.geojson` | `assets/geojson/populated_places.geojson` |
| `ne_10m_admin_0_boundary_lines_land.geojson` | `assets/geojson/borders.geojson` |

These files are already downloaded and clipped to the Asia region into `res/webmap/assets/geojson/`. The script clips them automatically; to clip manually run `node tools/filter_geojson.js <input> <output>`. The Bash script `bash tools/download_geojson.sh` is also available.

---

## Project Structure

```
src/
├── core/      Plugin entry point, lifecycle, logging, weather bridge
├── nav/       Navigation data parsing, procedure legs & route planning, FMS export
├── browser/   XPLM 4.4 native browser window wrapper
└── bridge/    JS↔C++ bridge, embedded HTTP server
res/webmap/    Frontend chart page (index.html + navApi.js + Leaflet + offline tiles)
tools/         Offline tile download script
test/          Desktop test program
SDK4.4.0r2/    X-Plane SDK 4.4.0r2 (default)
```

---

## Architecture

The plugin runs an embedded HTTP server on 127.0.0.1:15000. The SDK 4.4 browser window (`xplm_WindowContentTypeBrowser`) loads the frontend and API over same-origin HTTP:
- `/api/airport/<icao>` — airport CIFP data
- `/api/route` — full route including SID/STAR/APP waypoints
- `/api/weather` — in-game wind at a coordinate
- `/api/export_fms` — write .fms file
- `/api/aircraft` — live aircraft position

Exported .fms files drop internal SID/STAR/APP waypoints, keeping the departure airport, first direct fix (DRCT), enroute fixes, and arrival airport, with `SID`/`STAR` headers matching X-Plane 1100 format.