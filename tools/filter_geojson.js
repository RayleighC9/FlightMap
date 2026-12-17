#!/usr/bin/env node
// Copy/compact a GeoJSON FeatureCollection, optionally clipping to a bbox.
// Usage:
//   node tools/filter_geojson.js input.geojson output.geojson
//   node tools/filter_geojson.js input.geojson output.geojson lonMin lonMax latMin latMax
'use strict';

const fs = require('fs');

const input = process.argv[2];
const output = process.argv[3];
if (!input || !output) {
    console.error('Usage: node tools/filter_geojson.js input.geojson output.geojson [lonMin lonMax latMin latMax]');
    process.exit(1);
}

let BBOX = null;
if (process.argv.length >= 8) {
    BBOX = {
        lonMin: parseFloat(process.argv[4]),
        lonMax: parseFloat(process.argv[5]),
        latMin: parseFloat(process.argv[6]),
        latMax: parseFloat(process.argv[7])
    };
}

const KEEP_PROPS = [
    'name', 'NAME', 'name_zh', 'NAME_ZH', 'name_en', 'NAME_EN',
    'namealt', 'name_alt', 'type', 'class', 'subtype', 'category',
    'featurecla', 'FEATURECLA', 'scalerank', 'SCALERANK', 'min_zoom',
    'min_label', 'max_label', 'adm0name', 'ADM0NAME', 'adm0_a3', 'ADM0_A3',
    'adm0cap', 'ADM0CAP', 'ADM1NAME', 'pop_max', 'POP_MAX', 'labelrank',
    'LABELRANK', 'label', 'iata_code', 'icao_code', 'abbrev', 'gps_code',
    'admin', 'sr_subunit', 'sr_adm0_a3', 'region', 'subregion', 'location',
    'WORLDCITY', 'MEGACITY', 'CAPIN', 'NATSCALE',
    'ISO_A2', 'ISO_A2_EH',
    'name_ar', 'name_bn', 'name_de', 'name_es', 'name_fr', 'name_el',
    'name_hi', 'name_hu', 'name_id', 'name_it', 'name_ja', 'name_ko',
    'name_nl', 'name_pl', 'name_pt', 'name_ru', 'name_sv', 'name_tr',
    'name_vi'
];

function coordsInBox(coords) {
    if (typeof coords[0] === 'number') {
        const [lon, lat] = coords;
        return lon >= BBOX.lonMin && lon <= BBOX.lonMax && lat >= BBOX.latMin && lat <= BBOX.latMax;
    }
    for (const c of coords) {
        if (coordsInBox(c)) return true;
    }
    return false;
}

const data = JSON.parse(fs.readFileSync(input, 'utf8'));
const outFeatures = [];
for (const f of data.features || []) {
    if (!f || !f.geometry || !f.geometry.coordinates) continue;
    if (BBOX && !coordsInBox(f.geometry.coordinates)) continue;
    const srcProps = f.properties || {};
    const props = {};
    for (const k of KEEP_PROPS) {
        if (srcProps[k] !== undefined && srcProps[k] !== null && srcProps[k] !== '') {
            props[k] = srcProps[k];
        }
    }
    outFeatures.push({ type: 'Feature', properties: props, geometry: f.geometry });
}

fs.writeFileSync(output, JSON.stringify({ type: 'FeatureCollection', features: outFeatures }));
console.log(output, 'features:', outFeatures.length);
