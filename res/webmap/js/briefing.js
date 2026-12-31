// Optional local data for both the main and diversion navlogs.
async function briefingRoute(positions) {
    const result = [];
    // Repeat the initial fix of each subsequent batch to preserve its inbound leg.
    for (let i=0; i<positions.length; i+=1023) {
        const batch = positions.slice(i,i+1024);
        try {
            const body = batch.map(w => [w.lat,w.lon,Number(w.navType)||0,
                String(w.name||'').replace(/[^A-Z0-9]/gi,'') || '-'].join(' ')).join('\n');
            const response = await fetch(apiBaseUrl()+'/briefing/route',{method:'POST',body});
            const rows = await response.json();
            if (!Array.isArray(rows) || rows.length!==batch.length) break;
            result.push(...rows.slice(i ? 1 : 0));
        } catch { break; }
        if (batch.length<1024) break;
    }
    return result;
}

function briefingCrossings(rows,legs) {
    const entries = [];
    for (let i=1;i<rows.length;i++) {
        for (const e of rows[i].entries || []) {
            const minutes = Math.round((legs[i-1].timeCum + legs[i].timeSec*e.fraction)/60);
            const hhmm = String(Math.floor(minutes/60)).padStart(2,'0')+String(minutes%60).padStart(2,'0');
            entries.push({...e,hhmm});
        }
    }
    return entries;
}

function briefingSpeeds(model,ci,up) {
    const k = model.kinematics;
    if (!k) return '';
    const bias = Math.max(-1,Math.min(1,ci/ciPolicy(model).nominal-1));
    const low = Math.min(250,up ? k.climb_to_fl150_ias : k.approach_ias);
    const high = Math.min(model.performance.vmoKt,(up?k.climb_to_fl240_ias:k.descent_to_fl100_ias)+8*bias);
    const mach = (up ? k.mach_climb_mach : k.descent_to_fl240_mach)*100;
    const speeds = up ? [low,high,mach] : [mach,high,low];
    return speeds.every(Number.isFinite) ? speeds.map(Math.round).join('/') : '';
}

const sigmetCache = {rows:[], next:0, updated:''};
async function supplementSigmets() {
    if (sigmetCache.next > Date.now()) return;
    sigmetCache.next = Date.now()+60000;
    try {
        for (let n=0;n<30;n++) {
            const resp = await fetch(apiBaseUrl()+'/sigmets',{cache:'no-store'});
            if (!resp.ok) return;
            const rows = await resp.json();
            if (Array.isArray(rows)) {
                const changed = JSON.stringify(rows)!==JSON.stringify(sigmetCache.rows);
                sigmetCache.rows = rows;
                sigmetCache.next = Date.now()+300000;
                sigmetCache.updated = new Date().toISOString().split('.')[0]+'Z';
                if (changed && _routeLocked) scheduleRayleighBriefAutoSave();
                return;
            }
            if (!rows?.pending) return;
            await new Promise(resolve=>setTimeout(resolve,500));
        }
    } catch { /* Keep unexpired reports on network failure. */ }
}

// Longitudes relative to the start of each leg also cover date-line crossings.
function intersectsSigmet(points,polygon) {
    if (!Array.isArray(polygon) || polygon.length<3 ||
        polygon.some(p=>!Number.isFinite(p?.lat)||!Number.isFinite(p.lon)||Math.abs(p.lat)>90)) return false;
    const side = (a,b,c)=>(b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x);
    const overlap = (a,b,c,d)=>Math.max(Math.min(a,b),Math.min(c,d)) <= Math.min(Math.max(a,b),Math.max(c,d));
    for (let i=1;i<points.length;i++) {
        const origin=points[i-1];
        const xy = p=>({x:(p.lon-origin.lon+540)%360-180,y:p.lat});
        const a=xy(origin), b=xy(points[i]);
        let inside=false, c=xy(polygon[polygon.length-1]);
        for (const corner of polygon) {
            const d=xy(corner);
            if (Math.abs(c.x-d.x)>180) { inside=false; break; }
            if ((c.y>a.y)!==(d.y>a.y) && 0<(d.x-c.x)*(a.y-c.y)/(d.y-c.y)+c.x) inside=!inside;
            if (overlap(a.x,b.x,c.x,d.x) && overlap(a.y,b.y,c.y,d.y) &&
                side(a,b,c)*side(a,b,d)<=0 && side(c,d,a)*side(c,d,b)<=0) return true;
            c=d;
        }
        if (inside) return true;
    }
    return false;
}

function routeSigmets(logs,start,end) {
    const codes = new Set(logs.flatMap(l=>l.firs));
    const rows=[], seen=new Set();
    for (const r of sigmetCache.rows) {
        const raw = String(r.rawSigmet||'').trim();
        if (!raw || seen.has(raw) || !(r.validTimeTo>start && r.validTimeFrom<=end) || /\bCNL\b/.test(raw)) continue;
        if (!codes.has(r.firId) && !logs.some(l=>intersectsSigmet(l.positions,r.coords))) continue;
        seen.add(raw);
        rows.push(r);
    }
    return rows;
}

function sigmetsXml(rows) {
    const xml = ['  <sigmets>'];
    const iso = ms => Number.isFinite(ms) ? new Date(ms).toISOString().split('.')[0]+'Z' : '';
    for (const r of rows) {
        const raw=String(r.rawSigmet).trim();
        const h = raw.match(/^(W[SCV])([A-Z]{2}\d{2})\s+(\w{4})\s+(\d{2})(\d{2})(\d{2})/);
        let issued = Date.parse(r.receiptTime);
        if (h) {
            const t = new Date(issued || r.validTimeFrom*1000);
            const times = [-1,0,1].map(m=>Date.UTC(t.getUTCFullYear(),t.getUTCMonth()+m,+h[4],+h[5],+h[6]));
            issued = times.sort((a,b)=>Math.abs(a-t)-Math.abs(b-t))[0];
        }
        const name = String(r.firName||'').replace(/^\w{4}\s+/,'');
        const fields = {type:h?.[1],loc:h?.[2],address:h?.[3]||r.icaoId,title:h?.[0],
            fir:r.firId,fir_name:name && !/\bFIR$/.test(name) ? name+' FIR' : name,id:r.seriesId,
            hazard:r.hazard,qualifier:r.qualifier,issued:iso(issued),
            start:iso(r.validTimeFrom*1000),end:iso(r.validTimeTo*1000),
            text:raw.slice(h?.[0].length||0).trim().replace(/\s+/g,' ')};
        xml.push('    <sigmet>');
        for (const [key,value] of Object.entries(fields)) xml.push(sbXmlEl('      ',key,value));
        xml.push('    </sigmet>');
    }
    return xml.concat('  </sigmets>').join('\n');
}

// Use only bundled vector tiles. The temporary map never changes the user's view.
async function briefingBasemap(ctx,path,width,height) {
    if (typeof maplibregl==='undefined' || !document.body) return null;
    const host = document.createElement('div');
    host.style.cssText = 'position:fixed;left:-10000px;top:0;pointer-events:none;width:'+width+'px;height:'+height+'px';
    document.body.appendChild(host);
    let map, timer;
    try {
        const style = {version:8,sources:{local:{type:'vector',minzoom:1,maxzoom:4,
            tiles:[mapBaseOrigin()+'/assets/tiles/{z}/{x}/{y}.pbf']}},layers:[
            {id:'land',type:'background',paint:{'background-color':'#f2f1e9'}},
            {id:'water',type:'fill',source:'local','source-layer':'water',paint:{'fill-color':'#cce3ee'}},
            {id:'border',type:'line',source:'local','source-layer':'boundary',paint:{'line-color':'#94a4ad','line-width':1}}
        ]};
        map = new maplibregl.Map({container:host,style,interactive:false,attributionControl:false,
            pixelRatio:1,canvasContextAttributes:{preserveDrawingBuffer:true},fadeDuration:0});
        const bounds = new maplibregl.LngLatBounds();
        for (const w of path) bounds.extend([w.lng,w.lat]);
        const ready = await new Promise(resolve=>{
            timer=setTimeout(()=>resolve(false),3000);
            map.once('error',()=>resolve(false));
            map.once('idle',()=>resolve(true));
            map.fitBounds(bounds,{padding:{top:100,left:104,right:104,bottom:76},maxZoom:9,duration:0});
        });
        if (!ready) return null;
        const center=map.getCenter(), scale=512*2**map.getZoom()/360;
        ctx.drawImage(map.getCanvas(),0,0,width,height);
        return {center,scale};
    } catch { return null; }
    finally { clearTimeout(timer); map?.remove(); host.remove(); }
}

// Shared by all PDF page headers, including landscape charts.
let briefingMarkPromise;
function briefingMark() {
    if (!briefingMarkPromise) {
        const mark=new Image();
        mark.src='css/logo-mark.png';
        briefingMarkPromise=mark.decode().then(()=>mark).catch(()=>{
            briefingMarkPromise=null;
            return null;
        });
    }
    return briefingMarkPromise;
}
