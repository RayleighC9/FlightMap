# Download ArcGIS World Dark Gray Base tiles (and optional transparent Reference
# label tiles) for a custom bounding box and zoom range.
#
# Base tiles      -> res\webmap\assets\tiles\{z}\{x}\{y}.png
# Reference tiles -> res\webmap\assets\tiles_ref\{z}\{x}\{y}.png
#
# Examples:
#   powershell -ExecutionPolicy Bypass -File tools\download_tiles.ps1
#   powershell -ExecutionPolicy Bypass -File tools\download_tiles.ps1 `
#       -LonMin 120.8 -LonMax 122.2 -LatMin 30.6 -LatMax 31.8 -MinZoom 11 -MaxZoom 14
#   powershell -ExecutionPolicy Bypass -File tools\download_tiles.ps1 -BaseOnly `
#       -ProgressFile C:\temp\progress.json -CancelFile C:\temp\cancel.flag
param(
    [double]$LonMin = 115.8,
    [double]$LonMax = 117.2,
    [double]$LatMin = 39.4,
    [double]$LatMax = 40.5,
    [int]$MinZoom = 11,
    [int]$MaxZoom = 13,
    [int]$Jobs = 12,
    [int]$BatchSize = 256,
    [switch]$BaseOnly,
    [string]$ProgressFile = '',
    [string]$CancelFile = ''
)

$ErrorActionPreference = 'Stop'

$Root = Split-Path -Parent $PSScriptRoot
Set-Location $Root

$BaseUrl = 'https://server.arcgisonline.com/ArcGIS/rest/services/Canvas/World_Dark_Gray_Base/MapServer/tile'
$RefUrl = 'https://server.arcgisonline.com/ArcGIS/rest/services/Canvas/World_Dark_Gray_Reference/MapServer/tile'
$OutBase = Join-Path $Root 'res\webmap\assets\tiles'
$OutRef = Join-Path $Root 'res\webmap\assets\tiles_ref'
$MaxTilePositions = 300000

function Write-ProgressFile([string]$status, [int]$done, [int]$total, [string]$message) {
    if (-not $ProgressFile) { return }
    $obj = @{ status = $status; done = $done; total = $total; message = $message } | ConvertTo-Json -Compress
    try { [System.IO.File]::WriteAllText($ProgressFile, $obj, (New-Object System.Text.UTF8Encoding($false))) } catch {}
}

if ($LonMin -ge $LonMax -or $LatMin -ge $LatMax) {
    Write-ProgressFile 'error' 0 0 'invalid bbox'
    throw 'invalid bbox'
}
if ($MinZoom -lt 0 -or $MaxZoom -gt 20 -or $MinZoom -gt $MaxZoom) {
    Write-ProgressFile 'error' 0 0 'invalid zoom range'
    throw 'invalid zoom range (0-20)'
}

function Get-TileX([int]$z, [double]$lon) {
    $n = [math]::Pow(2, $z)
    return [int][math]::Floor((($lon + 180.0) / 360.0) * $n)
}
function Get-TileY([int]$z, [double]$lat) {
    $n = [math]::Pow(2, $z)
    $rad = $lat * [math]::PI / 180.0
    $y = [math]::Floor((1.0 - [math]::Log([math]::Tan($rad) + 1.0 / [math]::Cos($rad)) / [math]::PI) / 2.0 * $n)
    return [int]$y
}
function Get-ZoomRange([int]$z) {
    $max = [int]([math]::Pow(2, $z) - 1)
    $x0 = [math]::Max(0, [math]::Min($max, (Get-TileX $z $LonMin)))
    $x1 = [math]::Max(0, [math]::Min($max, (Get-TileX $z $LonMax)))
    $y0 = [math]::Max(0, [math]::Min($max, (Get-TileY $z $LatMax)))
    $y1 = [math]::Max(0, [math]::Min($max, (Get-TileY $z $LatMin)))
    return @($x0, $x1, $y0, $y1)
}

$layers = 1
if (-not $BaseOnly) { $layers = 2 }

# Pre-compute total tile positions (including already existing ones)
$ranges = @{}
$total = 0
for ($z = $MinZoom; $z -le $MaxZoom; $z++) {
    $r = Get-ZoomRange $z
    $ranges[$z] = $r
    $total += ($r[1] - $r[0] + 1) * ($r[3] - $r[2] + 1) * $layers
}

if ($total -gt $MaxTilePositions) {
    $msg = "too many tiles ($total > $MaxTilePositions), lower max zoom"
    Write-ProgressFile 'error' 0 $total $msg
    Write-Error $msg
    exit 1
}

$curl = Get-Command curl.exe -ErrorAction SilentlyContinue
if (-not $curl) {
    Write-ProgressFile 'error' 0 $total 'curl.exe not found'
    throw 'curl.exe not found (Windows 10/11 includes it)'
}

$processed = 0
$downloaded = 0
$batchCfg = Join-Path $env:TEMP ('flightmap_tiles_batch_' + [guid]::NewGuid().ToString('N') + '.cfg')
$batchEntries = 0
$stream = New-Object System.IO.StreamWriter($batchCfg, $false, [System.Text.Encoding]::ASCII)

function Flush-Batch() {
    if ($script:batchEntries -eq 0) { return }
    $script:stream.Close()
    & curl.exe --parallel --parallel-max $Jobs `
        --connect-timeout 10 --max-time 30 `
        --retry 4 --retry-delay 2 --retry-all-errors `
        --fail --silent --show-error `
        -K $script:batchCfg 2>$null
    $script:batchEntries = 0
    $script:stream = New-Object System.IO.StreamWriter($script:batchCfg, $false, [System.Text.Encoding]::ASCII)
}

function Add-Tile([string]$url, [string]$outPath) {
    if ((Test-Path $outPath) -and ((Get-Item $outPath).Length -gt 0)) { return }
    $dir = Split-Path -Parent $outPath
    if (-not (Test-Path $dir)) { New-Item -ItemType Directory -Force -Path $dir | Out-Null }
    if ($script:batchEntries -gt 0) { $script:stream.WriteLine('next') }
    $script:batchEntries++
    $script:downloaded++
    $script:stream.WriteLine('url = "' + $url + '"')
    $script:stream.WriteLine('output = "' + ($outPath -replace '\\', '/') + '"')
    if ($script:batchEntries -ge $BatchSize) { Flush-Batch }
}

Write-ProgressFile 'running' 0 $total ''
$lastProgress = Get-Date

for ($z = $MinZoom; $z -le $MaxZoom; $z++) {
    $r = $ranges[$z]
    for ($x = $r[0]; $x -le $r[1]; $x++) {
        for ($y = $r[2]; $y -le $r[3]; $y++) {
            if ($CancelFile -and (Test-Path $CancelFile)) {
                Flush-Batch
                $stream.Close()
                Remove-Item -Force $batchCfg -ErrorAction SilentlyContinue
                Write-ProgressFile 'cancelled' $processed $total 'cancelled by user'
                exit 0
            }
            Add-Tile "$BaseUrl/$z/$y/$x" (Join-Path $OutBase "$z\$x\$y.png")
            $processed++
            if (-not $BaseOnly) {
                Add-Tile "$RefUrl/$z/$y/$x" (Join-Path $OutRef "$z\$x\$y.png")
                $processed++
            }
        }
        $now = Get-Date
        if (($now - $lastProgress).TotalMilliseconds -gt 400) {
            Flush-Batch
            Write-ProgressFile 'running' $processed $total ''
            $lastProgress = $now
        }
    }
}

Flush-Batch
$stream.Close()
Remove-Item -Force $batchCfg -ErrorAction SilentlyContinue

if ($CancelFile -and (Test-Path $CancelFile)) {
    Write-ProgressFile 'cancelled' $processed $total 'cancelled by user'
    exit 0
}
Write-ProgressFile 'done' $processed $total ''
Write-Host "Done. Downloaded: $downloaded / positions: $processed"
