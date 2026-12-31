// Shared, DOM-free API. Units: kg, m, ft (elevation), kt, true degrees, °C and hPa.
globalThis.FlightMapTakeoff = (() => {
    "use strict";
    const models = new Map();
    function register(profile, solve) {
        if (!profile.id || !profile.icao || !profile.variant || !profile.source ||
            !["estimate","table"].includes(profile.kind) ||
            !(Number.isFinite(profile.minKg) && Number.isFinite(profile.maxKg) &&
              profile.maxKg>profile.minKg && profile.minKg>0) ||
            models.has(profile.id) || typeof solve !== "function")
            throw Error("无效或重复的性能配置 " + profile.id);
        const p = {bleeds:["STANDARD"], antiIce:["STANDARD"], ...profile};
        for (const k of ["flaps","thrust","surfaces","bleeds","antiIce"]) {
            if (!Array.isArray(p[k]) || !p[k].length || !p[k].every(x => typeof x === "string" && x))
                throw Error("配置缺项 " + k);
            p[k] = Object.freeze([...p[k]]);
        }
        models.set(p.id, {profile:Object.freeze(p), solve});
    }
    const capabilities = () => Array.from(models.values(), m => m.profile).filter(p=>!p.hidden);

    class InputError extends Error {
        constructor(status, message) {
            super(message);
            this.status = status;
        }
    }
    function number(n, min, max, name) {
        if (!Number.isFinite(n)) throw new InputError("missing_input", "需要填写" + name);
        if (n < min || n > max)
            throw new InputError("out_of_range", name + "范围 " + min + " – " + max);
        return n;
    }
    function runwayToraM(icao,end) {
        const airport=String(icao??"").trim().toUpperCase();
        const match=String(end??"").trim().toUpperCase().match(/^(?:RWY?\s*)?(\d{1,2})([A-Z]?)$/);
        if (!match) return null;
        const feet=globalThis.FlightMapRunwayFeet?.[airport]?.[match[1].padStart(2,"0")+match[2]];
        return Number.isFinite(feet) && feet>0 ? feet*.3048 : null;
    }
    function environment(r, w) {
        const heading = number(r.headingTrueDeg,0,360,"跑道真航向");
        const alt = number(r.elevationFt,-1500,16000,"标高 ft");
        number(r.slopePct,-3,3,"坡度 %");
        if (r.toraM != null) number(r.toraM,1,10000,"TORA m");
        if (r.lengthM != null) number(r.lengthM,1,10000,"物理长度 m");
        const csvM=runwayToraM(r.icao,r.end);
        const fullLength=csvM ?? r.lengthM;
        if (r.toraM != null && fullLength != null && r.toraM > fullLength + 1)
            throw new InputError("out_of_range","TORA 超出跑道物理长度，请核对方向及单位");
        const wind = number(w.windKt,0,120,"风速 kt");
        const dir = wind ? number(w.windFromTrueDeg,0,360,"真风向（VRB 请手填）") : heading;
        const angle = (dir-heading)*Math.PI/180;
        const qnh = number(w.qnhHpa,850,1100,"QNH hPa");
        const temp = number(w.oatC,-70,65,"温度 °C");
        const pressure = qnh * (1-alt*0.3048/44330.77)**5.25588;
        const pressureFt = 44330.77*(1-(pressure/1013.25)**(1/5.25588))/0.3048;
        return {headKt:wind*Math.cos(angle), rightKt:wind*Math.sin(angle),
            pressureFt, pressureHpa:pressure, density:pressure*100/(287.05*(temp+273.15)),
            availableM:r.toraM ?? csvM ?? r.lengthM ?? null,
            lengthSource:r.toraM != null ? "TORA" : csvM!=null ? "runways.csv" :
                r.lengthM != null ? "physical" : "unknown"};
    }
    function calculate(input) {
        const model = models.get(input?.profileId);
        if (!model) return {status:"unsupported", reason:"请选择有效机型及配置"};
        const {profile:p, solve} = model;
        const result = {profileId:p.id, source:p.source, kind:p.kind};
        try {
            const x = {...input, runway:{...input.runway}, weather:{...input.weather}};
            number(x.weightKg, p.minKg, p.maxKg, "起飞重量 kg");
            if (p.fullThrust) {
                if (x.flaps==="AUTO") x.flaps="OPT";
                x.flaps ??= "OPT";
                // Older callers omitted the single thrust setting.
                x.thrust ??= p.fullThrust;
                x.bleeds ??= "AUTO";
                x.antiIce ??= "AUTO";
                x.flex ??= x.thrust==="AUTO" ? "AUTO" : "OFF";
                x.improvedClimb ??= x.flex==="AUTO" ? "AUTO" : "OFF";
                for (const key of ["flex","improvedClimb"])
                    if (!["AUTO","OFF"].includes(x[key])) throw new InputError("unsupported","不支持的选项 "+key);
            }
            for (const [key,values] of Object.entries({flaps:p.flaps,thrust:p.thrust,
                    surface:p.surfaces,bleeds:p.bleeds,antiIce:p.antiIce})) {
                if (x[key] == null && values.length === 1) x[key] = values[0];
                if (!values.includes(x[key])) throw new InputError("unsupported","该配置不支持 " + key);
            }
            result.environment = environment(x.runway,x.weather);
            const output = solve(x,result.environment);
            const {v1Kt,vrKt,v2Kt} = output;
            if (![v1Kt,vrKt,v2Kt].every(v => Number.isFinite(v) && v > 0) ||
                v1Kt > vrKt || vrKt > v2Kt)
                throw new InputError("out_of_range","速度关系不满足 V1 ≤ VR ≤ V2，已撤销结果");
            if (output.calibration) result.source+=" + "+output.calibration.id;
            if (output.chart) result.source+=" + Airbus AC A320 "+output.chart.series;
            if (output.speedSource) result.source+=" + "+output.speedSource;
            return {...result,status:"ok",output};
        } catch (e) {
            if (!(e instanceof InputError)) throw e;
            return {...result,status:e.status,reason:e.message};
        }
    }
    return {register, capabilities, calculate, runwayToraM, InputError};
})();
