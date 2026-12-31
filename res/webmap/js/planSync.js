// The plugin owns the shared revision. Only the browser generating the OFP uploads
// charts and print objects. Other clients display the same release read-only.
const PlanSync = (() => {
    const el = id => document.getElementById(id);
    const procedureIds = ['depRwy','arrRwy','sidSelect','starSelect','appSelect','appTrans'];
    let revision = null, mode = 'editing', owner = null, outputs = null;
    let remotePdf = '', pendingProcedures = null, modified = false;
    let restoring = false, polling = false, writing = false, pending = null;
    let timer, change = 0, offline = false;
    const defaults = {}, placeholders = {};

    function procedures() {
        if (pendingProcedures) return pendingProcedures;
        if (!depData || !arrData) return null;
        return {
            depRwy: depRwyManual ? roInputVal('depRwy') : null,
            arrRwy: arrRwyManual ? roInputVal('arrRwy') : null,
            sidSelect: sidManual ? roInputVal('sidSelect') : null,
            starSelect: starManual ? roInputVal('starSelect') : null,
            appSelect: roInputVal('appSelect'),
            appTrans: appTransManual ? roInputVal('appTrans') : null
        };
    }

    function applyProcedures(values) {
        if (!values || !depData || !arrData) return;
        pendingProcedures = null;
        const choose = id => {
            const value = values[id];
            if (value == null || !Array.from(el(id).options).some(o => o.value === value)) return false;
            el(id).value = value;
            return true;
        };
        depRwyManual = choose('depRwy');
        arrRwyManual = choose('arrRwy');
        refreshSidOptions();
        refreshStarOptions();
        sidManual = choose('sidSelect');
        starManual = choose('starSelect');
        refreshAppOptions();
        choose('appSelect');
        refreshAppTransOptions();
        appTransManual = choose('appTrans');
    }

    function inputs() {
        const data = {fuelAircraft:el('fuelAircraftSelect').value, procedures:procedures(),
            routeSelection:RouteSelection.snapshot()};
        for (const id of SHARED_FIELD_IDS) data[id] = el(id).value;
        return data;
    }

    function capture(ofp) {
        const {airDistance,alt,altRwy} = lockedSummary || {};
        const snapshot = {
            route:routeCtx, waypoints:currentWaypoints, alternate:_alternateRouteData,
            routeChoices:RouteSelection.list(),
            fuel:_lastFuelPlan, summary:{airDistance,alt,altRwy},
            depWeather, arrWeather, depRwyRec, arrRwyRec,
            origin:depData && {lat:depData.lat,lon:depData.lon,runways:depData.runways,sids:depData.sids},
            destination:arrData && {lat:arrData.lat,lon:arrData.lon,runways:arrData.runways,stars:arrData.stars,
                approaches:arrData.approaches,app_transitions:arrData.app_transitions},
            pdfName:ofp?.pdfName || '',
            images:ofp?.preview.images.map(({name,level,link}) => ({name,level,link})) || []
        };
        // Detach results from the mutable editor. The aircraft tables live in assets/fuel.
        return JSON.parse(JSON.stringify(snapshot,(key,value) => key === 'model' ? undefined : value));
    }

    function toolbar() {
        if (mode !== 'generated') el('takeoffDialog')?.close();
        const ready = mode === 'generated' && !!outputs?.pdfName && outputs.pdfName === remotePdf;
        el('generateRouteBtn').disabled = !el('fuelAircraftSelect').value;
        el('viewPlanPdf').disabled = !ready;
        const pair = (routeCtx.dep || '') + (routeCtx.arr || '');
        for (const btn of document.querySelectorAll('#planExports button[data-format]')) {
            const format = btn.dataset.format;
            btn.disabled = !ready && (format === 'pdf' || format === 'zibo');
            btn.closest('tr').cells[1].textContent = format === 'zibo' ? 'b738x.xml' :
                pair + (format === 'pdf' ? '_RayleighBrief.pdf' : '01.fms');
        }
    }

    function clearPreview(redraw = true) {
        cancelPreview();
        loadFuelModel('');
        discardPreview(redraw);
        resetAirportMenus();
        RouteRanking.reset();
        lockedSummary = null;
        el('fuelPlanSummary').replaceChildren();
        el('navlogSection').style.display = 'none';
        el('flightPlanText').replaceChildren();
        el('lockedInfoPanel').replaceChildren();
        for (const [id, text] of Object.entries(placeholders)) el(id).placeholder = text;
        for (const id of ['fuelPax','fuelCargo'])
            el(id+'Auto').setAttribute('aria-pressed', String(!el(id+'Input').value));
        el('sbCiInput').max = '9999';
        el('sbCiInput').title = '';
        updateTimeInfo();
        renderAltitudeProfile();
    }

    function fill(data) {
        for (const id of SHARED_FIELD_IDS) el(id).value = data[id] ?? defaults[id];
        el('fuelAircraftSelect').value = data.fuelAircraft || '';
        for (const id of ['fuelPax','fuelCargo'])
            el(id+'Auto').setAttribute('aria-pressed', String(!el(id+'Input').value));
        pendingProcedures = data.procedures || null;
        RouteSelection.restore(data.routeSelection);
        refreshDepartureDate();
        updateTimeInfo();
        toolbar();
    }

    function resetImport() {
        RouteSelection.resetImport();
        el('fmsFileSelect').replaceChildren();
        el('departurePicker')?.close();
    }

    function newFlight() {
        owner = outputs = null;
        mode = 'editing';
        modified = false;
        setRouteLocked(false);
        fill({});
        clearPreview();
        resetImport();
        toolbar();
        send(null,true);
        el('sbAirline').focus();
    }

    function edit() {
        owner = null;
        mode = 'editing';
        setRouteLocked(false);
        toolbar();
        send();
        el('sbAirline').scrollIntoView({block:'center'});
    }

    function begin() {
        owner = {};
        mode = 'generating';
        modified = false;
        el('planExports').open = true;
        outputs = capture();
        toolbar();
        send();
    }

    function publish(ofp,body) {
        mode = 'generated';
        outputs = capture(ofp);
        toolbar();
        send(body);
    }

    function failed() {
        if (mode !== 'generating') return;
        edit();
        showToast(t('generateError'),'error');
    }

    function showExports() {
        const card = el('planExports');
        card.open = true;
        card.scrollIntoView({behavior:'smooth',block:'start'});
    }

    function previewUrl(file,part) {
        return apiBaseUrl()+'/plan/preview?'+new URLSearchParams({file,part});
    }

    async function read(file,part) {
        const response = await fetch(previewUrl(file,part),{cache:'no-store'});
        if (!response.ok) throw Error(t('generateError'));
        return response;
    }

    function viewPdf() {
        const url = new URL('../pdf.html',apiBaseUrl()+'/');
        url.search = new URLSearchParams({file:outputs.pdfName,lang:currentLang});
        const tab = window.open(url.href,'_blank');
        if (!tab) location.assign(url.href);
    }

    async function pdf() {
        const pdfName = outputs.pdfName;
        const {dep,arr} = outputs.route;
        return {pdfName,dep,arr,pdf:await (await read(pdfName,'pdf')).blob()};
    }

    async function ziboXml() {
        const xml = await (await read(outputs.pdfName,'xml')).text();
        // The B738X import excludes fetch metadata, charts and the HTML report.
        return xml.replace(/  <fetch>[\s\S]*?<\/fetch>\n/,'')
            .replace(/<plan_html>[\s\S]*?<\/plan_html>/,'<plan_html></plan_html>')
            .replace(/<images>[\s\S]*?<\/images>/,'<images>\n    <directory></directory>\n  </images>')
            .replace(/<files>\s*<directory>.*?<\/directory>/,'<files>\n    <directory></directory>')
            .replace(/<pdf>[\s\S]*?<\/pdf>/g,'<pdf>\n      <name></name>\n      <link></link>\n    </pdf>');
    }

    async function displayBriefing(result) {
        const file = result.pdfName;
        const xml = await (await read(file,'xml')).text();
        if (!_routeLocked || outputs !== result) return;
        const data = RayleighBriefDocument.parse(xml);
        const images = result.images.map(image => ({...image,url:previewUrl(file,image.link)}));
        BriefingPreview.publish({...data,report:RayleighBriefDocument.compose(data),images});
    }

    function setPreferences(s) {
        if (['light','dark'].includes(s.theme)) currentTheme = s.theme;
        if (['zh','en'].includes(s.language)) currentLang = s.language;
        if (s.fuelBeta !== undefined) _fuelBetaEnabled = [true,1,'1'].includes(s.fuelBeta);
        try {
            localStorage.setItem('flightmap_theme',currentTheme);
            localStorage.setItem('flightmap_lang',currentLang);
            localStorage.setItem('flightmap_fuel_beta',_fuelBetaEnabled ? '1' : '0');
        } catch (_) {}
        applyTheme();
        applyLanguage();
        applyFuelBetaState();
    }

    function restoreResult(result,selection) {
        const {dep,arr,sid,star,app,appTrans,depRwy,arrRwy} = result.route;
        currentWaypoints = result.waypoints;
        _alternateRouteData = result.alternate;
        currentDep = dep;
        currentArr = arr;
        depWeather = result.depWeather;
        arrWeather = result.arrWeather;
        depRwyRec = result.depRwyRec;
        arrRwyRec = result.arrRwyRec;
        depData = result.origin;
        arrData = result.destination;
        if (depData && arrData) {
            rebuildRunwaySelect('depRwy',depData.runways,depWeather,false);
            rebuildRunwaySelect('arrRwy',arrData.runways,arrWeather,false);
            el('depRwy').value = depRwy;
            el('arrRwy').value = arrRwy;
            applyProcedures(selection || {appSelect:app,appTrans});
            el('sidSelect').value = sid;
            el('starSelect').value = star;
            updateWeatherInfo(dep,arr,depWeather,arrWeather,depRwyRec,arrRwyRec);
        }
        if (!el('sbAlternate').value)
            el('sbAlternate').placeholder = 'AUTO (' + (result.alternate?.alternate || '–') + ')';
        renderFlightPlan(dep,arr,sid,star,app,appTrans,depRwy,arrRwy);
        RouteSelection.restoreList(result.routeChoices, currentWaypoints);
        _lastFuelPlan = result.fuel;
        if (_lastFuelPlan) {
            _lastFuelPlan.inputs.model = _fuelModel;
            if (_lastFuelPlan.alternatePlan?.inputs) _lastFuelPlan.alternatePlan.inputs.model = _fuelModel;
        }
        lockedSummary = {...result.summary,plan:_lastFuelPlan,alternate:_alternateRouteData};
        renderTable(false);
        if (_lastFuelPlan?.display && _fuelModel) renderFuelResult(_lastFuelPlan,_fuelModel);
        renderMap();
        renderAlternateRoute();
        if (_map) fitMapToAllRoutes();
    }

    async function restore(record,token) {
        const {data,pdf} = record;
        const fields = data.inputs || data; // older, flat web_settings.json
        const state = data.state || {};
        const result = data.outputs;
        const generated = state.mode === 'generated' && pdf && result?.pdfName === pdf;
        const generating = state.mode === 'generating' && state.revision === record.revision;
        const locked = !!(generated || generating);
        const code = fields.fuelAircraft || '';
        const available = code && Array.from(el('fuelAircraftSelect').options).some(o=>o.value===code);
        const reusable = available && !state.modified && result?.waypoints?.length >= 2;
        // Load the local model before replacing the UI. A keystroke during this
        // request invalidates the restore, just like a newer server revision.
        if (available) await readFuelModel(code);
        if (change !== token) return;
        restoring = true;
        owner = null;
        try {
            remotePdf = pdf;
            modified = !!state.modified;
            mode = !reusable ? 'editing' : generated ? 'generated' : generating ? 'generating' : 'editing';
            outputs = result || null;
            setRouteLocked(false,true);
            resetImport();
            clearPreview(!reusable);
            setPreferences(data.settings || data);
            fill(fields);
            const selected = el('fuelAircraftSelect').value;
            loadFuelModel(selected);
            if (reusable) {
                restoreResult(result,fields.procedures);
                setRouteLocked(locked,true);
            }
            toolbar();
            revision = record.revision;
        } finally {
            restoring = false;
        }
        if (generated && _routeLocked) {
            try { await displayBriefing(result); }
            catch (error) {
                if (outputs === result && _routeLocked) {
                    BriefingPreview.failed();
                    revision = null;
                    throw error;
                }
            }
        } else if (!reusable && el('fuelAircraftSelect').value) {
            updateFuelPlan();
            if (fields.depAirport && fields.arrAirport) schedulePreview(0);
        }
    }

    function reportOffline(error) {
        if (!offline) showToast(t('planOffline'),'error');
        offline = true;
        console.warn('Flight plan sync',error);
    }

    // Coalesce unsent edits and serialize writes. A completed upload may be
    // followed immediately by New Flight, so always use the last acknowledged base.
    function send(body = null, reset = false) {
        clearTimeout(timer);
        timer = null;
        ++change;
        const settings = {theme:currentTheme,language:currentLang,fuelBeta:_fuelBetaEnabled};
        const data = {settings,inputs:inputs(),outputs,state:{mode,modified,planId:outputs?.pdfName || ''}};
        const previousBody = pending?.data.outputs === outputs ? pending.body : null;
        pending = {data,body:body || previousBody,reset:reset || !!pending?.reset};
        void flush();
    }

    async function flush() {
        if (writing || !pending || revision === null) return;
        writing = true;
        try {
            while (pending) {
                const job = pending;
                pending = null;
                job.data.state.revision = revision + 1;
                const json = new Blob([JSON.stringify(job.data,(k,v) => k === 'model' ? undefined : v)]);
                const pdf = job.body ? job.data.outputs.pdfName : job.reset ? '' : remotePdf;
                const params = new URLSearchParams({base:revision,size:json.size,pdf,reset:job.reset && !job.body ? 1 : 0});
                try {
                    const response = await fetch(apiBaseUrl()+'/settings?'+params,{
                        method:'POST',body:new Blob(job.body ? [json,job.body] : [json],{type:'application/octet-stream'})
                    });
                    if (response.status === 409) {
                        clearTimeout(timer);
                        timer = pending = owner = null;
                        ++change;
                        revision = null;
                        showToast(t('planConflict'),'error');
                        break;
                    }
                    if (response.status === 400 && job.body) {
                        if (outputs === job.data.outputs) {
                            mode = 'generating';
                            outputs = capture();
                            failed();
                        }
                        continue;
                    }
                    if (!response.ok) throw Error('HTTP '+response.status);
                    revision = (await response.json()).revision;
                    remotePdf = pdf;
                    offline = false;
                    toolbar();
                } catch (error) {
                    if (!pending) pending = job;
                    else if (pending.data.outputs === job.data.outputs && !pending.body) {
                        pending.body = job.body;
                        pending.reset ||= job.reset;
                    }
                    reportOffline(error);
                    return;
                }
            }
        } finally { writing = false; }
        if (revision === null) void poll();
    }

    function schedule() {
        if (restoring || !initialized) return;
        if (mode === 'generating' && !owner) return;
        ++change;
        clearTimeout(timer);
        timer = setTimeout(() => send(),450);
    }

    async function poll() {
        if (polling || writing || timer || document.hidden) return;
        if (pending && revision !== null) return flush();
        polling = true;
        const token = change;
        try {
            const get = async path => {
                const response = await fetch(apiBaseUrl()+path,{cache:'no-store'});
                if (!response.ok) throw Error('HTTP '+response.status);
                return response.json();
            };
            if (revision !== null && await get('/plan/status') === revision) {
                offline = false;
                return;
            }
            if (token !== change) return;
            const record = await get('/plan/state');
            if (token !== change) return;
            if (pending) {
                revision = record.revision;
                remotePdf = record.pdf;
                return flush();
            }
            await restore(record,token);
            if (token !== change) return;
            offline = false;
            if (!record.data.inputs) send();
        } catch (error) { reportOffline(error); }
        finally { polling = false; }
    }

    function edited() {
        if (!_routeLocked) modified = true;
        schedule();
    }

    // Read the same snapshot for locally generated and remotely restored flights.
    function mountPerformance() {
        if (el('takeoffButton')) return;
        const button=document.createElement('button');
        button.id='takeoffButton';
        button.type='button';
        button.className='plan-generated';
        button.innerHTML='<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M2 20h20M3 11l3 2 5-2-6-6 2-1 9 5 4-2q4-1 2 2L6 16l-4-4z"/></svg><span lang="en">Takeoff Performance</span><span lang="zh">起飞性能计算</span>';
        const landingButton=button.cloneNode(true);
        landingButton.id='landingButton';
        landingButton.querySelector('[lang=en]').textContent='Landing Performance';
        landingButton.querySelector('[lang=zh]').textContent='着陆性能计算';
        landingButton.querySelector('path').setAttribute('d','M2 21h20M3 6l2 3 5 1-2-7 2 .5 5 8 5 1.5q4 1 1 3L3 12Z');
        document.querySelector('.plan-tools').append(button,landingButton);
        const dialog=document.createElement('dialog');
        dialog.id='takeoffDialog';
        dialog.setAttribute('aria-labelledby','takeoffTitle');
        dialog.innerHTML='<header><strong id="takeoffTitle"></strong><small></small><button class="settings-close" type="button"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M6 6l12 12M18 6 6 18"/></svg></button></header><section></section>';
        const icon=button.querySelector('svg').cloneNode(true);
        dialog.querySelector('header').prepend(icon);
        document.body.append(dialog);
        const close=dialog.querySelector('button');
        close.onclick=()=>dialog.close();
        dialog.addEventListener('click',e=>{if(e.target===dialog)dialog.close();});
        let resize, theme;
        dialog.addEventListener('close',()=>{
            resize?.disconnect();
            theme?.disconnect();
            dialog.querySelector('section').replaceChildren();
        });
        button.onclick=landingButton.onclick=event=>{
            if (dialog.open) return;
            const landing=event.currentTarget===landingButton;
            icon.querySelector('path').setAttribute('d',event.currentTarget.querySelector('path').getAttribute('d'));
            const zh=currentLang==='zh', route=outputs?.route || routeCtx || {};
            const plan=outputs?.fuel || _lastFuelPlan;
            const input={
                zh, landing,
                airport:landing ? route.arr || roInputVal('arrAirport') : route.dep || roInputVal('depAirport'),
                runway:normRwyDesignator(landing ? route.arrRwy || roInputVal('arrRwy') : route.depRwy || roInputVal('depRwy')),
                type:_fuelModel?.icao || roInputVal('fuelAircraftSelect'),
                engine:_fuelModel?.engine || '', registration:roInputVal('sbRegistration'),
                weight:landing ? plan?.lw : plan?.tow,
                wx:landing ? outputs?.arrWeather || arrWeather : outputs?.depWeather || depWeather
            };
            const frame=document.createElement('iframe');
            frame.title=el('takeoffTitle').textContent=event.currentTarget.querySelector(zh?'[lang=zh]':'[lang=en]').textContent;
            dialog.querySelector('small').textContent=zh?'仅限模拟':'Simulation only';
            close.setAttribute('aria-label',zh?'关闭':'Close');
            frame.src='takeoff/takeoff.html';
            frame.onload=()=>{
                const doc=frame.contentDocument, main=doc?.querySelector('main');
                if (!main || !frame.contentWindow.initTakeoff) return;
                // CSS custom properties do not cross the iframe boundary.
                const syncTheme=()=>{
                    const styles=getComputedStyle(document.body);
                    for (const name of ['bg-deep','bg-input','border-glow','border-weak','text-primary',
                        'text-secondary','text-muted','accent-cyan','accent-blue','success','danger']) {
                        doc.documentElement.style.setProperty('--'+name,styles.getPropertyValue('--'+name));
                    }
                    doc.documentElement.style.backgroundColor=getComputedStyle(dialog).backgroundColor;
                    doc.documentElement.style.colorScheme=document.body.classList.contains('light-theme')?'light':'dark';
                };
                syncTheme();
                theme=new MutationObserver(syncTheme);
                theme.observe(document.body,{attributes:true,attributeFilter:['class']});
                frame.contentWindow.initTakeoff(input);
                resize=new ResizeObserver(()=>{frame.style.height=main.offsetHeight+'px';});
                resize.observe(main);
            };
            dialog.querySelector('section').replaceChildren(frame);
            dialog.showModal();
        };
    }

    let initialized = false;
    function init() {
        mountPerformance();
        for (const id of SHARED_FIELD_IDS) {
            const node = el(id);
            defaults[id] = node.tagName === 'SELECT' ? node.options[0].value : node.defaultValue || '';
            if (node.placeholder === 'AUTO') placeholders[id] = 'AUTO';
        }
        initialized = true;
        const changed = e => {
            const id = e.target.id;
            if (!SHARED_FIELD_IDS.includes(id) && !procedureIds.includes(id) && id !== 'fuelAircraftSelect') return;
            edited();
        };
        document.addEventListener('input',changed);
        document.addEventListener('change',changed);
        window.addEventListener('focus',poll);
        document.addEventListener('visibilitychange',() => {
            if (!document.hidden) void poll();
            else if (timer) send();
        });
        setInterval(poll,1200);
        void poll();
    }

    return {init,schedule,edited,toolbar,begin,publish,failed,newFlight,edit,clearPreview,showExports,viewPdf,pdf,ziboXml,
        restoreProcedures() { applyProcedures(pendingProcedures); },
        clearProcedures() { pendingProcedures = null; },
        get restoring() { return restoring; }, get owner() { return owner; }};
})();
