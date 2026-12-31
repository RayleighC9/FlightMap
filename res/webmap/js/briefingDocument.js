// Local OFP document. The in-memory XML supplies both printable forms.
// Numeric times in the XML are seconds (UTC epoch for dates, elapsed for durations).
const RayleighBriefDocument = (() => {
    const columns=78, capacity=52;
    const dash='-'.repeat(columns);
    const clean=s=>String(s??'').replace(/[\x00-\x1f\x7f]/g,' ').trim();
    const val=s=>clean(s)||'--';
    const num=s=>clean(s)!=='' && Number.isFinite(+s) ? +s : null;
    const pad=(n,k=2)=>String(n).padStart(k,'0');
    const signed=(n,k=2)=>num(n)==null?'--':(+n<0?'M':'P')+pad(Math.abs(Math.round(n)),k);
    const deg=n=>num(n)==null?'---':pad(Math.round(n),3);
    const wind=(d,s)=>num(d)==null||num(s)==null?'---/---':deg(d)+'/'+deg(s);
    const time=s=>{
        if (num(s)==null) return '----';
        const minutes=Math.round(Math.abs(s)/60);
        return pad(Math.floor(minutes/60))+pad(minutes%60);
    };
    function utc(s,offset=0) {
        if (!(num(s)>0)) return null;
        const date=new Date((+s+offset*3600)*1000);
        return Number.isFinite(+date)?date:null;
    }
    function clock(s,offset=0) {
        const d=utc(s,offset);
        return d?pad(d.getUTCHours())+pad(d.getUTCMinutes()):'----';
    }
    function date(s) {
        const d=utc(s);
        return d?pad(d.getUTCDate())+'JANFEBMARAPRMAYJUNJULAUGSEPOCTNOVDEC'.slice(3*d.getUTCMonth(),3*d.getUTCMonth()+3)+d.getUTCFullYear():'UNDATED';
    }
    function coord(s,lon) {
        if(num(s)==null) return '--';
        const t=Math.round(Math.abs(s)*600);
        return (lon?(+s<0?'W':'E'):(+s<0?'S':'N'))+pad(Math.floor(t/600),lon?3:2)+pad(Math.floor(t%600/10))+'.'+t%10;
    }
    const width=s=>Array.from(s).reduce((n,c)=>n+(c.charCodeAt(0)>255?2:1),0);
    const row=(sizes,...fields)=>fields.map((v,i)=>{
        const s=val(v), size=sizes[i]||0;
        const gap=' '.repeat(Math.max(0,Math.abs(size)-width(s)));
        return size<0?gap+s:s+gap;
    }).join(' ').trimEnd();
    function wrap(text) {
        const lines=[];
        for (let line of String(text??'').replace(/\r/g,'').split('\n')) {
            line=line.replace(/[\t\x00-\x1f]/g,' ').trimEnd();
            while(width(line)>columns) {
                let n=0, used=0;
                for (const c of line) {
                    used+=width(c);
                    if (used>columns) break;
                    n+=c.length;
                }
                const space=line.lastIndexOf(' ',n);
                if (space>columns/2) n=space;
                lines.push(line.slice(0,n).trimEnd());
                line=line.slice(n).trimStart();
            }
            lines.push(line);
        }
        return lines;
    }

    // Freeze the takeoff data into the release. PDF, preview and remote clients
    // use the same tlr_section, without reading the live calculator again.
    async function runwayAnalysis(plan) {
        const [takeoff,landing]=await Promise.all([
            performanceData(plan,'takeoff'),
            performanceData({...plan,...plan.arrival,dep:plan.arr},'landing')
        ]);
        const supportsTlr=[takeoff,landing].filter(p=>p.result.supported).length;
        return {xml:takeoff.xml,landingXml:landing.xml,supportsTlr,text:analysisText(plan,takeoff.result,landing.result)};
    }

    async function performanceData(plan,phase) {
        const {dep,arr,runway,type,engine,weight,weather,metar,variation}=plan;
        const fields={airport:dep,runway,type,engine,weight,metar,pressure:'hPa',
            mtow:plan.mtow,mlw:plan.mlw,trip:plan.trip,variation:variation??'',
            valid:!!weather?.valid,wind_dir:weather?.wind_dir??'',
            wind_speed_kt:weather?.wind_speed_kt??'',temp_c:weather?.temp_c??''};
        let result;
        try {
            const response=await fetch(apiBaseUrl()+'/'+phase+'/analysis',{
                method:'POST',body:new URLSearchParams(fields)
            });
            if(!response.ok) throw Error('HTTP '+response.status);
            result=await response.json();
            if(result.error || !result.conditions || !Array.isArray(result.runways))
                throw Error(result.error||'Incomplete takeoff response');
        } catch(error) {
            console.warn('OFP '+phase+' analysis unavailable',error);
            result={conditions:{airport_icao:dep,planned_runway:runway,planned_weight:weight},
                runways:[],reason:phase.toUpperCase()+' ANALYSIS UNAVAILABLE'};
        }
        const node=(tag,values)=>['      <'+tag+'>',
            ...Object.entries(values).map(([key,v])=>sbXmlEl('        ',key,v)),'      </'+tag+'>'].join('\n');
        const xml=[node('conditions',result.conditions)];
        if(phase==='landing')for(const surface of ['dry','wet']){
            const rows=result[surface]||[];
            const entry=rows.find(r=>+r.weight>=+weight)||rows[rows.length-1];
            xml.push(node('distance_'+surface,entry||{}));
        }
        xml.push(...result.runways.map(r=>node('runway',r.data)));
        return {xml:xml.join('\n'),result};
    }

    function analysisText(plan,result,landing) {
        const {conditions:c,runways,reason,magWind,qnh,maxPlan}=result;
        const {dep,arr,airline,flightNo,reg,engine,name,oew,generated,departure}=plan;
        const day=s=>date(s).replace(/(\d{2}[A-Z]{3})\d{2}(\d{2})$/,'$1$2');
        const flight=[airline,flightNo].map(clean).filter(Boolean).join(' ')||val(reg);
        const caption='TAKEOFF AND LANDING REPORT '+flight+' '+dep+'-'+arr+' '+day(departure);
        const blocks=[];
        const group=(...lines)=>blocks.push(lines.join('\n'));
        const banner=text=>{
            const n=Math.max(1,66-text.length);
            return '-'.repeat(Math.floor(n/2))+' '+text+' '+'-'.repeat(Math.ceil(n/2));
        };
        const planned=runways.find(r=>r.data.identifier===c.planned_runway);
        const r=planned?.data||{};
        const divisor=+plan.mtow>=100000?100:10;
        const mass=n=>num(n)>0?String(Math.round(n/divisor)):'----';
        const speed=v=>num(v)==null?'--':String(v).replace(/^1(\d\d)$/,'$1');
        const limit=v=>v==='FIELD'?'FLD':v==='NO FIT'?'N/F':val(v);
        const config=v=>v.thrust_setting+' - BLEEDS '+v.bleed_setting;
        const windText=num(c.wind_direction)==null?'------':
            deg(num(magWind)??c.wind_direction)+(num(magWind)==null?'T':'M')+pad(c.wind_speed);
        group(caption,'TLR-1 SEQ-'+generated+' '+day(generated)+' '+clock(generated)+'Z',
            'A/C '+val(reg)+'  '+val(name)+' '+val(engine)+'  BEW/CG '+val(oew)+'/.....');
        group('/// TAKEOFF DATA ///','',
            'APT   PRWY  POAT PWIND  PQNH  PMRTW FLP MT V1 VR V2 PTOW MFPTW LIMIT',
            row([5,5,4,6,5,5,3,2,2,2,2,4,5],dep,c.planned_runway,
                num(c.temperature)==null?'--':(+c.temperature).toFixed(1),windText,qnh,
                mass(r.max_weight),r.flap_setting,r.max_temperature,
                speed(r.speeds_v1),speed(r.speeds_vr),speed(r.speeds_v2),
                mass(c.planned_weight),mass(maxPlan),limit(r.limit_code)));
        const remarks=[];
        if(reason)remarks.push(reason);
        else if(!planned)remarks.push('PLANNED RUNWAY UNAVAILABLE');
        if(r.thrust_setting) {
            remarks.push(config(r)+(r.flex_temperature?' - SEL TEMP '+r.flex_temperature:''));
            remarks.push('ENG A/I '+r.anti_ice_setting);
        }
        if(c.surface_condition)remarks.push(c.surface_condition.toUpperCase()+' RUNWAY ASSUMED FROM WX');
        if(planned?.note)remarks.push(clean(planned.note).toUpperCase());
        remarks.push('WEIGHTS X '+divisor+' KG / LENGTH FT / SIMULATION ONLY');
        remarks.push('PERFORMANCE ESTIMATES MAY BE INACCURATE');
        group('RMKS '+remarks.join('\n     '));
        group('---- ---- ------ ----- ------- --- --- --- --- --- -----------------',
              'RWY  OAT  WIND   QNH   MRTW    FLP V1  VR  V2  PWR CONFIG/CONDITION',
              ...(r.speeds_v1?[row([4,4,6,5,7,3,3,3,3],c.planned_runway,c.temperature,windText,qnh,
                  mass(r.max_weight),r.flap_setting,r.speeds_v1,r.speeds_vr,r.speeds_v2,config(r))]:[]));
        if(runways.length) group(banner('ACARS RUNWAYS'),'RWY          ACARS  LENGTH PMTOW NOTES',
            ...runways.map(({data:v})=>row([18,-7,-5],v.identifier,v.length,mass(v.max_weight))+
                (v.ils_frequency?' ILS '+v.ils_frequency:'')));
        const scenarios=['WET RWY - PTOW','WET RWY - PTOW PLUS 2000',
            'DRY RWY - PTOW','DRY RWY - PTOW PLUS 2000'];
        for(const [index,label] of scenarios.entries()) {
            const sample=runways.find(v=>v.scenarios[index])?.scenarios[index];
            if(!sample)continue;
            const ice=sample.anti_ice_setting==='ON'?' - ENG A/I ON':'';
            group(banner(label+' - CALM WIND'+ice),
                'RWY          MTOW MT CONFIG                   FLP  V1  VR  V2  LIMIT',
                ...runways.map(({data,scenarios})=>{
                    const v=scenarios[index];
                    if(!v)return data.identifier.padEnd(13)+'NOT AVAILABLE';
                    return row([12,4,2,24,-3,-3,-3,-3],data.identifier,mass(v.max_weight),
                        v.max_temperature,config(v),v.flap_setting,v.speeds_v1,v.speeds_vr,v.speeds_v2,limit(v.limit_code));
                }));
        }
        landingText(landing,group,banner,mass);
        group('END '+caption);
        return blocks.join('\n\n');
    }


    function landingText(result,group,banner,mass) {
        const {conditions:c,runways,magWind,qnh,reason,dry=[],wet=[],comparisons=[],corrections=[]}=result;
        const planned=runways.find(r=>r.data.identifier===c.planned_runway);
        const r=planned?.data||{},surface=c.surface_condition==='wet'?'wet':'dry';
        const windText=num(c.wind_direction)==null?'------':
            deg(num(magWind)??c.wind_direction)+(num(magWind)==null?'T':'M')+pad(c.wind_speed);
        const flap=c.flap_setting,limit=v=>mass(v['max_weight_'+surface]);
        group('/// LANDING DATA ///','',
            'APT   PRWY  POAT PWIND  PQNH  PMRLW FLP  PLDW  LIMIT',
            row([5,5,4,6,5,5,4,5],c.airport_icao,c.planned_runway,
                num(c.temperature)==null?'--':(+c.temperature).toFixed(1),windText,qnh,limit(r),
                flap,mass(c.planned_weight),r.limit_code));
        const remarks=[];
        if(reason)remarks.push(reason);
        else if(!planned)remarks.push('PLANNED RUNWAY UNAVAILABLE');
        if(planned?.note)remarks.push(clean(planned.note).toUpperCase());
        if(c.surface_condition)remarks.push(surface.toUpperCase()+' RUNWAY ASSUMED FROM WX');
        remarks.push('LDA ASSUMED EQUAL TO TORA / LENGTH FT');
        if(r.speeds_vref) {
            remarks.push('VREF +5 KT / REVERSE YES / DISTANCE FACTOR 1.25');
            if(!+r['max_weight_'+surface] || +r['max_weight_'+surface]<+c.planned_weight)
                remarks.push('PLANNED LANDING WEIGHT EXCEEDS RUNWAY LIMIT');
        }
        group('RMKS '+remarks.join('\n     '));
        group('-------- ---- ------ ----- ------- --- ----- --- -------------------',
            'RWY      OAT  WIND   QNH   MRLW    FLP VREF  PWR CONFIG/CONDITION',
            ...(r.speeds_vref?[row([8,4,6,5,7,3,5],r.identifier,c.temperature,windText,qnh,limit(r),flap,
                r.speeds_vref,'MAX MAN / '+surface.toUpperCase())]:[]));
        if(runways.length)group(banner('ACARS RUNWAYS'),'RWY          ACARS  LENGTH PMRLW NOTES',
            ...runways.map(({data:v})=>row([18,-7,-5],v.identifier,v.length_lda,limit(v))+
                (v.ils_frequency?' ILS '+v.ils_frequency:'')));
        for(let i=0;i<comparisons.length;i+=4){
            const items=comparisons.slice(i,i+4);
            const line=(name,read)=>name.padEnd(13)+items.map(v=>read(v).padEnd(15)).join('').trimEnd();
            group(banner('FLAPS '+flap+' - MAX MANUAL BRAKING - CALM WIND'),
                'DRY RWY / WET RWY',line('',v=>v.identifier),line('OAT',v=>v.length+' FT'),
                ...[-5,0,5].map(delta=>line((delta===0?'/ ':'  ')+(+c.temperature+delta),
                    v=>mass(v['dry'+delta])+'/'+mass(v['wet'+delta]))),
                line('HW/10KT '+surface.toUpperCase(),v=>mass(v.head)),
                line('TW/10KT '+surface.toUpperCase(),v=>mass(v.tail)));
        }
        if(!dry.length || dry.length!==wet.length)return;
        const selected=dry.find(v=>+v.weight>=+c.planned_weight)||dry[dry.length-1];
        const distances=(name,a,b,d,e)=>row([12,-10,-8,-8,-9],name,a,b,d,e);
        group(banner('LANDING DISTANCE - FLAPS '+flap+' - MAX MANUAL BRAKING'),
            '                    ACTUAL             FACTORED',
            '  LDW   VREF       DRY      WET      DRY      WET',
            ...dry.map((v,i)=>distances((v===selected?'/ ':'  ')+mass(v.weight)+'   '+v.speeds_vref,
                v.actual_distance,wet[i].actual_distance,v.factored_distance,wet[i].factored_distance)),
            ...corrections.map((v,i)=>distances(i?'TW/KT':'HW/KT',v.dry,v.wet,v.dryFactored,v.wetFactored)));
    }

    // Ignore nested containers (including any existing HTML from an imported plan).
    function parse(xml) {
        const root=new DOMParser().parseFromString(xml,'application/xml').documentElement;
        if (root.nodeName!=='OFP') throw Error('Invalid OFP XML');
        const children=(el,name)=>Array.from(el?.children||[]).filter(c=>!name||c.nodeName===name);
        const child=(el,name)=>children(el,name)[0];
        const fields=el=>Object.fromEntries(children(el).filter(c=>!c.children.length).map(c=>[c.nodeName,c.textContent.trim()]));
        const ofp=Object.create(null);
        for (const tag of ['params','general','origin','destination','alternate','atc','aircraft','fuel','times','weights','crew','database_updates'])
            ofp[tag]=fields(child(root,tag));
        for (const tag of ['navlog','alternate_navlog']) {
            ofp[tag]=children(child(root,tag),'fix').map(f=>({...fields(f),
                wind_data:children(child(f,'wind_data'),'level').map(fields),
                fir_crossing:children(child(f,'fir_crossing'),'fir').map(fields)}));
        }
        ofp.sigmets=children(child(root,'sigmets'),'sigmet').map(fields);
        ofp.tlrSection=child(child(root,'text'),'tlr_section')?.textContent.trim()||'';
        ofp.extra=children(child(root,'fuel_extra'),'bucket').map(fields);
        ofp.impacts=children(child(root,'impacts')).filter(c=>c.children.length)
            .map(c=>({key:c.nodeName,...fields(c)}));
        return ofp;
    }

    function compose(data) {
        const {params:p,general:g,origin:o,destination:d,alternate:a,atc,aircraft:ac,
            fuel:f,times:t,weights:w,crew,navlog,alternate_navlog,extra,impacts,sigmets}=data;
        const dep=o.icao_code, arr=d.icao_code, route=dep+' - '+arr;
        const flight=clean(g.icao_airline)+clean(g.flight_number)||atc.callsign||ac.reg||'OFP';
        const stamp=date(t.est_out||p.time_generated);
        const header=flight+'   /   '+route+'   /   '+stamp;
        const pages=[];
        let page, heading;
        function section(title,repeat=[]) {
            heading=repeat;
            page={title,lines:[...repeat]};
            pages.push(page);
        }
        function block(...strings) {
            const lines=strings.flatMap(wrap);
            if (lines.length<=capacity-heading.length && page.lines.length+lines.length>capacity)
                section(page.title,heading);
            for (const l of lines) {
                if (page.lines.length>=capacity) section(page.title,heading);
                page.lines.push(l);
            }
        }
        const runway=apt=>apt.icao_code+(apt.plan_rwy?'/'+apt.plan_rwy:'');
        const apt=airport=>[airport.icao_code,airport.iata_code].filter(Boolean).join('/');
        const pair=(l,r)=>row([39],l,r);
        const fuelLine=(l,airport,kg,sec)=>row([24,9,-8,-8],l,airport||' ',kg,time(sec));
        const summary=(label,prefix)=>row([14,-6,-10,-6,-10,-6,-10],label,'TOW',w[prefix+'tow'],'LDW',w[prefix+'ldw'],'ZFW',w[prefix+'zfw']);
        const sized=(v,unit)=>num(v)==null?'--':v+' '+unit;
        const plus=(x,y)=>num(x)==null||num(y)==null?'--':+x + +y;
        const planned=+t.est_time_enroute>0;
        const plannedTime=planned?+t.est_time_enroute:null;
        section('Summary and fuel');
        block(pair('OFP '+val(g.release)+'    '+flight+'    '+stamp,'RELEASE '+clock(p.time_generated)+'Z '+date(p.time_generated)),
            pair(apt(o)+'  '+val(o.name),apt(d)+'  '+val(d.name)),
            pair('ATC C/S    '+val(atc.callsign),'CRZ SYS     '+val(g.cruise_profile)),
            pair('AIRCRAFT   '+val(ac.icao_code)+'   '+val(ac.reg),'GND DIST    '+sized(g.route_distance,'NM')),
            pair(val(ac.name)+' / '+val(ac.engines),'AIR DIST    '+sized(g.air_distance,'NM')),
            pair('AIRAC      '+val(p.airac),'G/C DIST    '+sized(g.gc_distance,'NM')),
            pair('OUT/OFF    '+clock(t.est_out)+'/'+clock(t.est_off)+'Z','AVG WIND    '+wind(g.avg_wind_dir,g.avg_wind_spd)),
            pair('ON/IN      '+clock(t.est_on)+'/'+clock(t.est_in)+'Z','AVG W/C     '+signed(g.avg_wind_comp,3)+' KT'),
            pair('ALTN       '+(a.icao_code?runway(a):'--'),'AVG ISA     '+signed(g.avg_temp_dev)),
            pair('FL STEPS   '+val(g.stepclimb_string),'AVG FLOW    '+sized(f.avg_fuel_flow,'KG/H')),
            dash,summary('MAXIMUM KG','max_'),summary('ESTIMATED KG','est_'),dash);
        if (planned) {
            const extraRequired=+f.extra_required||0;
            const mandatory=+t.est_time_enroute + (+t.contfuel_time||0) + (+a.ete||0) + (+t.reserve_time||0) +
                extra.filter(b=>b.required==='1').reduce((sum,b)=>sum+(+b.time||0),0);
            block('PLANNED FUEL',row([24,9,-8,-8],'ITEM','AIRPORT','KG','HHMM'),
                fuelLine('TRIP',arr,f.enroute_burn,plannedTime),
                fuelLine('CONT '+val(g.cont_rule),'-',f.contingency,t.contfuel_time),
                fuelLine('ALTN',a.icao_code||'-',f.alternate_burn,a.ete),
                fuelLine('FINRES','-',f.reserve,t.reserve_time));
            for (const b of extra.filter(b=>+b.fuel>0 && b.required==='1'))
                block(fuelLine(b.label,'REQ',b.fuel,b.time));
            if(extraRequired && !extra.some(b=>+b.fuel>0 && b.required==='1')) block(fuelLine('EXTRA REQUIRED','-',extraRequired));
            block(dash,fuelLine('MINIMUM T/OFF FUEL','-',f.min_takeoff,mandatory));
            const optional=extra.filter(b=>+b.fuel>0 && b.required!=='1');
            if (optional.length) for(const b of optional) block(fuelLine(b.label,'OPT',b.fuel,b.time));
            else block(fuelLine('EXTRA','OPT',f.extra_optional,t.extrafuel_time));
            block(dash,fuelLine('T/OFF FUEL',dep,f.plan_takeoff,t.endurance),
                fuelLine('TAXI OUT',dep,f.taxi,t.taxi_out),fuelLine('BLOCK FUEL',dep,f.plan_ramp),
                fuelLine('LANDING FUEL',arr,f.plan_landing),dash,
                pair('FMC    FINRES + ALTN   '+plus(f.reserve,f.alternate_burn)+' KG','TRIP + TAXI   '+plus(f.enroute_burn,f.taxi)+' KG'));
        } else block('ROUTE ONLY    Fuel and performance plan unavailable.');
        block('','PIC EXTRA  ........ KG      TOTAL  ........ KG      REASON  ................',
            '',pair('DISPATCHER   '+val(crew.dx),'CAPTAIN   '+val(crew.cpt)),
            pair('FIRST OFFICER   '+val(crew.fo),'SIGNATURE  .........................'));

        section('Routing and operational impacts');
        block('ALTERNATE ROUTE',dash);
        if(a.icao_code) block(row([11,6,8,10,8,8,7],'APT/RWY','TRK','NM','ALT FT','W/C','ETE','KG'),
            row([11,6,8,10,8,8,7],runway(a),deg(a.track_true),a.distance,a.cruise_altitude,
                num(a.avg_wind_comp)==null?a.avg_wind_comp:signed(a.avg_wind_comp,3),time(a.ete),a.burn),
            'VIA   '+val(a.route));
        else block('No alternate specified.');
        block('',dash,'ROUTING','',runway(o)+' '+(g.route||'DCT')+' '+runway(d),'',
            pair('CLIMB    '+val(g.climb_profile),'DESCENT    '+val(g.descent_profile)),
            pair('CRUISE   '+val(g.cruise_profile),'TAS        '+sized(g.cruise_tas,'KT')),
            '',dash,'DEPARTURE ATC CLEARANCE','','...........................................................................',
            '','...........................................................................','',dash,'OPERATIONAL IMPACTS','');
        if(impacts.length) {
            const sizes=[20,-5,-4,-6,-8,-8,-8,-9];
            block(row(sizes,'CHANGE','FL','CI','TAS','TRIP KG','DELTA KG','EET','DELTA T'));
            for(const i of impacts) {
                const name=i.key.replaceAll('_',' ').toUpperCase();
                block(row(sizes,name,i.initial_fl,i.cost_index,i.initial_tas,i.enroute_burn,
                    num(i.burn_difference)==null?'--':(+i.burn_difference>=0?'+':'')+i.burn_difference,
                    time(i.time_enroute),num(i.time_difference)==null?'--':(+i.time_difference<0?'-':'+')+time(i.time_difference)));
            }
        } else block('No comparison data available.');

        section('Times and weights');
        const local=(s,offset)=>clock(s)+'Z / '+(num(offset)==null?'----':clock(s,+offset))+'L';
        block('TIMES   UTC / LOCAL',dash,row([12,20,20],'EVENT','ESTIMATED','SCHEDULED','ACTUAL'),'');
        for (const key of ['out','off','on','in']) {
            const offset=['out','off'].includes(key)?t.orig_timezone:t.dest_timezone;
            block(row([12,20,20],key.toUpperCase(),local(t['est_'+key],offset),local(t['sched_'+key],offset),'....Z / ....L'),'');
        }
        block(row([12,20,20],'BLOCK',time(t.est_block),time(t.sched_block),'....'),
            row([12,20,20],'AIRBORNE',time(plannedTime),time(t.sched_time_enroute),'....'),
            '',dash,'WEIGHTS   KG','',pair('PAX      '+val(w.pax_count),'BAGS     '+val(w.bag_count)),
            pair('CARGO    '+val(w.cargo),'PAYLOAD  '+val(w.payload)),'');
        const ws=[22,-11,-11,-11];
        block(row(ws,'ITEM','ESTIMATED','MAXIMUM','ACTUAL'),dash);
        for(const [l,x,y] of [['OPERATING EMPTY',w.oew],['ZERO FUEL',w.est_zfw,w.max_zfw],['RAMP',w.est_ramp],
            ['TAKEOFF',w.est_tow,w.max_tow],['LANDING',w.est_ldw,w.max_ldw]])
            block(row(ws,l,x,y,'........'));
        block('',dash,'RVSM   LEFT ..........     STANDBY ..........     RIGHT ..........',
            '','ATIS / CREW NOTES','','...........................................................................',
            '','...........................................................................','','...........................................................................');

        function log(title,fixes,from,to) {
            if(!fixes.length) return;
            const sizes=[10,10,-5,-5,-6,-5,-4,-7,-5,-6,-5];
            const line=(...args)=>row(sizes,...args);
            const labels=[from+'  /  '+to+'     ALT & MORA IN FT     DIST IN NM     FUEL IN KG     TIME HHMM',
                dash,line('VIA','LAT','LEG','MORA','ALT','MAG','MACH','WIND','OAT','EFOB','BURN'),
                line('IDENT','LON','TOTAL','DIST','REM','TRUE','TAS','COMP','ISA','MIN','GS'),dash];
            section(title,labels);
            let remaining=fixes.reduce((sum,fix)=>sum+(+fix.distance||0),0);
            for (const fix of fixes) {
                remaining-=+fix.distance||0;
                const lines=[];
                for(const fir of fix.fir_crossing||[])
                    lines.push('> FIR ENTRY   '+val(fir.fir_icao)+'  '+val(fir.fir_name)+'  '+
                        coord(fir.pos_lat_entry,false)+'  '+coord(fir.pos_long_entry,true));
                lines.push(line(fix.via_airway||'DCT',coord(fix.pos_lat,false),time(fix.time_leg),
                    fix.mora,planned?fix.altitude_feet:null,deg(fix.track_mag),
                    planned?clean(fix.mach).replace(/^0\./,'.'):'--',wind(fix.wind_dir,fix.wind_spd),
                    signed(fix.oat),planned?fix.fuel_plan_onboard:null,planned?fix.fuel_leg:null),
                    line(fix.ident,coord(fix.pos_long,true),time(fix.time_total),fix.distance,Math.max(0,remaining),
                        deg(fix.track_true),fix.true_airspeed,signed(fix.wind_component,3),signed(fix.oat_isa_dev),
                        planned?fix.fuel_min_onboard:null,fix.groundspeed),
                    row([10,10,15,12],fix.frequency||fix.stage,fix.fir,'TROP '+val(fix.tropopause_feet),
                        'SHR '+val(fix.shear),'ATO ....  AFOB ......'),'');
                block(...lines);
            }
        }
        log('Flight log',navlog,dep,arr);
        log('Alternate flight log',alternate_navlog,arr,a.icao_code);
        const winds=navlog.filter(fix=>fix.wind_data?.some(l=>num(l.wind_dir)!=null && num(l.wind_spd)!=null));
        if(winds.length) {
            const levels=[...new Set(winds.flatMap(fix=>fix.wind_data.map(l=>+l.altitude)))].sort((x,y)=>x-y);
            const target=+g.initial_altitude||30000;
            const rank=levels.filter(fl=>fl<target).length;
            const selected=levels.slice(Math.max(0,Math.min(rank-2,levels.length-5))).slice(0,5);
            const windrow=(...v)=>row([11,12,12,12,12,12],...v);
            section('Wind information',['WIND DIRECTION / SPEED KT / TEMPERATURE C     M MINUS   P PLUS','',
                windrow('FIX',...selected.map(l=>'FL'+pad(Math.round(l/100),3))),dash]);
            for(const fix of winds) block(windrow(fix.ident,...selected.map(alt=>{
                const l=fix.wind_data.find(item=>+item.altitude===alt);
                return l && num(l.wind_spd)!=null?wind(l.wind_dir,l.wind_spd)+signed(l.oat):'--';
            })));
        }
        section('ATC flight plan');
        block('ICAO FLIGHT PLAN   /   SIMULATION ONLY',dash,'',
            atc.flightplan_text||'FPL unavailable. Check callsign, departure time and fuel plan.',
            '',dash,'ADDITIONAL INFORMATION','',
            pair('CALLSIGN    '+val(atc.callsign),'EQUIPMENT   '+val(ac.equip)),
            pair('ORIGIN FIR  '+val(atc.fir_orig),'DEST FIR    '+val(atc.fir_dest)),
            pair('ENDURANCE   '+time(t.endurance),'PAX         '+val(w.pax_count)),
            '','RUNWAYS AND TRANSITIONS',dash,
            row([12,11,11,12,12],'AIRPORT','RWY','ELEV FT','TA FT','TL FT'));
        for(const item of [o,d,a].filter(item=>item.icao_code))
            block(row([12,11,11,12,12],apt(item),item.plan_rwy,item.elevation,item.trans_alt,item.trans_level));
        block('','FIR crossings are estimates based on local controller boundaries.',
            'NOTAMs and ATIS are not included.');

        if(data.tlrSection) {
            section('Runway Analysis');
            for(const part of data.tlrSection.split(/\n{2,}/)) {
                if(part.startsWith('/// LANDING DATA') && page.lines.length>capacity-14) section(page.title);
                const gap=page.lines.length && page.lines.length+wrap(part).length+1<=capacity;
                if(gap)block('');
                block(part);
            }
        }

        section('Airport weather');
        for(const [role,airport] of [['DEPARTURE',o],['DESTINATION',d],['ALTERNATE',a]]) {
            if (!airport.icao_code) continue;
            block(role+'    '+apt(airport)+'    '+val(airport.name),dash,
                'METAR   '+(airport.metar||'UNAVAILABLE'),'','TAF     '+(airport.taf||'UNAVAILABLE'),'','');
        }
        if(sigmets.length) {
            section('SIGMET',['ROUTE AND ALTERNATE   /   UTC',dash]);
            for(const s of sigmets) block(s.title||[s.fir,s.hazard,s.qualifier].filter(Boolean).join(' '),s.text,'');
        } else block('SIGMET    No reports included. This does not indicate all-clear conditions.');
        return {pages,header,routeKey:dep+arr,requestId:p.request_id};
    }

    function html(report) {
        const escape=s=>s.replace(/&/g,'&amp;').replace(/</g,'&lt;').replace(/>/g,'&gt;');
        return '<div style="font:13px/1.35 monospace"><pre><!--BKMK///OFP///0-->'+
            report.pages.map((page,i)=>(i?'<hr style="break-before:page">':'')+
                '<!--BKMK///'+page.title+'///1--><b>[ '+page.title.toUpperCase()+' ]</b>\n'+
                escape(page.lines.join('\n'))+'\n').join('')+
            '<b>FOR FLIGHT SIMULATION ONLY</b></pre></div>';
    }

    // Build PDF objects as byte sequences. Blob.size keeps xref offsets correct
    // when a document includes binary chart data or non-ASCII crew names.
    // Keep one destination per section, even when its body spans multiple pages.
    function navigation(pages) {
        const groups=[],ofp=[],maps=[];
        const names={
            'Summary and fuel':'Summary and Fuel',
            'Routing and operational impacts':'Routing and Impacts',
            'Times and weights':'Times and Weights',
            'Flight log':'Flight Log',
            'Alternate flight log':'Alternate Flight Log',
            'Wind information':'Wind Information'
        };
        pages.forEach((page,index)=>{
            const title=page.title;
            if(page.jpeg) {
                const caption=title==='Vertical Profile'?'Vertical profile':title;
                maps.push({title:caption,index});
                return;
            }
            if(pages[index-1]?.title!==title) {
                if(names[title])ofp.push({title:names[title],index});
                else groups.push({title:title==='ATC flight plan'?'ATC Flight Plan':
                    title==='Airport weather'?'Airport WX List':title,index});
            }
            if(title==='ATC flight plan') {
                // Both entries may be on the same page as the filed flight plan.
                for(const [line,caption] of [['ADDITIONAL INFORMATION','Additional Info'],
                    ['RUNWAYS AND TRANSITIONS','Runways and Transitions']]) {
                    const row=page.lines.indexOf(line);
                    if(row!==-1)groups.push({title:caption,index,top:Math.ceil(842-111-row*12.7+20)});
                }
            }
        });
        if(ofp.length)groups.unshift({title:'OFP',index:ofp[0].index,children:ofp});
        if(maps.length)groups.push({title:'Maps',index:maps[0].index,children:maps});
        groups.push({title:'End of Document',index:pages.length-1,top:0});
        return groups;
    }

    function layout(report,images=[],mark=null) {
        const objects=[null];
        const reserve=()=>objects.push(null)-1;
        const add=obj=>objects.push(obj)-1;
        const stream=(dict,blob)=>new Blob(['<< '+dict+' /Length '+blob.size+' >>\nstream\n',blob,'\nendstream']);
        const catalog=reserve(), tree=reserve(), outlines=reserve();
        const font=base=>add('<< /Type /Font /Subtype /Type1 /BaseFont /'+base+' /Encoding /WinAnsiEncoding >>');
        const regular=font('Courier'), bold=font('Courier-Bold'), titleFont=font('Helvetica-Bold'), sans=font('Helvetica');
        const fonts='/Font << /M '+regular+' 0 R /B '+bold+' 0 R /H '+titleFont+' 0 R /S '+sans+' 0 R >>';
        const literal=s=>'('+String(s).replace(/[^\x20-\x7e]/g,'?').replace(/[()\\]/g,'\\$&')+')';
        const ink='0.075 0.145 0.21', blue='0.035 0.32 0.48', grey='0.29 0.38 0.46';
        const pages=[...report.pages,...images];
        const pageIds=pages.map(reserve);
        const image=(blob,w,h)=>add(stream('/Type /XObject /Subtype /Image /Width '+w+' /Height '+h+
            ' /ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /DCTDecode',blob));

        // Each page references the same image object, including landscape charts.
        const markId=mark && image(mark.jpeg,mark.width,mark.height);
        pages.forEach((page,i)=>{
            const W=page.jpeg?842:595, H=page.jpeg?595:842;
            let content='', resources='';
            const draw=(id,x,y,w,h)=>{
                resources+='/I'+id+' '+id+' 0 R ';
                content+='q '+w+' 0 0 '+h+' '+x+' '+y+' cm /I'+id+' Do Q\n';
            };
            function print(x,y,str,size=10.5,face='M',color=ink) {
                if (!str) return;
                if (/[^\x20-\x7e]/.test(str) && typeof document!=='undefined') {
                    // Preserve native-script names without requiring a font on the PDF reader.
                    const canvas=document.createElement('canvas');
                    const w=Math.min(W-x-30,Math.ceil(width(str)*size*.64)+5);
                    canvas.width=w*3;
                    canvas.height=Math.ceil(size*1.5)*3;
                    const ctx=canvas.getContext('2d');
                    ctx.fillStyle='white';ctx.fillRect(0,0,canvas.width,canvas.height);
                    ctx.fillStyle='#132535';ctx.font=(size*3)+'px monospace';
                    ctx.fillText(str,0,size*3.35,canvas.width);
                    const raw=atob(canvas.toDataURL('image/jpeg',.96).split(',')[1]);
                    const bytes=Uint8Array.from(raw,c=>c.charCodeAt(0));
                    draw(image(new Blob([bytes]),canvas.width,canvas.height),x,y-size*.38,w,canvas.height/3);
                } else content+='BT '+color+' rg /'+face+' '+size+' Tf '+x+' '+y+' Td '+literal(str)+' Tj ET\n';
            }
            const rule=(y,color,weight)=>{content+=color+' RG '+weight+' w 38 '+y+' m '+(W-38)+' '+y+' l S\n';};
            if (markId) draw(markId,36.5,H-45,32,32);
            print(markId?79:38,H-32.5,report.header,10,'B',ink);
            print(W-107,H-32.5,pad(i+1)+' / '+pad(pages.length),10,'B',grey);
            rule(H-51,blue,1.4);
            print(38,H-82,page.title,19,'H');
            if (page.jpeg) {
                const factor=Math.min((W-76)/page.width,(H-168)/page.height);
                const w=page.width*factor,h=page.height*factor;
                draw(image(page.jpeg,page.width,page.height),(W-w)/2,63+(H-168-h)/2,w,h);
            } else {
                page.lines.forEach((s,j)=>{
                    const y=H-111-j*12.7;
                    if(s===dash) rule(y+3,'0.65 0.73 0.78',.5);
                    else {
                        const important=/^(PLANNED FUEL|T\/OFF FUEL|BLOCK FUEL|MINIMUM T\/OFF|DEPARTURE |DESTINATION |ALTERNATE |ROUTING|WEIGHTS |TIMES |OPERATIONAL |ICAO FLIGHT|> FIR |RUNWAYS )/.test(s);
                        print(38,y,s,10.5,important?'B':'M',important?blue:ink);
                    }
                });
            }
            rule(51,blue,.75);
            print(38,32,'FOR FLIGHT SIMULATION ONLY',9,'H',blue);
            print(W-200,32,'OFP  /  '+report.requestId,9,'S',grey);
            const body=add(stream('',new Blob([content])));
            objects[pageIds[i]]='<< /Type /Page /Parent '+tree+' 0 R /MediaBox [0 0 '+W+' '+H+'] /Resources << '+
                fonts+' /XObject << '+resources+' >> >> /Contents '+body+' 0 R >>';
        });
        // Positive counts expand the OFP and Maps branches in supporting readers.
        function outlineBranch(parent,items) {
            const ids=items.map(reserve);
            let count=items.length;
            items.forEach(({title,index,top,children},i)=>{
                const child=children && outlineBranch(ids[i],children);
                if(child)count+=child.count;
                const dest=top===undefined?'/Fit':'/XYZ null '+top+' null';
                objects[ids[i]]='<< /Title '+literal(title)+' /Parent '+parent+' 0 R /Dest ['+pageIds[index]+' 0 R '+dest+']'+
                    (i?' /Prev '+ids[i-1]+' 0 R':'')+(i+1<ids.length?' /Next '+ids[i+1]+' 0 R':'')+
                    (child?child.links:'')+' >>';
            });
            return {count,links:' /Count '+count+' /First '+ids[0]+' 0 R /Last '+ids[ids.length-1]+' 0 R'};
        }
        objects[catalog]='<< /Type /Catalog /Pages '+tree+' 0 R /PageMode /UseOutlines /Outlines '+outlines+' 0 R >>';
        objects[tree]='<< /Type /Pages /Count '+pages.length+' /Kids ['+pageIds.map(id=>id+' 0 R').join(' ')+'] >>';
        objects[outlines]='<< /Type /Outlines'+outlineBranch(outlines,navigation(pages)).links+' >>';
        const info=add('<< /Title '+literal(report.header)+' /Creator (RayleighBrief) >>');
        return {objects,catalog,info};
    }

    function pdf(report,images=[],mark=null) {
        const {objects,catalog,info}=layout(report,images,mark);
        const parts=[new Blob(['%PDF-1.4\n%RayleighBrief '+report.routeKey+' '+report.requestId+'\n'])];
        let offset=parts[0].size, xref='xref\n0 '+objects.length+'\n0000000000 65535 f \n';
        for(let i=1;i<objects.length;i++) {
            xref+=pad(offset,10)+' 00000 n \n';
            const obj=new Blob([i+' 0 obj\n',objects[i],'\nendobj\n']);
            parts.push(obj);
            offset+=obj.size;
        }
        parts.push(xref+'trailer\n<< /Size '+objects.length+' /Root '+catalog+' 0 R /Info '+info+
            ' 0 R >>\nstartxref\n'+offset+'\n%%EOF\n');
        return new Blob(parts,{type:'application/pdf'});
    }

    async function jpegImage(picture,quality) {
        const canvas=document.createElement('canvas');
        const width=canvas.width=picture.naturalWidth, height=canvas.height=picture.naturalHeight;
        const ctx=canvas.getContext('2d');
        // JPEG has no alpha channel. Match the page behind the rounded corners.
        ctx.fillStyle='white';
        ctx.fillRect(0,0,width,height);
        ctx.drawImage(picture,0,0);
        const jpeg=await new Promise(resolve=>canvas.toBlob(resolve,'image/jpeg',quality));
        return jpeg ? {jpeg,width,height} : null;
    }

    async function charts(images) {
        const result=[];
        for (const img of images) {
            if(!img.blob) continue;
            const url=URL.createObjectURL(img.blob);
            try {
                const picture=new Image();
                picture.src=url;
                await picture.decode();
                const chart=await jpegImage(picture,.94);
                if(chart) result.push({title:img.name,...chart});
            } catch (e) { console.warn('OFP chart unavailable',e); }
            finally { URL.revokeObjectURL(url); }
        }
        return result;
    }
    async function logo() {
        let mark=null;
        try {
            const picture=await briefingMark();
            if (picture) mark=await jpegImage(picture,.98);
        } catch (e) { console.warn('OFP logo unavailable',e); }
        return mark;
    }

    async function render(report,images) {
        return pdf(report,await charts(images),await logo());
    }

    // Store independent page objects in memory. The HTTP server can assemble a
    // requested PDF after the browser closes, using the same layout as manual export.
    async function snapshot(xml,preview) {
        const parts=[];
        function append(key,value) {
            const blob=value instanceof Blob ? value : new Blob([value]);
            parts.push(key+' '+blob.size+'\n',blob);
        }
        append('xml',xml);
        for (const image of preview.images) append(image.link,image.blob);
        try {
            const {objects}=layout(preview.report,await charts(preview.images),await logo());
            for (let i=1;i<objects.length;i++) append('obj',objects[i]);
        } catch (e) {
            console.warn('OFP print layout unavailable',e);
        }
        return new Blob(parts,{type:'application/octet-stream'});
    }

    return {parse,compose,html,pdf,render,snapshot,runwayAnalysis};
})();

