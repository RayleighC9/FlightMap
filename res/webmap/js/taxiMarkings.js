// Yellow lines carry geometry, not ATC names. Only the ends of authored
// segments may join another line. Two crossing strokes alone are not a turn.
const TaxiMarkings = (() => {
    'use strict';
    const JOIN = 1.8, CELL = 40;
    const dist = (a,b) => Math.hypot(a.x-b.x, a.y-b.y);
    const mix = (a,b,t) => [a[0]+t*(b[0]-a[0]), a[1]+t*(b[1]-a[1])];
    function project(p,a,b) {
        const x=b.x-a.x, y=b.y-a.y;
        const t=Math.max(0,Math.min(1, ((p.x-a.x)*x+(p.y-a.y)*y)/(x*x+y*y || 1)));
        const pos={ x:a.x+t*x, y:a.y+t*y, p:mix(a.p,b.p,t) };
        return { t, pos, d:dist(p,pos) };
    }
    function cosine(a,b,c) {
        const len=dist(a,b)*dist(b,c);
        return len<0.001 ? 1 : ((b.x-a.x)*(c.x-b.x)+(b.y-a.y)*(c.y-b.y))/len;
    }
    const turnPenalty = dot => dot < -0.17 ? Infinity : 55*(1-dot)**2;

    function network(lines) {
        const origin=lines[0][0], mx=111320*Math.cos(origin[1]*Math.PI/180);
        const local=p => ({p, x:(p[0]-origin[0])*mx, y:(p[1]-origin[1])*110540, out:[]});
        const grid=new Map(), endpoints=new Set(), segments=[];
        function cells(a,b,r,visit) {
            const x0=Math.floor((Math.min(a.x,b.x)-r)/CELL), y0=Math.floor((Math.min(a.y,b.y)-r)/CELL);
            const x1=Math.floor((Math.max(a.x,b.x)+r)/CELL), y1=Math.floor((Math.max(a.y,b.y)+r)/CELL);
            if ((x1-x0+1)*(y1-y0+1)>10000) return;
            for (let x=x0;x<=x1;x++) for (let y=y0;y<=y1;y++) visit(x+','+y);
        }
        function bucket(key) {
            if (!grid.has(key)) grid.set(key,{ends:[],edges:[]});
            return grid.get(key);
        }
        function endpoint(p) {
            let node;
            cells(p,p,JOIN,key => {
                for (const q of grid.get(key)?.ends || [])
                    if (dist(q,p)<=JOIN && (!node || dist(q,p)<dist(node,p))) node=q;
            });
            if (node) return node;
            endpoints.add(p);
            cells(p,p,0,key => bucket(key).ends.push(p));
            return p;
        }
        for (const line of lines) {
            let a=endpoint(local(line[0]));
            const first=a;
            for (let i=1;i<line.length;i++) {
                const p=local(line[i]), b=i===line.length-1 ? endpoint(p) : p;
                if (dist(a,b)>0.01) {
                    const e={a,b,cuts:[]};
                    segments.push(e);
                    cells(a,b,0,key => bucket(key).edges.push(e));
                }
                a=b;
            }
            // Retain the authored endpoints and tangents. Opposite runway
            // entries can share a graph node but have distinct painted ends.
            (first.strokes ||= []).push({line,reverse:false,to:a});
            (a.strokes ||= []).push({line,reverse:true,to:first});
        }
        function nearby(p,r) {
            const edges=new Set();
            cells(p,p,r,key => {
                for (const e of grid.get(key)?.edges || []) edges.add(e);
            });
            return edges;
        }
        // A branch often ends midway along a long straight marking. Split it
        // at the nearest such contact, not at every sampled Bezier point.
        for (const node of endpoints) {
            let best;
            for (const e of nearby(node,JOIN)) {
                if (e.a===node || e.b===node) continue;
                const hit=project(node,e.a,e.b);
                if (hit.t>0 && hit.t<1 && hit.d<=JOIN && (!best || hit.d<best.d))
                    best={...hit,e};
            }
            if (best) best.e.cuts.push({t:best.t,node});
        }
        for (const cell of grid.values()) cell.edges=[];
        for (const e of segments) {
            e.cuts.sort((x,y)=>x.t-y.t);
            e.cuts.push({node:e.b});
            let a=e.a;
            for (const {node:b} of e.cuts) {
                if (dist(a,b)>0.01) {
                    const edge={a,b};
                    a.out.push({from:a,to:b});
                    b.out.push({from:b,to:a});
                    cells(a,b,0,key=>bucket(key).edges.push(edge));
                }
                a=b;
            }
        }
        function snap(ll,r,dir) {
            const p=local(ll);
            let best;
            for (const e of nearby(p,r)) {
                const hit=project(p,e.a,e.b);
                if (hit.d>r) continue;
                let score=hit.d;
                if (dir) {
                    const [u,v]=dir.map(local);
                    const alignment=Math.abs((v.x-u.x)*(e.b.x-e.a.x)+(v.y-u.y)*(e.b.y-e.a.y)) /
                        (dist(u,v)*dist(e.a,e.b) || 1);
                    // Custom scenery can offset the ATC network from the paint.
                    // Only allow the larger offset on almost parallel strokes.
                    if (alignment<(hit.d>16 ? 0.96 : 0.8)) continue;
                    score+=12*(1-alignment);
                }
                if (!best || score<best.score) best={...hit,e,score};
            }
            return best;
        }
        return {snap,local,endpoints};
    }

    function pointsOf(step) {
        const points=[];
        for (;step;step=step.prev) {
            points.push(step.to.p);
            if (!step.prev) points.push(step.from.p);
        }
        return points.reverse();
    }

    // With a target use A*. From a stand, explore each branch up to its
    // first real taxiway contact instead of aiming for a perpendicular foot.
    function search(start,end,limit,contact) {
        const best=new Map(), open=new Set();
        let result=null;
        function offer(edge,prev) {
            const {from,to}=edge;
            const turn=prev ? cosine(prev.from,from,to) : 1;
            const span=dist(from,to);
            const length=(prev?.length || 0)+span;
            const cost=(prev?.cost || 0)+span+turnPenalty(turn);
            const remaining=end ? dist(to,end.pos) : 0;
            const estimate=cost+remaining;
            if (length+remaining>limit || estimate>=(result?.cost ?? Infinity) ||
                cost>=(best.get(edge)?.cost ?? Infinity)) return;
            const step={from,to,prev,cost,length,estimate};
            if (end && to===end.pos) result=step;
            else { best.set(edge,step); open.add(edge); }
        }
        for (const to of [start.e.a,start.e.b]) offer({from:start.pos,to},null);
        for (let i=0;open.size && i<12000;i++) {
            let current;
            for (const e of open) if (!current || best.get(e).estimate<best.get(current).estimate) current=e;
            open.delete(current);
            const step=best.get(current);
            if (result && step.estimate>=result.cost) break;
            if (contact && contact(step)) continue;
            if (end && (step.to===end.e.a || step.to===end.e.b)) offer({from:step.to,to:end.pos},step);
            for (const edge of step.to.out) if (edge.to!==step.from) offer(edge,step);
        }
        return result && pointsOf(result);
    }

    function trace(start,end,limit) {
        if (!start || !end) return null;
        if (start.e===end.e) return [start.pos.p,end.pos.p];
        return search(start,end,limit);
    }

    const metres=(a,b)=>taxiDistMeters(a[0],a[1],b[0],b[1]);

    // Search from the stand in both arrival and departure cases. Keep the
    // lead-in tangent so the ATC planner can reject a reversal at the join.
    function standLinks(graph,gate,stage,nearestDistance) {
        if (!graph.markings?.length || nearestDistance<=0.5 || nearestDistance>450) return [];
        const net=graph.paintNetwork ||= network(graph.markings);
        const start=net.snap([gate.lon,gate.lat],12);
        if (!start) return [];
        const limit=nearestDistance*1.6+40;
        const candidates=stage.edges.filter(e=>
            projectPointToSegmentMeters(gate.lon,gate.lat,e.A,e.B).dist<=limit+28
        ).map(edge=>({edge,a:net.local(edge.A),b:net.local(edge.B)}));
        const links=[];
        search(start,null,limit,step=>{
            const node=step.to;
            if (node.out.length<2 || step.length<0.5) return false;
            let match=null;
            for (const {edge,a,b} of candidates) {
                const hit=project(node,a,b);
                if (hit.d>16) continue;
                // Require a through stroke on the requested taxiway. A nearby
                // fork on the apron or a crossing without a joint is insufficient.
                const dot=(u,v)=>((v.x-u.x)*(b.x-a.x)+(v.y-u.y)*(b.y-a.y)) /
                    (dist(u,v)*dist(a,b) || 1);
                let lo=0,hi=0;
                for (const branch of node.out) {
                    if (branch.to===step.from) continue;
                    const value=dot(node,branch.to);
                    lo=Math.min(lo,value);
                    hi=Math.max(hi,value);
                }
                // At a taxiway terminus there is only one onward stroke.
                const atA=dist(node,a)<=JOIN && stage.adj.get(edge.a).length===1;
                const atB=dist(node,b)<=JOIN && stage.adj.get(edge.b).length===1;
                if ((lo>-.8 && !atA) || (hi<.8 && !atB)) continue;
                if (lo>-.8 && hi<.8) continue;
                const score=hit.d+12*(2+lo-hi);
                if (!match || score<match.score)
                    match={edge,score,tangent:dot(step.from,node),lo,hi};
            }
            if (!match) return false;
            const cost=start.d+step.cost+match.score;
            links.push({edge:match.edge,pos:node.p,standPath:pointsOf(step),
                costA:match.lo<=-.8 ? cost+turnPenalty(-match.tangent) : Infinity,
                costB:match.hi>=.8 ? cost+turnPenalty(match.tangent) : Infinity});
            return true;
        });
        return links;
    }

    // Walk from the runway out towards the taxiway in both cases. For line-up
    // this is backwards along the path, so the runway tangent is reversed.
    function runwayTurn(graph,net,segments,token,atStart) {
        const runway=graph.runways.find(r=>runwayTokenMatch(r.name,token));
        if (!runway || !segments.length) return;
        const local=net.local;
        const thresholdA=runway.name.split('/')[0].trim().toUpperCase()===token;
        const a=local(runway.A), b=local(runway.B), length=dist(a,b);
        if (!length) return;
        const sign=thresholdA===atStart ? 1 : -1;
        const dx=sign*(b.x-a.x)/length, dy=sign*(b.y-a.y)/length;
        const lateral=p=>(p.x-a.x)*dy-(p.y-a.y)*dx;
        const endIndex=atStart ? 0 : segments.length-1;
        const index=segments[endIndex].index;
        if (index<0) return;
        const legs=[];
        let walked=0;
        for (let i=endIndex; i>=0 && i<segments.length && walked<320; i+=atStart ? 1 : -1) {
            const e=segments[i];
            if (e.index!==index) break;
            const from=local(atStart ? e.A : e.B), to=local(atStart ? e.B : e.A);
            legs.push({from,to,i});
            walked+=e.length;
        }
        const crossing=legs[0].from;
        if (project(crossing,a,b).d>12) return;
        let best=null;
        function follow(stroke,path,travel,depth) {
            const {line,reverse,to}=stroke;
            const next=path.slice();
            for (let j=0;j<line.length;j++) {
                const p=local(line[reverse ? line.length-1-j : j]);
                if (next.length) {
                    const last=next.at(-1), span=dist(last,p);
                    if (j===0 && span<=JOIN) continue;
                    if (span<0.01) continue;
                    if (next.length>1 && cosine(next.at(-2),last,p)<0.5) return;
                    if (travel<6 && travel+span>=6) {
                        const x=p.x-next[0].x, y=p.y-next[0].y;
                        if (x*dx+y*dy<0.82*Math.hypot(x,y)) return;
                    }
                    travel+=span;
                    if (travel>360) return;
                }
                next.push(p);
            }
            const join=next.at(-1);
            if (next.length>=3 && travel>=6 && Math.abs(lateral(join))>=12) {
                // Match the actual approach side. A crossing bar, opposite
                // entry or neighbouring parallel taxiway cannot substitute.
                const prev=next.at(-2);
                let joined=false;
                for (const leg of legs) {
                    const hit=project(join,leg.from,leg.to);
                    if (hit.d>6) continue;
                    // Near-coincident endpoints can be on either side of the
                    // join. Snap once instead of adding a tiny reverse leg.
                    const snapEnd=dist(join,leg.to)<=JOIN;
                    if (!snapEnd && (hit.t===1 || cosine(prev,join,leg.to)<0.78)) continue;
                    const alignment=((join.x-prev.x)*(leg.to.x-leg.from.x)+
                        (join.y-prev.y)*(leg.to.y-leg.from.y))/(dist(prev,join)*dist(leg.from,leg.to) || 1);
                    if (alignment<0.78) continue;
                    const score=hit.d+15*(1-alignment)+0.04*dist(next[0],crossing)+0.02*travel;
                    joined=true;
                    if (!best || score<best.score) best={score,leg,path:next,snapEnd};
                }
                if (joined) return;
            }
            if (depth>=5) return;
            for (const branch of to.strokes) {
                if (branch.line!==line) follow(branch,next,travel,depth+1);
            }
        }
        for (const node of net.endpoints) {
            if (dist(node,crossing)>300 || project(node,a,b).d>8) continue;
            for (const stroke of node.strokes) follow(stroke,[],0,0);
        }
        if (!best) return;
        const {leg,path,snapEnd}=best;
        // Replace only the part between the painted junction and the old ATC
        // crossing. The runway pin and progress tracking use these same points.
        const replacement=[];
        if (snapEnd) path.pop();
        path.push(leg.to);
        for (let i=1;i<path.length;i++) {
            const u=path[i-1].p,v=path[i].p, length=metres(u,v);
            if (length>0.01) replacement.push({A:atStart ? u : v,B:atStart ? v : u,length,index,painted:true});
        }
        if (atStart) segments.splice(0,leg.i+1,...replacement);
        else segments.splice(leg.i,segments.length-leg.i,...replacement.reverse());
    }

    function refine(graph,route,automatic) {
        if (!graph.markings?.length) return;
        const original=route.segments;
        const gatePair=automatic && route.start.type==='gate' && route.end.type==='gate';
        if (!original.length && !gatePair) return;
        const net=graph.paintNetwork ||= network(graph.markings);
        const output=[];
        function append(A,B,index,painted=false) {
            const length=metres(A,B);
            if (length>0.01) output.push({A,B,index,length,painted});
        }
        // Some scenery includes lead-ins but lacks the ATC graph in the apron.
        if (gatePair && (!original.length || route.disconnected)) {
            const a=[route.start.lon,route.start.lat], b=[route.end.lon,route.end.lat];
            const path=trace(net.snap(a,12),net.snap(b,12),metres(a,b)*2+200);
            if (path) {
                append(a,path[0],-1);
                for (let i=1;i<path.length;i++) append(path[i-1],path[i],0,true);
                append(path.at(-1),b,-2);
                route.segments=output;
                route.disconnected=false;
            }
            return;
        }

        // Lock selected lead-ins. Re-snapping a stand to a later anchor can
        // switch to the other entrance and draw a double-backed taxiway.
        function appendStand(e) {
            const path=e.standPath;
            append(e.A,path[0],e.index);
            for (let n=1;n<path.length;n++) append(path[n-1],path[n],e.index,true);
            append(path.at(-1),e.B,e.index);
        }
        const departure=original[0]?.index===-1 && original[0].standPath ? original[0] : null;
        const arrival=original.at(-1)?.index===-2 && original.at(-1).standPath ? original.at(-1) : null;
        const main=original.slice(departure ? 1 : 0,arrival ? -1 : undefined);
        if (departure) appendStand(departure);
        if (main.length) refineTaxiway(net,main,append);
        if (arrival) appendStand(arrival);
        if (route.start?.type==='runway') runwayTurn(graph,net,output,route.start.name,true);
        if (!route.disconnected && route.end?.type==='runway') runwayTurn(graph,net,output,route.end.name,false);
        route.segments=output;
    }

    function refineTaxiway(net,original,append) {
        // Anchor straight sections along the selected ATC route. Leave room
        // on both sides of every turn, even when the ATC edges are very short.
        let total=0;
        const turns=[];
        for (let i=0;i<original.length;i++) {
            const e=original[i], prev=original[i-1];
            e.start=total;
            e.end=total+=e.length;
            if (!prev) continue;
            const dot=(metres(prev.A,e.B)**2-prev.length**2-e.length**2)/(2*prev.length*e.length);
            if (dot<0.92 || prev.index!==e.index) turns.push(e.start);
        }
        const first=original[0], last=original.at(-1);
        const anchors=[{s:0,p:first.A,hit:net.snap(first.A,first.index===-1?12:16)}];
        let k=0;
        for (let s=55;s<total-40;s+=55) {
            while (original[k].end<s) k++;
            const e=original[k];
            if (e.index<0 || turns.some(x=>Math.abs(x-s)<70)) continue;
            const p=mix(e.A,e.B,(s-e.start)/e.length);
            const hit=net.snap(p,30,[e.A,e.B]);
            anchors.push({s,p,hit});
        }
        anchors.push({s:total,p:last.B,hit:net.snap(last.B,last.index===-2?12:16)});
        const links=anchors.slice(1).map((b,i)=>{
            const a=anchors[i], span=b.s-a.s;
            if (!a.hit || !b.hit) return null;
            const path=trace(a.hit,b.hit,span*1.35+45);
            if (!path) return null;
            const legs=original.filter(e=>e.end>a.s && e.start<b.s);
            // Reject shortcuts across a different taxiway or adjacent stand.
            for (const p of path) {
                if (!legs.some(e=>projectPointToSegmentMeters(p[0],p[1],e.A,e.B).dist<=38)) return null;
            }
            let length=0;
            for (let j=1;j<path.length;j++) length+=metres(path[j-1],path[j]);
            return length>Math.max(0.01,span*0.65-12) ? {path,length} : null;
        });
        if (!links.some(Boolean)) {
            for (const e of original) append(e.A,e.B,e.index);
            return;
        }
        k=0;
        for (let i=0;i<links.length;i++) {
            const a=anchors[i], b=anchors[i+1], link=links[i];
            while (original[k].end<=a.s && k<original.length-1) k++;
            if (!link) {
                for (let j=k;j<original.length && original[j].start<b.s;j++) {
                    const e=original[j];
                    append(e.start<=a.s ? a.p : e.A, e.end>=b.s ? b.p : e.B, e.index);
                }
                continue;
            }
            const {path,length}=link;
            if (!links[i-1]) append(a.p,path[0],original[k].index);
            let along=0;
            for (let j=1;j<path.length;j++) {
                const len=metres(path[j-1],path[j]);
                const s=a.s+(b.s-a.s)*(along+len/2)/length;
                while (original[k].end<s && k<original.length-1) k++;
                append(path[j-1],path[j],original[k].index,true);
                along+=len;
            }
            if (!links[i+1]) append(path.at(-1),b.p,original[k].index);
        }
    }
    return {refine,standLinks};
})();
