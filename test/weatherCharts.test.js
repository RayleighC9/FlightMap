const fs=require('fs'),assert=require('node:assert/strict'),vm=require('vm');
const path=require('path');
const src=['briefing','weatherCharts'].map(f=>fs.readFileSync(path.join(__dirname,'../res/webmap/js',f+'.js'),'utf8')).join('\n');
const texts=[],fills=[],saved=[],pages=[];
const context={document:{createElement(){
    const labels=[];
    const canvas={toBlob(cb){pages.push(labels);cb({size:500});}};
    const methods={canvas,fillText(t,x,y){texts.push(String(t));labels.push({t,x,y});},fillRect(){fills.push(this.fillStyle);},
        createLinearGradient(){return {addColorStop(){}};}};
    canvas.getContext=()=>new Proxy(methods,{get:(obj,k)=>obj[k]??(()=>{})});
    return canvas;
}},console,AbortController,setTimeout,clearTimeout,apiBaseUrl:()=>'/api'};
vm.createContext(context);
const weather=vm.runInContext(src+'\nbriefingMark=async()=>null;BriefingWeather',context);
const positions=[
    {name:'AAAA',type:'wp',cumNm:0,lat:21,lon:178,altFt:0},
    {name:'TOC',type:'toc',cumNm:100,lat:21.5,lon:179.5,altFt:34100},
    {name:'MID',type:'wp',cumNm:500,lat:21.75,lon:180,altFt:34100},
    {name:'TOD',type:'tod',cumNm:900,lat:22,lon:-179.5,altFt:34100},
    {name:'BBBB',type:'wp',cumNm:1000,lat:23,lon:-178,altFt:0}];
const main={positions,chart:positions.map(w=>[w.cumNm,w.altFt]),rows:[{},{mora:9500},{},{}],firs:[]};
assert.deepEqual([...weather.selectLevels(main).feet],[30000,34000,39000]);
const step=weather.selectLevels({...main,chart:[[0,0],[100,34000],[200,34000],[300,38000],[900,38000],[1000,0]]});
assert.equal(step.cruise,37250);
assert.deepEqual([...step.feet],[34000,39000,45000]);
for(const [alt,expected] of [[3000,[5000,10000,14000]],[51000,[39000,45000,52000]]]) {
    assert.deepEqual([...weather.selectLevels({positions:[{altFt:alt}]}).feet],expected);
}
assert.equal(Math.abs(weather.profilePath(positions)[90][1]),180);
const view=weather.projection([{lat:21,lng:178},{lat:23,lng:182}],null);
const [lat,lon]=view.geo(...view.xy(181,22));
assert(Math.abs(lat-22)<1e-6&&Math.abs(lon+179)<1e-6);
const area={firId:'TEST',seriesId:'A1',hazard:'TS',coords:[
    {lat:21,lon:179},{lat:21,lon:-179},{lat:22,lon:-179},{lat:22,lon:179}
]};
let available=true;
context.fetch=async(url,{body})=>{
    if(!url.endsWith('/briefing/weather')) {saved.push(url);return {ok:true};}
    const lines=body.split('\n');
    assert.equal(lines.shift(),'34100 30000 34000 39000');
    if(!available)return {ok:false};
    const grid=type=>lines.filter(s=>s.startsWith(type));
    assert.equal(grid('P').length,181);
    assert(lines.every(l=>Math.abs(+l.split(' ')[2])<=180));
    const hazards=grid('H').map(()=>[.05]);
    hazards[5010]=[.2,.4,5000,42000];hazards[6010]=[.45];hazards[7010]=[.105];
    return {ok:true,json:async()=>({stamp:'2026-12-24-06.00',wind:grid('W').map(()=>Array(8).fill([270,85,-22])),
        profile:grid('P').map(()=>Array(10).fill([25,50,-32])),heights:grid('P').map(()=>[1200,42500]),
        hazards,turbHpa:250,cbAvailable:true})};
};
(async()=>{
    vm.runInContext('briefingBasemap=async()=>({center:{lng:180,lat:22},scale:200})',context);
    const charts=await weather.publish([main],'AAAABBBB',()=>true,false,[area,{}],{flight:'MU591',dep:'PVG',arr:'CAN'});
    assert.deepEqual(Array.from(charts,c=>c.link),['ROUTE','WEATHER','WINDS30000','WINDS34000','WINDS39000','PROFILE'].map(n=>'AAAABBBB_'+n+'.png'));
    assert.equal(charts[1].name, 'SIG WX');
    assert.deepEqual(Array.from(charts.slice(2,5), c=>c.level), ['FL300','FL340','FL390']);
    assert.equal(saved.length,6);
    assert(!texts.some(t=>/OpenFreeMap|OpenMapTiles|X-Plane GRIB|2026-12-24/.test(t)));
    for(const [i,page] of pages.entries()) {
        const footer=page.filter(p=>p.y>742);
        assert.equal(new Set(footer.map(p=>p.y)).size,i?2:1);
        assert(footer.some(p=>p.t==='Flight: MU591'));
        assert(footer.some(p=>p.t==='Dep / Dest: PVG / CAN'));
        if(i)assert(footer.some(p=>p.t.includes('VALID 06 UTC ON 24.DEC.2026')));
        if(i>=2&&i<=4)assert(footer.some(p=>p.t.endsWith('FL '+[300,340,390][i-2])));
    }
    assert(texts.includes('180.0W')&&texts.includes('22.0N'));
    for(const page of pages.slice(2,5))assert.equal(page.filter(p=>p.t==='-22').length,16*10);
    const profile=pages[5];
    assert.equal(profile.filter(p=>p.t==='-32').length,18*8);
    const mid=profile.find(p=>p.t==='MID');
    assert(mid&&mid.x===640&&Math.abs(mid.y-(672-562*34100/45000))<=24);
    assert(profile.filter(p=>['AAAA','MID','BBBB'].includes(p.t)).every(p=>p.y<672));
    for(const t of ['SIGMET TEST A1 TS','CB 050–420','TOC','TOD','NM','-22','-32'])assert(texts.includes(t),t);
    for(const color of ['#ed8826','#bd2f67','#f1d25a'])assert(fills.includes(color));
    available=false;
    assert.equal((await weather.publish([main],'AAAABBBB',()=>true,true,[area])).length,3);
    assert.equal((await weather.publish([main],'AAAABBBB',()=>true,true)).length,2);
    assert.equal((await weather.publish([main],'AAAABBBB',()=>false,false)).length,0);
    assert.equal(saved.length,6);
    console.log('Passed UAD, step climb, date line, hazard overlays, profile and offline fallback checks.');
})().catch(e=>{console.error(e);process.exitCode=1;});
