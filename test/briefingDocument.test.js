// node test/briefingDocument.test.js
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const doc = vm.runInNewContext(fs.readFileSync(path.join(__dirname,
    '../res/webmap/js/briefingDocument.js'),'utf8')+'\nRayleighBriefDocument',{Blob});
const sample = require('../simbrief/simbrief_1364638.json');

// The XML uses seconds. The corresponding JSON uses ISO dates and hh:mm:ss.
function seconds(s) {
    const [h,m,t]=s.replace(/^[+-]/,'').split(':').map(Number);
    return (s.startsWith('-')?-1:1)*(3600*h+60*m+t);
}
const times=Object.fromEntries(Object.entries(sample.times).map(([key,s])=>[key,
    s.includes('T')?Date.parse(s)/1000:seconds(s)/(key.endsWith('timezone')?3600:1)]));
const fix=f=>({...f,time_leg:seconds(f.time_leg),time_total:seconds(f.time_total)});
const data={...sample,params:{...sample.params,time_generated:Date.parse(sample.params.time_generated)/1000},
    times, navlog:sample.navlog.map(fix),alternate_navlog:sample.alternate_navlog[0].map(fix),
    alternate:{...sample.alternate[0],ete:seconds(sample.alternate[0].ete)},
    impacts:[],extra:sample.fuel_extra.bucket.map(b=>({...b,required:b.required?'1':'',time:seconds(b.time)}))};

async function run(){
    const report=doc.compose(data);
    const html=doc.html(report);
    assert.match(html,/23DEC2026/);
    assert.match(html,/CI 40/);
    assert.match(html,/TRIP\s+ZGGG\s+4612\s+0159/);
    assert.match(html,/BLOCK FUEL\s+ZSPD\s+7927/);
    assert.match(html,/0630Z \/ 1430L/);
    assert.match(html,/FIR ENTRY\s+ZGZU/);
    assert.match(html,/ALTERNATE FLIGHT LOG/);
    assert.match(html,/FPL-MU591/);
    assert.match(html,/SIGMET/);
    assert.doesNotMatch(html,/NaN|Infinity|undefined|simbrief\.com/);
    assert(report.pages.filter(p=>p.title==='Flight log').length>1);
    const escaped=doc.html(doc.compose({...data,crew:{cpt:'张三 <script> & "B"'},
        general:{...data.general,route:'A'.repeat(500)}}));
    assert.match(escaped,/张三 &lt;script&gt; &amp;/);
    const long=doc.compose({...data,navlog:Array.from({length:300},()=>data.navlog[0])});
    assert(long.pages.every(page=>page.lines.length<=52 && page.lines.every(l=>l.length<=78)));
    const partial=doc.compose({...data,alternate:{},times:{},navlog:[],alternate_navlog:[],sigmets:[]});
    assert.match(doc.html(partial),/ROUTE ONLY/);
    assert.doesNotMatch(doc.html(partial),/NaN|undefined|Infinity/);
    const bytes=Buffer.from(await doc.pdf(report).arrayBuffer());
    const str=bytes.toString('latin1');
    assert(str.startsWith('%PDF-1.4\n%RayleighBrief ZSPDZGGG 197883020\n'));
    const start=Number(str.match(/startxref\n(\d+)\n%%EOF\n$/)[1]);
    const entries=str.slice(start).split('\n');
    assert.equal(entries[0],'xref');
    const count=Number(entries[1].split(' ')[1]);
    for(let i=1;i<count;i++) {
        const at=Number(entries[i+2].slice(0,10));
        assert(str.startsWith(i+' 0 obj\n',at));
    }
    assert.equal((str.match(/\/Type \/Page /g)||[]).length,report.pages.length);
    assert.match(str,/\/PageMode \/UseOutlines/);
    assert(!str.includes('/Title (Maps)'));
    assert.equal((str.match(/\/Title \(Flight Log\)/g)||[]).length,1);
    // The logo is one shared object, even for a report with a landscape chart.
    const mark={width:240,height:240,jpeg:new Blob(['mark-fixture'])};
    const chart={width:1280,height:800,title:'Route',jpeg:new Blob(['chart-fixture'])};
    const branded=await doc.pdf(report,[chart],mark).text();
    assert.equal(branded.split('mark-fixture').length-1,1);
    const markId=branded.match(/(\d+) 0 obj\n<< \/Type \/XObject \/Subtype \/Image \/Width 240 /)[1];
    assert.equal(branded.split('/I'+markId+' Do Q').length-1,report.pages.length+1);
    assert(!branded.includes('(RayleighBrief) Tj'));
    const titles=['Route','SIG WX','UAD 1 of 3','UAD 2 of 3','UAD 3 of 3','Vertical Profile'];
    const full=await doc.pdf(report,titles.map(title=>({...chart,title}))).text();
    const objects=new Map([...full.matchAll(/^(\d+) 0 obj\n(.*?)\nendobj$/gms)].map(m=>[+m[1],m[2]]));
    const pages=[...objects].filter(([,s])=>s.startsWith('<< /Type /Page ')).map(([id])=>id);
    const root=[...objects].find(([,s])=>s.startsWith('<< /Type /Outlines'))[0];
    const ref=(body,key)=>Number(body.match(new RegExp('/'+key+' (\\d+) 0 R'))?.[1]||0);
    const visited=new Set();
    function readBranch(parent) {
        const body=objects.get(parent), start=visited.size, list=[];
        let prev=0;
        for(let id=ref(body,'First');id;id=ref(objects.get(id),'Next')) {
            assert(!visited.has(id));
            visited.add(id);
            const item=objects.get(id);
            assert.equal(ref(item,'Parent'),parent);
            assert.equal(ref(item,'Prev'),prev);
            const title=item.match(/\/Title \(([^)]+)\)/)[1];
            const page=pages.indexOf(+item.match(/\/Dest \[(\d+) 0 R/)[1]);
            assert(page>=0);
            list.push({title,page,children:readBranch(id),item});
            prev=id;
        }
        assert.equal(prev,ref(body,'Last'));
        assert.equal(visited.size-start,Number(body.match(/\/Count (\d+)/)?.[1]||0));
        return list;
    }
    const tree=readBranch(root);
    assert.equal(tree[0].title,'OFP');
    assert.equal(tree[0].children.find(n=>n.title==='Flight Log').page,report.pages.findIndex(p=>p.title==='Flight log'));
    const maps=tree.find(n=>n.title==='Maps');
    assert.deepEqual(maps.children.map(n=>n.title),['Route','SIG WX','UAD 1 of 3','UAD 2 of 3','UAD 3 of 3','Vertical profile']);
    assert.deepEqual(maps.children.map(n=>n.page),titles.map((_,i)=>report.pages.length+i));
    assert.equal(tree.at(-1).title,'End of Document');
    assert.equal(tree.at(-1).page,pages.length-1);
    for(const title of ['Additional Info','Runways and Transitions']) {
        const dest=tree.find(n=>n.title===title);
        assert.equal(report.pages[dest.page].title,'ATC flight plan');
        assert.match(dest.item,/\/XYZ null \d+ null/);
    }
    console.log('Passed document pagination, PDF offsets, logo, outline hierarchy and destination checks.');
}
run().catch(e=>{console.error(e);process.exitCode=1;});
