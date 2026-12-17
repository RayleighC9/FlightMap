#!/usr/bin/env bash
# Download offline base-map tiles for FlightMap (ArcGIS World Dark Gray Base).
# Coverage: world z1-z5, China bbox (lon 73..135, lat 18..54) z6-z10.
# Output: res/webmap/assets/tiles/{z}/{x}/{y}.png
# Re-run safe: existing non-empty tiles are skipped.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

TILE_URL="https://server.arcgisonline.com/ArcGIS/rest/services/Canvas/World_Dark_Gray_Base/MapServer/tile"
OUT="res/webmap/assets/tiles"
JOBS="${JOBS:-12}"

WORLD_Z="1 2 3 4 5"
CHINA_Z="6 7 8 9 10"
LON_MIN=73
LON_MAX=135
LAT_MIN=18
LAT_MAX=54

mkdir -p "$OUT"
CFG="$(mktemp)"
trap 'rm -f "$CFG"' EXIT

tile_x() { gawk -v z="$1" -v lon="$2" 'BEGIN{print int((lon+180)/360*2^z)}'; }
tile_y() { gawk -v z="$1" -v lat="$2" 'BEGIN{pi=atan2(0,-1); lat=lat*pi/180; print int((1 - log(sin(lat)/cos(lat)+1/cos(lat))/pi)/2 * 2^z)}'; }

MISSING=0
emit_tile() {
    local z="$1" x="$2" y="$3"
    local f="$OUT/$z/$x/$y.png"
    if [ ! -s "$f" ]; then
        local d="$OUT/$z/$x"
        if [ ! -d "$d" ]; then mkdir -p "$d"; fi
        if [ "$MISSING" -gt 0 ]; then echo "next" >> "$CFG"; fi
        MISSING=$((MISSING + 1))
        printf 'url = "%s/%s/%s/%s"\noutput = "%s"\n' "$TILE_URL" "$z" "$y" "$x" "$f" >> "$CFG"
    fi
}

for z in $WORLD_Z; do
    max=$(( (1 << z) - 1 ))
    for ((x=0; x<=max; x++)); do
        for ((y=0; y<=max; y++)); do
            emit_tile "$z" "$x" "$y"
        done
    done
done

for z in $CHINA_Z; do
    x0=$(tile_x "$z" "$LON_MIN")
    x1=$(tile_x "$z" "$LON_MAX")
    y0=$(tile_y "$z" "$LAT_MAX")
    y1=$(tile_y "$z" "$LAT_MIN")
    max=$(( (1 << z) - 1 ))
    [ "$x0" -lt 0 ] && x0=0; [ "$x1" -gt "$max" ] && x1=$max
    [ "$y0" -lt 0 ] && y0=0; [ "$y1" -gt "$max" ] && y1=$max
    for ((x=x0; x<=x1; x++)); do
        for ((y=y0; y<=y1; y++)); do
            emit_tile "$z" "$x" "$y"
        done
    done
done

echo "Tiles to download: $MISSING"
if [ "$MISSING" -gt 0 ]; then
    curl --parallel --parallel-max "$JOBS" \
         --connect-timeout 10 --max-time 30 \
         --retry 4 --retry-delay 2 --retry-all-errors \
         --fail --silent --show-error --create-dirs \
         -K "$CFG"
fi

echo "Done. Tile count: $(find "$OUT" -name '*.png' | wc -l)"
