# Download Natural Earth GeoJSON overlays (roads / populated places / borders)
# and filter them to the East/Southeast Asia region for offline use.
# Output: res\webmap\assets\geojson\{roads,populated_places,borders}.geojson
# Usage:
#   powershell -ExecutionPolicy Bypass -File tools\download_geojson.ps1
#   powershell -ExecutionPolicy Bypass -File tools\download_geojson.ps1 -Force
param(
    [switch]$Force,
    [switch]$IncludeRailroads
)

$ErrorActionPreference = 'Stop'

$Root = Split-Path -Parent $PSScriptRoot
Set-Location $Root

$Base = 'https://raw.githubusercontent.com/PrinsFrank/natural-earth-vector-geojson-only/master/geojson'
$Out = Join-Path $Root 'res\webmap\assets\geojson'
$Tmp = Join-Path $env:TEMP 'flightmap_geojson'
New-Item -ItemType Directory -Force -Path $Out, $Tmp | Out-Null

if (-not (Get-Command node -ErrorAction SilentlyContinue)) {
    Write-Error 'node is required to filter GeoJSON (https://nodejs.org/)'
    exit 1
}

$files = @(
    @{ Src = 'ne_10m_roads.geojson';                          Out = 'roads.geojson' },
    @{ Src = 'ne_10m_populated_places.geojson';               Out = 'populated_places.geojson' },
    @{ Src = 'ne_10m_admin_0_boundary_lines_land.geojson';    Out = 'borders.geojson' },
    @{ Src = 'ne_10m_lakes.geojson';                          Out = 'lakes.geojson' },
    @{ Src = 'ne_10m_rivers_lake_centerlines.geojson';        Out = 'rivers.geojson' },
    @{ Src = 'ne_10m_parks_and_protected_lands_area.geojson'; Out = 'parks.geojson' },
    @{ Src = 'ne_10m_admin_1_states_provinces_lines.geojson'; Out = 'province_borders.geojson' },
    @{ Src = 'ne_10m_railroads.geojson';                      Out = 'railroads.geojson' },
    @{ Src = 'ne_10m_airports.geojson';                       Out = 'ne_airports.geojson' },
    @{ Src = 'ne_10m_ports.geojson';                          Out = 'ports.geojson' },
    @{ Src = 'ne_10m_minor_islands.geojson';                  Out = 'minor_islands.geojson' },
    @{ Src = 'ne_10m_coastline.geojson';                      Out = 'coastline.geojson' },
    @{ Src = 'ne_10m_minor_islands_coastline.geojson';        Out = 'minor_coastlines.geojson' },
    @{ Src = 'ne_10m_glaciated_areas.geojson';                Out = 'glaciers.geojson' }
)

$toFilter = @()
foreach ($f in $files) {
    $outPath = Join-Path $Out $f.Out
    if ((Test-Path $outPath) -and ((Get-Item $outPath).Length -gt 0) -and (-not $Force)) {
        Write-Host "skip existing $($f.Out)"
        continue
    }

    $tmpFile = Join-Path $Tmp $f.Src
    Write-Host "downloading $($f.Src) ... (may be slow, please wait)"
    if (Get-Command curl.exe -ErrorAction SilentlyContinue) {
        & curl.exe -L --fail --compressed --retry 5 --retry-delay 2 --max-time 1200 `
            -o $tmpFile "$Base/$($f.Src)"
        if ($LASTEXITCODE -ne 0) { throw "download failed: $($f.Src)" }
    } else {
        Invoke-WebRequest -Uri "$Base/$($f.Src)" -OutFile $tmpFile -UseBasicParsing
    }
    $toFilter += @{ Tmp = $tmpFile; Out = $outPath; Name = $f.Src }
}

foreach ($item in $toFilter) {
    Write-Host "filtering $($item.Name) ..."
    & node (Join-Path $Root 'tools\filter_geojson.js') $item.Tmp $item.Out
    if ($LASTEXITCODE -ne 0) { throw "filter failed: $($item.Name)" }
    Remove-Item -Force $item.Tmp -ErrorAction SilentlyContinue
}

Write-Host "Done. GeoJSON overlays in $Out"


