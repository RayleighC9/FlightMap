// Compare only main-route profiles. Diversion, final payload iteration,
// maps and briefing are computed once the route has been selected.
const RouteRanking = (() => {
    const fields = ['sbClimbProfile','sbCruiseProfile','sbDescentProfile',
        'sbCiInput','sbTaxiOutInput','sbTaxiInInput','sbBlockTimeInput','sbAltitudeInput',
        'sbPayloadInput','sbZfwInput','sbContingencyInput','sbReserveInput','sbTaxiFuelInput',
        'sbBlockFuelInput','sbArrivalFuelInput','sbMelFuelInput','sbAtcFuelInput','sbWxxFuelInput',
        'sbTankeringInput','fuelPaxInput','fuelCargoInput','fuelExtraInput'];
    const inputs = () => JSON.stringify(fields.map(roInputVal));

    // Cache just the latest runway/procedure combination. Performance inputs
    // invalidate its ranking, without repeating the graph search.
    let search = null;
    function candidates(params) {
        const key = JSON.stringify(params);
        if (search?.key === key && search.until > Date.now()) return search.task;
        const task = requestMainRoute({...params,alternatives:'1'}).then(async primary => {
            const {alternatives = [], ...first} = primary;
            const local = [first,...alternatives];
            let published = [];
            try { published = await RouteSelection.published(params,local); }
            catch (error) { console.warn('Local route catalogue unavailable',error); }
            return [...published, ...local];
        });
        search = {key,task,until:Date.now()+300000};
        const discard = () => { if (search?.task === task) search = null; };
        task.then(data => { if (!data?.length) discard(); },discard);
        return task;
    }

    function reset() { search = null; }

    // Deduplicate samples across procedures, airway segments and flight levels.
    // Return to the original shortest track if the wind source changes mid-pass.
    async function fillWeather(points, snapshot, current) {
        const missing = new Map();
        for (const {lat,lon,altFt} of points) {
            const key = weatherPointKey(lat,lon,altFt);
            if (snapshot.rows.has(key)) continue;
            const cached = _wxPointCache.get(key);
            if (cached?.grib_time && (!snapshot.stamp || snapshot.stamp === cached.grib_time)) {
                snapshot.stamp = cached.grib_time;
                snapshot.rows.set(key,cached);
            }
            else missing.set(key,[lat,lon,altFt]);
        }
        const samples = [...missing];
        for (let offset = 0; offset < samples.length; offset += 4000) {
            if (!current()) return false;
            const chunk = samples.slice(offset,offset+4000);
            const body = chunk.map(([,p])=>p.join(' ')).join('\n');
            const response = await fetch(apiBaseUrl()+'/route/weather',{method:'POST',body});
            if (!response.ok || !current()) return false;
            const {stamp,rows} = await response.json();
            if (!stamp || rows?.length !== chunk.length || (snapshot.stamp && snapshot.stamp !== stamp)) return false;
            snapshot.stamp = stamp;
            for (let i=0;i<rows.length;i++) {
                const row = rows[i];
                if (!Array.isArray(row) || row.length !== 5 || !row.every(Number.isFinite)) return false;
                const [wind_dir,wind_speed_kt,temp_c,isa_dev_c,inside] = row;
                const [key] = chunk[i];
                snapshot.rows.set(key,{valid:true,wind_dir,wind_speed_kt,temp_c,isa_dev_c,
                    in_grid:!!inside,grib_time:stamp});
            }
        }
        return current();
    }

    async function rank(routes, params, model, current) {
        const elevations = await loadAirportElevations();
        if (!current()) return [];
        const load = editorLoad(model);
        const entries = [];
        const samples = [];
        for (const data of routes) {
            const route = dispatchRoute(data.waypoints);
            if (route.length < 2 || route.length !== data.waypoints.length) continue;
            const {opts} = routeDispatchInputs(model,route,params.dep,params.arr,elevations,load);
            const base = baselinePlan(opts);
            for (const fl of dispatchLevels(opts,base).candidates) {
                for (const w of route.slice(0,-1)) samples.push({lat:w.lat,lon:w.lon,altFt:fl*100});
            }
            entries.push({data,opts,base,groundNm:route[route.length-1].cumNm});
        }
        let profiles = [];
        try { profiles = await compare(entries,samples,model,current); }
        catch (err) { console.warn('Using ground distance for route ranking',err); }
        if (!current()) return [];
        // Never mix wind-corrected and uncorrected distances in a comparison.
        const measured = new Map(profiles.map(item => [item.data,item]));
        const ranked = entries.map(({data,base,groundNm}) => {
            const profile = measured.get(data);
            const p = profile?.p ?? base;
            const infeasible = profiles.length ? !profile : !!p.infeasible;
            return {...data,groundNm,airNm:profile?.airNm ?? null,
                minutes:infeasible ? null : p.airTimeMin, fuel:infeasible ? null : p.tripFuel,
                infeasible};
        });
        ranked.sort((a,b) => Number(a.infeasible)-Number(b.infeasible) ||
            Number(!!b.published)-Number(!!a.published) ||
            Math.round(a.airNm ?? a.groundNm)-Math.round(b.airNm ?? b.groundNm) ||
            a.fuel-b.fuel || a.groundNm-b.groundNm);
        return ranked;
    }

    async function compare(entries,samples,model,current) {
        const primary = []; // no consistent forecast, rank all entries by track length
        const snapshot = {stamp:'',rows:new Map()};
        const read = (lat,lon,ft)=>snapshot.rows.get(weatherPointKey(lat,lon,ft));
        if (!await fillWeather(samples,snapshot,current)) return primary;
        if (samples.some(w=>w.altFt > 3000 && !read(w.lat,w.lon,w.altFt)?.in_grid)) return primary;

        // Compare at equal payload before iterating auto cargo for the winner.
        // Use the same cost index, cruise level and step-climb solver as dispatch.
        const profiles = [];
        let lastYield = performance.now();
        for (const {data,opts,base} of entries) {
            if (performance.now() - lastYield > 16) {
                await new Promise(resolve=>setTimeout(resolve,0));
                lastYield = performance.now();
            }
            if (!current()) return primary;
            const sample = fl => sampleRouteWeather(fl,opts.route,read);
            const best = await optimizeDispatch(opts,base,sample,()=>!current());
            if (!best?.wx.available) return primary;
            const p = best.p;
            if (p.infeasible) continue;
            const nav = fuelBuildNavPositions(model,p,p.isaDevC);
            if (!nav?.positions?.length) return primary;
            profiles.push({data,p,nav});
        }
        if (!profiles.length || !await fillWeather(profiles.flatMap(x=>x.nav.positions.slice(1)),snapshot,current))
            return primary;

        for (const item of profiles) {
            const {nav,p} = item;
            const legs = [];
            for (let i=1;i<nav.positions.length;i++) {
                const a = nav.positions[i-1], b = nav.positions[i];
                const dist = b.cumNm - a.cumNm;
                if (dist <= 0) continue;
                const surface = b.altFt <= 0 && i === nav.positions.length-1 && arrWeather?.valid;
                const wx = surface ? arrWeather : read(b.lat,b.lon,b.altFt);
                // GRIB pressure levels may stop above the runway. Allow the
                // same near-surface clamping as the OFP, never extrapolate aloft.
                if (!wx || (!wx.in_grid && b.altFt > 3000)) return primary;
                legs.push({dist,...airLegSpeed(a,b,wx,p.tasKt,p.isaDevC)});
            }
            item.airNm = airDistanceNm(legs);
            if (!(item.airNm > 0) || !Number.isFinite(item.airNm)) return primary;
        }
        if (!current()) return primary;
        for (const [key,w] of snapshot.rows) {
            // Leave surface observations to the simulator.
            if (Number(key.split(',')[2]) > 0) _wxPointCache.set(key,w);
        }
        return profiles;
    }
    return {fields,inputs,candidates,rank,reset};
})();
