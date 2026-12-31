// Directed taxi routes over the airport's local GeoJSON network. Coordinates are [lon, lat].
const TaxiRoute = (() => {
    'use strict';
    const MATCH_METRES = 35;
    const TURN_METRES = 50;
    const MAX_SPEED_MPS = 30;
    // Bounded routing preference in equivalent metres, never a mandatory waypoint.
    const TURN_PREFERENCE = 120;
    // Maximum unverified apron link. Longer links require continuous markings.
    const MAX_STAND_LINK = 150;
    const distance = (a, b) => taxiDistMeters(a[0], a[1], b[0], b[1]);
    const project = (p, e) => projectPointToSegmentMeters(p[0], p[1], e.A, e.B);
    const point = p => [p.lon, p.lat];

    function nearest(edges, pos) {
        let best = null;
        for (const edge of edges) {
            const p = project(pos, edge);
            if (!best || p.dist < best.dist) best = { edge, pos: point(p), dist: p.dist };
        }
        return best;
    }

    // A name can occur on several disconnected taxiways. The clicked line/label
    // identifies the component, but does not force a detour to the label itself.
    function stage(graph, step) {
        const adj = new Map();
        const named = graph.edges.filter(e => (!step || e.name === step.name) && e.length >= 0.01);
        for (const e of named) {
            for (const id of [e.a, e.b]) {
                if (!adj.has(id)) adj.set(id, []);
                adj.get(id).push(e);
            }
        }
        // With two endpoints and no taxiway instructions use the connected
        // network, including unnamed links. Never join isolated components.
        if (!step) return { adj, nodes: new Set(adj.keys()), edges: named };
        const hit = nearest(named, step.pos);
        const nodes = new Set(), edges = new Set();
        if (hit) nodes.add(hit.edge.a);
        for (const id of nodes) {
            for (const e of adj.get(id)) {
                edges.add(e);
                nodes.add(e.a === id ? e.b : e.a);
            }
        }
        const ends = [...nodes].filter(id => adj.get(id).length === 1);
        const s = { adj, nodes, edges: [...edges], ends, hit };
        if (hit) {
            // Work backwards from the click. At each fork this tells us which
            // arm leads towards it, including on a curved or asymmetric taxiway.
            const seeds = [hit.edge.a, hit.edge.b].map(id => ({
                id, cost: distance(hit.pos, graph.nodes[id])
            }));
            s.guide = paths(graph, s, seeds, -1);
        }
        return s;
    }

    // Multi-source Dijkstra. Each stage inherits all possible exits of the
    // previous instruction, including the cost and direction of the path so far.
    function paths(graph, s, seeds, index) {
        const best = new Map(), open = new Set();
        // Each stand exit can start on a different edge. Only block the
        // immediate reversal at that seed, not that edge for every path.
        function offer(id, cost, prev, from, direction = 'pending', splitEdge = null) {
            if (best.has(id) && best.get(id).cost <= cost) return;
            const to = graph.nodes[id];
            best.set(id, { id, cost, prev, from, to, index, direction, splitEdge });
            open.add(id);
        }
        for (const seed of seeds) offer(seed.id, seed.cost, seed.prev, seed.from, seed.direction, seed.splitEdge);
        while (open.size) {
            let cur = null;
            for (const id of open) {
                const candidate = best.get(id);
                if (!cur || candidate.cost < cur.cost) cur = candidate;
            }
            open.delete(cur.id);
            for (const e of s.adj.get(cur.id)) {
                if (e === cur.splitEdge) continue;
                const id = e.a === cur.id ? e.b : e.a;
                let cost = cur.cost + e.length;
                let direction = cur.direction;
                if (s.guide && direction === 'pending') {
                    const here = s.guide.get(cur.id).cost;
                    if (here < 0.1 || e === s.hit.edge) direction = 'passed';
                    else if (e.length + s.guide.get(id).cost > here + 0.1) {
                        // Charge only once, so splitting a line into short edges
                        // never changes the strength of the direction preference.
                        direction = 'away';
                        cost += TURN_PREFERENCE;
                    }
                }
                offer(id, cost, cur, cur.to, direction);
            }
        }
        return best;
    }

    function runwayContacts(graph, s, token) {
        const runways = graph.runways.filter(r => !token || runwayTokenMatch(r.name, token));
        return [...s.nodes].filter(id => runways.some(r => project(graph.nodes[id], r).dist <= 8));
    }

    function gateContacts(graph,s,gate) {
        const closest=nearest(s.edges,point(gate));
        if (!closest) return [];
        const links=TaxiMarkings.standLinks(graph,gate,s,closest.dist);
        if (links.length) return links;
        return closest.dist<=MAX_STAND_LINK ? [{...closest,cost:closest.dist}] : [];
    }

    // Both directions are evaluated looking out from the stand. On arrival,
    // the anchor-to-approach vector is the reverse of actual taxi motion.
    function contactCost(anchor,towardB) {
        return (towardB ? anchor.costB : anchor.costA) ?? anchor.cost ?? 0;
    }

    function firstSeeds(graph, s, targets, start, aircraft, targetGate) {
        if (start && start.type === 'runway') {
            return runwayContacts(graph, s, start.name).map(id => ({ id, cost: 0 }));
        }
        const gate = start && start.type === 'gate' ? start : null;
        const fix = gate || (aircraft && aircraft.speed <= MAX_SPEED_MPS ? aircraft : null);
        const aircraftHit = !gate && fix && nearest(s.edges, point(fix));
        const contacts = gate ? gateContacts(graph,s,gate)
            : aircraftHit && aircraftHit.dist <= MATCH_METRES ? [aircraftHit] : [];
        if (gate || contacts.length) return contacts.flatMap(anchor => {
            const prev = gate && distance(point(gate),anchor.pos) > 0.5
                ? { from: point(gate), to: anchor.pos, index: -1, standPath:anchor.standPath } : null;
            // Start between nodes, including when both points lie on one long edge.
            const ends = [anchor.edge.a, anchor.edge.b];
            const via = s.guide && ends.map(id => distance(anchor.pos, graph.nodes[id]) + s.guide.get(id).cost);
            return ends.map((id, i) => {
                const length = distance(anchor.pos, graph.nodes[id]);
                let direction = 'pending';
                if (s.hit && anchor.edge === s.hit.edge) {
                    direction = distance(anchor.pos, s.hit.pos) + s.guide.get(id).cost <= length + 0.1
                        ? 'passed' : 'away';
                } else if (via && via[i] > via[1 - i] + 0.1) direction = 'away';
                const entryCost = contactCost(anchor,i===1);
                const cost = entryCost + length + (direction === 'away' ? TURN_PREFERENCE : 0);
                return { id, cost, direction, from: anchor.pos, prev, splitEdge: anchor.edge, entryCost };
            }).filter(seed=>Number.isFinite(seed.cost));
        });
        // Preview before the aircraft joins. Start on the approach side of
        // the first junction, never at an arbitrary GeoJSON edge.
        let ends = s.ends.filter(id => !targets.includes(id));
        if (!ends.length) ends = s.ends.length ? s.ends : [...s.nodes];
        const origin = aircraftHit && aircraftHit.dist < 2000 ? point(fix) : null;
        if (origin) {
            ends.sort((a, b) => distance(graph.nodes[a], origin) - distance(graph.nodes[b], origin));
        } else if (targetGate) {
            const dest = point(targetGate);
            ends.sort((a, b) => distance(graph.nodes[b], dest) - distance(graph.nodes[a], dest));
        } else {
            ends.sort((a, b) => (targets.length ? 1 : -1) * (s.guide.get(a).cost - s.guide.get(b).cost));
        }
        // Only a preview without a fixed origin may switch sides if the
        // preferred approach would require turning back at the stand.
        return ends.length ? [{ id: ends[0], cost: 0,
            alternatives: targetGate && !origin ? ends.slice(1) : [] }] : [];
    }

    function finishAtGate(graph, contacts, best, seeds, gate, index) {
        let winner=null;
        for (const dest of contacts) {
            function consider(from,prev,base,towardB) {
                const cost=base+distance(from,dest.pos)+contactCost(dest,towardB);
                if (!Number.isFinite(cost) || (winner && cost>=winner.cost)) return;
                winner={cost,dest,path:{from,to:dest.pos,prev,index,cost}};
            }
            // Do not overshoot a contact on the same edge as the start.
            for (const seed of seeds) {
                if (seed.splitEdge!==dest.edge) continue;
                const towardB=seed.id===dest.edge.b;
                const node=graph.nodes[seed.id];
                if (distance(dest.pos,node)>distance(seed.from,node)+0.01) continue;
                consider(seed.from,seed.prev,seed.entryCost,!towardB);
            }
            for (const id of [dest.edge.a, dest.edge.b]) {
                const prev=best.get(id);
                if (!prev || prev.splitEdge===dest.edge) continue;
                const other=id===dest.edge.a ? dest.edge.b : dest.edge.a;
                if (prev.prev?.id===other && prev.from) continue;
                consider(prev.to,prev,prev.cost,id===dest.edge.b);
            }
        }
        if (!winner) return null;
        const {dest,path}=winner;
        if (distance(dest.pos,point(gate))<0.5) return path;
        return {from:dest.pos,to:point(gate),prev:path,index:-2,standPath:dest.standPath?.slice().reverse()};
    }

    function plan(graph, steps, start, end, aircraft) {
        const automatic = !steps.length && !!start && !!end;
        const stages = automatic ? [stage(graph, null)] : steps.map(step => stage(graph, step));
        const toGate = end && end.type === 'gate';
        const toRunway = end && end.type === 'runway';
        const route = { segments: [], preview: [], total: 0, progress: 0, matched: false,
            start, end, disconnected: false, lastFix: null, unmatchedTravel: 0 };
        let seeds, finish;
        for (let i = 0; i < stages.length; i++) {
            const s = stages[i], next = stages[i + 1];
            const targets = next ? [...s.nodes].filter(id => next.nodes.has(id))
                                 : toRunway ? runwayContacts(graph, s, end.name) : [];
            if (!i) seeds = firstSeeds(graph, s, targets, start, aircraft, !next && toGate ? end : null);
            if (!seeds.length) {
                route.disconnected = true;
                if (!automatic) route.preview = stages.slice(i).flatMap(part => part.edges);
                break;
            }
            const best = paths(graph, s, seeds, i);
            if (!next && toGate) {
                const contacts = gateContacts(graph,s,end);
                finish = finishAtGate(graph, contacts, best, seeds, end, i);
                if (!finish && contacts.length && seeds[0].alternatives?.length) {
                    const other = seeds[0].alternatives.map(id=>({id,cost:0}));
                    finish = finishAtGate(graph,contacts,paths(graph,s,other,i),other,end,i);
                }
                if (finish) break;
                route.disconnected = true;
                // A failed gate connection is not an open-ended instruction.
                // Keep the confirmed prefix and preview the unconnected taxiway.
                if (!automatic) {
                    route.preview = s.edges;
                    const prefix = seeds.filter(seed => seed.prev).sort((a,b) => a.cost-b.cost)[0];
                    finish = prefix?.prev;
                }
                break;
            }
            // At a shared junction an immediate transfer can silently omit an
            // entire instruction (e.g. A → B → A). Require a distinct entry.
            const exits = [];
            for (const id of targets) {
                let path = best.get(id);
                if (!path) continue;
                if (!path.from) {
                    const other = seeds.filter(seed => seed.id !== id);
                    if (!other.length) continue;
                    path = paths(graph, s, other, i).get(id);
                    if (!path) continue;
                }
                exits.push(path);
            }
            if (next && exits.length) {
                seeds = exits.map(prev => ({ id: prev.id, cost: prev.cost, prev }));
                continue;
            }
            if (next) {
                // Never draw a straight connector across a gap. Keep subsequent
                // instructions as a separate, untracked preview.
                route.disconnected = true;
                route.preview = stages.slice(i + 1).flatMap(part => part.edges);
            }
            if (!next && toRunway && !exits.length) route.disconnected = true;
            if (automatic && !exits.length) break;
            if (!exits.length) {
                // Open-ended instruction: choose the branch indicated by the click.
                const ends = s.ends.filter(id => {
                    const path = best.get(id);
                    return path?.from && path.cost > 0 && distance(path.from, path.to) > 0.1;
                });
                const choices = ends.length ? ends : [...s.nodes].filter(id => best.get(id)?.from);
                // Without a downstream constraint the indicated arm wins even
                // when its endpoint is much farther away than a short side arm.
                choices.sort((a, b) => {
                    const x = best.get(a), y = best.get(b);
                    return Number(x.direction === 'away') - Number(y.direction === 'away') ||
                        x.cost - y.cost;
                });
                if (choices.length) exits.push(best.get(choices[0]));
            }
            for (const candidate of exits) {
                if (!finish || candidate.cost < finish.cost) finish = candidate;
            }
            break;
        }
        for (let cur = finish; cur; cur = cur.prev) {
            if (!cur.from) continue;
            const length = distance(cur.from, cur.to);
            if (length > 0.01) route.segments.push({ A: cur.from, B: cur.to, length, index: cur.index, standPath: cur.standPath });
        }
        route.segments.reverse();
        TaxiMarkings.refine(graph, route, automatic);
        let previous;
        for (const e of route.segments) {
            e.start = route.total;
            route.total += e.length;
            e.end = route.total;
            if (previous) {
                const chord = distance(previous.A, e.B);
                const cosine = (chord ** 2 - previous.length ** 2 - e.length ** 2) /
                    (2 * previous.length * e.length);
                if (cosine < (e.painted ? 0.998 : 0.94) || previous.index !== e.index) {
                    previous.turnOut = e.turnIn = true;
                }
            }
            previous = e;
        }
        return route;
    }

    // Measure motion between samples even when a turn temporarily loses the
    // centreline. Only accepted progress can remove a piece of the highlight.
    function advance(route, aircraft) {
        if (!route || !route.total || route.progress >= route.total ||
            !Number.isFinite(aircraft.speed) || aircraft.speed > MAX_SPEED_MPS) return;
        const pos = point(aircraft);
        const moved = route.lastFix ? distance(pos, route.lastFix) : 0;
        if (route.matched && (aircraft.speed < 0.2 || moved < 0.25)) return;
        const travel = route.unmatchedTravel + moved;
        const reach = travel * 1.6 + 5;
        const limit = route.matched ? route.progress + reach + TURN_METRES : Infinity;
        let best = null;
        for (const e of route.segments) {
            if (e.end < route.progress - 3) continue;
            if (e.start > limit) break;
            const p = project(pos, e);
            if (p.dist > TURN_METRES) continue;
            const along = e.start + Math.min(e.length, distance(e.A, point(p)));
            if (along < route.progress - 3 || along > limit) continue;
            const turning = (e.turnIn && along - e.start <= TURN_METRES) ||
                            (e.turnOut && e.end - along <= TURN_METRES);
            if (!turning && p.dist > MATCH_METRES) continue;
            const ahead = along - route.progress;
            // Cutting across a corner can advance the route by much more than
            // the straight-line displacement. Keep the wider window local.
            if (route.matched && ahead > reach && !(turning && e.turnIn &&
                Math.abs(e.start - route.progress) <= TURN_METRES && along - e.start <= TURN_METRES)) continue;
            if (route.matched) {
                // Use movement, not nose heading: the aircraft may be pushing back.
                const prior = project(route.lastFix, e);
                const forward = along - e.start - distance(e.A, point(prior));
                if (forward < -0.3 && (!turning || ahead > reach)) continue;
                if (!turning && p.dist > 12 && forward < moved * 0.3 && ahead > 0) continue;
                if (ahead > reach && forward < moved * 0.1) continue;
                if (ahead > 85 && (p.dist > 15 || forward < moved * 0.5)) continue;
            }
            // Prefer the earlier pass at a crossing, and the current segment
            // over a nearby parallel return leg.
            const score = p.dist + (route.matched ? Math.abs(ahead - travel) * (turning ? 0.1 : 0.2) : 0);
            if (!best || score < best.score - 0.3) best = { along, score };
        }
        route.lastFix = pos;
        if (!best || (route.matched && best.along <= route.progress)) {
            route.unmatchedTravel = route.matched ? Math.min(300, travel) : 0;
            return;
        }
        route.unmatchedTravel = 0;
        route.matched = true;
        route.progress = Math.max(route.progress, best.along);
        if (route.total - route.progress < 1) route.progress = route.total;
    }

    function at(e, metres) {
        const f = Math.max(0, Math.min(1, (metres - e.start) / e.length));
        return [e.A[1] + f * (e.B[1] - e.A[1]), e.A[0] + f * (e.B[0] - e.A[0])];
    }

    // Only carry progress across an edit when the geometry actually overlaps.
    function commonLength(a, b) {
        if (!a || !b) return 0;
        let length = 0;
        for (let i = 0; i < Math.min(a.segments.length, b.segments.length); i++) {
            const x = a.segments[i], y = b.segments[i];
            if (x.index !== y.index || distance(x.A, y.A) > 0.1 || distance(x.B, y.B) > 0.1) break;
            length = y.end;
        }
        return length;
    }

    function view(map) {
        const group = L.layerGroup().addTo(map);
        const opts = { pane: 'taxiPane', interactive: false, lineJoin: 'round', lineCap: 'round', smoothFactor: 0 };
        const line = style => L.polyline([], { ...opts, ...style }).addTo(group);
        const preview = line({ color: '#ef8344', opacity: 0.8, weight: 3, dashArray: '6 6' });
        const lead = line({ weight: 2.5, dashArray: '5 6' });
        const casing = line({ opacity: 0.85 });
        const main = line({ opacity: 1 });
        const arrows = line({ color: '#fff', opacity: 0.95, weight: 1.7 });
        const endpoint = () => L.circleMarker([0, 0], { ...opts, radius: 5, weight: 2, fillOpacity: 1 });
        const startPin = endpoint(), endPin = endpoint();
        let route, shown = 0, reveal = 0, animation = 0, arrowPoints = [];

        function pin(marker, item, segment, start) {
            if (!item || (item.type === 'runway' && !segment)) {
                if (group.hasLayer(marker)) group.removeLayer(marker);
                return;
            }
            if (group.hasLayer(marker)) return;
            const runway = item.type === 'runway';
            marker.setStyle({ color: runway ? '#543616' : '#063747',
                fillColor: runway ? '#ffbe49' : start ? '#00d9ee' : '#51ea94' });
            marker.setLatLng(runway ? at(segment, start ? segment.start : segment.end) : [item.lat, item.lon]);
            group.addLayer(marker);
        }

        // Anchor chevrons to the far end so they don't jump when the start is trimmed.
        function placeArrows() {
            arrowPoints = [];
            if (!route || !route.total || map.getZoom() < 14) return;
            let offset = 44;
            for (let i = route.segments.length - 1; i >= 0; i--) {
                const e = route.segments[i];
                if (e.index < 0 && !e.painted) continue;
                const a = map.project(at(e, e.start)), b = map.project(at(e, e.end));
                const length = a.distanceTo(b);
                if (length < 0.001) continue;
                const dir = b.subtract(a).divideBy(length);
                const side = L.point(-dir.y, dir.x).multiplyBy(2.5);
                for (; offset <= length; offset += 90) {
                    const tip = b.subtract(dir.multiplyBy(offset));
                    const back = tip.subtract(dir.multiplyBy(4));
                    arrowPoints.push({
                        metres: e.end - offset / length * e.length,
                        points: [back.add(side), tip, back.subtract(side)].map(p => map.unproject(p))
                    });
                }
                offset -= length;
            }
        }

        function draw(metres) {
            shown = metres;
            const points = [];
            const stubs = [];
            if (route) {
                for (const e of route.segments) {
                    if (e.end <= shown) continue;
                    if (e.start >= reveal) break;
                    if (e.index < 0 && !e.painted) {
                        stubs.push([at(e, shown), at(e, reveal)]);
                        continue;
                    }
                    if (!points.length) points.push(at(e, shown));
                    points.push(at(e, reveal));
                }
            }
            lead.setLatLngs(stubs);
            casing.setLatLngs(points);
            main.setLatLngs(points);
            arrows.setLatLngs(arrowPoints.filter(a => a.metres > shown && a.metres <= reveal).map(a => a.points));
            const visible = route && (!route.total || shown < route.total);
            pin(startPin, visible && shown < 1 && route.start, route && route.segments[0], true);
            pin(endPin, visible && reveal >= route.total && route.end,
                route && !route.disconnected && route.segments[route.segments.length - 1], false);
        }

        function style() {
            const light = map.getContainer().classList.contains('style-light');
            const weight = Math.max(3, Math.min(8, map.getZoom() - 11));
            const color = light ? '#0078bf' : '#00d9ee';
            casing.setStyle({ color: light ? '#fff' : '#052637', weight: weight + 3 });
            main.setStyle({ color, weight });
            lead.setStyle({ color });
            placeArrows();
            draw(shown);
        }

        function setRoute(next, animate) {
            cancelAnimationFrame(animation);
            for (const marker of [startPin, endPin]) if (group.hasLayer(marker)) group.removeLayer(marker);
            const shared = commonLength(route, next);
            route = next;
            shown = route ? route.progress : 0;
            const total = route ? route.total : 0;
            preview.setLatLngs(route ? route.preview.map(e => [[e.A[1], e.A[0]], [e.B[1], e.B[0]]]) : []);
            const start = Math.max(shared, shown);
            const extend = animate && total > start && map.getZoom() >= 14 &&
                !window.matchMedia('(prefers-reduced-motion: reduce)').matches;
            reveal = extend ? start : total;
            style();
            if (!extend) return;
            const began = performance.now();
            function frame(now) {
                const f = Math.max(0, Math.min(1, (now - began) / 340));
                reveal = f === 1 ? total : start + (total - start) * (1 - (1 - f) ** 3);
                draw(shown);
                if (f < 1) animation = requestAnimationFrame(frame);
            }
            animation = requestAnimationFrame(frame);
        }

        map.on('zoomend', style);
        map.once('unload', () => {
            cancelAnimationFrame(animation);
            map.off('zoomend', style);
        });
        return { setRoute, style, draw, get shown() { return shown; } };
    }

    return { plan, advance, commonLength, view, MAX_SPEED_MPS };
})();
