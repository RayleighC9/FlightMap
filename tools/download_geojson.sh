#!/usr/bin/env bash
# Download Natural Earth GeoJSON overlay layers and filter them to the
# East/Southeast Asia region for offline use.
# Output: res/webmap/assets/geojson/*.geojson
# Re-run safe: existing output files are kept unless FORCE=1.
# Set INCLUDE_RAILROADS=1 to also download the large railroads layer.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

BASE="https://raw.githubusercontent.com/PrinsFrank/natural-earth-vector-geojson-only/master/geojson"
OUT="res/webmap/assets/geojson"
TMP="${TMPDIR:-/tmp}/flightmap_geojson"
mkdir -p "$OUT" "$TMP"

if ! command -v node >/dev/null 2>&1; then
    echo "node is required to filter GeoJSON" >&2
    exit 1
fi

SRCS=(
    ne_10m_roads
    ne_10m_populated_places
    ne_10m_admin_0_boundary_lines_land
    ne_10m_lakes
    ne_10m_rivers_lake_centerlines
    ne_10m_parks_and_protected_lands_area
    ne_10m_admin_1_states_provinces_lines
    ne_10m_railroads
    ne_10m_airports
    ne_10m_ports
    ne_10m_minor_islands
    ne_10m_coastline
    ne_10m_minor_islands_coastline
    ne_10m_glaciated_areas
)
OUTS=(
    roads.geojson
    populated_places.geojson
    borders.geojson
    lakes.geojson
    rivers.geojson
    parks.geojson
    province_borders.geojson
    railroads.geojson
    ne_airports.geojson
    ports.geojson
    minor_islands.geojson
    coastline.geojson
    minor_coastlines.geojson
    glaciers.geojson
)

PIDS=()
for i in "${!SRCS[@]}"; do
    src="${SRCS[$i]}"
    out="${OUTS[$i]}"
    if [ -s "$OUT/$out" ] && [ "${FORCE:-0}" != "1" ]; then
        echo "skip existing $out"
        continue
    fi
    echo "downloading $src ..."
    curl -sS --compressed --retry 3 --retry-delay 2 --max-time 900 \
         -o "$TMP/$src.geojson" "$BASE/$src.geojson" &
    PIDS+=($!)
done

FAIL=0
for pid in "${PIDS[@]:-}"; do
    if ! wait "$pid"; then FAIL=1; fi
done
if [ "$FAIL" != "0" ]; then
    echo "one or more downloads failed" >&2
    exit 1
fi

for i in "${!SRCS[@]}"; do
    src="${SRCS[$i]}"
    out="${OUTS[$i]}"
    if [ -s "$OUT/$out" ] && [ "${FORCE:-0}" != "1" ]; then
        continue
    fi
    node "$ROOT/tools/filter_geojson.js" "$TMP/$src.geojson" "$OUT/$out"
    rm -f "$TMP/$src.geojson"
done

echo "Done. GeoJSON overlays in $OUT"


