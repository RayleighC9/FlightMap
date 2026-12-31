// Selection belongs to the editor. The briefing always uses the committed
// waypoint list, never a preview that arrived after Generate Flight.
const RouteSelection = (() => {
    const el = id => document.getElementById(id);
    let catalogue, context = '', rows = [], selected = null, pinned = null;
    let imports = [], expanded = false, fms = false, drafts = ['', ''], fileRevision = 0;
    const geometry = data => data.waypoints.map(w => w.lat.toFixed(4)+','+w.lon.toFixed(4)).join('|');
    const signature = data => [data.sid,data.star,geometry(data)].join(':');
    const raw = ({sid,star,waypoints,published,imported,via}) => ({sid,star,waypoints,published,imported,via});

    async function resolve(params,via,join='') {
        const res = await fetch(apiBaseUrl()+'/route/resolve', {
            method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({...params,via,join})
        });
        const data = await res.json();
        if (!res.ok || !data.waypoints?.length) throw Error(data.error || t('noRouteData'));
        return data;
    }

    async function published(params, local) {
        if (!catalogue) catalogue = fetch('assets/eaip-routes.json').then(r => r.json())
            .catch(err => { catalogue = null; throw err; });
        const db = await catalogue;
        const {dep,arr} = params;
        const matches = [];
        for (const [code,,via] of db.regional)
            if (code.startsWith(dep+'-'+arr+'-')) matches.push({code,via,join:'regional'});
        for (const [code,ports,via] of db.outbound)
            if (code.startsWith(dep+'-') && ports.includes(arr)) matches.push({code,via,join:'after'});
        for (const [code,ports,via] of db.inbound)
            if (code.split('-')[1] === arr && ports.includes(dep)) matches.push({code,via,join:'before'});
        // A transit table has no airport pairs. Require both boundary fixes
        // in order on one of the locally computed tracks before substituting it.
        if (!matches.length) {
            const tracks = local.map(r => r.waypoints.map(w => w.name));
            const fixes = new Set(tracks.flat());
            for (const [code,,via] of db.transit) {
                const words = via.split(' '), entry = words[0], exit = words.at(-1);
                if (fixes.has(entry) && fixes.has(exit) && tracks.some(track =>
                    track.includes(entry) && track.indexOf(entry) < track.lastIndexOf(exit)))
                    matches.push({code,via,join:'both'});
            }
        }
        const results = [];
        for (const {code,via,join} of matches) {
            try {
                const data = await resolve(params,via,join);
                const legs = data.waypoints.filter(w => w.section === 'ENR');
                const keys = legs.map(w => w.name+'@'+w.lat.toFixed(3)+','+w.lon.toFixed(3));
                if (new Set(keys).size !== keys.length) continue;
                results.push({...data,published:code});
            } catch (err) { console.debug('Skipping eAIP route',code,err.message); }
        }
        return results;
    }

    function reset() {
        context = '';
        rows = [];
        selected = pinned = null;
        imports = [];
        expanded = false;
        render();
    }
    function snapshot() {
        return context && (pinned || imports.length) ? {context,pinned,imports} : null;
    }
    function restore(value) {
        context = value?.context || '';
        pinned = value?.pinned || null;
        imports = value?.imports || [];
    }
    function restoreList(value, route) {
        if (!value?.rows?.length) {
            // Older releases only saved the selected waypoints.
            context = JSON.stringify(routeParams(currentDep,currentArr));
            pinned = {sid:routeCtx.sid,star:routeCtx.star,waypoints:route};
            selected = {...pinned,groundNm:computeRouteDistanceNm()};
            rows = [selected];
            render();
            return;
        }
        context = value.context;
        rows = value.rows;
        selected = rows[value.index] || rows[0];
        selected.waypoints = route;
        render();
    }

    async function choose(params,model,current) {
        const key = JSON.stringify(params);
        if (key !== context) {
            // Retain the chosen enroute legs when only the terminal procedures
            // change. Never splice an old SID or STAR onto a new runway.
            const previous = context && JSON.parse(context);
            let adapted = null;
            if (previous && pinned && previous.dep === params.dep && previous.arr === params.arr) {
                const via = pinned.via || buildRouteString(false,null,false,
                    pinned.waypoints.filter(w => w.section === 'ENR'), {sid:'',star:''});
                if (via && via !== 'DCT') {
                    try {
                        const result = await resolve(params,via,pinned.published ? 'regional' : '');
                        adapted = {...raw(result),via,imported:pinned.imported,published:pinned.published};
                    } catch (e) { console.debug('Route no longer connects to procedures',e.message); }
                    if (!current()) return;
                }
            }
            reset();
            context = key;
            pinned = adapted;
            if (adapted?.imported) imports = [adapted];
        }
        let options;
        try { options = await RouteRanking.candidates(params); }
        catch (error) {
            if (!current()) return;
            if (!pinned && !imports.length) throw error;
            options = [];
        }
        if (!current()) return;
        const pinId = pinned && signature(pinned);
        const unique = new Map();
        for (const data of [...(pinned ? [pinned] : []),...imports,...options]) {
            if (data.waypoints?.length < 2 || !data.waypoints?.every(w => isValidCoord(w.lat,w.lon))) continue;
            const id = geometry(data);
            if (!unique.has(id)) unique.set(id,raw(data));
            else if (data.published) unique.get(id).published = data.published;
        }
        const choices = [...unique.values()];
        if (!choices.length) throw Error(t('noRouteData'));
        const ranked = await RouteRanking.rank(choices,params,model,current);
        if (!current()) return;
        if (!ranked.length) throw Error(t('noRouteData'));
        rows = ranked;
        selected = (pinId && rows.find(x => signature(x) === pinId)) || rows[0];
        if (pinned && signature(selected) !== pinId) pinned = null;
        return selected;
    }

    function pick(item) {
        if (_routeLocked || !context || !rows.includes(item) || el('routeSuggestions').hasAttribute('aria-busy')) return;
        const params = JSON.parse(context);
        if (JSON.stringify(routeParams(currentDep,currentArr)) !== context) return;
        pinned = raw(item);
        selected = item;
        cancelPreview();
        applyRouteCandidate(item,params);
        ensureAlternateRoute();
        PlanSync.edited();
    }

    function render() {
        const list = el('routeSuggestions'), more = el('routesMore');
        const stats = el('routeSelectedStats'), text = el('routeSelectedText');
        if (!list) return;
        el('importText').placeholder = t(fms ? 'importPlaceholder' : 'routeTextHint');
        el('importText').setAttribute('aria-label', t('importTitle'));
        el('fmsFileSelect').setAttribute('aria-label', t('fmsSelectPrompt'));
        if (el('fmsFileSelect').options.length) el('fmsFileSelect').options[0].textContent = t('fmsSelectPrompt');
        const oldTop = list.scrollTop;
        list.replaceChildren();
        stats.replaceChildren();
        more.hidden = rows.length <= 5;
        more.textContent = t(expanded ? 'lessRoutes' : 'viewAllRoutes');
        more.setAttribute('aria-expanded', String(expanded));
        text.textContent = selected ? buildRouteString(false, null, false, selected.waypoints, selected) : t('noRoute');
        text.nextElementSibling.disabled = !selected;
        if (!selected) { list.textContent = t(list.hasAttribute('aria-busy') ? 'routePending' : 'noRouteData'); return; }
        const first = selected.waypoints[0], last = selected.waypoints.at(-1);
        const gc = calcDistance(first.lat,first.lon,last.lat,last.lon);
        const extra = gc > 0 ? 100*(selected.groundNm/gc-1) : null;
        for (const [label,val] of [['fuelRouteDist',roFmtNm(selected.groundNm)],
            ['roAirDistance',selected.airNm ? roFmtNm(selected.airNm) : '–'],
            ['routeDetour',extra == null ? '–' : '+'+Math.max(0,extra).toFixed(1)+'%']]) {
            const cell = document.createElement('span'), value = document.createElement('b');
            value.textContent = val;
            cell.append(t(label),value);
            stats.append(cell);
        }
        const visible = expanded ? rows : shortlist();
        if (!visible.includes(selected)) visible[4] = selected;
        for (const [index, item] of visible.entries()) {
            const button = document.createElement('button');
            button.type = 'button';
            button.className = 'route-suggestion';
            button.setAttribute('aria-pressed',String(item === selected));
            const head = document.createElement('span'), rank = document.createElement('b');
            head.className = 'route-suggestion-head';
            const number = index < 20 ? String.fromCodePoint(0x2460 + index) : '(' + (index + 1) + ')';
            rank.textContent = item === rows[0] ? number + ' ' + t('routeRecommended') : number;
            head.append(rank);
            const path = document.createElement('span'), info = document.createElement('small');
            path.className = 'route-suggestion-path';
            path.textContent = buildRouteString(false,null,false,item.waypoints,item) || 'DCT';
            button.title = path.textContent;
            info.textContent = [roFmtNm(item.groundNm),item.minutes != null && formatHoursMinutes(item.minutes),
                item.fuel != null && roFmtKg(item.fuel)].filter(Boolean).join('  ·  ');
            if (item.published || !item.imported) {
                const icon = document.createElement('img');
                icon.src = item.published ? 'css/eaip.svg' : 'css/logo-mark.svg';
                icon.alt = item.published ? 'eAIP' : 'FlightMap';
                icon.title = icon.alt;
                icon.draggable = false;
                head.append(icon);
            }
            button.append(head,path,info);
            button.onclick = () => pick(item);
            list.append(button);
        }
        list.scrollTop = oldTop;
    }

    // Prefer distinct corridors in the collapsed list. Near-identical tracks
    // remain selectable in View All and fill gaps on sparse city pairs.
    function shortlist() {
        const distinct = [], similar = [], tracks = [];
        for (const row of rows) {
            const fixes = row.waypoints.filter(w => w.section === 'ENR').map(w => w.name);
            const legs = new Set(fixes.slice(1).map((fix,i) => fixes[i]+'-'+fix));
            const near = legs.size && tracks.some(track => {
                let shared = 0;
                for (const leg of legs) if (track.has(leg)) shared++;
                return shared >= Math.max(legs.size,track.size)*0.95;
            });
            if (near) similar.push(row);
            else { distinct.push(row); tracks.push(legs); }
            if (distinct.length === 5) break;
        }
        return distinct.concat(similar).slice(0,5);
    }

    function parseFile(text) {
        const headers = {}, points = [];
        for (const line of text.split(/\r?\n/)) {
            const fields = line.trim().split(/\s+/);
            const [type,name,airway] = fields;
            if (['ADEP','ADES','DEPRWY','DESRWY','SID','STAR','NUMENR'].includes(type)) {
                headers[type] = name;
            } else if (/^\d+$/.test(type) && fields.length >= 6) {
                const lat = Number(fields[4]), lon = Number(fields[5]);
                if (!isValidCoord(lat,lon)) throw Error(t('noValidWaypoints')+' · '+name);
                points.push({type,name,airway,lat,lon,section:'ENR'});
            }
        }
        if (points.length < 2 || (headers.NUMENR && +headers.NUMENR !== points.length))
            throw Error(t('noValidWaypoints'));
        const first = points[0], last = points.at(-1);
        const dep = headers.ADEP || (first.type === '1' ? first.name : '');
        const arr = headers.ADES || (last.type === '1' ? last.name : '');
        if (first.type === '1' && first.name === dep) first.section = 'DEP';
        if (last.type === '1' && last.name === arr) last.section = 'ARR';
        return {dep,arr,points,depRwy:headers.DEPRWY,arrRwy:headers.DESRWY,
            sid:headers.SID || '',star:headers.STAR || ''};
    }

    async function parseText(text) {
        const airports = await loadAirportElevations();
        const words = text.split(/\s+/);
        const endpoint = (word,field) => {
            const m = word?.match(/^([A-Z][A-Z0-9]{3})(?:\/(?:RW)?(\d{2}[LRC]?))?$/);
            return m && (m[2] || m[1] === roInputVal(field) || Object.hasOwn(airports,m[1]) ||
                (!roInputVal(field) && /^[A-Z]{4}$/.test(m[1]))) ? m : null;
        };
        const dep = endpoint(words[0],'depAirport');
        if (dep) words.shift();
        const arr = endpoint(words.at(-1),'arrAirport');
        if (arr) words.pop();
        return {dep:dep?.[1],arr:arr?.[1],depRwy:dep?.[2],arrRwy:arr?.[2],words};
    }

    function terminal(airport,wx,preferred,explicit,proc,lists) {
        const runways = airport.runways || [];
        const usable = runways.filter(r => (!explicit || normRwyDesignator(r) === normRwyDesignator(explicit)) &&
            (!proc || (lists?.[r] || lists?.default || []).includes(proc)));
        if (!usable.length) throw Error(t('routeMismatch')+' · '+[explicit,proc].filter(Boolean).join(' '));
        if (usable.includes(preferred)) return preferred;
        const wind = r => wx?.valid ? computeRunwayWind(r,wx)?.head ?? -Infinity : 0;
        return usable.reduce((a,b) => wind(b) > wind(a) ? b : a);
    }

    async function importRoute() {
        if (_routeLocked || el('routeImportApply').disabled) return;
        const text = el('importText').value.trim().toUpperCase();
        const fromFile = fms;
        cancelPreview();
        const revision = routeRevision;
        const current = () => !_routeLocked && revision === routeRevision &&
            fms === fromFile && el('importText').value.trim().toUpperCase() === text;
        el('routeImportError').textContent = '';
        el('routeImportApply').disabled = true;
        try {
            if (!text) throw Error(t('pasteRoute'));
            if (!roInputVal('fuelAircraftSelect')) throw Error(t('selectAircraft'));
            const spec = fromFile ? parseFile(text) : await parseText(text);
            const dep = spec.dep || await resolveAirportCodeValue(roInputVal('depAirport'));
            const arr = spec.arr || await resolveAirportCodeValue(roInputVal('arrAirport'));
            if (![dep,arr].every(x => /^[A-Z0-9]{4}$/.test(x))) throw Error(t('invalidIcao'));
            if (!current()) return;
            const same = dep === currentDep && arr === currentArr && depData && arrData;
            const pair = same ? {origin:depData,destination:arrData,departureWx:depWeather,arrivalWx:arrWeather}
                : await readAirportPair(dep,arr,current);
            if (!current()) return;
            const {origin,destination,departureWx,arrivalWx} = pair;
            const words = spec.words;
            if (words) {
                const has = (lists,word) => Object.values(lists || {}).some(list => list.includes(word));
                if (has(origin.sids,words[0])) spec.sid = words.shift();
                if (has(destination.stars,words.at(-1))) spec.star = words.pop();
                if (words.length === 1 && ['DRCT','DCT'].includes(words[0])) spec.direct = true;
                else {
                    if (['DRCT','DCT'].includes(words[0])) words.shift();
                    if (['DRCT','DCT'].includes(words.at(-1))) words.pop();
                }
                if (!words.length) throw Error(t('noValidWaypoints'));
            }
            const depRwy = terminal(origin,departureWx,same && roInputVal('depRwy'),spec.depRwy,
                fromFile ? '' : spec.sid,origin.sids);
            const arrRwy = terminal(destination,arrivalWx,same && roInputVal('arrRwy'),spec.arrRwy,
                fromFile ? '' : spec.star,destination.stars);
            const keepApp = same && roInputVal('arrRwy') === arrRwy;
            const app = keepApp ? roInputVal('appSelect') : approachOptions(destination,arrRwy)[0] || '';
            const trans = keepApp ? roInputVal('appTrans') : destination.app_transitions?.[app]?.[0] || '';
            const params = {dep,arr,rwy_dep:depRwy,rwy_arr:arrRwy,app,app_trans:trans,route_type:'high',
                sid:spec.sid || 'DEFAULT',star:spec.star || 'DEFAULT'};
            let data;
            if (fromFile || spec.direct) {
                const points = spec.points || [];
                for (const [section,airport,name] of [['DEP',origin,dep],['ARR',destination,arr]]) {
                    if ((section === 'DEP' ? points[0] : points.at(-1))?.section === section) continue;
                    if (!isValidCoord(airport.lat,airport.lon)) throw Error(t('noValidWaypoints')+' · '+name);
                    const wp = {type:'1',name,section,airway:section === 'DEP' ? 'ADEP' : 'ADES',lat:airport.lat,lon:airport.lon};
                    if (section === 'DEP') points.unshift(wp);
                    else points.push(wp);
                }
                data = {waypoints:points,sid:spec.sid || '',star:spec.star || ''};
            } else {
                const via = words.join(' ');
                data = {...await resolve(params,via),via};
            }
            if (!current()) return;
            // Commit only after parsing and graph expansion succeeded.
            PlanSync.clearProcedures();
            if (!same) {
                resetAirportMenus();
                installAirportPair(dep,arr,pair);
            }
            el('depAirport').value = dep;
            el('arrAirport').value = arr;
            el('depRwy').value = depRwy;
            el('arrRwy').value = arrRwy;
            depRwyManual = !!spec.depRwy || !!spec.sid || !!(same && depRwyManual);
            arrRwyManual = !!spec.arrRwy || !!spec.star || !!(same && arrRwyManual);
            sidManual = starManual = false;
            if (!keepApp) appTransManual = false;
            refreshSidOptions();
            refreshStarOptions();
            refreshAppOptions();
            el('appSelect').value = app;
            refreshAppTransOptions();
            el('appTrans').value = trans;
            const key = JSON.stringify(routeParams(dep,arr));
            if (context !== key) reset();
            context = key;
            pinned = {...raw(data),imported:true};
            imports = [pinned,...imports.filter(x => geometry(x) !== geometry(pinned))];
            previewKey = '';
            el('importArea').hidden = true;
            el('routeImportButton').setAttribute('aria-expanded','false');
            PlanSync.edited();
            await queryRoute();
            if (!_routeLocked && selected?.imported && signature(selected) === signature(data))
                showToast(t('importedCount').replace('{n}', selected.waypoints.length),'success');
        } catch (error) {
            if (current()) {
                let detail = error.message;
                if (currentLang === 'zh') detail = detail.replace('Disconnected airway:', '航段不连通或方向不符')
                    .replace('Unknown fix:', '无法识别航点').replace('Missing exit fix:', '缺少出口航点')
                    .replace('Invalid route token:', '无法识别航路字段').replace('Missing fix after DCT','DCT 后缺少航点')
                    .replace('Missing enroute fix','缺少航路点');
                el('routeImportError').textContent = t('importFailed')+' · '+detail;
            }
        } finally { el('routeImportApply').disabled = false; }
    }

    function mode(useFile) {
        drafts[Number(fms)] = el('importText').value;
        fms = useFile;
        ++fileRevision;
        el('routeImportError').textContent = '';
        el('routeTextMode').setAttribute('aria-pressed', String(!fms));
        el('routeFmsMode').setAttribute('aria-pressed', String(fms));
        el('routeFmsFiles').hidden = !fms;
        el('importText').value = drafts[Number(fms)];
        render();
        if (fms) loadFmsList();
    }

    function toggleImport() {
        const area = el('importArea');
        area.hidden = !area.hidden;
        el('routeImportButton').setAttribute('aria-expanded',String(!area.hidden));
        if (!area.hidden) {
            if (fms) loadFmsList();
            el('importText').focus();
        }
    }
    function clearImport() {
        ++fileRevision;
        el('routeImportError').textContent = '';
        el('fmsFileSelect').value = '';
        drafts[Number(fms)] = el('importText').value = '';
    }
    function resetImport() {
        clearImport();
        drafts = ['',''];
        mode(false);
        if (!el('importArea').hidden) toggleImport();
    }

    return {choose,published,render,reset,snapshot,restore,restoreList,importRoute,mode,toggleImport,
        clearImport,resetImport,typing() { ++fileRevision; el('fmsFileSelect').value = ''; },
        fileToken() { return ++fileRevision; }, fileCurrent(id) { return fms && id === fileRevision && !_routeLocked; },
        more() { expanded = !expanded; render(); },
        list:() => ({context,rows,index:rows.indexOf(selected)})};
})();
