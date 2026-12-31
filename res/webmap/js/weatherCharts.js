// Local OFP charts. Keep one projection for the base map, weather grids and both routes.
const BriefingWeather = (()=>{
    const W=1280,H=800,rad=Math.PI/180,blue='#0062a4',orange='#ae4c13',ink='#172f46';
    const levels=[5000,10000,14000,18000,24000,30000,34000,39000,45000,52000];
    const upper=[240,300,340,390,450];
    const clamp=(x,a,b)=>Math.min(b,Math.max(a,x));
    const fl=ft=>'FL'+String(Math.round(ft/100)).padStart(3,'0');
    const wrap=lon=>lon-360*Math.floor((lon+180)/360);
    const merc=lat=>Math.asinh(Math.tan(clamp(lat,-85.0511,85.0511)*rad))/rad;
    const columns=144, rows=80, nx=16,ny=10;
    const cellW=W/columns,cellH=680/rows;
    const windPoint=i=>[40+i%nx*80,106+Math.floor(i/nx)*67];
    const cellPoint=i=>[(i%columns+.5)*cellW,60+(Math.floor(i/columns)+.5)*cellH];

    function selectLevels(main) {
        const chart=main.chart||[];
        const toc=main.positions.find(w=>w.type==='toc')?.cumNm;
        const tod=main.positions.find(w=>w.type==='tod')?.cumNm;
        let sum=0,length=0;
        // Integrate the planned climb steps over the cruise portion only.
        if(tod>toc) for(let i=1;i<chart.length;i++) {
            const [d0,a]=chart[i-1], [d1,b]=chart[i];
            const l=Math.max(toc,d0),r=Math.min(tod,d1);
            if(r<=l) continue;
            sum+=(r-l)*(a+(b-a)*((l+r)/2-d0)/(d1-d0));
            length+=r-l;
        }
        const cruise=Math.round(length ? sum/length : Math.max(0,...chart.map(p=>p[1]),...main.positions.map(w=>w.altFt||0)));
        let mid=levels.reduce((j,h,i)=>Math.abs(h-cruise)<Math.abs(levels[j]-cruise)?i:j,0);
        mid=clamp(mid,1,levels.length-2);
        return {cruise,feet:levels.slice(mid-1,mid+2)};
    }

    function projection(path,base) {
        const xs=path.map(p=>p.lng),ys=path.map(p=>merc(p.lat));
        const mid=a=>(Math.min(...a)+Math.max(...a))/2;
        const center=base?base.center.lng+360*Math.round((mid(xs)-base.center.lng)/360):mid(xs);
        const north=base?merc(base.center.lat):mid(ys);
        const scale=base?.scale||Math.min(1060/Math.max(.01,Math.max(...xs)-Math.min(...xs)),
            584/Math.max(.01,Math.max(...ys)-Math.min(...ys)));
        return {center,scale,
            xy:(lng,lat)=>[640+(lng-center)*scale,400+(north-merc(lat))*scale],
            geo:(x,y)=>[Math.atan(Math.sinh((north+(400-y)/scale)*rad))/rad,wrap(center+(x-640)/scale)]
        };
    }

    function profilePath(route) {
        const total=route[route.length-1].cumNm, points=[];
        let j=1;
        for(let i=0;i<=180;i++) {
            const nm=total*i/180;
            while(j<route.length-1 && nm>route[j].cumNm) j++;
            const a=route[j-1],b=route[j], t=clamp((nm-a.cumNm)/(b.cumNm-a.cumNm||1),0,1);
            points.push([a.lat+(b.lat-a.lat)*t,wrap(a.lon+wrap(b.lon-a.lon)*t)]);
        }
        return points;
    }

    async function sample(view,route,plan) {
        if(!(plan.cruise>0)) return {};
        const request=[[plan.cruise,...plan.feet].join(' ')];
        const add=(tag,[lat,lon])=>request.push(tag+' '+lat.toFixed(5)+' '+lon.toFixed(5));
        for(let i=0;i<nx*ny;i++) add('W',view.geo(...windPoint(i)));
        for(const p of profilePath(route)) add('P',p);
        for(let i=0;i<rows*columns;i++) add('H',view.geo(...cellPoint(i)));
        const controller=new AbortController(),timer=setTimeout(()=>controller.abort(),10000);
        try {
            const res=await fetch(apiBaseUrl()+'/briefing/weather',{method:'POST',body:request.join('\n'),signal:controller.signal});
            return res.ok ? await res.json() : {};
        } catch { return {}; }
        finally {clearTimeout(timer);}
    }

    function makeCanvas(height=H) {
        const canvas=document.createElement('canvas');
        canvas.width=W;canvas.height=height;
        const c=canvas.getContext('2d');
        c.fillStyle='#f5f8fa';c.fillRect(0,0,W,H);
        c.lineJoin='round';c.lineCap='round';
        return c;
    }
    function line(c,points,color,width=1,dash=[]) {
        c.strokeStyle=color;c.lineWidth=width;c.setLineDash(dash);
        c.beginPath();
        points.forEach(([x,y],i)=>i?c.lineTo(x,y):c.moveTo(x,y));
        c.stroke();c.setLineDash([]);
    }
    function label(c,text,x,y,color=ink,size=15,bold=false,align='left') {
        c.font=(bold?'bold ':'')+size+'px Arial, sans-serif';
        c.textAlign=align;
        c.strokeStyle='rgba(250,252,253,.94)';c.lineWidth=4;
        c.strokeText(text,x,y);
        c.fillStyle=color;c.fillText(text,x,y);
    }
    // The common PDF page header already identifies the flight and carries the logo.
    const mapTop=54, mapBottom=742, rowHeight=29;
    function validTime(stamp) {
        const m=/^(\d{4})-(\d\d)-(\d\d)-(\d\d)\.(\d\d)$/.exec(stamp);
        if(!m)return '';
        const month='JAN FEB MAR APR MAY JUN JUL AUG SEP OCT NOV DEC'.split(' ')[+m[2]-1];
        return month?'VALID '+m[4]+(m[5]==='00'?'':m[5])+' UTC ON '+m[3]+'.'+month+'.'+m[1]:'';
    }
    function chartFrame(c,info,details) {
        const bottom=mapBottom+(details?2:1)*rowHeight;
        c.fillStyle='white';c.fillRect(0,mapBottom,W,bottom-mapBottom);
        c.fillStyle=ink;c.textAlign='left';c.font='bold 17px "Courier New", monospace';
        if(details) {
            line(c,[[0,mapBottom],[W,mapBottom]],ink,1.5);
            c.fillText(details,10,mapBottom+20,W-20);
        }
        line(c,[[0,bottom-rowHeight],[W,bottom-rowHeight]],ink,1.5);
        c.fillText('Flight: '+(info.flight||'–'),82,bottom-9,280);
        c.fillText('Dep / Dest: '+info.dep+' / '+info.arr,406,bottom-9,780);
        c.strokeStyle=ink;c.lineWidth=2;c.strokeRect(1,mapTop+1,W-2,bottom-mapTop-2);
    }

    function graticule(c,view) {
        const {center,scale,xy,geo}=view;
        const step=[.01,.02,.05,.1,.2,.5,1,2,5,10,15,30,45,90].find(v=>v*scale>=104)||90;
        const tag=(x,y,value,positive,negative)=>{
            const text=Math.abs(value).toFixed(step<.1?2:1)+(value<0?negative:positive);
            const width=text.length*8+6;
            c.fillStyle='rgba(44,59,72,.72)';c.fillRect(x,y,width,17);
            c.fillStyle='white';c.fillText(text,x+3,y+13);
        };
        c.font='13px "Courier New", monospace';c.textAlign='left';
        const west=center-W/(2*scale),east=center+W/(2*scale);
        for(let i=Math.ceil(west/step);i<=Math.floor(east/step);i++) {
            const lon=i*step,x=xy(lon,0)[0];
            line(c,[[x,mapTop],[x,mapBottom]],'#7c909c',.8,[5,5]);
            if(x>68&&x<W-70)tag(x+2,mapTop+2,wrap(lon),'E','W');
        }
        const south=geo(0,mapBottom)[0],north=geo(0,mapTop)[0];
        for(let i=Math.ceil(south/step);i<=Math.floor(north/step);i++) {
            const lat=i*step,y=xy(center,lat)[1];
            line(c,[[0,y],[W,y]],'#7c909c',.8,[5,5]);
            if(y>mapTop+24&&y<mapBottom-20)tag(2,y+2,lat,'N','S');
        }
    }

    function fixLabel(c,text,x,y,alternate=false) {
        c.font='bold 14px "Courier New", monospace';c.textAlign='center';
        const width=String(text).length*8.5+8;
        c.fillStyle=alternate?'#ffe27b':'#bee8f7';
        c.fillRect(x-width/2,y-14,width,18);
        c.strokeStyle=ink;c.lineWidth=1;c.strokeRect(x-width/2,y-14,width,18);
        c.fillStyle=ink;c.fillText(text,x,y);
    }

    function drawRoute(c,logs,path,view,compact) {
        let offset=0;
        const pixels=path.map(w=>view.xy(w.lng,w.lat));
        for (const log of logs) {
            const track=pixels.slice(offset,offset+log.positions.length);
            line(c,track,'white',compact?6:8);
            line(c,track,offset?orange:blue,compact?3:4,offset?[9,6]:[]);
            offset+=track.length;
        }
        const labels=[],n=logs[0].positions.length;
        const key=i=>i===0 || i===n-1 || i===path.length-1;
        for(const i of path.map((_,i)=>i).sort((a,b)=>Number(key(b))-Number(key(a)))) {
            const w=path[i],[x,y]=pixels[i],color=i<n?blue:orange;
            if(w.type!=='wp'||i===n)continue;
            const size=key(i)?9:6;
            c.fillStyle=color;c.fillRect(x-size/2,y-size/2,size,size);
            if(!key(i))continue;
            const left=clamp(x+9,8,W-92);
            const dy=[-10,24,-34,48].find(o=>y+o>72&&y+o<736&&labels.every(p=>Math.abs(p.x-left)>87||Math.abs(p.y-y-o)>21));
            if(dy!==undefined) {
                fixLabel(c,w.name,left+21,y+dy,i>=n);
                labels.push({x:left,y:y+dy});
            }
        }
    }

    // Meteorological convention: staff points toward the wind source, in true degrees.
    function barb(c,x,y,[dir,kt,temp],small=false) {
        const color=kt>=100?'#803058':'#19384b';
        c.save();c.translate(x,y);c.rotate(dir*rad);
        if(small)c.scale(.85,.85);
        let speed=5*Math.round(kt/5),dy=-17;
        if(!speed) {
            c.beginPath();c.arc(0,0,4,0,2*Math.PI);c.strokeStyle=color;c.lineWidth=1.6;c.stroke();
        } else {
            line(c,[[0,11],[0,dy]],color,1.9);
            while(speed>=50) {
                c.fillStyle=color;c.beginPath();c.moveTo(0,dy);c.lineTo(12,dy-4);c.lineTo(0,dy+6);c.fill();
                dy+=7;speed-=50;
            }
            if(speed===5 && dy===-17)dy+=4;
            while(speed>0) {
                line(c,[[0,dy],speed>=10?[11,dy-4]:[6,dy-2]],color,1.8);
                dy+=4;speed-=10;
            }
        }
        c.restore();
        label(c,(temp>0?'+':'')+temp,x+15,y+15,'#883328',small?12:14,true);
    }

    // Keep labels clear of the route. Wind barbs use the full grid.
    function nearLine(points,x,y,rx,ry) {
        for(let i=1;i<points.length;i++) {
            const a=points[i-1],b=points[i];
            if(Math.max(a[0],b[0])<x-rx||Math.min(a[0],b[0])>x+rx||
                Math.max(a[1],b[1])<y-ry||Math.min(a[1],b[1])>y+ry)continue;
            const dx=(b[0]-a[0])/rx,dy=(b[1]-a[1])/ry;
            const u=(x-a[0])/rx,v=(y-a[1])/ry;
            const t=clamp((dx*u+dy*v)/(dx*dx+dy*dy||1),0,1);
            if(Math.hypot(u-dx*t,v-dy*t)<1)return true;
        }
        return false;
    }

    function polygons(c,reports,view) {
        let count=0;
        for(const r of reports) {
            if(!Array.isArray(r.coords)||r.coords.length<3||
                !r.coords.every(p=>Number.isFinite(p?.lat)&&Number.isFinite(p.lon)&&Math.abs(p.lat)<=90))continue;
            let prev=view.center;
            const points=r.coords.map(p=>{
                prev+=wrap(p.lon-prev);
                return view.xy(prev,p.lat);
            });
            const xs=points.map(p=>p[0]),ys=points.map(p=>p[1]);
            if(Math.max(...xs)<0||Math.min(...xs)>W||Math.max(...ys)<54||Math.min(...ys)>742)continue;
            const color='#af1244';
            line(c,[...points,points[0]],color,2.8,[9,5]);
            c.fillStyle='rgba(185,19,72,.12)';c.fill();
            const title=['SIGMET',r.firId,r.seriesId,r.hazard].filter(Boolean).join(' ');
            label(c,title,clamp((Math.max(...xs)+Math.min(...xs))/2,135,W-135),
                clamp(Math.min(...ys)+20,76,723),color,16,true,'center');
            count++;
        }
        return count;
    }

    function hazards(c,wx,track) {
        const cells=wx.hazards||[];
        const cloud=[];
        cells.forEach(([edr,cover,lo,hi],i)=>{
            const [x,y]=cellPoint(i);
            const left=Math.round(x-cellW/2),top=Math.round(y-cellH/2);
            const width=Math.round(x+cellW/2)-left,height=Math.round(y+cellH/2)-top;
            const color=edr>=.45?'#bd2f67':edr>=.20?'#ed8826':edr>.10?'#f1d25a':null;
            if(color) {
                c.fillStyle=color;c.globalAlpha=.51;
                c.fillRect(left,top,width,height);c.globalAlpha=1;
            }
            if(cover>0) {
                c.fillStyle='rgba(70,48,157,.16)';
                c.fillRect(left,top,width,height);
                c.fillStyle='#56358e';c.beginPath();c.arc(x,y,1+cover*1.5,0,2*Math.PI);c.fill();
                const l=x-cellW/2,r=x+cellW/2,t=y-cellH/2,b=y+cellH/2;
                for(const [n,a,z] of [[i-columns,[l,t],[r,t]],[i+columns,[l,b],[r,b]],
                    [i-1,[l,t],[l,b]],[i+1,[r,t],[r,b]]]) {
                    if(!(cells[n]?.[1]>0))line(c,[a,z],'#6444a0',1.3);
                }
                if(hi>lo)cloud.push({x,y,lo,hi,cover});
            }
        });
        const labels=[];
        for(const p of cloud.sort((a,b)=>b.cover-a.cover)) {
            const {x,y,lo,hi}=p;
            if(labels.some(q=>Math.hypot((q.x-x)/210,(q.y-y)/110)<1)||x<65||x>W-65||y<85||y>722||
                nearLine(track,x,y,65,26))continue;
            label(c,'CB '+fl(lo).slice(2)+'–'+fl(hi).slice(2),x,y,'#462578',14,true,'center');
            labels.push(p);
        }
    }

    // Trace estimated jet axes through upper-level wind maxima.
    function jets(c,grid) {
        const paths=[];
        for(let k=0;k<upper.length;k++)for(const vertical of [false,true]) {
            const at=(a,b)=>grid[vertical?b+nx*a:a+nx*b]?.[k+3];
            let active=[];
            for(let a=0;a<(vertical?ny:nx);a++) {
                const next=[];
                for(let b=1;b<(vertical?nx:ny)-1;b++) {
                    const w=at(a,b),l=at(a,b-1),r=at(a,b+1);
                    if(!w||!l||!r||w[1]<80||w[1]<=l[1]||w[1]<r[1]||
                        (Math.abs(Math.sin(w[0]*rad))<.707)!==vertical)continue;
                    const index=vertical?b+nx*a:a+nx*b;
                    if(grid[index].slice(3).some(other=>other && other[1]>w[1]+5))continue;
                    // A quadratic fit gives the cross-flow maximum between grid points.
                    const xy=windPoint(index);
                    xy[vertical?0:1]+=(vertical?80:67)*.5*(l[1]-r[1])/(l[1]-2*w[1]+r[1]);
                    const point={xy,b,w};
                    const prev=active.find(p=>Math.abs(p.last.b-b)<=1&&Math.abs(wrap(w[0]-p.last.w[0]))<40);
                    const path=prev||{points:[],peak:point,level:upper[k]};
                    if(!prev)paths.push(path);
                    else active.splice(active.indexOf(prev),1);
                    path.last=point;path.points.push(point);next.push(path);
                    if(w[1]>path.peak.w[1])path.peak=point;
                }
                active=next;
            }
        }
        const used=[];
        for(const path of paths.filter(p=>p.points.length>=3).sort((a,b)=>b.peak.w[1]-a.peak.w[1])) {
            const pts=path.points.map(p=>p.xy);
            if(pts.some(([x,y])=>used.some(([u,v])=>Math.hypot(x-u,y-v)<150)))continue;
            const [x,y]=path.peak.xy,[dir,kt]=path.peak.w;
            const color='#046457';
            line(c,pts,'white',6);line(c,pts,color,3);
            c.save();c.translate(x,y);c.rotate((dir+180)*rad);
            c.fillStyle=color;c.beginPath();c.moveTo(0,-12);c.lineTo(-8,9);c.lineTo(8,9);c.fill();c.restore();
            label(c,kt+' kt  FL'+path.level,clamp(x,75,W-75),y-16,color,14,true,'center');
            used.push(...pts);
        }
        return used.length>0;
    }

    function profileFixes(c,route,points,x,y) {
        const occupied=[];
        for(const w of route.filter(p=>p.type==='toc'||p.type==='tod')) {
            const left=w.type==='toc',px=clamp(x(w.cumNm),left?196:80,left?1200:1084),py=y(w.altFt)-14;
            fixLabel(c,w.type.toUpperCase(),px+(left?-24:24),py);
            occupied.push({x:px+(left?-48:48),y:py,half:48});
        }
        // Give the airports priority over closely spaced procedure fixes.
        const last=route.length-1;
        for(const i of [0,last,...route.slice(1,last).map((_,j)=>j+1)]) {
            const w=route[i];
            if(w.type!=='wp'||!w.name||!Number.isFinite(w.altFt))continue;
            const px=x(w.cumNm),py=y(w.altFt),airport=i===0||i===last;
            const half=Math.max(22,w.name.length*5);
            const center=clamp(px,68+half,1212-half);
            const spots=[[center,py-12],[center,py+24],[px+half+9,py+5],[px-half-9,py+5]];
            const spot=spots.find(([tx,ty])=>tx-half>=68&&tx+half<=1212&&ty>=95&&ty<=666&&
                (airport||!nearLine(points,tx,ty-5,half+3,12))&&
                occupied.every(p=>Math.abs(p.x-tx)>p.half+half+5||Math.abs(p.y-ty)>18));
            if(!spot)continue;
            const [tx,ty]=spot;
            c.fillStyle='#ffdb44';c.fillRect(px-3,py-3,6,6);
            c.strokeStyle=ink;c.lineWidth=1;c.strokeRect(px-3,py-3,6,6);
            fixLabel(c,w.name,tx,ty);
            occupied.push({x:tx,y:ty,half});
        }
    }

    function profile(c,main,wx) {
        const route=main.positions,total=route[route.length-1].cumNm;
        const heights=wx.heights||[],terrain=heights.some(h=>Number.isFinite(h[0]));
        const trop=heights.length>1&&heights.every(h=>h[1]>0);
        const ceiling=Math.max(15000,...main.chart.map(p=>p[1]+4000),...main.rows.map(r=>r.mora||0),
            ...heights.map(h=>(h[1]||0)+1500));
        const top=Math.ceil(ceiling/5000)*5000;
        const x=d=>76+1128*d/total,y=ft=>672-562*ft/top;
        const pt=i=>x(i*total/(heights.length-1));
        label(c,'FL',30,90,ink,14,true);label(c,'hPa',1224,90,ink,14,true);
        for(let ft=0;ft<=top;ft+=5000) {
            line(c,[[76,y(ft)],[1204,y(ft)]],'#c6d5df');
            label(c,fl(ft).slice(2),58,y(ft)+5,ink,14,false,'right');
            const m=ft*.3048;
            const pressure=m<=11000?1013.25*(1-.0065*m/288.15)**5.25588:226.32*Math.exp(-(m-11000)/6341.6);
            label(c,Math.round(pressure),1224,y(ft)+5,ink,14);
        }
        for(let i=0;i<=10;i++) {
            const d=total*i/10;
            line(c,[[x(d),110],[x(d),672]],'#dae4ea');
            label(c,Math.round(d),x(d),696,ink,15,false,'center');
        }
        const points=main.chart.map(([d,ft])=>[x(d),y(ft)]);
        const hasWinds=wx.profile?.some(w=>w.some(Boolean));
        if(hasWinds) for(let i=5;i<wx.profile.length;i+=10) {
            wx.profile[i].forEach((w,j)=>{
                const ft=(j+1)*5000;
                if(!w||ft>=top||ft<=(heights[i]?.[0]||0)+500) return;
                barb(c,pt(i),y(ft),w,true);
            });
        }
        if(terrain) {
            const gradient=c.createLinearGradient(0,y(0),0,y(18000));
            gradient.addColorStop(0,'#52956a');gradient.addColorStop(.35,'#99b96b');
            gradient.addColorStop(.65,'#d9bb75');gradient.addColorStop(1,'#a5764b');
            c.fillStyle=gradient;
            for(let i=1;i<heights.length;i++) {
                const a=heights[i-1][0],b=heights[i][0];
                if(!Number.isFinite(a)||!Number.isFinite(b))continue;
                c.beginPath();c.moveTo(pt(i-1),y(0));c.lineTo(pt(i-1),y(Math.max(0,a)));
                c.lineTo(pt(i),y(Math.max(0,b)));c.lineTo(pt(i),y(0));c.fill();
            }
        }
        if(trop)line(c,heights.map((h,i)=>[pt(i),y(h[1])]),'#5260a0',2.6,[9,5]);
        for(let i=1;i<route.length;i++) {
            const mora=main.rows[i]?.mora;
            if(mora)line(c,[[x(route[i-1].cumNm),y(mora)],[x(route[i].cumNm),y(mora)]],orange,2.6);
        }
        line(c,points,'white',7);line(c,points,'#b12843',4);
        profileFixes(c,route,points,x,y);
        label(c,'NM',1224,696,ink,14,true);
    }

    async function publish(logs,routeKey,current,localOnly=false,reports=[],info={}) {
        if(typeof document.createElement!=='function'||logs[0].positions.length<2)return [];
        const images=[],main=logs[0],route=main.positions,last=route[route.length-1],path=[];
        for(const log of logs)for(const w of log.positions) {
            const prev=path.length?path[path.length-1].lng:w.lon;
            path.push({...w,lng:prev+wrap(w.lon-prev)});
        }
        const baseCanvas=makeCanvas();
        const base=await briefingBasemap(baseCanvas,path,W,H);
        const view=projection(path,base),plan=selectLevels(main);
        if(!current())return [];
        const wx=await sample(view,route,plan).catch(()=>({}));
        const flight={flight:info.flight,dep:info.dep||routeKey.slice(0,4),arr:info.arr||routeKey.slice(4)};
        const valid=validTime(wx.stamp);
        async function add(name,suffix,details,draw,level='') {
            if(!current())return;
            try {
                const c=makeCanvas(mapBottom-mapTop+(details?2:1)*rowHeight);
                c.translate(0,-mapTop);
                if(suffix!=='PROFILE')c.drawImage(baseCanvas.canvas,0,0);
                if(draw(c)===false)return;
                chartFrame(c,flight,details);
                const blob=await new Promise(resolve=>c.canvas.toBlob(resolve,'image/png'));
                if(!blob||!current())return;
                const link=routeKey+'_'+suffix+'.png';
                const saved=localOnly||(await fetch(apiBaseUrl()+'/rayleighbrief/images/'+link,{method:'POST',body:blob})).ok;
                if(saved)images.push({name,link,blob,level});
            } catch(e) {console.warn('OFP chart unavailable',name,e);}
        }
        const mapRoute=(c,compact)=>{
            graticule(c,view);
            drawRoute(c,logs,path,view,compact);
        };
        await add('Route','ROUTE','',c=>mapRoute(c,false));
        const track=path.map(w=>view.xy(w.lng,w.lat));
        if(wx.stamp||reports.length) {
            const details=['SIG WX (LOCAL)',valid,wx.turbHpa?'EDR '+wx.turbHpa+' hPa':'',
                wx.cbAvailable?'CB BASE/TOP (100 FT)':''].filter(Boolean).join('    ');
            await add('SIG WX','WEATHER',details,c=>{
                hazards(c,wx,track);
                const jet=jets(c,wx.wind||[]);
                const count=polygons(c,reports,view);
                if(!count&&!wx.turbHpa&&!wx.cbAvailable&&!jet)return false;
                mapRoute(c,true);
            });
        }
        for(const [i,ft] of plan.feet.entries()) {
            if(!wx.wind?.some(row=>row[i]))continue;
            const details=['UAD',valid,'FL '+fl(ft).slice(2)].filter(Boolean).join('     ');
            await add('UAD '+(i+1)+' of 3','WINDS'+String(ft).padStart(5,'0'),details,c=>{
                graticule(c,view);
                wx.wind.forEach((row,j)=>{
                    const [x,y]=windPoint(j);
                    if(row[i])barb(c,x,y,row[i]);
                });
                drawRoute(c,logs,path,view,true);
            },fl(ft));
        }
        if(main.chart?.length&&last.cumNm>0) {
            const details=['Profile',valid].filter(Boolean).join('     ');
            await add('Vertical Profile','PROFILE',details,c=>profile(c,main,wx));
        }
        return images;
    }
    return {publish,selectLevels,profilePath,projection,polygons};
})();

async function publishBriefingCharts(...args) {
    try {return await BriefingWeather.publish(...args);}
    catch(e) {console.warn('OFP charts unavailable',e);return [];}
}
