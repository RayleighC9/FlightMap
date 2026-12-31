// Table providers return speeds only. No extrapolation, nearest-engine
// substitution, interpolation over null cells or switching to estimated speeds.
((api) => {
    "use strict";
    const fail = reason => { throw new api.InputError("missing_data",reason); };
    function interpolate(grid,x,read,label) {
        if (!grid) fail("没有对应的表格：" + label);
        const keys = Object.keys(grid).map(Number).sort((a,b)=>a-b);
        const i = keys.findIndex(k => k>=x-1e-8);
        if (i<0 || x<keys[0]-1e-8)
            throw new api.InputError("out_of_range",label+" 超出表格范围 "+keys[0]+" … "+keys.at(-1));
        function cell(k) {
            const value = read(grid[k]);
            if (!Number.isFinite(value)) fail(label+" 对应的表格单元为空");
            return value;
        }
        const right = keys[i];
        if (Math.abs(right-x)<1e-8) return cell(right);
        const left = keys[i-1], v = cell(left);
        return v+(cell(right)-v)*(x-left)/(right-left);
    }
    function grid2(table,x,y,label) {
        return interpolate(table,x,row=>interpolate(row,y,v=>v,label),label);
    }
    function lookup(t,weight,x,env) {
        const base = [0,1,2].map(i=>interpolate(t.base[x.flaps],weight,row=>row[i],"重量"));
        const alt = t.alt.map(g=>grid2(g,x.weather.oatC,env.pressureFt/1000,"温度/气压高度"));
        const slope = grid2(t.slope,weight,x.runway.slopePct,"重量/坡度");
        const wind = grid2(t.wind,weight,env.headKt,"重量/纵风");
        const mcg = grid2(t.mcg,x.weather.oatC,env.pressureFt/1000,"V1 MCG");
        const raw = base[0]+alt[0]+slope+wind;
        const warnings = ["仅干跑道速度表，标准构型，不含道面污染、净空道或停止道修正。"];
        if (raw<mcg) warnings.push("V1 已受表内 MCG 下限约束。");
        return {v1Kt:Math.max(raw,mcg),vrKt:base[1]+alt[1],v2Kt:base[2]+alt[2],
            flaps:x.flaps,corrections:{base,alt,slope,wind,mcg},warnings};
    }
    if (globalThis.FlightMapOpt737) {
        api.opt738=(x,env,rating,temp)=>{
            const table=globalThis.FlightMapOpt737[{TO:"MAX",TO1:"24K",TO2:"22K"}[rating]];
            if (!table) return null;
            const request={...x,weather:{...x.weather,oatC:temp ?? x.weather.oatC}};
            const y=lookup(table,x.weightKg/1000,request,env);
            if (y.v1Kt>y.vrKt || y.vrKt>y.v2Kt) return null;
            return {...y,speedSource:"OPT737 "+rating};
        };
        // Preserve old speed-only API requests without a second aircraft entry.
        api.register({id:"OPT737",hidden:true,icao:"B738",name:"737 · OPT 表（子型号未确认）",
            variant:"OPT_737 / DRY", source:"OPT_737 · MIT", kind:"table",
            minKg:40000,maxKg:90000,flaps:["1","5","10","15","25"],
            surfaces:["DRY"],thrust:["MAX","24K","22K"]}, (x,env)=>{
            const y=lookup(globalThis.FlightMapOpt737[x.thrust],x.weightKg/1000,x,env);
            y.warnings.unshift("子型号、发动机未确认。MAX 表示最大推力档。");
            return y;
        });
    }

    const variants = {
        B772ER:{icao:"B772", name:"Boeing 777-200ER", engines:["GE90-90B","PW4090","RR892"]},
        B773ER:{icao:"B77W", name:"Boeing 777-300ER", engines:["GE90-115B","GE90-115BL"]},
        B777F:{icao:"B77F", name:"Boeing 777F", engines:["GE90-110B1L","GE90-115BL"]}
    };
    const names = ["vspeeds-dry.txt","vspeeds-alt-adj.txt","vspeeds-slope-and-wind-v1-adj.txt","v1mcg.txt"];
    function rows(s) {
        return s.split(/\r?\n/).map(line=>line.split("#")[0].trim()).filter(Boolean).map(line=>{
            const values=line.split(/\s+/).map(Number);
            if (!values.every(Number.isFinite)) fail("777 表含无法识别的字段");
            return values;
        });
    }
    function blocks(lines) {
        const groups = {};
        let current;
        for (const row of lines) {
            if (row.length===1) {
                if (![5,15,20].includes(row[0]) || groups[row[0]]) fail("777 襟翼分段异常");
                current = groups[row[0]] = [];
            } else if (current) current.push(row);
            else fail("缺少襟翼分段");
        }
        return groups;
    }
    const zip = (axis,values) => Object.fromEntries(axis.map((v,i)=>[v,values[i] ?? null]));
    // The same engine label can have metric tables in one variant and
    // imperial tables in another. Require unambiguous units in both files.
    function massUnit(text) {
        const units = new Set();
        for (const match of text.matchAll(/^\s*#[^\r\n]*?\b1000\s*(kg|lb)s?\b/gim))
            units.add(match[1].toLowerCase());
        if (units.size!==1) fail("777 表未明确标注唯一的重量单位");
        return units.has("kg") ? 1000 : 453.59237;
    }
    function parse777(texts) {
        const unitKg = massUnit(texts[0]);
        if (unitKg!==massUnit(texts[2])) fail("777 基准表与修正表重量单位不一致");
        const [speeds,altitude,slopeWind,minimum] = texts.map(rows);
        const base = {}, alt = {}, slope = {}, wind = {}, mcg = {};
        for (const [flap,rows] of Object.entries(blocks(speeds))) {
            base[flap] = {};
            for (const [w,...v] of rows) base[flap][w] = v.length===3 ? v : [null,null,null];
        }
        for (const [flap,rows] of Object.entries(blocks(altitude))) {
            const axes = rows.shift();
            if (axes?.length!==18) fail("777 高度轴格式异常");
            alt[flap] = [{},{},{}];
            for (const [temp,...v] of rows) {
                // Equal blocks, each with a possible missing high-altitude tail.
                // Preserve a malformed row as a gap instead of shifting columns.
                const n = v.length%3===0 && v.length<=18 ? v.length/3 : 0;
                for (let i=0;i<3;i++)
                    alt[flap][i][temp] = zip(axes.slice(6*i,6*i+6),v.slice(n*i,n*i+n));
            }
        }
        const axis = slopeWind.shift(), heights = minimum.shift();
        if (axis?.length!==13 || heights?.length!==5) fail("777 修正表轴格式异常");
        for (const [w,...v] of slopeWind) {
            slope[w] = zip(axis.slice(0,5),v.slice(0,5));
            const values = v.slice(5);
            // PW4090 has explicit blanks under +10 and +30 kt.
            if (values.length===6) {
                values.splice(4,0,null);
                values.splice(6,0,null);
            }
            wind[w] = zip(axis.slice(5),values.length===8 ? values : []);
        }
        for (const [temp,...v] of minimum) mcg[temp] = zip(heights,v);
        const flaps = Object.keys(base).filter(f=>alt[f] && Object.keys(base[f]).length);
        if (!flaps.length) fail("未找到可用的干跑道起飞速度表");
        return {flaps,base,alt,slope,wind,mcg,unitKg};
    }

    // Distance tables have independent thrust axes for each weight block.
    // Low-thrust columns may be empty; the last populated cell is right aligned.
    function distanceGrid(text) {
        if (massUnit(text)!==1000) fail("777 距离表重量单位异常");
        const grid = {};
        let block, axis;
        for (const row of rows(text)) {
            if (row.length===1) {
                block = grid[row[0]] = {};
                axis = null;
            } else if (!axis) {
                axis = row[0]===0 ? row.slice(1) : row;
                if (!block || axis.length<2 || axis.some((x,i)=>x<=0 || (i && x<=axis[i-1])))
                    fail("777 距离表推力轴异常");
            } else {
                const [speed,...values] = row;
                if (values.length>axis.length) fail("777 距离表列数异常");
                const cells = Array(axis.length-values.length).fill(null);
                for (const v of values) cells.push(v>0 && v!==9999 && v<20000 ? v : null);
                block[speed]=zip(axis,cells);
            }
        }
        return grid;
    }
    const extra = ["brake-distance.txt","to-dist-5.txt","to-dist-15.txt","to-dist-20.txt"];
    const profiles = {
        "FF/B772ER/GE90-90B":"B772/GE90-90B",
        "FF/B772ER/PW4090":"B772/PW4090",
        "FF/B772ER/RR892":"B772/Trent 892",
        "FF/B773ER/GE90-115B":"B77W/GE90-115B",
        "FF/B773ER/GE90-115BL":"B77W/GE90-115BL",
        "FF/B777F/GE90-110B1L":"B77F/GE90-110B1L",
        "FF/B777F/GE90-115BL":"B77F/GE90-115BL"
    };
    const calibration = new Map();
    function attach(id,t) {
        if (!Object.hasOwn(profiles,id)) return;
        calibration.set(profiles[id],{
            id,
            speeds(x,env) {
                if (!t.alt[x.flaps]) fail("FF777 缺少该襟翼修正表");
                return lookup({...t,alt:t.alt[x.flaps]},x.weightKg/t.unitKg,x,env);
            },
            run(flap,kg,kt,kN) {
                return interpolate(t.run?.[flap],kg/1000,
                    block=>grid2(block,kt,kN,"滑跑速度/推力"),"滑跑重量");
            },
            brake(kt) { return interpolate(t.brake,kt,v=>v,"刹车地速"); }
        });
    }
    api.ff777For = profileId => calibration.get(profileId);
    for (const [id,t] of Object.entries(globalThis.FlightMapLocal777 || {})) attach(id,t);

    // Shared by the in-memory browser import and the local cache builder.
    api.read777 = async files => {
        const groups = new Map();
        for (const f of files) {
            if (!names.includes(f.name) && !extra.includes(f.name)) continue;
            const path = f.webkitRelativePath.split("/");
            const variant = path.at(-3), engine = path.at(-2);
            if (!Object.hasOwn(variants,variant) || !variants[variant].engines.includes(engine)) continue;
            const id = "FF/"+variant+"/"+engine;
            if (!groups.has(id)) groups.set(id,{variant,engine,files:new Map()});
            const group = groups.get(id);
            if (group.files.has(f.name)) fail("发现多份同名配置，请只选择一个 B777 目录");
            group.files.set(f.name,f);
        }
        const tables = {}, skipped = [];
        for (const [id,g] of groups) {
            try {
                const read = name => {
                    const file = g.files.get(name);
                    if (!file || file.size>262144) fail(name+" 缺失或过大");
                    return file.text();
                };
                const t = parse777(await Promise.all(names.map(read)));
                tables[id]=t;
                t.run={};
                for (const name of extra) {
                    if (!g.files.has(name)) continue;
                    try {
                        const text=await read(name);
                        if (name==="brake-distance.txt") {
                            t.brake=Object.fromEntries(rows(text).map(([k,v])=>[k,v>0 ? v : null]));
                        } else t.run[name.split("-")[2].split(".")[0]]=distanceGrid(text);
                    } catch (e) { skipped.push(id+" "+name+" "+e.message); }
                }
            } catch(e) { skipped.push(id+" "+e.message); }
        }
        return {tables,skipped};
    };
    api.import777 = async files => {
        const {tables,skipped}=await api.read777(files);
        const imported=[];
        for (const [id,t] of Object.entries(tables)) {
            if (api.capabilities().some(p=>p.id===id)) continue;
            try {
                const [,variant,engine]=id.split("/");
                const info = variants[variant];
                const masses = Object.values(t.base).flatMap(row=>Object.keys(row).map(Number));
                const unitKg = t.unitKg;
                api.register({id,icao:info.icao,name:info.name,variant:variant+" / "+engine+" · FF",
                    source:"FlightFactor 777 · 本机干跑道表",kind:"table",flaps:t.flaps,
                    minKg:Math.min(...masses)*unitKg,maxKg:Math.max(...masses)*unitKg,
                    thrust:["TO"],surfaces:["DRY"]}, (x,env)=>{
                    const y=lookup({...t,alt:t.alt[x.flaps]},x.weightKg/unitKg,x,env);
                    y.warnings.push("查表范围不等于该变体的结构重量限制。");
                    return y;
                });
                attach(id,t);
                imported.push(id);
            } catch(e) { skipped.push(id+" "+e.message); }
        }
        return {imported,skipped};
    };
})(globalThis.FlightMapTakeoff);
