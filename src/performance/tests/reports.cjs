const assert=require('node:assert/strict');
const {execFileSync}=require('node:child_process');
const fs=require('node:fs'),vm=require('node:vm'),path=require('node:path');
process.chdir(path.resolve(__dirname,'../../..'));
function call(action,fields={}) {
    return JSON.parse(execFileSync('build_vs/perf-tests/Driver.exe',
        ['FlightMap/res/webmap',action,...Object.entries(fields).map(([k,v])=>k+'='+v)],{encoding:'utf8'}));
}
const takeoff={airport:'ZBAD',runway:'17L',weight:65100,mass:'kg',distance:'m',wind:'120/08',temp:15,
    qnh:1017,pressure:'hPa',surface:'DRY',flaps:'OPT',thrust:'AUTO',bleeds:'AUTO',antiIce:'AUTO',flex:'AUTO',improved:'AUTO'};
const plan={dep:'ZBAD',arr:'ZGGG',runway:'17R',type:'B738',engine:'CFM56-7B26',name:'B737-800',
    airline:'CSN',flightNo:'695',weight:65100,mlw:66360,mtow:79015,oew:41400,trip:6106,
    departure:1798632000,generated:1798620000,variation:-7,metar:'ZBAD 300600Z 12008KT 9999 RA BKN009 15/12 Q1017',
    arrival:{runway:'20R',weight:58994,variation:-3,metar:'ZGGG 300600Z 14002KT 9999 RA BKN009 18/12 Q1016'}};
async function ofp(seed) {
    const context={console,Blob,TextEncoder,URLSearchParams,apiBaseUrl:()=>'/api',
        sbXmlEl:(indent,key,val)=>indent+'<'+key+'>'+val+'</'+key+'>',
        fetch:async(url,opt)=>({ok:true,json:()=>call(url.includes('/landing/')?'landing/analysis':'analysis',Object.fromEntries(opt.body))})};
    const document=vm.runInNewContext(fs.readFileSync('res/webmap/js/briefingDocument.js','utf8')+'\nRayleighBriefDocument',context);
    const parts=await document.runwayAnalysis(seed);
    assert.equal(parts.supportsTlr,2);
    assert.match(parts.xml,/<speeds_v1>\d+/);
    assert.match(parts.text,/WET RUNWAY ASSUMED/);
    assert.match(parts.text,/DRY RWY - PTOW PLUS 2000/);
    assert.match(parts.landingXml,/<planned_runway>20R<\/planned_runway>/);
    assert.match(parts.landingXml,/<actual_distance>\d+/);
    assert.match(parts.landingXml,/<factored_distance>\d+/);
    assert.match(parts.landingXml,/<max_weight_wet>\d+/);
    assert.match(parts.text,/LANDING DISTANCE - FLAPS/);
    assert.match(parts.text,/END TAKEOFF AND LANDING REPORT/);
    const xml='<OFP><tlr><takeoff>'+parts.xml+'</takeoff><landing>'+parts.landingXml+
        '</landing></tlr><text><tlr_section>'+parts.text+'</tlr_section></text></OFP>';
    const json=JSON.parse(execFileSync('build_vs/perf-tests/Driver.exe',['.','xml'],{input:xml,encoding:'utf8'}));
    assert.ok(Array.isArray(json.tlr.takeoff.runway));
    assert.ok(Array.isArray(json.tlr.landing.runway));
    assert.ok(+json.tlr.landing.distance_wet.factored_distance>0);
    assert.equal(json.tlr.landing.conditions.airport_icao,'ZGGG');
    assert.match(json.text.tlr_section,/LANDING DISTANCE - FLAPS/);
    const report=document.compose({params:{},general:{},origin:{icao_code:seed.dep},destination:{icao_code:seed.arr},
        alternate:{},atc:{},aircraft:{},fuel:{},times:{},weights:{},crew:{},navlog:[],alternate_navlog:[],
        extra:[],impacts:[],sigmets:[],tlrSection:parts.text});
    assert.ok(report.pages.every(p=>p.lines.length<=52 && p.lines.every(l=>l.length<=78)));
    assert.match(document.html(report),/TAKEOFF AND LANDING REPORT/);
    const pdf=await document.pdf(report).text();
    assert.match(pdf,/Runway Analysis/);
    assert.match(pdf,/ACARS RUNWAYS/);
    assert.match(pdf,/LANDING DISTANCE - FLAPS/);
    return parts;
}
async function run() {
    for(const [profile,weight] of [['B738/CFM56-7B26',65100],['A20N/LEAP-1A26/26E1',65100],
        ['B77W/GE90-115B',265000],['A332/Trent 772',170172]]) {
        const {report,summary,error}=call('calculate',{...takeoff,profile,weight});
        assert.ok(report,error);
        assert.match(report,/MESSAGES:\nPERFORMANCE ESTIMATES MAY BE INACCURATE/);
        const speeds=['V1','VR','V2'].map(v=>+report.match(new RegExp('\\b'+v+'\\s+(\\d+)'))[1]);
        assert.ok(speeds[0]>0 && speeds[0]<=speeds[1] && speeds[1]<=speeds[2]);
        assert.deepEqual([+summary.speeds_v1,+summary.speeds_vr,+summary.speeds_v2],speeds);
        console.log(profile,speeds);
    }
    assert.ok(call('calculate',{...takeoff,profile:'B738/CFM56-7B26',weight:0}).error);
    const parts=await ofp(plan);
    console.log('OFP takeoff + landing XML, preview and PDF OK',parts.text.length);
    const base={airport:'ZGGG',runway:'20R',profile:'BCS3/PW1521G-3',mass:'kg',distance:'ft',pressure:'inHg',
        wind:'140/02',temp:18,qnh:30,weight:49478,flaps:'5',brakes:'AUTO',reverse:'YES',additive:5,surface:'WET',lda:11811};
    const calculate=fields=>{
        const {report,summary,error}=call('landing/calculate',{...base,...fields});
        assert.ok(report,error);
        const numbers=[...report.matchAll(/(?:DISTANCE|MARGIN)\s+(-?\d+) (?:FT|M)\n/g)].map(m=>+m[1]);
        assert.equal(numbers.length,3);
        assert.deepEqual([+summary.actual,+summary.factored,+summary.margin],numbers);
        assert.equal(summary.unit,fields.distance || base.distance);
        assert.ok(numbers[0]>0 && numbers[1]>numbers[0]);
        return {report,actual:numbers[0],factored:numbers[1],margin:numbers[2]};
    };
    const ref=calculate({});
    assert.equal(ref.margin+ref.factored,11811);
    assert.match(ref.report,/VAPP\s+126\s+BRAKES\s+AUTO LOW/);
    assert.match(ref.report,/MESSAGES:\nPERFORMANCE ESTIMATES/);
    assert.ok(Math.abs(ref.actual-5539)<300);
    assert.ok(calculate({reverse:'NO'}).actual>ref.actual);
    assert.ok(calculate({surface:'DRY'}).actual<ref.actual);
    assert.ok(calculate({additive:10}).actual>ref.actual);
    assert.ok(calculate({wind:'200/10'}).actual<ref.actual);
    assert.ok(calculate({wind:'020/10'}).actual>ref.actual);
    assert.ok(calculate({brakes:'MAX MAN'}).actual<ref.actual);
    assert.ok(calculate({lda:2000}).margin<0);
    assert.match(calculate({lang:'zh'}).report,/PERFORMANCE ESTIMATES MAY BE INACCURATE\.\nFOR FLIGHT SIMULATION ONLY\./);
    assert.ok(call('landing/calculate',{...base,lda:16000}).error);
    assert.ok(call('landing/calculate',{...base,weight:66000}).error);
    assert.ok(call('landing/calculate',{...base,brakes:'INVALID'}).error);
    const metric=calculate({mass:'lb',distance:'m',pressure:'hPa',qnh:30*33.86388667,lda:11811*.3048,weight:49478/.45359237});
    assert.ok(Math.abs(metric.actual-ref.actual*.3048)<1);
    const models=call('landing/profiles').filter(p=>p.preferred);
    assert.ok(models.length>=40);
    assert.ok(models.some(p=>p.icao==='A332'));
    calculate({airport:'ZBAA',runway:'01',profile:'A332/Trent 772',weight:161188,flaps:'FULL',lda:''});
    for(const p of models){
        const source=fs.readFileSync('thirdparty/aerox-0.11/src/aerox/data/aircraft/yml/turbofan/'+p.icao.toLowerCase()+'.yml','utf8');
        const weight=Math.round((+source.match(/^oew: (\d+)/m)[1]+ +source.match(/^mlw: (\d+)/m)[1])/2);
        calculate({profile:p.id,flaps:p.flaps[0],weight,lda:''});
    }
    console.log('Landing profiles, conditions, validation and conversions OK',models.length);
}
run().catch(err=>{console.error(err);process.exitCode=1;});
