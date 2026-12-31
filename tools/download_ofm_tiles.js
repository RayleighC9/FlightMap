#!/usr/bin/env node
// Download OpenFreeMap vector tiles into res/webmap/assets/tiles/{z}/{x}/{y}.pbf
// Enforces OpenFreeMap offline download terms:
//   - at most 3000 tiles and 50 MB per user-initiated download
//   - at most 4 parallel requests
//   - User-Agent supplied by the plugin (local user + X-Plane12)
'use strict';

const fs = require('fs');
const path = require('path');
const https = require('https');

function arg(name, def) {
    const i = process.argv.indexOf('--' + name);
    return (i >= 0 && i + 1 < process.argv.length) ? process.argv[i + 1] : def;
}

const MAX_TILES = 3000;
const MAX_BYTES = 50 * 1024 * 1024;
const MAX_PARALLEL = 4;
const MAX_LAT = 85.05112878;

const mode = arg('mode', 'province');
const maxZoom = Math.max(1, Math.min(14, parseInt(arg('zoom', '8'), 10) || 8));
const minZoomArg = Math.max(1, Math.min(14, parseInt(arg('minzoom', '1'), 10) || 1));
const userAgent = arg('user', 'user X-Plane12');
const progressFile = arg('progress', '') || process.env.FM_PROGRESS_FILE || '';
const cancelFile = arg('cancel', '') || '';
const outRoot = arg('out', path.join(__dirname, '..', 'res', 'webmap', 'assets', 'tiles'));

function writeProgress(status, done, total, message) {
    if (!progressFile) return;
    try {
        fs.writeFileSync(progressFile, JSON.stringify({
            status: status, done: done, total: total, message: message || ''
        }));
    } catch (e) {}
}

function tileX(lon, z) {
    const n = Math.pow(2, z);
    return Math.max(0, Math.min(n - 1, Math.floor((lon + 180) / 360 * n)));
}

function tileY(lat, z) {
    const n = Math.pow(2, z);
    const r = lat * Math.PI / 180;
    const y = Math.floor((1 - Math.log(Math.tan(r) + 1 / Math.cos(r)) / Math.PI) / 2 * n);
    return Math.max(0, Math.min(n - 1, y));
}

let lonMin, latMin, lonMax, latMax, minZoom;
if (mode === 'world') {
    lonMin = -180;
    latMin = -MAX_LAT;
    lonMax = 180;
    latMax = MAX_LAT;
    minZoom = minZoomArg;
} else {
    const parts = String(arg('bbox', '')).split(',').map(Number);
    if (parts.length !== 4 || parts.some(v => !isFinite(v))) {
        writeProgress('error', 0, 0, 'invalid bbox');
        process.exit(1);
    }
    lonMin = Math.max(-180, Math.min(180, Math.min(parts[0], parts[2])));
    lonMax = Math.max(-180, Math.min(180, Math.max(parts[0], parts[2])));
    latMin = Math.max(-MAX_LAT, Math.min(MAX_LAT, Math.min(parts[1], parts[3])));
    latMax = Math.max(-MAX_LAT, Math.min(MAX_LAT, Math.max(parts[1], parts[3])));
    minZoom = minZoomArg;
}
const topZoom = Math.min(maxZoom, 14);
if (minZoom > topZoom) minZoom = topZoom;
if (lonMin >= lonMax || latMin >= latMax) {
    writeProgress('error', 0, 0, 'invalid bbox');
    process.exit(1);
}

const tiles = [];
for (let z = minZoom; z <= topZoom; z++) {
    const x0 = tileX(lonMin, z), x1 = tileX(lonMax, z);
    const y0 = tileY(latMax, z), y1 = tileY(latMin, z);
    for (let y = y0; y <= y1; y++) {
        for (let x = x0; x <= x1; x++) {
            const dest = path.join(outRoot, String(z), String(x), String(y) + '.pbf');
            try {
                if (fs.statSync(dest).size > 0) continue;
            } catch (e) {}
            tiles.push({ z: z, x: x, y: y, dest: dest });
        }
    }
}

if (tiles.length > MAX_TILES) {
    writeProgress('error', 0, tiles.length,
        'too many tiles (' + tiles.length + ' > ' + MAX_TILES + '), lower max zoom or split area');
    process.exit(1);
}

const total = tiles.length;
if (total === 0) {
    writeProgress('done', 0, 0, 'all tiles already downloaded');
    process.exit(0);
}

let next = 0;
let done = 0;
let failed = 0;
let downloadedBytes = 0;
let active = 0;
let aborted = false;
let abortStatus = '';
let abortMessage = '';

function requestTile(tile, attempt) {
    return new Promise((resolve) => {
        let settled = false;
        let retryScheduled = false;
        function finish() {
            if (settled) return;
            settled = true;
            resolve();
        }
        function retryOrFail() {
            if (settled || retryScheduled) return;
            if (attempt < 2 && !aborted) {
                retryScheduled = true;
                setTimeout(() => {
                    requestTile(tile, attempt + 1).then(() => { settled = true; resolve(); });
                }, 500);
            } else {
                failed++;
                finish();
            }
        }
        function doGet(url, redirects) {
            const req = https.get(url, {
                headers: { 'User-Agent': userAgent, 'Accept': '*/*' },
                timeout: 20000
            }, (res) => {
                const code = res.statusCode || 0;
                if ((code === 301 || code === 302 || code === 303 || code === 307 || code === 308) &&
                    res.headers.location && redirects < 4) {
                    res.resume();
                    doGet(new URL(res.headers.location, url).toString(), redirects + 1);
                    return;
                }
                if (code !== 200) {
                    res.resume();
                    if ((code >= 500 || code === 429) && attempt < 2 && !aborted) retryOrFail();
                    else finish();
                    return;
                }
                const chunks = [];
                let size = 0;
                res.on('data', (c) => {
                    size += c.length;
                    if (downloadedBytes + size > MAX_BYTES && !aborted) {
                        aborted = true;
                        abortStatus = 'error';
                        abortMessage = '50 MB per download limit exceeded, lower max zoom';
                        req.destroy();
                        return;
                    }
                    if (!aborted) chunks.push(c);
                });
                res.on('end', () => {
                    if (aborted) { finish(); return; }
                    if (!res.complete) { retryOrFail(); return; }
                    downloadedBytes += size;
                    try {
                        fs.mkdirSync(path.dirname(tile.dest), { recursive: true });
                        const tmp = tile.dest + '.tmp';
                        fs.writeFileSync(tmp, Buffer.concat(chunks));
                        fs.renameSync(tmp, tile.dest);
                    } catch (e) {
                        failed++;
                    }
                    finish();
                });
                res.on('error', () => { if (!aborted) retryOrFail(); else finish(); });
            });
            req.on('timeout', () => { req.destroy(new Error('timeout')); });
            req.on('error', () => { if (!aborted) retryOrFail(); else finish(); });
        }
        doGet('https://tiles.openfreemap.org/planet/latest/' + tile.z + '/' + tile.x + '/' + tile.y + '.pbf', 0);
    });
}

function pump() {
    if (aborted) {
        if (active === 0) finish();
        return;
    }
    if (cancelFile) {
        try {
            if (fs.existsSync(cancelFile)) {
                aborted = true;
                abortStatus = 'cancelled';
                abortMessage = 'cancelled';
                if (active === 0) finish();
                return;
            }
        } catch (e) {}
    }
    while (active < MAX_PARALLEL && next < total && !aborted) {
        const tile = tiles[next++];
        active++;
        requestTile(tile, 0).then(() => {
            active--;
            done++;
            if (!aborted) {
                const mb = (downloadedBytes / (1024 * 1024)).toFixed(1);
                writeProgress('running', done, total, mb + ' MB');
            }
            if (aborted && active === 0) finish();
            else pump();
        });
    }
    if (!aborted && next >= total && active === 0) finish();
}

let finished = false;
function finish() {
    if (finished) return;
    finished = true;
    if (abortStatus === 'cancelled') {
        writeProgress('cancelled', done, total, abortMessage);
        process.exit(0);
    }
    if (abortStatus === 'error') {
        writeProgress('error', done, total, abortMessage);
        process.exit(1);
    }
    if (failed > 0) {
        writeProgress('error', done, total, failed + ' tiles failed, downloaded ' + done);
        process.exit(1);
    }
    writeProgress('done', done, total, (downloadedBytes / (1024 * 1024)).toFixed(1) + ' MB');
    process.exit(0);
}

writeProgress('running', 0, total, '0.0 MB');
pump();

setInterval(() => {
    if (!finished && cancelFile) {
        try {
            if (fs.existsSync(cancelFile) && !aborted) {
                aborted = true;
                abortStatus = 'cancelled';
                abortMessage = 'cancelled';
                if (active === 0) finish();
            }
        } catch (e) {}
    }
}, 300);
