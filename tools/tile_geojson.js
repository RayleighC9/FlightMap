#!/usr/bin/env node
// Split GeoJSON overlays into spatial tiles so the map only loads/parses
// features for the currently visible viewport.
// Output: res/webmap/assets/geojson/tiled/<layer>/<cx>_<cy>.json       (5 deg, high zoom)
//         res/webmap/assets/geojson/tiled_coarse/<layer>/<cx>_<cy>.json (20 deg, low zoom)
//         res/webmap/assets/geojson/tiles_manifest.json
'use strict';

const fs = require('fs');
const path = require('path');

function writeProgress(status, done, total, message) {
    const f = process.env.FM_PROGRESS_FILE;
    if (!f) return;
    try {
        fs.writeFileSync(f, JSON.stringify({ status, done, total, message: message || '' }));
    } catch (e) {}
}

const geoDir = path.join(__dirname, '..', 'res', 'webmap', 'assets', 'geojson');
const tileFine = path.join(geoDir, 'tiled');
const tileCoarse = path.join(geoDir, 'tiled_coarse');
const FINE = 5;
const COARSE = 20;
// Layers only displayed at zoom >= 7 always use fine tiles; skip coarse copies.
const COARSE_SKIP = new Set([
    'airport_layout.geojson', 'airport_taxiways.geojson', 'runways.geojson',
    'railroads.geojson', 'urban_areas.geojson', 'runway_labels.geojson',
    'taxiway_labels.geojson', 'gate_labels.geojson', 'buildings.geojson'
]);

fs.rmSync(tileFine, { recursive: true, force: true });
fs.rmSync(tileCoarse, { recursive: true, force: true });
fs.mkdirSync(tileFine, { recursive: true });
fs.mkdirSync(tileCoarse, { recursive: true });

function addPointCell(lon, lat, set, cell) {
    if (!isFinite(lon) || !isFinite(lat)) return;
    set.add(Math.floor(lon / cell) + '_' + Math.floor(lat / cell));
}

function walkCoords(coords, set, cell) {
    if (!coords || !coords.length) return;
    if (typeof coords[0] === 'number') {
        addPointCell(coords[0], coords[1], set, cell);
        return;
    }
    if (typeof coords[0][0] === 'number') {
        let prev = null;
        for (const p of coords) {
            addPointCell(p[0], p[1], set, cell);
            if (prev) {
                for (let k = 1; k < 4; k++) {
                    const t = k / 4;
                    addPointCell(prev[0] + (p[0] - prev[0]) * t,
                                 prev[1] + (p[1] - prev[1]) * t, set, cell);
                }
            }
            prev = p;
        }
        return;
    }
    for (const c of coords) walkCoords(c, set, cell);
}

function writeTiles(rootDir, layerName, cells) {
    const layerDir = path.join(rootDir, layerName);
    fs.mkdirSync(layerDir, { recursive: true });
    const keys = Array.from(cells.keys()).sort();
    for (const key of keys) {
        fs.writeFileSync(path.join(layerDir, key + '.json'),
            JSON.stringify({ type: 'FeatureCollection', features: cells.get(key) }));
    }
    return keys;
}

const files = fs.readdirSync(geoDir).filter(f => f.endsWith('.geojson'));
const manifest = {
    cellSize: FINE,
    coarseCellSize: COARSE,
    originLon: 0,
    originLat: 0,
    layers: {},
    coarseLayers: {}
};

writeProgress('running', 62, 100, 'Tiling GeoJSON...');
for (let fi = 0; fi < files.length; fi++) {
    const file = files[fi];
    const data = JSON.parse(fs.readFileSync(path.join(geoDir, file), 'utf8'));
    const fineCells = new Map();
    const coarseCells = new Map();
    const skipCoarse = COARSE_SKIP.has(file);
    for (const feature of data.features || []) {
        if (!feature || !feature.geometry || !feature.geometry.coordinates) continue;
        const fk = new Set();
        const ck = new Set();
        walkCoords(feature.geometry.coordinates, fk, FINE);
        if (!skipCoarse) walkCoords(feature.geometry.coordinates, ck, COARSE);
        for (const key of fk) {
            let arr = fineCells.get(key);
            if (!arr) { arr = []; fineCells.set(key, arr); }
            arr.push(feature);
        }
        if (!skipCoarse) {
            for (const key of ck) {
                let arr = coarseCells.get(key);
                if (!arr) { arr = []; coarseCells.set(key, arr); }
                arr.push(feature);
            }
        }
    }
    const layerName = file.replace(/\.geojson$/, '');
    const fKeys = writeTiles(tileFine, layerName, fineCells);
    const cKeys = skipCoarse ? [] : writeTiles(tileCoarse, layerName, coarseCells);
    manifest.layers[file] = fKeys;
    manifest.coarseLayers[file] = cKeys;
    const pct = 62 + Math.round(36 * (fi + 1) / Math.max(1, files.length));
    writeProgress('running', pct, 100, 'Tiling ' + file);
    console.log(file, 'fine tiles:', fKeys.length, 'coarse tiles:', cKeys.length);
}

writeProgress('running', 99, 100, 'Writing manifest...');
fs.writeFileSync(path.join(geoDir, 'tiles_manifest.json'), JSON.stringify(manifest));
console.log('Done. manifest: tiles_manifest.json');
