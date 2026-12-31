const fs=require('node:fs'),assert=require('node:assert/strict'),vm=require('node:vm');
const html=fs.readFileSync(require('node:path').join(__dirname,'../res/webmap/index.html'),'utf8');
function part(a,b) {
    const i=html.indexOf(a), j=html.indexOf(b,i+1);
    assert(i>=0 && j>i);
    return html.slice(i,j);
}
const ctx=vm.createContext({_acPos:{lat:30,lon:121,altitude:8.2}});
vm.runInContext([part('    const I18N =','\n    };')+'\n    };',
    "let currentLang='en';",part('    function t(key)', '    function updateHeaderSubtitle'),
    part('    function calcDistance(', '    function getTypeInfo('),
    part('    function escapeHtml(s)', '    function importRoute'),
    part('    const trafficSamples =','    function updateTrafficTargets')].join('\n'),ctx);
const tr={callsign:'MU540',mode_s:123,type:'A20N',speed:160,lat:31,lon:121,alt:2198};
const show=(data,now)=>ctx._trafficTooltipHTML(ctx.trafficReadings(data,now));
const first=show(tr,0);
assert(first.includes('2198 ft · 2171 above') && first.includes('60.0 nm'));
assert(show(tr,1000).includes('level'));
assert(show({...tr,alt:2200},2000).includes('+60 ft/min'));
assert(show({...tr,vertical_fpm:0},3000).includes('level'));
assert(show({...tr,vertical_fpm:-1},4000).includes('-1 ft/min'));
const direct=show({...tr,vertical_fpm:50,distance_nm:23.9,relative_ft:-20},5000);
assert(direct.includes('+50 ft/min') && direct.includes('23.9 nm') && direct.includes('20 below'));
const taxi={...tr,speed:12,alt:350,vertical_fpm:100,relative_ft:323,distance_nm:1.5};
const ground=show(taxi,5100);
assert(ground.includes('Altitude</span><b>350 ft · On ground</b>'));
assert(ground.includes('Vertical speed</span><b>On ground</b>'));
assert(ground.includes('12 kt') && ground.includes('1.5 nm') && !ground.includes('323 above'));
assert(show({...taxi,speed:49.9,alt:9999},5200).includes('On ground'));
for (const override of [{speed:50},{alt:10000},{speed:null},{alt:null}]) {
    const airborne=show({...taxi,...override},5300);
    assert(!airborne.includes('On ground') && airborne.includes('+100 ft/min'));
}
assert(show({...taxi,speed:50},5400).includes('350 ft · 323 above'));
vm.runInContext("currentLang='zh'",ctx);
assert(show({...tr,vertical_fpm:0},6000).includes('平飞'));
for (const vertical_fpm of [0,null]) {
    const parked=show({...taxi,speed:0,vertical_fpm},7000);
    assert(parked.includes('高度</span><b>350 ft · 在地面</b>'));
    assert(parked.includes('垂直速度</span><b>在地面</b>'));
    assert(!parked.includes('平飞'));
}
console.log('Traffic tooltip checks passed');
