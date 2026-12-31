// Simulator planning heuristics. These are ranking inputs, not operational minima.
const AlternatePlanner = (() => {
    const metars = new Map(), procedures = new Map(), routes = new Map();
    const clamp = n => Math.max(0, Math.min(1, n));
    const designator = id => String(id || '').toUpperCase().replace(/^RWY?/, '').replace(/^(\d)([LRC]?)$/, '0$1$2');
    const order = (a,b) => b.score-a.score || a.distance-b.distance || a.id.localeCompare(b.id);

    function clear() {
        metars.clear();
        procedures.clear();
        routes.clear();
    }

    async function cached(cache,key,read,ttl=300000) {
        const hit = cache.get(key);
        if (hit && hit.expires > Date.now()) return hit.value;
        const value = await read();
        if (value) {
            if (cache.size >= 64) cache.delete(cache.keys().next().value);
            cache.set(key,{value,expires:Date.now()+ttl});
        }
        return value;
    }

    async function airportData(id) {
        return cached(procedures,id,async () => {
            const data = await window.navApi.getAirport(id);
            const ends = new Map();
            for (const [key,names] of Object.entries(data.approaches || {})) {
                const apps = names.filter(name => name && name !== 'DEFAULT');
                if (apps.length) ends.set(designator(key),apps);
            }
            return ends;
        },3600000);
    }

    // Read only runway tiles near the destination. Never depend on the visible map.
    async function nearby(from, model, elevations, stale) {
        const [airports, manifest, coords] = await Promise.all([
            localAirportFeatures(),loadGeoManifest(),getAirportCoordsForTaxi(from)
        ]);
        const point = airports.find(f=>f.properties?.icao === from)?.geometry?.coordinates;
        const origin = point ? {lat:point[1],lon:point[0]} : coords;
        if (!origin || stale()) return [];
        const minLength = model.kinematics.landing_distance_m * 1.2;
        const minWidth = model.performance.wingSpanM > 36 ? 45 : 30;
        if (!(minLength > 0)) return [];
        const points = new Map();
        for (const f of airports) {
            const id = f.properties?.icao;
            if (!id || id === from || !/^[A-Z0-9]{4}$/.test(id)) continue;
            const [lon,lat] = f.geometry?.coordinates || [];
            if (!Number.isFinite(lat) || !Number.isFinite(lon) || Math.abs(lat-origin.lat) > 6.8) continue;
            const distance = calcDistance(origin.lat,origin.lon,lat,lon);
            if (distance > 0 && distance <= 400) points.set(id,{
                id, lat, lon, distance, elevation:Number(elevations[id]) || 0, ends:[]
            });
        }
        const size = manifest.cellSize || 5, ox = manifest.originLon || 0, oy = manifest.originLat || 0;
        const available = new Set(manifest.layers?.['runways.geojson']);
        const loaded = new Set(), checked = new Set(), candidates = [];
        for (const radius of [150,250,400]) {
            const airportsInRange = [...points.values()].filter(a=>a.distance <= radius);
            const cells = new Set();
            for (const a of airportsInRange) {
                for (const dx of [-.15,.15]) for (const dy of [-.15,.15]) {
                    const lon = (a.lon+dx+540)%360-180;
                    const key = Math.floor((lon-ox)/size)+'_'+Math.floor((a.lat+dy-oy)/size);
                    if (!loaded.has(key) && (!available.size || available.has(key))) cells.add(key);
                }
            }
            for (const key of cells) {
                if (stale()) return [];
                const tile = await loadGeoTileJson('runways.geojson',key);
                loaded.add(key);
                for (const f of tile?.features || []) {
                    const props = f.properties, a = points.get(props?.icao);
                    if (!a || !(props.width >= minWidth) || f.geometry?.type !== 'LineString') continue;
                    const line = f.geometry.coordinates, start = line[0], end = line[line.length-1];
                    if (!start || !end) continue;
                    const length = calcDistance(start[1],start[0],end[1],end[0])*1852;
                    if (!(length >= minLength)) continue;
                    const pavement = [props.rwy1,props.rwy2].sort().join('/');
                    for (const [raw,x,y] of [[props.rwy1,start,end],[props.rwy2,end,start]]) {
                        const id = designator(raw);
                        if (!/^(0[1-9]|[12]\d|3[0-6])[LRC]?$/.test(id) || a.ends.some(r=>r.id===id)) continue;
                        const fit = clamp(.65 + .35*(length/minLength-1) + (props.width-minWidth)/300 -
                            Math.max(0,a.elevation-3000)/30000);
                        a.ends.push({id,pavement,fit,bearing:fuelBearingDeg(x[1],x[0],y[1],y[0])});
                    }
                }
            }
            const eligible = airportsInRange.filter(a=>a.ends.length && !checked.has(a.id));
            for (const a of eligible) {
                a.score = 20*Math.max(...a.ends.map(r=>r.fit)) + 35*(1-a.distance/400);
            }
            for (const a of eligible.sort(order)) {
                if (stale()) return [];
                checked.add(a.id);
                const apps = await airportData(a.id).catch(()=>null);
                if (!apps) continue;
                a.ends = a.ends.filter(r=>apps.has(r.id));
                if (!a.ends.length) continue;
                for (const r of a.ends) r.preferred = apps.get(r.id).some(name=>/^[IR]/.test(name));
                a.redundancy = clamp((new Set(a.ends.map(r=>r.pavement)).size-1)/2);
                candidates.push(a);
                if (candidates.length === 10) break;
            }
            if (candidates.length >= 5) break;
        }
        return candidates;
    }

    // Select the active TAF period at estimated alternate touchdown. Resolve day
    // numbers around the issue date so month rollovers and 24:00 work as well.
    function forecast(id, eta) {
        const record = currentTaf(id);
        if (!record.taf || eta*1000 >= record.until) return [];
        const issued = new Date(record.taf_time);
        const at = token => {
            const times = [-1,0,1].map(m=>Date.UTC(issued.getUTCFullYear(),issued.getUTCMonth()+m,
                +token.slice(0,2),+token.slice(2,4),+token.slice(4,6) || 0));
            return times.sort((a,b)=>Math.abs(a-issued)-Math.abs(b-issued))[0]/1000;
        };
        const text = record.taf.toUpperCase().replace(/\s+/g,' ');
        const validity = text.match(/\b(\d{4})\/(\d{4})\b/);
        if (!validity || eta < at(validity[1]) || eta >= at(validity[2])) return [];
        const groups = text.slice(validity.index+9).trim().split(/ (?=FM\d{6}\b|BECMG\b|TEMPO\b|PROB\d{2}\b)/);
        let base = groups.shift();
        const temporary = [];
        for (const group of groups) {
            const fm = group.match(/^FM(\d{6}) /);
            if (fm) {
                if (eta >= at(fm[1])) base = group.slice(fm[0].length);
                continue;
            }
            const period = group.match(/\b(\d{4})\/(\d{4})\b/);
            if (!period || eta < at(period[1])) continue;
            const changes = group.slice(period.index+9).trim();
            if (eta < at(period[2])) temporary.push(changes);
            else if (group.startsWith('BECMG')) base = changes + ' ' + base;
        }
        return [base,...temporary].filter(Boolean);
    }

    function conditions(text, sdk) {
        const obs = String(text || '').split(/\s(?:TEMPO|BECMG|NOSIG|RMK)\b/)[0];
        const wind = obs.match(/\b(\d{3}|VRB)(\d{2,3})(?:G(\d{2,3}))?(KT|MPS|KMH)\b/);
        const speed = wind ? Number(wind[3] || wind[2])*({KT:1,MPS:3600/1852,KMH:1/1.852}[wind[4]]) :
            sdk?.valid ? sdk.wind_speed_kt : null;
        const direction = wind ? Number(wind[1]) : sdk?.wind_dir;
        const category = airportReport(obs).metar_category;
        const hazard = /(?:^|\s)[+-]?(?:VC)?(?:TS\w*|FZ\w*|FG|\+?SHRA)\b|\+RA\b/.test(obs);
        return {speed,direction,hazard,category};
    }

    function weatherScore(wx,end) {
        let quality = ({vfr:1,mvfr:.8,ifr:.45,lifr:.12})[wx.category] ?? .5;
        if (wx.hazard) quality -= .45;
        if (Number.isFinite(wx.speed)) {
            const angle = (wx.direction-end.bearing)*Math.PI/180;
            if (Number.isFinite(angle)) {
                const tail = -wx.speed*Math.cos(angle), cross = Math.abs(wx.speed*Math.sin(angle));
                quality -= Math.max(0,tail)/25 + Math.max(0,cross-12)/40;
            } else quality -= Math.max(0,wx.speed-8)/35;
        }
        return clamp(quality);
    }

    function rankEnds(a,eta) {
        const predicted = forecast(a.id,eta).map(text=>conditions(text,a.wx));
        const observed = conditions(a.wx?.metar,a.wx);
        for (const r of a.ends) {
            let quality = weatherScore(observed,r);
            if (predicted.length) quality = .35*quality + .65*Math.min(...predicted.map(wx=>weatherScore(wx,r)));
            r.score = 30*quality + 20*r.fit + (r.preferred ? 4 : 2) + 5*a.redundancy;
        }
        a.ends.sort((x,y)=>y.score-x.score);
        a.score = a.ends[0].score + 35*(1-a.distance/400);
    }

    async function choose(from,model,request,stale,job) {
        const elevations = await loadAirportElevations();
        const candidates = await nearby(from,model,elevations,stale);
        if (!candidates.length || stale()) return null;

        // Start one optional forecast request alongside sequential SDK observations.
        const ids = candidates.map(a=>a.id).filter(id=>!currentTaf(id).taf);
        const reports = Promise.race([
            Promise.all([supplementTaf(ids,null),supplementSigmets()]),
            new Promise(resolve=>setTimeout(resolve,600))
        ]);
        for (const a of candidates) {
            if (stale()) return null;
            a.wx = await cached(metars,a.id,()=>fetchWeather(a.lat,a.lon,a.id,true));
        }
        if (pendingFuelPlan) await pendingFuelPlan;
        await reports;
        if (stale()) return null;
        // A forecast may finish between preview and generation. Reuse the local
        // route cache but refresh the ranking on the next request in that case.
        const reportsKey = () => [sigmetCache.updated,...candidates.map(a=>currentTaf(a.id).taf)].join('|');
        const snapshot = reportsKey();
        job.weatherChanged = () => reportsKey() !== snapshot;
        const plan = _lastFuelPlan;
        const departure = departureSeconds(parseDepTimeMinutes(roInputVal('depTimeInput')),
            airportOffset(roInputVal('depAirport'),'sbDepUtc')) ?? Date.now()/1000;
        const missedAt = departure + 60*(plan ? plan.taxiMin + plan.airTimeMin :
            FUEL_DEFAULT_TAXI_MIN + computeRouteDistanceNm()/420*60);
        const weight = plan?.lw || (model.mass.oew + model.mass.mlw)*.5;
        for (const a of candidates) rankEnds(a,missedAt + (12 + a.distance/300*60)*60);
        const evaluated = [];
        for (const a of candidates.sort(order)) {
            if (stale()) return null;
            // Preserve alternatives with comparable wind and runway scores.
            const allowed = a.ends.filter(r=>r.score >= a.ends[0].score-4).map(r=>r.id);
            const routeFor = ends => {
                const key = [from,routeCtx.arrRwy || arrRwyRec,routeCtx.app,a.id,...ends].join('/');
                return cached(routes,key,()=>request(a.id,ends)).catch(()=>null);
            };
            let data = await routeFor(allowed);
            if (!data && !stale() && allowed.length < a.ends.length) {
                data = await routeFor(a.ends.map(r=>r.id));
            }
            if (!data || data.from !== from || data.alternate !== a.id || stale()) continue;
            const end = a.ends.find(r=>r.id===designator(data.alternate_runway));
            if (!end) continue;
            const info = await computeAltnTimeInfo(model,elevations,data);
            const trip = diversionPlan(model,info.alternate,weight);
            if (!trip || trip.vertical.infeasible || !Number.isFinite(trip.airTimeMin) ||
                !(trip.tripFuel > 0) || !(data.distance_nm > 0)) continue;
            evaluated.push({a,data,end,trip});
            if (evaluated.length >= 5) break;
        }
        if (!evaluated.length || stale()) return null;
        const shortest = Math.min(...evaluated.map(x=>x.data.distance_nm));
        const fastest = Math.min(...evaluated.map(x=>x.trip.airTimeMin));
        const leastFuel = Math.min(...evaluated.map(x=>x.trip.tripFuel));
        for (const {a,data,end,trip} of evaluated) {
            const eta = missedAt + trip.airTimeMin*60;
            rankEnds(a,eta);
            const hazard = routeSigmets([{positions:data.waypoints,firs:[]}],missedAt,eta).length > 0;
            const efficiency = 15*shortest/data.distance_nm + 15*leastFuel/trip.tripFuel +
                5*fastest/trip.airTimeMin;
            const approach = /^[IR]/.test(data.alternate_approach) ? 4 : 2;
            a.score = end.score - (end.preferred ? 4 : 2) + approach + (data.connected ? 6 : 0) +
                efficiency - (hazard ? 12 : 0);
        }
        evaluated.sort((x,y)=>order(x.a,y.a));
        return evaluated[0].data;
    }
    return {choose,clear};
})();
