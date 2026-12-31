// All seven panels belong to the locked route. Only the in-memory OFP publishes
// a snapshot here. Manual exports and live weather never replace that snapshot.
const BriefingPreview = (() => {
    const sections = {
        atc: 'briefAtc', report: 'briefPreview', maps: 'briefMaps',
        origin: 'briefOrigin', destination: 'briefDestination', alternate: 'briefAlternate'
    };
    const cards = new Map();
    const live = new Map();
    const runwayLookups = new WeakMap();
    let plan = null, charts = [], selected = 0, viewer = null, unavailable = false;

    function el(tag, cls, text) {
        const node = document.createElement(tag);
        if (cls) node.className = cls;
        if (text != null) node.textContent = text;
        return node;
    }

    function button(label, action, cls = 'sb-collapse-btn', title = label) {
        const b = el('button', cls, label);
        b.type = 'button';
        b.title = title;
        b.setAttribute('aria-label', title);
        b.onclick = action;
        return b;
    }

    function note(key) {
        return el('p', 'brief-note', t(key));
    }

    function message(text, missing) {
        if (!text) return note(missing);
        const box = el('div', 'brief-message');
        box.append(el('pre', '', text), button(t('btnCopy'), () => copyPlanText(text), 'route-copy-btn'));
        return box;
    }

    function clearCharts() {
        for (const chart of charts) if (chart.blob) URL.revokeObjectURL(chart.url);
        charts = [];
    }

    function reset(locked) {
        if (viewer) viewer.close();
        clearCharts();
        plan = null;
        unavailable = false;
        selected = 0;
        live.clear();
        cards.clear();
        document.getElementById('flightPlanCard').open = false;
        const host = document.getElementById('briefingPanels');
        host.replaceChildren();
        host.hidden = !locked;
        if (!locked) return;
        for (const key of Object.keys(sections)) {
            if (key === 'origin') host.append(el('hr', 'brief-divider'));
            const card = el('details', 'ro-section brief-card');
            const summary = el('summary', 'ro-section-title');
            const body = el('div', 'brief-body');
            card.append(summary, body);
            card.ontoggle = () => {
                // Reattach a freshly decoded image after CEF hides a details subtree.
                if (card.open && (key === 'maps' || !body.childElementCount)) render(key);
            };
            cards.set(key, {card, summary, body});
            host.append(card);
        }
        language();
    }

    function language() {
        for (const [key, {summary}] of cards) {
            const title = el('span', 'brief-title', t(sections[key]));
            if (['origin', 'destination', 'alternate'].includes(key)) {
                const airport = plan?.[key];
                const id = airport?.icao_code || (key === 'alternate' ? selectedAlternate() :
                    roInputVal(key === 'origin' ? 'depAirport' : 'arrAirport'));
                const codes = [id, airport?.iata_code].filter(Boolean).join(' / ');
                const name = airport?.name !== id ? airport?.name : '';
                if (codes) title.append(el('small', '', [codes, name].filter(Boolean).join(' · ')));
            }
            const toggle = el('span', 'sb-collapse-btn ro-details-toggle');
            toggle.append(el('span', '', t('briefShow')), el('span', '', t('briefHide')));
            summary.replaceChildren(title, toggle);
            render(key);
        }
    }

    function publish(snapshot) {
        const previous = charts[selected]?.link;
        clearCharts();
        plan = snapshot;
        unavailable = false;
        charts = plan.images.map(({name, level, link, blob, url}) =>
            ({name, level, link, blob, url: blob ? URL.createObjectURL(blob) : url}));
        selected = Math.max(0, charts.findIndex(c => c.link === previous));
        language();
    }

    function failed() {
        if (plan) return;
        unavailable = true;
        language();
    }

    function render(key) {
        const panel = cards.get(key);
        if (!panel) return;
        const {body, card} = panel;
        const scroll = body.querySelector('.brief-scroll');
        const oldTop = scroll?.scrollTop || 0, oldLeft = scroll?.scrollLeft || 0;
        body.replaceChildren();
        if (!card.open) return;
        if (!plan) body.append(note(unavailable ? 'briefFailed' : 'briefLoading'));
        else if (key === 'atc') body.append(message(plan.atc.flightplan_text, 'briefNoFpl'));
        else if (key === 'report') renderReport(body, oldTop, oldLeft);
        else if (key === 'maps') renderMaps(body);
        else renderAirport(body, key);
    }

    function chartName(chart) {
        const name = chart.name === 'Route' ? t('routeTitle') :
            chart.name === 'Vertical Profile' ? t('briefProfile') : chart.name;
        return [name, chart.level].filter(Boolean).join(' · ');
    }

    function chartImage(chart) {
        const img = el('img', 'brief-chart-image');
        img.alt = chartName(chart);
        img.draggable = false;
        img.src = chart.url;
        return img;
    }

    // Use the same preformatted page lines as plan_html without injecting any
    // HTML from a flight plan, airport, weather report or imported file.
    function renderReport(body, oldTop, oldLeft) {
        const bar = el('div', 'brief-row');
        const jump = el('select', 'brief-jump');
        jump.setAttribute('aria-label', t('briefJump'));
        jump.add(new Option(t('briefJump'), ''));
        const scroll = el('div', 'brief-scroll');
        scroll.tabIndex = 0;
        const targets = [], pages = plan.report.pages;
        function chapter(title, node) {
            jump.add(new Option(title, String(targets.length)));
            targets.push(node);
        }
        for (const [i, page] of pages.entries()) {
            const text = el('pre', 'brief-page');
            const heading = '[ ' + page.title.toUpperCase() + ' ]';
            text.append(el('b', '', heading), '\n' + page.lines.join('\n') + '\n');
            if (i === pages.length - 1) text.append(el('b', '', 'FOR FLIGHT SIMULATION ONLY'));
            if (i === 0 || pages[i - 1].title !== page.title) chapter(page.title, text);
            scroll.append(text);
        }
        charts.forEach((chart, i) => {
            const caption = el('h4', 'brief-caption', chartName(chart));
            chapter(caption.textContent, caption);
            const picture = button('', () => openViewer(i), 'brief-picture', caption.textContent);
            picture.append(chartImage(chart));
            scroll.append(caption, picture);
        });
        jump.onchange = () => {
            if (!jump.value) return;
            scroll.scrollTop = targets[Number(jump.value)].offsetTop;
            scroll.scrollLeft = 0;
            jump.value = '';
        };
        bar.append(jump, button(t('btnCopy'), () => copyPlanText(
            Array.from(scroll.querySelectorAll('pre'), p => p.textContent).join('\n')
        ), 'route-copy-btn'));
        body.append(bar, scroll);
        scroll.scrollTop = oldTop;
        scroll.scrollLeft = oldLeft;
    }

    function renderMaps(body) {
        if (!charts.length) { body.append(note('briefNoMaps')); return; }
        const row = el('div', 'brief-row');
        const caption = el('strong'), count = el('span');
        row.append(caption, count);
        const stage = el('div', 'brief-stage');
        const dots = el('div', 'brief-dots');
        const frame = el('div', 'brief-chart-frame');
        stage.append(frame);
        let request = 0;
        const ready = new Map();
        function preload(chart) {
            if (!ready.has(chart)) {
                const img = chartImage(chart);
                // Handle failed speculative loads here, even if the user never navigates there.
                const loaded = img.decode().then(() => img, () => null);
                ready.set(chart, loaded);
            }
            return ready.get(chart);
        }
        async function show(index) {
            const ticket = ++request;
            selected = (index + charts.length) % charts.length;
            const chart = charts[selected];
            const current = () => ticket === request && frame.isConnected &&
                body.parentElement?.open && charts[selected] === chart;
            frame.setAttribute('aria-busy', 'true');
            let img = await preload(chart);
            if (!current()) return;
            if (!img) {
                ready.delete(chart);
                img = await preload(chart);
                if (!current()) return;
            }
            caption.textContent = chartName(chart);
            count.textContent = (selected + 1) + ' / ' + charts.length;
            frame.removeAttribute('aria-busy');
            if (img) frame.replaceChildren(img);
            else {
                ready.delete(chart);
                frame.replaceChildren(button(t('briefRetryChart'), () => show(selected)));
            }
            Array.from(dots.children).forEach((b, i) => b.setAttribute('aria-current', String(i === selected)));
            // Keep only the displayed image and its neighbours decoded.
            const nearby = new Set([chart, charts[(selected+1)%charts.length],
                charts[(selected+charts.length-1)%charts.length]]);
            for (const key of ready.keys()) if (!nearby.has(key)) ready.delete(key);
            for (const other of nearby) if (other !== chart) preload(other);
        }
        if (charts.length > 1) {
            stage.append(button('‹', () => show(selected - 1), 'brief-arrow prev', t('briefPrev')),
                button('›', () => show(selected + 1), 'brief-arrow next', t('briefNext')));
            charts.forEach((c, i) => dots.append(button('', () => show(i), 'brief-dot', chartName(c))));
            let start;
            frame.ontouchstart = e => { start = e.touches.length === 1 ? e.touches[0] : null; };
            frame.ontouchend = e => {
                if (!start) return;
                const dx = e.changedTouches[0].clientX - start.clientX;
                const dy = e.changedTouches[0].clientY - start.clientY;
                if (Math.abs(dx) > Math.max(36, Math.abs(dy))) {
                    e.preventDefault();
                    show(selected + (dx < 0 ? 1 : -1));
                }
            };
            body.onkeydown = e => {
                if (e.key === 'ArrowLeft' || e.key === 'ArrowRight') {
                    e.preventDefault();
                    show(selected + (e.key === 'ArrowLeft' ? -1 : 1));
                }
            };
        } else body.onkeydown = null;
        body.append(row, stage);
        if (charts.length > 1) body.append(dots);
        show(selected);
    }

    function openViewer(index) {
        if (viewer) return;
        const dialog = viewer = el('dialog', 'brief-viewer');
        const bar = el('div', 'brief-row');
        const title = el('strong', '', chartName(charts[index]));
        dialog.setAttribute('aria-label', title.textContent);
        const canvas = el('div', 'brief-canvas');
        const img = el('img');
        img.alt = title.textContent;
        img.draggable = false;
        let scale = 1, drag = null;
        function zoom(value, x = canvas.clientWidth / 2, y = canvas.clientHeight / 2) {
            if (!img.naturalWidth) return;
            scale = Math.min(6, Math.max(1, value));
            const u = (canvas.scrollLeft + x - img.offsetLeft) / (img.offsetWidth || 1);
            const v = (canvas.scrollTop + y - img.offsetTop) / (img.offsetHeight || 1);
            const fit = Math.min(canvas.clientWidth / img.naturalWidth, canvas.clientHeight / img.naturalHeight);
            img.style.width = Math.round(img.naturalWidth * fit * scale) + 'px';
            canvas.scrollLeft = u * img.offsetWidth + img.offsetLeft - x;
            canvas.scrollTop = v * img.offsetHeight + img.offsetTop - y;
        }
        img.onload = () => zoom(1);
        // Background TAF/SIGMET updates can replace the carousel while this
        // chart is enlarged. Keep the viewer's image alive until it closes.
        const {blob, url:source} = charts[index];
        const url = blob ? URL.createObjectURL(blob) : source;
        img.src = url;
        canvas.append(img);
        bar.append(title,
            button('−', () => zoom(scale / 1.35), 'sb-collapse-btn', t('briefZoomOut')),
            button(t('briefFit'), () => zoom(1)),
            button('+', () => zoom(scale * 1.35), 'sb-collapse-btn', t('briefZoomIn')),
            button('×', () => dialog.close(), 'sb-collapse-btn', t('briefClose')));
        dialog.append(bar, canvas);
        canvas.onwheel = e => {
            e.preventDefault();
            const rect = canvas.getBoundingClientRect();
            zoom(scale * (e.deltaY < 0 ? 1.2 : 1 / 1.2), e.clientX - rect.left, e.clientY - rect.top);
        };
        canvas.onpointerdown = e => {
            if (e.button !== 0 || !e.isPrimary) return;
            canvas.setPointerCapture(e.pointerId);
            drag = {x: e.clientX + canvas.scrollLeft, y: e.clientY + canvas.scrollTop};
        };
        canvas.onpointermove = e => {
            if (!drag || !e.isPrimary) return;
            canvas.scrollLeft = drag.x - e.clientX;
            canvas.scrollTop = drag.y - e.clientY;
        };
        canvas.onlostpointercapture = () => { drag = null; };
        dialog.onkeydown = e => { if (e.key === 'Escape') e.stopPropagation(); };
        dialog.onclick = e => { if (e.target === dialog) dialog.close(); };
        const resize = () => zoom(scale);
        window.addEventListener('resize', resize);
        dialog.onclose = () => {
            if (blob) URL.revokeObjectURL(url);
            window.removeEventListener('resize', resize);
            dialog.remove();
            viewer = null;
        };
        document.body.append(dialog);
        dialog.showModal();
    }

    function utc(value) {
        if (!value) return '–';
        const date = new Date(value);
        return Number.isFinite(date.getTime()) ?
            date.toISOString().slice(0, 16).replace('T', ' ') + ' UTC' : '–';
    }

    function visibility(wx) {
        if (wx.metar_visibility === '' || wx.metar_visibility == null) return '–';
        const m = Number(wx.metar_visibility);
        const sm = statuteMileVisibility(wx.metar);
        if (sm && Math.round(sm.miles * 1609.344) === m) {
            const sign = sm.limit === 'P' ? '> ' : sm.limit === 'M' ? '< ' : '';
            return sign + m.toLocaleString('en-US') + ' m / ' + sign + sm.label + ' SM';
        }
        if (m === 9999) return '≥ 10 km';
        if (m === 0) return '< 50 m';
        return m.toLocaleString('en-US') + ' m / ' + (m / 1609.344).toFixed(1) + ' SM';
    }

    // Fetch SDK METAR first. A pending supplemental forecast must not delay it.
    // No route is supplied to supplementTaf, so this view cannot request a save.
    async function viewCurrent(key, airport) {
        const id = airport.icao_code;
        const state = {id, loading: true};
        live.set(key, state);
        render(key);
        const taf = supplementTaf([id], null);
        const lat = parseFloat(airport.pos_lat), lon = parseFloat(airport.pos_long);
        const response = await fetchWeather(lat, lon, id, true);
        if (live.get(key) !== state) return;
        state.weather = {...airportReport(response?.metar), ...currentTaf(id)};
        state.checked = Date.now();
        render(key);
        await taf;
        if (live.get(key) !== state) return;
        Object.assign(state.weather, currentTaf(id));
        state.loading = false;
        render(key);
    }

    // Read the observation only. Forecast groups and remarks can contain other winds.
    function surfaceWeather(metar) {
        const obs = String(metar || '').toUpperCase().split(/\s(?:TEMPO|BECMG|NOSIG|RMK)\b/)[0];
        const temperatures = obs.match(/(?:^|\s)(M?\d{2}|\/\/)\/(M?\d{2}|\/\/)?(?=\s|=|$)/);
        const temperature = part => part && part !== '//' ? part.replace('M', '−') + ' °C' : '–';
        const pressure = obs.match(/\b([QA])(\d{4})\b/);
        let qnh = '–';
        if (pressure) {
            const hPa = pressure[1] === 'Q' ? +pressure[2] : +pressure[2] * 0.3386389;
            qnh = Math.round(hPa) + ' hPa';
        }
        const wx = {
            temperature: temperature(temperatures?.[1]), dewPoint: temperature(temperatures?.[2]),
            qnh, wind: '–', speed: null, direction: null
        };
        const wind = obs.match(/\b(\d{3}|VRB)(\d{2,3})(?:G(\d{2,3}))?(KT|MPS|KMH)\b/);
        if (!wind || Number(wind[1]) > 360) return wx;
        const factor = {KT:1, MPS:3600/1852, KMH:1/1.852}[wind[4]];
        wx.speed = Number(wind[2]) * factor;
        const gust = wind[3] ? 'G' + Math.round(Number(wind[3]) * factor) : '';
        const variable = wind[1] === 'VRB';
        if (!variable) wx.direction = Number(wind[1]);
        const from = variable ? 'VRB' : wind[1] + '°';
        wx.wind = wx.speed === 0 && !gust ? '0 kt' : from + '/' + Math.round(wx.speed) + gust + ' kt';
        return wx;
    }

    function runwayId(value) {
        const match = String(value || '').trim().toUpperCase().match(/^(?:RWY?)?(\d{1,2})([LRC]?)$/);
        return match ? match[1].padStart(2, '0') + match[2] : '';
    }

    // Use the actual threshold order for true bearing, including reverse and parallel runways.
    async function readRunway(airport, id) {
        const lat = parseFloat(airport.pos_lat), lon = parseFloat(airport.pos_long);
        if (!id || !Number.isFinite(lat) || !Number.isFinite(lon)) return null;
        const manifest = await loadGeoManifest();
        const size = manifest.cellSize || 5;
        const ox = manifest.originLon || 0, oy = manifest.originLat || 0;
        const available = manifest.layers?.['runways.geojson'];
        // Airport reference points and runway endpoints can be in adjacent tiles.
        const cells = new Set();
        for (const x of [lon, lon - 0.15, lon + 0.15]) {
            for (const y of [lat, lat - 0.15, lat + 0.15]) {
                const longitude = (x + 540) % 360 - 180;
                const cell = Math.floor((longitude - ox) / size) + '_' + Math.floor((y - oy) / size);
                if (!available || available.includes(cell)) cells.add(cell);
            }
        }
        for (const cell of cells) {
            const tile = await loadGeoTileJson('runways.geojson', cell);
            for (const feature of tile?.features || []) {
                const props = feature.properties;
                if (props?.icao !== airport.icao_code || feature.geometry?.type !== 'LineString') continue;
                const reverse = runwayId(props.rwy2) === id;
                if (!reverse && runwayId(props.rwy1) !== id) continue;
                const points = feature.geometry.coordinates;
                if (!points || points.length < 2) continue;
                const first = points[0], last = points[points.length - 1];
                if (![first?.[0], first?.[1], last?.[0], last?.[1]].every(Number.isFinite)) continue;
                const [a, b] = reverse ? [last, first] : [first, last];
                const length = Math.round(calcDistance(a[1], a[0], b[1], b[0]) * 1852);
                if (length > 0) return {length, bearing:fuelBearingDeg(a[1], a[0], b[1], b[0])};
            }
        }
        return null;
    }

    function drawWind(center, wx, runway) {
        if (wx.speed === null) return;
        if (!wx.speed || wx.direction === null) {
            center.textContent = wx.wind;
            return;
        }
        if (!runway) return;
        // The runway points right. METAR gives the direction FROM which wind blows.
        const relative = wx.direction - runway.bearing;
        const rad = relative * Math.PI / 180;
        const along = -wx.speed * Math.cos(rad), across = -wx.speed * Math.sin(rad);
        // Screen axes: +x along the runway, +y down. The SVG tip points down (+90°).
        const arrowAngle = Math.atan2(across, along) * 180 / Math.PI - 90;
        const vector = el('span', 'brief-wind-vector');
        vector.style.transform = 'rotate(' + arrowAngle + 'deg)';
        vector.setAttribute('aria-hidden', 'true');
        function component(value, negative, positive) {
            const magnitude = Math.round(Math.abs(value));
            const arrow = magnitude ? (value < 0 ? negative : positive) : '';
            return arrow + magnitude + ' kt';
        }
        const text = component(along, '←', '→') + ' / ' + component(across, '↑', '↓');
        center.replaceChildren(vector, el('span', '', text));
        center.title = wx.wind;
    }

    function airportStrip(airport, wx) {
        const strip = el('div', 'brief-strip');
        const id = runwayId(airport.plan_rwy);
        const runway = el('div', 'brief-runway');
        const number = el('strong', 'brief-runway-id', id || '–');
        const wind = el('div', 'brief-runway-wind', '–');
        const length = el('span', 'brief-runway-length', '–');
        runway.append(number, wind, length);
        const row = el('div', 'brief-conditions');
        for (const [icon, label, value] of [
            ['Temperature', t('briefTemperature'), wx.temperature],
            ['DewPoint', t('briefDewPoint'), wx.dewPoint],
            ['QNH', 'QNH', wx.qnh],
            ['Wind', t('briefWind'), wx.wind]
        ]) {
            const item = el('span');
            const img = el('img');
            img.src = 'css/' + icon + '.svg';
            img.alt = item.title = label;
            item.append(img, el('b', '', value));
            row.append(item);
        }
        strip.append(runway, row);
        if (!runwayLookups.has(airport)) {
            runwayLookups.set(airport, readRunway(airport, id).catch(() => null));
        }
        runwayLookups.get(airport).then(data => {
            if (!strip.isConnected) return;
            if (data) length.textContent = data.length + ' m';
            drawWind(wind, wx, data);
        });
        return strip;
    }

    function renderAirport(body, key) {
        const airport = plan[key];
        if (!airport.icao_code) { body.append(note('briefNoAlt')); return; }
        const state = live.get(key);
        const current = state?.id === airport.icao_code;
        const wx = current ? state.weather : airport;
        const facts = el('dl', 'brief-facts');
        function fact(label, text, cls) {
            const item = el('div');
            const value = el('dd');
            value.append(el('span', cls, text || '–'));
            item.append(el('dt', '', t(label)), value);
            facts.append(item);
        }
        fact('briefRwy', airport.plan_rwy);
        fact('briefElev', airport.elevation && airport.elevation + ' ft');
        const category = wx?.metar_category?.toUpperCase();
        fact('briefCategory', category, category ? 'brief-category ' + category : '');
        const ceiling = wx?.metar_ceiling;
        fact('briefCeiling', ceiling != null && ceiling !== '' ? ceiling + ' ft' : '');
        fact('briefVis', wx && visibility(wx));
        const switcher = el('div', 'brief-switch');
        const stamp = current ? state.checked : Number(plan.params.time_generated) * 1000;
        switcher.append(el('span', '', !wx ? t('weatherLoading') :
            t(current ? 'briefCurrent' : 'briefPlanned') + ' · ' + utc(stamp)));
        switcher.append(button(t(current ? 'briefViewPlan' : 'briefViewLive'), () => {
            if (current) { live.delete(key); render(key); }
            else viewCurrent(key, airport);
        }, 'brief-link'));
        body.append(facts, airportStrip(airport, surfaceWeather(wx?.metar)), switcher);
        if (!wx) return;
        for (const kind of ['metar', 'taf']) {
            const bar = el('div', 'brief-row brief-wx');
            bar.append(el('strong', '', kind.toUpperCase()), el('span', '', utc(wx[kind + '_time'])));
            const loading = current && state.loading && kind === 'taf';
            body.append(bar, message(wx[kind], loading ? 'weatherLoading' : 'briefNoReport'));
        }
    }

    return {reset, publish, failed, language};
})();
