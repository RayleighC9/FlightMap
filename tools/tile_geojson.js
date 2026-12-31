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
const tileDetail = path.join(geoDir, 'tiled_small');
const FINE = 5;
const COARSE = 20;
const DETAIL = 0.5;
const DETAIL_LAYERS = new Set(['gate_labels.geojson', 'taxiway_labels.geojson',
    'airport_markings.geojson', 'airport_holds.geojson']);
// Layers only displayed at zoom >= 7 always use fine tiles; skip coarse copies.
const COARSE_SKIP = new Set([
    'airport_layout.geojson', 'airport_taxiways.geojson', 'runways.geojson',
    'railroads.geojson', 'urban_areas.geojson', 'runway_labels.geojson',
    'taxiway_labels.geojson', 'gate_labels.geojson', 'buildings.geojson'
]);

fs.rmSync(tileFine, { recursive: true, force: true });
fs.rmSync(tileCoarse, { recursive: true, force: true });
fs.rmSync(tileDetail, { recursive: true, force: true });
fs.mkdirSync(tileFine, { recursive: true });
fs.mkdirSync(tileCoarse, { recursive: true });
fs.mkdirSync(tileDetail, { recursive: true });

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

// Keep the named ATC network for selection. Suppress its duplicate stroke only
// where a nearby, similarly oriented yellow line covers the segment.
function flagPaintedEdges(lines, edges) {
    if (!edges?.length || !lines.length) return;
    const origin = lines[0][0];
    const mx = 111320 * Math.cos(origin[1]*Math.PI/180);
    const local = p => [(p[0]-origin[0])*mx, (p[1]-origin[1])*110540];
    const grid = new Map();
    function cells(a,b,pad,visit) {
        const x1=Math.floor((Math.max(a[0],b[0])+pad)/40), y1=Math.floor((Math.max(a[1],b[1])+pad)/40);
        const x0=Math.floor((Math.min(a[0],b[0])-pad)/40), y0=Math.floor((Math.min(a[1],b[1])-pad)/40);
        if ((x1-x0+1)*(y1-y0+1)>10000) return;
        for (let x=x0; x<=x1; x++) for (let y=y0; y<=y1; y++) visit(x+','+y);
    }
    for (const line of lines) {
        let a=local(line[0]);
        for (let i=1; i<line.length; i++) {
            const b=local(line[i]), dx=b[0]-a[0], dy=b[1]-a[1];
            const segment={a,dx,dy,len:Math.hypot(dx,dy)};
            if (segment.len>0) cells(a,b,0,key => {
                if (!grid.has(key)) grid.set(key,[]);
                grid.get(key).push(segment);
            });
            a=b;
        }
    }
    for (const f of edges) {
        const [a,b]=f.geometry.coordinates.map(local);
        const dx=b[0]-a[0], dy=b[1]-a[1], len=Math.hypot(dx,dy);
        let hits=0;
        for (const t of [.2,.5,.8]) {
            const p=[a[0]+t*dx,a[1]+t*dy];
            let hit=false;
            cells(p,p,30,key => {
                for (const s of grid.get(key) || []) {
                    const alignment=Math.abs(dx*s.dx+dy*s.dy)/(len*s.len || 1);
                    if (alignment<0.82) continue;
                    const x=p[0]-s.a[0], y=p[1]-s.a[1];
                    const u=Math.min(1, Math.max(0,(x*s.dx+y*s.dy)/(s.len*s.len)));
                    if (Math.hypot(x-u*s.dx,y-u*s.dy)<=(alignment>=0.96 ? 30 : 16)) { hit=true; break; }
                }
            });
            if (hit) hits++;
        }
        if (hits>=2) f.properties.painted=true;
    }
}

const files = fs.readdirSync(geoDir).filter(f => f.endsWith('.geojson')).sort();
const taxiFile = 'airport_taxiways.geojson';
const taxiData = files.includes(taxiFile) ? JSON.parse(fs.readFileSync(path.join(geoDir,taxiFile),'utf8')) : null;
const taxiByAirport = new Map();
for (const f of taxiData?.features || []) {
    const id = f.properties.icao;
    if (!taxiByAirport.has(id)) taxiByAirport.set(id, []);
    taxiByAirport.get(id).push(f);
}
const manifest = {
    cellSize: FINE,
    coarseCellSize: COARSE,
    originLon: 0,
    originLat: 0,
    detailCellSize: DETAIL,
    layers: {},
    coarseLayers: {},
    detailLayers: {},
    markingCells: {}
};

writeProgress('running', 62, 100, 'Tiling GeoJSON...');
for (let fi = 0; fi < files.length; fi++) {
    const file = files[fi];
    const data = file === taxiFile ? taxiData : JSON.parse(fs.readFileSync(path.join(geoDir, file), 'utf8'));
    const isDetail = DETAIL_LAYERS.has(file);
    if (isDetail) {
        const detailCells = new Map();
        for (const feature of data.features || []) {
            if (!feature || !feature.geometry || !feature.geometry.coordinates) continue;
            const dk = new Set();
            walkCoords(feature.geometry.coordinates, dk, DETAIL);
            // Each occupied cell carries the complete airport, so the route
            // planner needs a single request even across a tile boundary.
            if (file === 'airport_markings.geojson' && dk.size) {
                manifest.markingCells[feature.properties.icao] = dk.values().next().value;
                flagPaintedEdges(feature.geometry.coordinates, taxiByAirport.get(feature.properties.icao));
            }
            for (const key of dk) {
                let arr = detailCells.get(key);
                if (!arr) { arr = []; detailCells.set(key, arr); }
                arr.push(feature);
            }
        }
        const layerName = file.replace(/\.geojson$/, '');
        const dKeys = writeTiles(tileDetail, layerName, detailCells);
        manifest.detailLayers[file] = dKeys;
        console.log(file, 'detail tiles:', dKeys.length);
        continue;
    }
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
