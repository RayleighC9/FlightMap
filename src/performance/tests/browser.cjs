// Run against the packaged resources with the native driver in place of X-Plane.
const fs=require('node:fs'),path=require('node:path'),http=require('node:http');
const {spawn,execFileSync}=require('node:child_process');
process.chdir(path.resolve(__dirname,'../../..'));
const root='FlightMap/res/webmap/';
const assets=['js/planSync.js','js/briefingDocument.js','css/planEditor.css','takeoff/takeoff.html','takeoff/takeoff.css','takeoff/takeoff.js'];
const fixture=String.raw`<!doctype html><html lang="zh-CN"><meta charset="utf-8">
<link rel="stylesheet" href="/css/planEditor.css">
<body class="route-locked" style="--accent-cyan:#00d4ff;--bg-input:#121a24;--text-primary:white">
<nav class="plan-tools"></nav><script src="/js/planSync.js"></script>
<script src="/js/briefingDocument.js"></script>
<script>
const currentLang='zh',routeCtx={dep:'ZBAD',arr:'ZGGG',depRwy:'17R',arrRwy:'20R'};
const _lastFuelPlan={tow:55584,lw:49478},_fuelModel={icao:'BCS3',engine:'PW1524G'};
const depWeather={metar:'ZBAD 300600Z 12008KT 9999 RA BKN009 15/12 Q1017'};
const arrWeather={metar:'ZGGG 300600Z 14002KT 9999 RA BKN009 18/12 Q1016'};
const roInputVal=()=> 'N203SB',normRwyDesignator=r=>r,apiBaseUrl=()=>'/api';
const sbXmlEl=(i,k,v)=>i+'<'+k+'>'+v+'</'+k+'>';
const done=body=>fetch('/done',{method:'POST',body});
const delay=()=>new Promise(resolve=>setTimeout(resolve,60));
async function wait(read,msg) {
    for(let i=0;i<100;i++){if(read())return;await delay();}
    throw Error(msg);
}
(async()=>{
    PlanSync.mountPerformance();
    const dialog=document.querySelector('dialog');
    if(location.hash==='#mobile')dialog.style.width='390px';
    for(const phase of ['takeoff','landing','landing']){
        const arrival=phase==='landing';
        document.getElementById(phase+'Button').click();
        const frame=document.querySelector('iframe'),get=id=>frame.contentDocument?.getElementById(id);
        await wait(()=>get('qnh')?.value && get('profile')?.value,'no weather or profiles');
        if(get('airport').value!==(arrival?'ZGGG':'ZBAD') || get('runway').value!==(arrival?'20R':'17R') ||
            +get('weight').value!==(arrival?49478:55584) || get('surface').value!=='WET')throw Error('seed mismatch');
        if(!!get('brakes')!==arrival || !!get('thrust')===arrival)throw Error('invalid configuration');
        if(frame.contentDocument.documentElement.scrollWidth>frame.clientWidth+1)throw Error('horizontal overflow');
        get('calculate').click();
        await wait(()=>get('out').textContent,'failed to calculate');
        const text=get('out').textContent;
        if(!text.includes(phase.toUpperCase()+' PERFORMANCE') || !text.includes('FOR FLIGHT SIMULATION ONLY.'))throw Error(text);
        if(arrival && !text.includes('FACTORED DISTANCE MARGIN'))throw Error('missing results');
        const visible=id=>get(id).getClientRects().length>0;
        if(!visible('summary') || visible('copy') || visible('out'))throw Error('invalid summary view');
        const labels=Array.from(get('summary').querySelectorAll('dt'),el=>el.textContent);
        if(labels.join(',')!==(arrival?'VREF,VAPP,MARGIN,FLAPS,BRAKES,ACTUAL,FACTORED':'V1,VR,V2,FLAPS,THRUST,SEL TEMP'))
            throw Error('unexpected summary '+labels);
        get('details').click();
        if(visible('summary') || !visible('copy') || !visible('out'))throw Error('invalid details view');
        get('details').click();
        if(!visible('summary') || visible('copy') || visible('out'))throw Error('failed to restore summary');
        document.querySelector('dialog button').click();
        await wait(()=>!document.querySelector('iframe'),'did not close dialog');
    }
    const p={dep:'ZBAD',arr:'ZGGG',runway:'17R',type:'BCS3',name:'A220-300',engine:'PW1524G',weight:55584,
        airline:'CSN',flightNo:'695',oew:37200,mtow:70896,mlw:61008,trip:6106,generated:1798620000,
        departure:1798632000,metar:depWeather.metar,arrival:{runway:'20R',weight:49478,metar:arrWeather.metar}};
    const parts=await RayleighBriefDocument.runwayAnalysis(p);
    const xml='<OFP><tlr><takeoff>'+parts.xml+'</takeoff><landing>'+parts.landingXml+
        '</landing></tlr><text><tlr_section>'+parts.text+'</tlr_section></text></OFP>';
    const doc=RayleighBriefDocument.parse(xml);
    const pages=RayleighBriefDocument.compose(doc).pages.filter(page=>page.title==='Runway Analysis');
    if(!doc.tlrSection.includes('LANDING DISTANCE - FLAPS 5') || pages.length<2)throw Error('missing analysis');
    done('OK '+(location.hash||window.innerWidth+'px')+', dialogs and '+pages.length+' runway pages');
})().catch(err=>done(String(err.stack||err)));
</script></body></html>`;
const server=http.createServer(async(req,res)=>{
    try {
        const url=req.url.slice(1);
        let body='';
        for await(const chunk of req)body+=chunk;
        if(url==='done'){
            res.end('ok');
            console.log(body);
            finish(body.startsWith('OK '));
        }else if(!url){
            res.setHeader('Content-Type','text/html;charset=utf-8');
            res.end(fixture);
        }else if(assets.includes(url)){
            res.setHeader('Content-Type',({'js':'text/javascript','css':'text/css','html':'text/html'})[url.split('.').pop()]+';charset=utf-8');
            const data=fs.readFileSync(root+url,'utf8');
            res.end(url==='js/planSync.js'?data.replace('return {init,schedule','return {mountPerformance,init,schedule'):data);
        }else if(/^api\/(takeoff|landing)\/(airport|weather|profiles|calculate|analysis|convert)$/.test(url)){
            const action=url.replace(/^api\/(takeoff\/)?/,'');
            const fields=Array.from(new URLSearchParams(body),([k,v])=>k+'='+v);
            res.setHeader('Content-Type','application/json');
            res.end(execFileSync('build_vs/perf-tests/Driver.exe',['FlightMap/res/webmap',action,...fields]));
        }else{res.writeHead(404);res.end();}
    }catch(err){console.error(err);res.writeHead(500);res.end();}
});
let browser;
const timeout=setTimeout(()=>{console.error('Browser timeout');finish(false);},25000);
function finish(ok){
    clearTimeout(timeout);process.exitCode=ok?0:1;
    if(browser)browser.kill();
    server.close();
}
server.listen(0,'127.0.0.1',()=>{
    const edge=process.env.EDGE || 'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe';
    browser=spawn(edge,['--headless','--disable-gpu','--disable-background-networking','--no-first-run',
        '--no-default-browser-check','--window-size='+(process.argv[2]||'1380,850'),
        '--user-data-dir='+path.resolve('build_vs/perf-tests/edge-'+process.pid),
        'http://127.0.0.1:'+server.address().port+'/'+(process.argv[2]?'#mobile':'')],{windowsHide:true,stdio:['ignore','ignore','inherit']});
    browser.on('error',err=>{console.error(err);finish(false);});
});
