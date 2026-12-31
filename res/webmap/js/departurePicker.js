// A calendar day is a wall-clock value. UTC arithmetic keeps browser DST
// changes out of the calendar. The airport offsets are applied by the planner.
function initDeparturePicker() {
    const date = document.getElementById('depDate');
    const time = document.getElementById('depTimeInput');
    const arrow = document.getElementById('depCalendar');
    const popup = document.createElement('dialog');
    popup.id = 'departurePicker';
    popup.setAttribute('aria-labelledby', 'depMonth');
    popup.innerHTML = `
        <div class="month-nav">
            <button type="button" class="prev-month">‹</button>
            <strong id="depMonth" aria-live="polite"></strong>
            <button type="button" class="next-month">›</button>
        </div>
        <div class="calendar-days"></div>
        <div class="clock-select"><select></select> : <select></select></div>
        <div class="picker-actions"><button type="button" class="sb-collapse-btn"></button>
            <button type="button" class="btn-primary"></button></div>`;
    document.body.append(popup);
    const days = popup.querySelector('.calendar-days');
    const [hour, minute] = popup.querySelectorAll('select');
    const [prev, next] = popup.querySelectorAll('.month-nav button');
    const [cancel, apply] = popup.querySelectorAll('.picker-actions button');
    const pad = n => String(n).padStart(2, '0');
    for (let i = 0; i < 24; i++) hour.add(new Option(pad(i), pad(i)));
    for (let i = 0; i < 60; i++) minute.add(new Option(pad(i), pad(i)));
    let draft, month;
    function place() {
        const rect = date.parentElement.getBoundingClientRect();
        const {offsetWidth:w, offsetHeight:h} = popup;
        popup.style.left = Math.max(6, Math.min(rect.left, innerWidth - w - 6)) + 'px';
        const top = rect.bottom + h + 6 <= innerHeight ? rect.bottom + 4 : rect.top - h - 4;
        popup.style.top = Math.max(6, top) + 'px';
    }
    function draw() {
        const locale = currentLang === 'zh' ? 'zh-CN' : 'en-US';
        popup.querySelector('strong').textContent = month.toLocaleDateString(locale,
            {year:'numeric', month:'long', timeZone:'UTC'});
        days.replaceChildren();
        const labels = currentLang === 'zh' ? [...'日一二三四五六'] : ['Su','Mo','Tu','We','Th','Fr','Sa'];
        for (const label of labels) {
            const weekday = document.createElement('span');
            weekday.textContent = label;
            days.append(weekday);
        }
        const today = localDay();
        for (let i = 0; i < 42; i++) {
            const d = new Date(month.getTime() + (i - month.getUTCDay()) * 86400000);
            const iso = d.toISOString().slice(0, 10);
            const b = document.createElement('button');
            b.type = 'button';
            b.textContent = d.getUTCDate();
            b.setAttribute('aria-label', iso);
            b.setAttribute('aria-pressed', String(draft === iso));
            if (iso === today) b.setAttribute('aria-current', 'date');
            if (d.getUTCMonth() !== month.getUTCMonth()) b.className = 'adjacent';
            b.onclick = () => {
                draft = iso;
                month = new Date(iso.slice(0, 7) + '-01T00:00:00Z');
                draw();
                days.querySelector('[aria-pressed="true"]').focus({preventScroll:true});
            };
            days.append(b);
        }
    }
    function open() {
        if (popup.open) return;
        draft = departureDay();
        month = new Date(draft.slice(0, 7) + '-01T00:00:00Z');
        const now = new Date();
        const mins = parseDepTimeMinutes(time.value) ?? (now.getHours() * 60 + now.getMinutes());
        hour.value = pad(Math.floor(mins / 60));
        minute.value = pad(mins % 60);
        prev.setAttribute('aria-label', t('prevMonth'));
        next.setAttribute('aria-label', t('nextMonth'));
        hour.setAttribute('aria-label', t('depHour'));
        minute.setAttribute('aria-label', t('depMinute'));
        cancel.textContent = t('depCancel');
        apply.textContent = t('depApply');
        draw();
        popup.showModal();
        place();
        window.addEventListener('resize', place);
    }
    prev.onclick = () => { month.setUTCMonth(month.getUTCMonth() - 1); draw(); };
    next.onclick = () => { month.setUTCMonth(month.getUTCMonth() + 1); draw(); };
    cancel.onclick = () => popup.close();
    apply.onclick = () => {
        setDeparture(draft, hour.value + ':' + minute.value);
        popup.close();
    };
    popup.onclose = () => window.removeEventListener('resize', place);
    popup.onkeydown = e => { if (e.key === 'Escape') e.stopPropagation(); };
    popup.onclick = e => {
        const r = popup.getBoundingClientRect();
        if (e.target === popup && (e.clientX < r.left || e.clientX > r.right ||
            e.clientY < r.top || e.clientY > r.bottom)) popup.close();
    };
    date.onclick = arrow.onclick = open;
    time.onkeydown = e => {
        if (e.altKey && e.key === 'ArrowDown') { e.preventDefault(); open(); }
    };
    refreshDepartureDate();
}
