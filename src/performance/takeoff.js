(() => {
    'use strict';
    const $ = id => document.getElementById(id);
    function value(id) {
        const field = $(id);
        return field.type === 'checkbox' ? (field.checked ? 'AUTO' : 'OFF') : field.value;
    }
    const inputs = 'profile airport runway weight distance mass wind temp qnh pressure flaps surface'.split(' ');
    const wxFields = ['wind','temp','qnh'];
    let seed, profiles = [], ends = [], manualLength = false, timer, variation, copyTimer;
    let airportVersion = 0, wxVersion = 0, revision = 0, manualSurface = false;
    const tr = (zh,en) => seed.zh ? zh : en;
    const status = message => $('status').textContent = message;
    const airport = () => value('airport').trim().toUpperCase();
    const end = () => ends.find(r => r.id === value('runway'));
    const integer = new Intl.NumberFormat('en',{useGrouping:false,maximumFractionDigits:0});
    function copyLabel(copied) {
        clearTimeout(copyTimer);
        $('copy').classList.toggle('success',copied);
        $('copy').querySelector('span').textContent = copied ? tr('已复制','Copied') : tr('复制','Copy');
        if (copied) copyTimer = setTimeout(() => copyLabel(false),1800);
    }
    function showDetails(open) {
        const toggle = $('details');
        toggle.setAttribute('aria-expanded',String(open));
        toggle.querySelector('span').textContent = open ? tr('收起详情','Hide details') : tr('详细信息','Show details');
        $('fullReport').hidden = !open;
        $('summary').hidden = open || !$('out').textContent;
        if (open) $('out').scrollTop = $('out').scrollLeft = 0;
        copyLabel(false);
    }
    $('details').onclick = () => showDetails($('fullReport').hidden);
    function renderSummary(s) {
        function item(label,number,unit = '') {
            const cell = document.createElement('div');
            const name = document.createElement('dt'), val = document.createElement('dd');
            name.textContent = label;
            val.textContent = number || '—';
            if (number && unit) {
                const suffix = document.createElement('small');
                suffix.textContent = unit;
                val.append(suffix);
            }
            cell.append(name,val);
            return cell;
        }
        const landing = seed.landing;
        const metrics = landing
            ? [item('VREF',s.speeds_vref,'kt'),item('VAPP',s.speeds_vapp,'kt'),item('MARGIN',s.margin,s.unit)]
            : [item('V1',s.speeds_v1,'kt'),item('VR',s.speeds_vr,'kt'),item('V2',s.speeds_v2,'kt')];
        const settings = landing
            ? [item('BRAKES',s.brakes),item('ACTUAL',s.actual,s.unit),item('FACTORED',s.factored,s.unit)]
            : [item('THRUST',s.thrust_setting),item('SEL TEMP',s.flex_temperature,'°C')];
        $('metrics').replaceChildren(...metrics);
        $('settings').replaceChildren(item('FLAPS',s.flap_setting),...settings);
        $('warning').textContent = s.warning || '';
        $('summary').classList.toggle('limited',!!s.warning);
        $('metrics').classList.toggle('landing',landing);
    }
    function resetReport() {
        revision++;
        $('out').textContent = '';
        $('result').classList.remove('has-report');
        $('details').hidden = true;
        showDetails(false);
        $('copy').disabled = true;
    }
    async function api(action,fields = {}) {
        const response = await fetch((seed.landing?'/api/landing/':'/api/takeoff/')+action,{method:'POST',body:new URLSearchParams(fields)});
        if (!response.ok) throw Error(tr('本地性能服务不可用','Local performance service unavailable'));
        const data = await response.json();
        if (data.error) throw Error(data.error);
        return data;
    }
    function options(id,list,preferred) {
        const select = $(id);
        select.replaceChildren(...list.map(([key,label]) => new Option(label,key)));
        if (preferred && list.some(([key]) => key === preferred)) select.value = preferred;
    }
    function settings() {
        const p = profiles.find(p => p.id === value('profile'));
        if(seed.landing) {
            options('flaps',p ? p.flaps.map(f => [f,f]) : []);
            return;
        }
        const auto = tr('最佳','Optimum');
        const ratings = p?.icao === 'B738' && p.ratings.includes('TO2')
            ? {TO:'TO (26K)',TO1:'TO1 (24K)',TO2:'TO2 (22K)'} : {};
        options('thrust',p ? [['AUTO',auto],...p.ratings.map(r => [r,ratings[r] || r])] : []);
        options('flaps',p ? [['OPT',auto],...p.flaps.map(f => [f,f])] : []);
    }
    function variants(engine = '') {
        const list = profiles.filter(p => p.icao === value('type'));
        const best = list.find(p => engine && (p.engine === engine || p.engine.startsWith(engine+'/')))
            || list.find(p => p.preferred) || list[0];
        options('profile',list.map(p => [p.id,p.engine]),best?.id);
        settings();
    }
    function setLength() {
        manualLength = false;
        const length = end()?.[value('distance')];
        $('tora').value = length ? integer.format(length) : '';
    }
    async function fillWeather(initial) {
        const id = airport(), runway = end() || ends[0], version = ++wxVersion;
        const original = Object.fromEntries(wxFields.map(k => [k,value(k)]));
        const pressure = value('pressure');
        const current = () => version === wxVersion && airport() === id;
        if (!runway) return;
        const read = obs => api('weather',{
            airport:id,pressure,metar:obs.metar || '',valid:!!obs.valid,
            wind_dir:obs.wind_dir ?? '',wind_speed_kt:obs.wind_speed_kt ?? '',temp_c:obs.temp_c ?? ''
        });
        $('populate').disabled = true;
        try {
            const data = initial && id === seed.airport && seed.wx ? await read(seed.wx) : {};
            if (!current()) return;
            if (wxFields.some(k => !data[k]) && runway.lat != null && runway.lon != null) {
                const query = new URLSearchParams({icao:id,lat:runway.lat,lon:runway.lon});
                try {
                    const response = await fetch('/api/weather?'+query,{cache:'no-store'});
                    const local = await read(await response.json());
                    for (const k of wxFields) if (!data[k]) data[k] = local[k];
                    if (!data.surface) data.surface=local.surface;
                } catch { /* Keep available plan weather. */ }
            }
            if (!current()) return;
            let changed = false;
            if (!manualSurface && data.surface && data.surface !== value('surface')) {
                $('surface').value=data.surface;
                changed=true;
            }
            for (const key of wxFields) {
                if (!data[key] || original[key] !== value(key) || (initial && value(key))) continue;
                if (key === 'qnh' && pressure !== value('pressure')) continue;
                if (key === 'wind') {
                    if ($('windRef').disabled) continue;
                    $('windRef').value = 'true';
                }
                $(key).value = data[key];
                changed = true;
            }
            if (changed) resetReport();
            status(wxFields.some(k => !data[k]) ? tr('部分天气数据缺失，请核对并手动补充。','Incomplete weather. Check and enter missing values.') : '');
        } catch (err) {
            if (current()) status(err.message);
        } finally {
            if (current()) $('populate').disabled = false;
        }
    }
    function loadAirport(initial = false) {
        const id = airport(), version = ++airportVersion;
        clearTimeout(timer);
        wxVersion++;
        ends = [];
        variation = null;
        manualSurface=false;
        $('surface').value='DRY';
        $('windRef').value = 'true';
        options('runway',[]);
        setLength();
        $('populate').disabled = true;
        for (const k of wxFields) $(k).value = '';
        status('');
        if (id.length < 3) return;
        timer = setTimeout(async () => {
            try {
                const rows = await api('airport',{airport:id});
                if (version !== airportVersion) return;
                ends = rows;
                if (!rows.length) return status(tr('跑道库中未找到该机场。','Airport not found in runway database.'));
                const preferred = initial ? seed.runway : '';
                const list = rows.map(r => [r.id,r.id]);
                if (!rows.some(r => r.id === preferred) && (preferred || rows.length > 1)) list.unshift(['',tr('选择跑道','Select')]);
                options('runway',list,preferred);
                setLength();
                fillWeather(true);
            } catch (err) {
                if (version === airportVersion) status(err.message);
            }
        },initial ? 0 : 260);
    }
    function unitChange(unit,key) {
        const selector = $(unit);
        let from = selector.value;
        selector.onchange = async () => {
            const to = selector.value, before = value(key);
            selector.disabled = true;
            $(key).readOnly = true;
            try {
                if (key === 'tora' && !manualLength) setLength();
                else if (before) {
                    const data = await api('convert',{value:before,from,to});
                    if (value(key) === before) $(key).value = data.value;
                }
                from = to;
            } catch (err) {
                selector.value = from;
                status(err.message);
            } finally {
                $(key).readOnly = false;
                selector.disabled = false;
            }
        };
    }
    $('form').oninput = resetReport;
    $('type').onchange = () => variants();
    $('profile').onchange = settings;
    $('airport').oninput = () => loadAirport();
    $('runway').onchange = setLength;
    $('surface').onchange = () => { manualSurface=true; };
    $('windRef').onchange = async () => {
        const version = airportVersion, to = value('windRef'), from = to === 'mag' ? 'true' : 'mag';
        const point = end() || ends[0];
        $('windRef').disabled = $('wind').readOnly = true;
        try {
            if (variation == null && point?.lat != null && point?.lon != null) {
                const response = await fetch('/api/magvar',{method:'POST',body:point.lat+' '+point.lon});
                const values = await response.json();
                if (version !== airportVersion) return;
                variation = values[0];
            }
            if (!Number.isFinite(variation)) throw Error(tr('无法获取机场磁差。','Magnetic variation unavailable.'));
            if (value('wind')) {
                const result = await api('convert',{from,to,variation,value:value('wind')});
                if (version === airportVersion) $('wind').value = result.value;
            }
        } catch (err) {
            if (version === airportVersion) {
                $('windRef').value = from;
                status(err.message);
            }
        } finally {
            $('windRef').disabled = $('wind').readOnly = false;
        }
    };
    $('tora').oninput = () => manualLength = !!value('tora');
    $('tora').onblur = () => { if (!manualLength) setLength(); };
    $('populate').onclick = () => fillWeather(false);
    $('form').onsubmit = async event => {
        event.preventDefault();
        if (document.querySelector('select:disabled')) return;
        const fields = Object.fromEntries(inputs.map(k => [k,value(k)]));
        fields.airport = airport();
        fields.windRef = value('windRef');
        if (fields.windRef === 'mag') fields.variation = variation;
        fields[seed.landing?'lda':'tora'] = manualLength ? value('tora') : '';
        if (value('type') === seed.type) fields.registration = seed.registration || '';
        resetReport();
        const version = revision;
        $('calculate').disabled = true;
        status('');
        try {
            const data = await api('calculate',fields);
            if (revision !== version) return;
            $('out').textContent = data.report;
            if (data.summary) renderSummary(data.summary);
            $('details').hidden = !data.summary;
            showDetails(!data.summary);
            $('result').classList.add('has-report');
            $('copy').disabled = false;
            if (matchMedia('(max-width:935px)').matches) $('result').scrollIntoView({block:'start'});
        } catch (err) {
            if (revision === version) status(err.message);
        } finally {
            $('calculate').disabled = false;
        }
    };
    $('copy').onclick = async () => {
        try {
            await navigator.clipboard.writeText($('out').textContent);
        } catch {
            const selection = window.getSelection();
            selection.selectAllChildren($('out'));
            if (!document.execCommand('copy')) return status(tr('请手动复制选中的文字。','Copy the selected text manually.'));
            selection.removeAllRanges();
        }
        copyLabel(true);
    };
    document.addEventListener('keydown',event => {
        if (event.key === 'Escape') window.frameElement?.closest('dialog')?.close();
    });
    window.initTakeoff = async input => {
        seed = input;
        if (seed.landing) {
            inputs.push('brakes','reverse','additive');
            document.title=seed.zh?'着陆性能计算':'Landing Performance';
            for (const id of ['thrust','bleeds','antiIce','flex','improved']) $(id).closest('label').remove();
            document.querySelector('.configuration').append($('landingControls').content.cloneNode(true));
            options('additive',Array.from({length:21},(_,i)=>[String(i),String(i)]),'5');
            for (const label of document.querySelectorAll('[data-landing]')) {
                label.textContent=label.dataset.landing;
                label.dataset.zh=label.dataset.landingZh;
            }
            $('calculate').querySelector('path').setAttribute('d','M2 21h20M3 6l2 3 5 1-2-7 2 .5 5 8 5 1.5q4 1 1 3L3 12Z');
        } else inputs.push('thrust','bleeds','antiIce','flex','improved');
        if (seed.zh) {
            document.documentElement.lang = 'zh-CN';
            for (const label of document.querySelectorAll('[data-zh]')) label.textContent = label.dataset.zh;
            for (const field of document.querySelectorAll('[data-aria-zh]')) field.setAttribute('aria-label',field.dataset.ariaZh);
        }
        resetReport();
        $('airport').value = seed.airport || '';
        $('weight').value = seed.weight ? integer.format(seed.weight) : '';
        unitChange('mass','weight');
        unitChange('distance','tora');
        unitChange('pressure','qnh');
        $('calculate').disabled = true;
        loadAirport(true);
        try {
            profiles = await api('profiles');
            if (!Array.isArray(profiles) || !profiles.length) {
                throw Error(tr('机型库为空，请检查 res/performance/aircraft.dat。','No profiles found. Check res/performance/aircraft.dat.'));
            }
            const types = new Map(profiles.map(p => [p.icao,p.icao+' - '+p.name]));
            options('type',[['',tr('选择机型','Select aircraft')],...types],seed.type);
            variants(seed.engine);
            $('calculate').disabled = false;
        } catch (err) {
            $('profileError').textContent = tr('机型加载失败。','Failed to load aircraft. ') + err.message;
        }
    };
    if (window === parent) {
        document.body.classList.add('standalone');
        window.initTakeoff({zh:navigator.language.startsWith('zh')});
    }
})();
