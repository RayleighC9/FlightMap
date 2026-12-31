#!/usr/bin/env node
// Generate offline GeoJSON overlays (airports / runways / cities) from X-Plane apt.dat.
// apt.dat is located relative to the plugin install:
//   <X-Plane 12>/Resources/plugins/FlightMap/tools -> <X-Plane 12>/Global Scenery/...
// or via XPLANE_PATH env / explicit argument.
// Usage: node tools/generate_aviation_geojson.js [path/to/apt.dat]
'use strict';

const fs = require('fs');
const path = require('path');
const readline = require('readline');

function writeProgress(status, done, total, message) {
    const f = process.env.FM_PROGRESS_FILE;
    if (!f) return;
    try {
        fs.writeFileSync(f, JSON.stringify({ status, done, total, message: message || '' }));
    } catch (e) {}
}

writeProgress('running', 5, 100, 'Reading apt.dat...');

function findAptDat() {
    const rel = path.join('Global Scenery', 'Global Airports', 'Earth nav data', 'apt.dat');
    const candidates = [];
    if (process.env.XPLANE_PATH) candidates.push(path.join(process.env.XPLANE_PATH, rel));
    let dir = __dirname;
    for (let i = 0; i < 8; i++) {
        const parent = path.dirname(dir);
        if (!parent || parent === dir) break;
        dir = parent;
        candidates.push(path.join(dir, rel));
    }
    for (const c of candidates) {
        try { if (fs.existsSync(c)) return c; } catch (e) {}
    }
    return '';
}

const aptPath = process.argv[2] || findAptDat();
const outDir = path.join(__dirname, '..', 'res', 'webmap', 'assets', 'geojson');

// Keep custom scenery discovery available, but use one consistent Global
// Airports dataset for all layers unless explicitly enabled by the caller.
function airportSources(file, includeCustom = false) {
    const globalFile = path.resolve(file);
    if (!includeCustom) return [globalFile];
    const root = path.resolve(globalFile, '../../../..');
    const ini = path.join(root, 'Custom Scenery', 'scenery_packs.ini');
    if (!fs.existsSync(ini) || path.basename(path.dirname(path.dirname(globalFile))) !== 'Global Airports')
        return [globalFile];
    const files = new Set();
    for (const row of fs.readFileSync(ini, 'utf8').split(/\r?\n/)) {
        const m = row.trim().match(/^SCENERY_PACK\s+(.+)$/);
        if (!m) continue; // Includes SCENERY_PACK_DISABLED
        const pack = m[1].replace(/^"|"$/g, '');
        const source = pack === '*GLOBAL_AIRPORTS*' ? globalFile
            : path.resolve(root, pack, 'Earth nav data', 'apt.dat');
        if (fs.existsSync(source)) files.add(source);
    }
    files.add(globalFile);
    return [...files];
}

// Keep global coverage (plugin may be used outside Asia)
const BBOX = { lonMin: -180, lonMax: 180, latMin: -90, latMax: 90 };
function inBox(lon, lat) {
    return lon >= BBOX.lonMin && lon <= BBOX.lonMax && lat >= BBOX.latMin && lat <= BBOX.latMax;
}

fs.mkdirSync(outDir, { recursive: true });

if (!aptPath || !fs.existsSync(aptPath)) {
    console.error('apt.dat not found. Pass its path as argument or set XPLANE_PATH.');
    process.exit(1);
}

const airports = [];
const runways = [];
const airportTaxiways = [];
const runwayLabels = [];
const taxiwayLabels = [];
const gateLabels = [];
let cur = null;
let block = null;
const selected = new Map();

// Stream dense layers one airport at a time. The global file has
// millions of nodes and can exceed V8's single-string limit when expanded.
function collection(file) {
    const fd = fs.openSync(path.join(outDir, file), 'w');
    fs.writeSync(fd, '{"type":"FeatureCollection","features":[');
    let count = 0;
    return {
        add(feature) {
            fs.writeSync(fd, (count++ ? ',\n' : '\n') + JSON.stringify(feature));
        },
        close() { fs.writeSync(fd, '\n]}'); fs.closeSync(fd); return count; }
    };
}
const layout = collection('airport_layout.geojson');
const markings = collection('airport_markings.geojson');
const holds = collection('airport_holds.geojson');
// Standard and wide single yellow lines, with or without a black border.
const centrelineCodes = new Set([1, 10, 51, 60]);
// Plain, bordered and wide variants of runway, ILS and taxiway holding marks.
const holdCodes = new Set([4,5,6,7,11,12,13,14,54,55,56,57,61,62,63,64]);

function finishAirport() {
    flushBlock();
    const a = cur;
    cur = null;
    if (!a || !/^[A-Z0-9]{4}$/.test(a.icao) || a.icao === 'XXXX') return;
    const prior = selected.get(a.icao);
    if (prior) {
        // Custom scenery often omits metadata present in the default airport.
        if (!prior.iata) prior.iata = a.iata;
        if (!prior.city) prior.city = a.city;
        return;
    }
    if (!a.runways.length && !(Number.isFinite(a.lat) && Number.isFinite(a.lon) && validCoord(a.lat, a.lon))) return;
    selected.set(a.icao, a);
    for (const [items, target] of [[a.rwys, runways], [a.taxi, airportTaxiways],
        [a.rwyLabels, runwayLabels], [a.twLabels, taxiwayLabels], [a.gates, gateLabels]]) {
        for (const f of items) {
            f.properties.icao = a.icao;
            target.push(f);
        }
    }
    for (const f of a.layout) { f.properties.icao = a.icao; layout.add(f); }
    if (a.lines.length) markings.add({
        type: 'Feature', properties: { icao: a.icao },
        geometry: { type: 'MultiLineString', coordinates: a.lines }
    });
    for (const {marking, lights, line} of a.holds) holds.add({
        type: 'Feature', properties: { icao: a.icao, marking, lights },
        geometry: { type: 'LineString', coordinates: line }
    });
    delete a.taxiNodes;
    delete a.lines;
    delete a.holds;
    delete a.layout;
    delete a.rwys;
    delete a.taxi;
    delete a.rwyLabels;
    delete a.twLabels;
    delete a.gates;
    airports.push(a);
}

// apt.dat stores the outgoing Bezier handle. The incoming handle is reflected
// about the node. A marking code applies from that node up to the next one.
function addMarking(a, b) {
    if (!b) return;
    const {marking, lights} = a;
    // A dashed line alone can be ordinary guidance. ZSHC K/J0 uses 52
    // combined with hold-short lights (103 steady or 104 flashing).
    const hold = holdCodes.has(marking) || ((marking === 2 || marking === 52) && lights);
    if (!hold && !centrelineCodes.has(marking)) return;
    const p = a.point, q = b.point;
    if (p[0] === q[0] && p[1] === q[1]) return;
    const line = [p];
    if (!a.handle && !b.handle) line.push(q);
    else {
        const c = a.handle || p;
        const d = b.handle ? [2*q[0]-b.handle[0], 2*q[1]-b.handle[1]] : q;
        // Bound the chord error by the maximum second derivative / (8*n^2).
        const mx = 111320 * Math.cos(p[1]*Math.PI/180);
        const bend = (x,y,z) => Math.hypot((x[0]-2*y[0]+z[0])*mx, (x[1]-2*y[1]+z[1])*110540);
        const n = Math.max(2, Math.min(64, Math.ceil(Math.sqrt(3*Math.max(bend(p,c,d), bend(c,d,q))))));
        for (let i=1; i<n; i++) {
            const t=i/n, s=1-t;
            line.push([0,1].map(k => Math.round((s*s*s*p[k] + 3*s*s*t*c[k] +
                3*s*t*t*d[k] + t*t*t*q[k])*1e7)/1e7));
        }
        line.push(q);
    }
    if (hold) cur.holds.push({marking, lights, line});
    else cur.lines.push(line);
}

function validCoord(lat, lon) {
    return isFinite(lat) && isFinite(lon) &&
        lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180 &&
        (Math.abs(lat) > 0.001 || Math.abs(lon) > 0.001);
}

function roundCoord(lon, lat) {
    return [Math.round(lon * 1e5) / 1e5, Math.round(lat * 1e5) / 1e5];
}

function flushBlock() {
    if (!block || !cur) { block = null; return; }
    const b = block;
    block = null;
    if (!b.points || b.points.length < 2) return;
    const firstInBox = b.points.some(p => inBox(p[0], p[1]));
    if (!cur.include && firstInBox) cur.include = true;
    if (!cur.include) return;

    if (b.kind === 'pavement') {
        if (b.points.length < 3) return;
        const ring = b.points.slice();
        const f = ring[0], l = ring[ring.length - 1];
        if (f[0] !== l[0] || f[1] !== l[1]) ring.push(f);
        if (ring.length < 4) return;
        cur.layout.push({
            type: 'Feature',
            properties: { icao: cur.icao, kind: 'pavement' },
            geometry: { type: 'Polygon', coordinates: [ring] }
        });
    }
}

function parseLine(rawLine) {
    const line = rawLine.trimStart();
    if (/^(1|16|17)\s/.test(line)) {
        finishAirport();
        if (line.startsWith('1 ')) {
            // Airport header: 1 elevation has_atc deprecated ICAO Name...
            const m = line.match(/^1\s+(-?\d+)\s+\d+\s+\d+\s+(\S+)\s*(.*)$/);
            if (m) {
                // Header code may be a temporary placeholder (e.g. ZUTF uses XZ0015);
                // real ICAO / IATA come from the 1302 icao_code / iata_code rows below.
                const icao = m[2].toUpperCase();
                const name = m[3].trim();
                const elevation = parseInt(m[1], 10);
                cur = { icao, name, iata: '', city: '', elevation: isFinite(elevation) ? elevation : null,
                        lat: null, lon: null, runways: [], include: false, lines: [], holds: [], layout: [],
                        rwys: [], taxi: [], rwyLabels: [], twLabels: [], gates: [] };
            }
        }
        return;
    }
    if (cur && line.startsWith('1302 ')) {
        const m = line.match(/^1302\s+(\S+)\s+(.*)$/);
        if (m) {
            if (m[1] === 'datum_lat') cur.lat = parseFloat(m[2]);
            else if (m[1] === 'datum_lon') cur.lon = parseFloat(m[2]);
            else if (m[1] === 'city') cur.city = m[2].trim();
            else if (m[1] === 'icao_code') {
                const code = m[2].trim().toUpperCase();
                if (/^[A-Z0-9]{4}$/.test(code)) cur.icao = code;
            } else if (m[1] === 'iata_code') {
                const code = m[2].trim().toUpperCase();
                if (/^[A-Z0-9]{3}$/.test(code)) cur.iata = code;
            }
            if (validCoord(cur.lat, cur.lon) && inBox(cur.lon, cur.lat)) cur.include = true;
        }
    } else if (cur && line.startsWith('100 ')) {
        const t = line.trim().split(/\s+/);
        if (t.length >= 20) {
            // Runway row: ... end1(name lat lon + 6 fields) end2(name lat lon ...)
            const r1 = t[8];
            const lat1 = parseFloat(t[9]);
            const lon1 = parseFloat(t[10]);
            const r2 = t[17];
            const lat2 = parseFloat(t[18]);
            const lon2 = parseFloat(t[19]);
            if (validCoord(lat1, lon1) && validCoord(lat2, lon2)) {
                // Runway length must be sane (< 15 km) to catch malformed rows
                const dLat = (lat2 - lat1) * 111.32;
                const dLon = (lon2 - lon1) * 111.32 * Math.cos((lat1 + lat2) / 2 * Math.PI / 180);
                const lenKm = Math.sqrt(dLat * dLat + dLon * dLon);
                if (lenKm > 0.05 && lenKm < 15) {
                    const width = parseFloat(t[1]) || 30;
                    if (inBox(lon1, lat1) || inBox(lon2, lat2)) {
                        cur.runways.push([lon1, lat1, lon2, lat2]);
                        cur.include = true;
                        cur.rwys.push({
                            type: 'Feature',
                            properties: { icao: cur.icao, rwy1: r1, rwy2: r2, width },
                            geometry: { type: 'LineString', coordinates: [[lon1, lat1], [lon2, lat2]] }
                        });
                        if (r1) cur.rwyLabels.push({
                            type: 'Feature', properties: { icao: cur.icao, name: r1 },
                            geometry: { type: 'Point', coordinates: roundCoord(lon1, lat1) }
                        });
                        if (r2) cur.rwyLabels.push({
                            type: 'Feature', properties: { icao: cur.icao, name: r2 },
                            geometry: { type: 'Point', coordinates: roundCoord(lon2, lat2) }
                        });
                    }
                }
            }
        }
    } else if (cur && line.startsWith('1201 ')) {
        const t = line.trim().split(/\s+/);
        const lat = parseFloat(t[1]);
        const lon = parseFloat(t[2]);
        if (validCoord(lat, lon)) {
            if (inBox(lon, lat)) cur.include = true;
            if (cur.include) {
                if (!cur.taxiNodes) cur.taxiNodes = {};
                if (t[4] !== undefined) cur.taxiNodes[t[4]] = [lon, lat];
            }
        }
    } else if (cur && line.startsWith('1202 ')) {
        const t = line.trim().split(/\s+/);
        const fromId = t[1];
        const toId = t[2];
        const edgeType = t[4] || '';
        const name = t.slice(5).join(' ').trim();
        if (cur.include && cur.taxiNodes && edgeType.indexOf('taxiway') === 0) {
            const a = cur.taxiNodes[fromId];
            const b = cur.taxiNodes[toId];
            if (a && b) {
                cur.taxi.push({
                    type: 'Feature',
                    properties: { icao: cur.icao, kind: 'taxiway', name: name },
                    geometry: { type: 'LineString', coordinates: [a, b] }
                });
                if (name) {
                    // Label every taxiway segment (between intersections), like X-Plane's built-in map
                    const mx = Math.round((a[0] + b[0]) / 2 * 1e5) / 1e5;
                    const my = Math.round((a[1] + b[1]) / 2 * 1e5) / 1e5;
                    cur.twLabels.push({
                        type: 'Feature',
                        properties: { icao: cur.icao, name: name },
                        geometry: { type: 'Point', coordinates: [mx, my] }
                    });
                }
            }
        }
    } else if (cur && line.startsWith('1300 ')) {
        const t = line.trim().split(/\s+/);
        const lat = parseFloat(t[1]);
        const lon = parseFloat(t[2]);
        const name = t.slice(6).join(' ').trim();
        if (validCoord(lat, lon) && cur.include && name) {
            cur.gates.push({
                type: 'Feature',
                properties: { icao: cur.icao, name: name, hdg: (Number(t[3]) % 360 + 360) % 360 },
                geometry: { type: 'Point', coordinates: [lon, lat] }
            });
        }
    } else if (cur && /^(110|120|130)(\s|$)/.test(line)) {
        flushBlock();
        block = line.startsWith('110') ? { kind: 'pavement', points: [] }
            : line.startsWith('120') ? { kind: 'paint' } : null;
    } else if (cur && block) {
        const t = line.trim().split(/\s+/);
        const code = t[0];
        if (code === '111' || code === '112' || code === '113' || code === '114' || code === '115' || code === '116') {
            const lat = parseFloat(t[1]);
            const lon = parseFloat(t[2]);
            if (block.kind === 'paint') {
                if (!validCoord(lat, lon)) { block = null; return; }
                const bezier = Number(code) % 2 === 0;
                const handle = bezier && validCoord(+t[3], +t[4]) ? [+t[4], +t[3]] : null;
                const attrs = t.slice(bezier ? 5 : 3).map(Number);
                const marking = attrs.find(code => code > 0 && code < 100);
                const lights = attrs.find(code => code === 103 || code === 104);
                const node = { point: [lon, lat], handle, marking, lights };
                if (block.last) addMarking(block.last, node);
                else block.first = node;
                block.last = node;
                if (code === '113' || code === '114') addMarking(node, block.first);
            } else if (validCoord(lat, lon)) block.points.push(roundCoord(lon, lat));
            if (code === '113' || code === '114' || code === '115' || code === '116') {
                flushBlock();
            }
        }
    }
}

async function generate() {
    for (const file of airportSources(aptPath)) {
        const input = fs.createReadStream(file);
        const rl = readline.createInterface({ input, crlfDelay: Infinity });
        await new Promise((resolve, reject) => {
            rl.on('line', parseLine);
            rl.once('error', reject);
            rl.once('close', resolve);
        });
        finishAirport();
    }
    const layoutCount = layout.close(), markedAirports = markings.close(), holdCount = holds.close();
    const airportFeatures = [];
    const cityFeatures = [];
    const citySeen = new Set();

    // Airports that still have no valid 4-letter ICAO (placeholder header without 1302 icao_code) are dropped
    const validIcaos = new Set();
    for (const a of airports) {
        if (/^[A-Z0-9]{4}$/.test(a.icao) && a.icao !== 'XXXX') validIcaos.add(a.icao);
    }
    const ownedByValidAirport = arr => arr.filter(f => validIcaos.has(f.properties.icao));

    // IATA -> ICAO lookup for the web UI airport inputs
    const iataMap = {};
    for (const a of airports) {
        if (!validIcaos.has(a.icao) || !a.iata) continue;
        if (!iataMap[a.iata]) iataMap[a.iata] = a.icao;
    }

    for (const a of airports) {
        if (!validIcaos.has(a.icao)) continue;
        const validDatum = isFinite(a.lat) && isFinite(a.lon) &&
            a.lat >= -90 && a.lat <= 90 && a.lon >= -180 && a.lon <= 180 &&
            (Math.abs(a.lat) > 0.001 || Math.abs(a.lon) > 0.001);
        if (!validDatum) {
            a.lat = null;
            a.lon = null;
        }
        if (a.lat === null || a.lon === null) {
            if (a.runways.length > 0) {
                let sx = 0, sy = 0;
                for (const r of a.runways) { sx += r[0] + r[2]; sy += r[1] + r[3]; }
                a.lon = sx / (a.runways.length * 2);
                a.lat = sy / (a.runways.length * 2);
            } else {
                continue;
            }
        }
        if (!inBox(a.lon, a.lat) && !a.include) continue;
        airportFeatures.push({
            type: 'Feature',
            properties: { icao: a.icao, iata: a.iata, name: a.name, city: a.city },
            geometry: { type: 'Point', coordinates: [a.lon, a.lat] }
        });
        if (a.city && !citySeen.has(a.city)) {
            citySeen.add(a.city);
            cityFeatures.push({
                type: 'Feature',
                properties: { name: a.city },
                geometry: { type: 'Point', coordinates: [a.lon, a.lat] }
            });
        }
    }

    writeProgress('running', 50, 100, 'Writing airport GeoJSON...');
    fs.writeFileSync(path.join(outDir, 'airports.geojson'),
        JSON.stringify({ type: 'FeatureCollection', features: airportFeatures }));
    fs.writeFileSync(path.join(outDir, 'runways.geojson'),
        JSON.stringify({ type: 'FeatureCollection', features: ownedByValidAirport(runways) }));
    fs.writeFileSync(path.join(outDir, 'places.geojson'),
        JSON.stringify({ type: 'FeatureCollection', features: cityFeatures }));
    fs.writeFileSync(path.join(outDir, 'airport_taxiways.geojson'),
        JSON.stringify({ type: 'FeatureCollection', features: ownedByValidAirport(airportTaxiways) }));
    fs.writeFileSync(path.join(outDir, 'runway_labels.geojson'),
        JSON.stringify({ type: 'FeatureCollection', features: ownedByValidAirport(runwayLabels) }));
    fs.writeFileSync(path.join(outDir, 'taxiway_labels.geojson'),
        JSON.stringify({ type: 'FeatureCollection', features: ownedByValidAirport(taxiwayLabels) }));
    fs.writeFileSync(path.join(outDir, 'gate_labels.geojson'),
        JSON.stringify({ type: 'FeatureCollection', features: ownedByValidAirport(gateLabels) }));
    fs.writeFileSync(path.join(outDir, 'iata_index.json'), JSON.stringify(iataMap));

    // Airport elevations (feet MSL, from apt.dat header) for holding fuel calculation
    const elevationMap = {};
    for (const a of airports) {
        if (!validIcaos.has(a.icao) || a.elevation === null) continue;
        elevationMap[a.icao] = a.elevation;
    }
    fs.writeFileSync(path.join(outDir, 'airport_elevation.json'), JSON.stringify(elevationMap));

    writeProgress('running', 60, 100, 'Airport GeoJSON ready');

    console.log('airports:', airportFeatures.length,
        'runways:', runways.length,
        'cities:', cityFeatures.length,
        'layout features:', layoutCount, 'airports with markings:', markedAirports,
        'holding segments:', holdCount,
        'taxiways:', airportTaxiways.length,
        'runway labels:', runwayLabels.length,
        'taxiway labels:', taxiwayLabels.length,
        'gates:', gateLabels.length,
        'iata codes:', Object.keys(iataMap).length);
}
generate().catch(err => { console.error(err); process.exitCode = 1; });
