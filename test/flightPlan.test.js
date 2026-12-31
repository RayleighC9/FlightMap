// Run with node test/flightPlan.test.js. No network, browser or simulator required.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const path = require('node:path');
const web = path.join(__dirname, '../res/webmap');
const html = fs.readFileSync(path.join(web, 'index.html'), 'utf8');
const engine = ['flightPlan','briefing','weatherCharts','briefingDocument'].map(name => fs.readFileSync(path.join(web,'js/'+name+'.js'),'utf8')).join('\n');
new vm.Script(engine + '\n' + [...html.matchAll(/<script(?: [^>]*)?>([\s\S]*?)<\/script>/g)].map(m => m[1]).join('\n'));

const sample = require('../simbrief/simbrief_1364638.json');
const fields = { depAirport: 'ZSPD', arrAirport: 'ZGGG', depTimeInput: '23:50', fuelAircraftSelect: 'A20N' };
const summary = {};
const env = vm.createContext({
    window: {navApi:{getAirport:async()=>({transitionFt:9850,transitionLevelFt:11800})}},
    fetch: async (url,opt) => ({json: async()=>opt ? opt.body.split('\n').map(()=>-4) :
        {features:[{properties:{icao:'ZSPD',name:'Shanghai Pudong Intl'}}]}}),
    URL, apiBaseUrl: () => 'http://192.168.1.2:15007/api',
    document: { getElementById: id => id === 'fuelPlanSummary' ? summary : ({ value: fields[id] || '' }) },
    _fuelBetaEnabled:true, _fuelWeatherSeq:0, _navlogSeq:0, _routeLocked:false, currentArr:'ZGGG',
    updateTimeInfo:()=>{}, updateNavlogTables:()=>{}, renderAltitudeProfile:()=>{},
    _routeWxCache:new Map(), fuelRouteWxSignature:()=>'', refreshWeatherCache:()=>{},
    escapeHtml:String, t:String, computeAltnTimeInfo:async()=>({minutes:25}),
    currentCycle: '2503', routeCtx: {}, _alternateRouteData: null, _iataReverse: {},
    resolveAirportCodeValue: x => x, loadIataReverse: () => {}, loadAirportElevations: () => ({}),
    getAirportCoordsForTaxi: () => ({lat:31, lon:121}), normRwyDesignator: x => x,
    buildRouteString: () => 'DCT TEST', normalizeAirwayToken: x => x,
    computeRouteDistanceNm: () => 747, isValidCoord: () => true, calcDistance: () => 373.5,
    currentWaypoints: [{ name: 'ZSPD',lat:31,lon:121 },{ name:'TEST',lat:27,lon:117 },{ name:'ZGGG',lat:23,lon:113 }],
    fetchWaypointWeather: async () => null, fetchWeather: async () => ({metar: sample.origin.metar}),
    sampleRouteWeather: async () => ({available:true,componentKt:-35,isaDevC:10})
});
function part(start, end) {
    const i = html.indexOf(start), j = html.indexOf(end, i + 1);
    assert(i >= 0 && j > i, start);
    return html.slice(i, j);
}
vm.runInContext([engine, part('function roInputVal(', 'function stripAircraftManufacturer('),
    part('function sbOptNumber(', 'function formatClockTime('),
    part('let pendingFuelPlan =', '    // ========== 离线矢量叠加层'),
    part('function fuelBearingDeg(', 'async function fetchWaypointWeather('),
    part('function fuelInterpAltByDist(', 'function toggleNavlogBlock('),
    part('const tafCache =', 'let _rayleighBriefAutoSaveTimer')].join('\n'), env);

const options = {distanceNm:747,pax:150,taxiMin:20,taxiInMin:8,apuMin:5,altnMin:25};
const load = code => require(path.join(web,'assets/fuel/'+code+'.json'));
for (const code of Object.keys(load('index').aircraft)) {
    const opts = {...options, model:load(code)};
    const model = opts.model;
    const profile = require('../tools/ci_profiles.json').aircraft[code];
    assert.deepEqual(model.costIndex,profile);
    const scale = code.startsWith('B') ? 45.359237 : 60;
    const max = code==='B738' ? 500 : code.startsWith('B77') ? 9999 : 999;
    assert.equal(profile.max,max);
    assert(Math.abs(env.dispatchCost({tripFuel:1000,airTimeMin:60},model,30)-(1000+scale*30))<1e-8);
    let previous=0;
    for (const ci of [0,5,20,30,profile.autoMax,max]) {
        const perf = env.economicCruise({model,ci},350,model.mass.mtow*.8,0,500);
        assert(Math.abs(perf.cost*perf.gsKt-perf.flow-scale*ci)<1e-8);
        assert(perf.mach>=previous && perf.mach<=model.performance.mmo,code);
        previous=perf.mach;
    }
    const base = env.baselinePlan(opts);
    const capped = env.solveDispatch({...opts,manualCi:12000},base,{});
    assert.equal(capped.ci,max);
    assert(capped.ciClamped);
    assert.equal(env.solveDispatch({...opts,manualCi:-1},base,{}).ci,0);
    const priced = {...model,costIndex:{...profile,timeCostPerHour:1200,fuelPricePerKg:1}};
    const pricedOpts = {...opts,model:priced};
    assert.equal(env.solveDispatch(pricedOpts,env.baselinePlan(pricedOpts),{}).ci,Math.round(1200/scale));
    const [head, calm, tail] = [-35,0,35].map(componentKt => env.solveDispatch(opts, base, {componentKt}));
    assert([head,calm,tail].every(p=>p.ci===profile.nominal),code);
    assert(head.mach >= calm.mach && calm.mach >= tail.mach,code);
    assert(head.blockTimeMin > calm.blockTimeMin && calm.blockTimeMin > tail.blockTimeMin,code);
    const timed = {...opts,scheduledBlockMin:base.scheduledBlockMin};
    const [late,early] = [-35,35].map(componentKt=>env.solveDispatch(timed,base,{componentKt}));
    assert(late.ci > early.ci && late.ci <= profile.autoMax,code);
    for (const p of [head,calm,tail]) {
        assert(p.mach <= opts.model.performance.mmo && p.tripFuel > 0);
        assert(Math.abs(p.blockTimeMin - p.airTimeMin - 28) < 1e-6);
        assert(Math.abs(p.tow - p.lw - p.tripFuel) < 1e-6);
    }
}
const opts = {...options, model:load('A20N'), cruiseAltFt:34100, scheduledBlockMin:145};
const base = env.baselinePlan(opts);
const manual = env.solveDispatch({...opts,manualCi:0},base,{});
assert.equal(manual.ci,0);
assert.equal(manual.ciMode,'MANUAL');
const mixed = env.solveDispatch({...opts,manualCi:0},base,{legs:[{nm:373.5,wind:100},{nm:373.5,wind:-100}]});
assert(mixed.cruiseGsKt !== manual.cruiseGsKt);
const tight = env.solveDispatch(opts, {...base,scheduledBlockMin:90}, {componentKt:-35});
const relaxed = env.solveDispatch(opts, {...base,scheduledBlockMin:180}, {componentKt:-35});
assert(tight.ci > relaxed.ci && tight.blockTimeMin > 90 && tight.blockTimeMin < relaxed.blockTimeMin);
const t = env.dispatchTimes({...manual,airTimeMin:7160/60},0);
assert.equal(t.scheduledAir,7020);
assert.equal(t.scheduledSec,8700);
assert.equal(t.blockSec,8840);
assert.equal(t.estIn,'8840');
assert.equal(t.schedIn,'8700');
assert.equal(env.blockDuration('2:25'),145);
assert.equal(env.blockDuration('225'),145);
assert.equal(env.blockDuration('02:65'),null);
const report = env.airportReport(sample.origin.metar,Date.parse(sample.origin.metar_time));
for (const k of Object.keys(report)) assert.equal(String(report[k]),sample.origin[k]);
assert.equal(env.airportReport(null).metar,'');
async function checkExport() {
    assert(!html.includes('tafReports') && !html.includes('requestTaf('));
    const local = vm.createContext({...env,API_BASE:'/api',_routeLocked:true,
        scheduleRayleighBriefAutoSave:()=>{local.saved=true;},
        fetch:async url=>{
            if (url.includes('/taf?')) throw Error('offline');
            return {ok:true,json:async()=>({valid:true,wind_speed_kt:16,metar:sample.origin.metar})};
        }});
    vm.runInContext(part('async function fetchWeather(', 'function rebuildRunwaySelect(')+
        part('const tafCache =','function sbXmlEsc('),local);
    await local.supplementTaf(['ZSPD'],local.currentWaypoints);
    const weather = await local.fetchWeather(31,121,'ZSPD',true);
    assert.equal(weather.wind_speed_kt,16);
    assert.equal(weather.metar,sample.origin.metar);
    assert.equal(local.currentTaf('ZSPD').taf,'');
    local.fetch = async()=>({ok:true,json:async()=>[{icaoId:'ZGGG',issueTime:new Date().toISOString(),
        validTimeTo:Date.now()/1000+600,rawTAF:'TAF ZGGG 250301Z'}]});
    await local.supplementTaf(['ZGGG'],local.currentWaypoints);
    assert.equal(local.currentTaf('ZGGG').taf,'ZGGG 250301Z');
    assert(local.saved);
    // The alternate request must pair the selected arrival runway with its approach.
    const requests = [];
    const inputs = {arrAirport:'ZGGG',sbAlternate:'ZGSZ'};
    const alternate = vm.createContext({...env,arrRwyRec:'RW02L',_alternateRouteSeq:0,updateFuelPlan:async()=>{},
        _map:null,renderAlternateRoute:()=>{},roInputVal:id=>inputs[id] || '',
        document:{getElementById:id=>({value:inputs[id]})},
        fetch:async url=>{
            requests.push(new URL(url).searchParams);
            return {json:async()=>({success:true,waypoints:[{},{}]})};
        }});
    vm.runInContext(part('async function fetchAlternateRoute()', 'function renderMap()'),alternate);
    for (const [runway,approach,expected] of [
        ['RW02R','I02RZ','RW02R'], ['RW02L','I02LZ','RW02L'], ['','','RW02L']
    ]) {
        inputs.arrRwy = runway;
        inputs.appSelect = approach;
        await alternate.fetchAlternateRoute();
        assert.equal(requests.at(-1).get('rwy'),expected);
        assert.equal(requests.at(-1).get('app') || '',approach);
    }
    alternate.routeCtx = {arr:'ZGGG',arrRwy:'20R'};
    inputs.arrRwy = 'RW02L';
    inputs.appSelect = 'I02LZ';
    await alternate.fetchAlternateRoute();
    assert.equal(requests.at(-1).get('rwy'),'20R');
    assert.equal(requests.at(-1).has('app'),false);
    const fix = (name,cumNm,extra={}) => ({name,cumNm,section:'ENR',lat:30,lon:110+cumNm/60,...extra});
    const high = {...opts, depElevFt:6901,airportElevFt:11,distanceNm:60,
        route:[fix('START',0),fix('END',60)]};
    const short = env.solveDispatch(high,env.baselinePlan(high),{});
    assert(short.short && short.fl < 341);
    const profile = env.fuelBuildNavPositions(high.model,short,0);
    assert.equal(profile.positions[0].altFt,6901);
    assert.equal(profile.positions.at(-1).altFt,11);
    assert(profile.climbDist+profile.descentDist <= 60 && profile.chart.length > 5);
    const constrained = {...opts,route:[fix('START',0),fix('PD302',30,
        {procedure:'out',minFt:3940,maxFt:5910,maxKt:210}),
        fix('FINAL',730,{procedure:'in',maxFt:3000,maxKt:190}),fix('END',747)]};
    const bounded = env.solveDispatch(constrained,base,{});
    const nav = env.fuelBuildNavPositions(opts.model,bounded,0);
    const sid = nav.positions.find(w=>w.name==='PD302');
    assert(sid.altFt>=3940 && sid.altFt<=5910 && sid.ias<=210);
    assert(nav.positions.find(w=>w.name==='FINAL').altFt<=3000);
    assert.equal(env.metricLevel(341),1040);
    assert.equal(env.gribEpoch('2026-12-24-18.00'),Date.UTC(2026,11,24,18)/1000);
    const long = {...opts,manualCi:30,pax:70,cruiseAltFt:null,distanceNm:2600,course:90,
        route:[fix('START',0),fix('CLIMB',1300),fix('END',2600)]};
    const ref = env.baselinePlan(long);
    const levels = env.routeLevels(long,ref).slice(-3);
    const wx = async fl => {
        const wind = fl === levels[0] ? 95 : -95;
        return {available:true, legs:[{nm:1300,endNm:1300,wind},{nm:1300,endNm:2600,wind:-wind}]};
    };
    const chosen = await env.optimizeDispatch(long,ref,wx,()=>false);
    assert.equal(chosen.p.step?.name,'CLIMB');
    assert.equal(chosen.p.step.fl,chosen.p.fl+20);
    assert(chosen.p.step.endNm>1300);
    const fixed = {...long,cruiseAltFt:33000};
    const single = await env.optimizeDispatch(fixed,env.baselinePlan(fixed),wx,()=>false);
    assert.equal(single.p.step,null);
    assert.equal(single.p.fl,330);

    env._fuelModel = opts.model;
    Object.assign(fields, {sbCiInput:'0',sbBlockTimeInput:'02:25',sbTaxiOutInput:'20',sbTaxiInInput:'8'});
    await env.updateFuelPlan();
    assert.match(summary.innerHTML,/MANUAL 0/);
    assert.equal(env._lastFuelPlan.scheduledBlockMin,145);
    assert.notEqual(env._lastFuelPlan.blockTimeMin,145);
    fields.sbCiInput = '';
    fields.sbBlockTimeInput = '00:10';
    await env.updateFuelPlan();
    assert.match(summary.innerHTML,/invalidSchedule/);
    assert.equal(env._lastFuelPlan.ciMode,'AUTO');
    fields.sbBlockTimeInput = '02:25';
    const plan = env.solveDispatch(opts,base,{componentKt:-35,isaDevC:10});
    env._lastFuelPlan = plan;
    env._fuelModel = opts.model;
    fields.sbAtcCallsign = 'MU591';
    fields.sbPbn = 'A1B1';
    fields.sbEquipment = 'SDE2/LB1';
    fields.sbCaptain = 'A & B';
    env.storeTaf(['ZSPD','ZGGG'],['ZGGG','ZSPD'].map(icaoId=>({icaoId,issueTime:'2026-12-25T03:07:00.000Z',
        rawTAF:'TAF '+icaoId+' 250307Z 2506/2612 32009G15MPS 6000 SCT030',validTimeTo:Date.now()/1000+(icaoId==='ZSPD'?3600:-10)})));
    const {xml,filename} = await env.buildRayleighBriefOFP();
    assert.match(xml,/<orig_taf>ZSPD 250307Z/);
    assert.match(xml,/<taf_time>2026-12-25T03:07:00Z<\/taf_time>/);
    assert(!xml.includes('ZGGG 250307Z'));
    assert.equal(filename,'ZSPDZGGG_RayleighBrief.xml');
    assert(xml.includes('<fetch>'));
    const zibo = await env.buildRayleighBriefOFP(true);
    assert(!zibo.xml.includes('<fetch>') && zibo.xml.includes('<navlog>'));
    const writes = [];
    const pdfStub={pdf:{size:2048},pdfName:'ZSPDZGGG_PDF_123.pdf'};
    const ui = vm.createContext({...env,routeCtx:{dep:'ZSPD',arr:'ZGGG',sid:'SID1',star:'STAR1'},
        currentWaypoints:['DEP','SID','ENR','STAR','APP','ARR'].map(section=>({section,airway:section})),
        document:{getElementById:()=>({textContent:'2612'})},
        window:{location:{hostname:'127.0.0.1'},navApi:{exportFms:async p=>{writes.push(p);return {success:true};}}},
        buildRayleighBriefOFP:async (flag,pdfOnly)=>flag ? zibo : pdfOnly ? pdfStub : null,
        fetch:async (url,opts)=>{writes.push({url,body:opts.body});return {json:async()=>({success:true})};},
        showToast:()=>{}});
    vm.runInContext(part('async function exportRoute(', 'function normalizeAirwayToken('),ui);
    for (const fmt of ['xp12','enroute','zibo','pdf']) {
        fields.exportFormat = fmt;
        const button = {};
        await ui.exportRoute(button);
        assert.equal(button.disabled,false);
    }
    assert.equal(writes[0].sid,'SID1');
    assert.equal(writes[0].star,'STAR1');
    assert.equal(writes[1].sid,'');
    assert.equal(writes[1].star,'');
    assert.equal(writes[1].waypoints.map(w=>w.section).join(','),'DEP,ENR,ARR');
    assert.equal(writes[1].waypoints[1].airway,'DRCT');
    assert.equal(writes[2].url,'http://192.168.1.2:15007/api/export_zibo');
    assert.equal(writes[2].body,zibo.xml);
    assert.equal(writes[3].url,'http://192.168.1.2:15007/api/export_pdf?file=ZSPDZGGG_PDF_123.pdf');
    assert.equal(writes[3].body,pdfStub.pdf);
    assert(!/NaN|undefined|Infinity/.test(xml));
    const value = tag => xml.split('<'+tag+'>')[1].split('</'+tag+'>')[0];
    assert.match(value('flightplan_text'),/FPL-MU591-IS/);
    assert.match(value('flightplan_text'),/ZSPD1550/);
    assert.equal(+value('dephour') + +value('depmin'),57000);
    assert.match(value('flightplan_text'),/PBN\/A1B1/);
    assert.equal(value('equip'),'M-SDE2R/LB1');
    assert.equal(value('trans_alt'),'09850');
    assert.equal(value('trans_level'),'11800');
    assert.equal(value('cpt'),'A &amp; B');
    assert(value('origin').includes('Shanghai Pudong Intl'));
    assert(+value('ind_airspeed') > 0);
    assert.equal(+value('track_mag'), (+value('track_true')+4)%360);
    assert.equal(value('sched_block'),'8700');
    assert.equal(+value('est_block'),Math.round(plan.blockTimeMin*60));
    assert.equal(+value('est_in') - +value('est_on'),480);
    assert.equal((+value('est_in') - +value('est_out')), +value('est_block'));
    assert.equal(+value('stehour') + +value('stemin'),8700);
    assert.equal(+value('sched_in') - +value('sched_out'),8700);
    const downloads = value('fms_downloads');
    assert(downloads.includes('<directory>http://127.0.0.1:15007/api/rayleighbrief/fms/</directory>'));
    assert(downloads.includes('<link>ZSPDZGGG_XPN_' + value('request_id') + '.fms</link>'));
    assert.equal(value('orig_metar'),sample.origin.metar);
    assert.equal(+value('costindex'),plan.ci);
    assert.equal(value('plus_6000ft'),'');
    assert.equal(plan.ci,0);
    assert.equal(value('lower_ci'),'');
    assert.match(value('higher_ci'),/<cost_index>80<\/cost_index>/);
    const positive = env.solveDispatch({...opts,manualCi:30},base,{});
    assert.equal((await env.flightImpacts(positive,async()=>({}))).lower_ci.cost_index,0);
    assert.match(value('minus_2000ft'),/<initial_fl>321<\/initial_fl>/);
    assert.match(value('navlog'),/<ident>TOC<\/ident>/);
    assert(+value('navlog').match(/<distance>(\d+)<\/distance>/)[1] > 0);
    assert.equal([...value('navlog').matchAll(/<time_leg>(\d+)<\/time_leg>/g)].reduce((s,m)=>s+Number(m[1]),0),+value('est_time_enroute'));
    env._lastFuelPlan = manual;
    const zero = (await env.buildRayleighBriefOFP()).xml;
    assert.match(zero,/<cruisesub>0<\/cruisesub>/);
    for (const [icao,requested,expected] of [['B738',700,500],['B77W',1234,1234]]) {
        const model=load(icao);
        const boeing={...opts,model,manualCi:requested};
        env._fuelModel=model;
        fields.fuelAircraftSelect=icao;
        env._lastFuelPlan=env.solveDispatch(boeing,env.baselinePlan(boeing),{});
        const output=(await env.buildRayleighBriefOFP()).xml;
        assert(output.includes('<costindex>'+expected+'</costindex>'));
        assert(output.includes('<cruisesub>'+expected+'</cruisesub>'));
    }
    // Exercise automatic diversion routing, actual fuel buckets, and optional data.
    vm.runInContext(part('async function computeAltnTimeInfo(', 'function fuelBearingDeg(')+
        part('function calcDistance(', 'function getTypeInfo('),env);
    env._fuelModel=opts.model;
    Object.assign(fields,{fuelAircraftSelect:'A20N',sbAlternate:'ZGSZ',sbMelFuelInput:'90',
        sbAtcFuelInput:'110',sbWxxFuelInput:'80',fuelExtraInput:'150',sbTankeringInput:'200',
        sbContingencyInput:'400',sbReserveInput:'0'});
    env.currentWaypoints[1].type='3';
    env.computeRouteDistanceNm=()=>env.dispatchRoute().at(-1).cumNm;
    env.getAirportCoordsForTaxi=id=>id==='ZGSZ'?{lat:22.64,lon:113.8}:{lat:23.39,lon:113.3};
    env.loadAirportElevations=async()=>({ZSPD:13,ZGGG:50,ZGSZ:12});
    env._alternateRouteData={success:true,from:'ZGGG',alternate:'ZGSZ',alternate_approach:'I15',
        waypoints:[{name:'RW02R',lat:23.39,lon:113.3,section:'MISSED'},
            {name:'MIS01',lat:23.6,lon:113.5,section:'MISSED',maxKt:215},
            {name:'AP001',lat:22.85,lon:113.9,section:'ALTN',airway:'I15'},
            {name:'ZGSZ',lat:22.64,lon:113.8,section:'ALTN',airway:'ADES'}]};
    const start=Math.floor(Date.now()/1000);
    const report={firId:'ZSHA',firName:'ZSHA SHANGHAI',icaoId:'ZSSS',
        validTimeFrom:start-60,validTimeTo:start+2*86400,seriesId:'4',hazard:'TURB',
        rawSigmet:'WSCI34 ZSSS 230306\nZSHA SIGMET 4 SEV TURB TEST & END='};
    const polygon=[{lat:24,lon:113.2},{lat:24,lon:114.1},{lat:25,lon:115.1},{lat:25,lon:114.0}];
    assert(env.intersectsSigmet(env.currentWaypoints,polygon));
    assert(!env.intersectsSigmet(env.currentWaypoints,polygon.map(p=>({...p,lat:p.lat+10}))));
    assert(env.intersectsSigmet([{lat:1,lon:179},{lat:1,lon:-179}],
        [{lat:0,lon:179.5},{lat:2,lon:179.5},{lat:2,lon:-179.5},{lat:0,lon:-179.5}]));
    env.fetch=async(url,opt)=>({ok:true,json:async()=>{
        if(url.endsWith('/sigmets')) return [report,report,
            {...report,validTimeTo:start-2,rawSigmet:'EXPIRED'},
            {...report,validTimeFrom:start+5*86400,rawSigmet:'FUTURE'},
            {...report,firId:'XXXX',rawSigmet:'OUTSIDE'},
            {...report,firId:'XXXX',coords:polygon,rawSigmet:'IN AREA'}];
        if(!opt?.body) return [];
        let previous;
        return opt.body.split('\n').map(line=>{
            if(url.endsWith('/terrain')) return null;
            if(url.endsWith('/magvar')) return -4;
            const [lat,lon,kind]=line.split(' ');
            const fir= +lat>26?'ZSHA':'ZGZU';
            const entries=previous && previous!==fir ?
                [{code:fir,name:'GUANGZHOU',lat:26,lon:116,fraction:.5}] : [];
            previous=fir;
            return {fir,entries,region:'ZS',frequency:kind==='3'?11690:0,mora:9100};
        });
    }});
    vm.runInContext('sigmetCache.next=0',env);
    env.currentWaypoints[1].lat=29;
    env.fetchWaypointWeather=async()=>({wind_dir:220,wind_speed_kt:24,temp_c:9});
    env.sampleRouteWeather=async(fl,wps)=>({available:true,avgDir:220,avgSpeedKt:24,
        componentKt:wps ? 18 : -20,isaDevC:4});
    await env.updateFuelPlan();
    const full=env._lastFuelPlan;
    assert(full.altnDistNm>71 && full.alternatePlan.fl<full.fl);
    assert.equal(full.alternatePlan.inputs.route[2].procedure,'in');
    assert.equal(full.extraRequired,280);
    assert.equal(full.extraOptional,350);
    assert.equal(full.extraFuel,630);
    const minimum=env.computeFuelPlan({...full.inputs,blockFuelKg:1});
    assert.equal(minimum.extraOptional,0);
    assert.equal(minimum.extraRequired,280);
    assert.equal(minimum.blockFuel,minimum.minBlockFuel);
    assert.equal(env.computeFuelPlan({...opts,altnMin:0}).alternateFuel,0);
    // The image directory must only advertise successfully published charts.
    const publish=env.publishBriefingCharts;
    env.publishBriefingCharts=async(logs,key)=>[
        {name:'Route',link:key+'_ROUTE.png'},{name:'Vertical Profile',link:key+'_PROFILE.png'}];
    const enriched=(await env.buildRayleighBriefOFP()).xml;
    env.publishBriefingCharts=publish;
    const get=(tag,body=enriched)=>body.split('<'+tag+'>')[1]?.split('</'+tag+'>')[0];
    const altLog=get('alternate_navlog'), mainLog=get('navlog');
    assert.match(get('images'),/127\.0\.0\.1:15007\/api\/rayleighbrief\/images\//);
    assert.match(get('images'),/ZSPDZGGG_PROFILE.png/);
    assert.equal(get('fir_orig'),'ZSHA');
    assert.equal(get('fir_dest'),'ZGZU');
    assert.match(get('section18'),/EET\/ZGZU\d{4}/);
    assert.match(mainLog,/<fir_icao>ZGZU<\/fir_icao>/);
    assert.match(mainLog,/<frequency>116\.90<\/frequency>/);
    assert.match(mainLog,/<ground_height><\/ground_height>/);
    assert.match(mainLog,/<ground_height>50<\/ground_height>/);
    assert.match(mainLog,/<mora>9100<\/mora>/);
    assert.equal(get('cont_rule'),'400KG');
    assert.equal(get('reserve_time'),'0');
    assert.equal(+get('plan_takeoff')-get('min_takeoff'),350);
    assert.match(get('climb_profile'),/^\d+\/\d+\/\d+$/);
    assert(+get('air_distance')>+get('route_distance'));
    assert(+get('gc_distance')!==+get('route_distance'));
    assert.equal((get('sigmets').match(/<sigmet>/g)||[]).length,2);
    assert.match(get('sigmets'),/TEST &amp; END/);
    assert.match(get('sigmets'),/IN AREA/);
    assert.match(altLog,/<ident>MIS01<\/ident>/);
    assert.match(altLog,/<ident>TOC<\/ident>/);
    assert.match(altLog,/<ground_height>12<\/ground_height>/);
    const sum=(tag,body)=>[...body.matchAll(new RegExp('<'+tag+'>(\\d+)</'+tag+'>','g'))].reduce((s,m)=>s+Number(m[1]),0);
    assert.equal(sum('time_leg',altLog),+get('ete',get('alternate')));
    assert.equal(sum('fuel_leg',altLog),+get('alternate_burn'));
    assert.equal(sum('fuel_leg',mainLog),+get('enroute_burn'));
    assert.equal(sum('fuel',get('fuel_extra')),630);
    assert.equal(+get('endurance'),+get('est_time_enroute')+Number(get('ete',get('alternate')))+Number(get('contfuel_time'))+Number(get('extrafuel_time')));
    if (process.env.FLIGHTMAP_TEST_XML) fs.writeFileSync(process.env.FLIGHTMAP_TEST_XML,enriched);
    env._fuelBetaEnabled=false;
    env._lastFuelPlan=null;
    const routeOnly=(await env.buildRayleighBriefOFP()).xml;
    assert.match(get('alternate_navlog',routeOnly),/<ident>MIS01<\/ident>/);
    assert.doesNotMatch(get('images',routeOnly),/PROFILE.png/);
    env._fuelBetaEnabled=true;
    env._alternateRouteData=null;
    await env.updateFuelPlan();
    assert(env._lastFuelPlan.altnDistNm<full.altnDistNm);
    assert.equal(env._lastFuelPlan.alternatePlan.inputs.route.length,2);
    console.log('Passed local dispatch, weather and OFP checks for 10 aircraft and the A20N reference case.');
}
checkExport().catch(error => {console.error(error); process.exitCode = 1;});
