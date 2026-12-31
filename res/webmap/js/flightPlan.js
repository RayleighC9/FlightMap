const FUEL_PAX_WEIGHT_KG = 100;
const FUEL_CLIMB_TIME_FACTOR = 1.2;
const FUEL_DESCENT_TIME_FACTOR = 1.2;
const FUEL_APU_KG_PER_HOUR = 130;
const FUEL_DEFAULT_TAXI_MIN = 15;
const FUEL_DEFAULT_APU_MIN = 5;
const FUEL_CONTINGENCY_PCT = 0.05;
const FUEL_GO_AROUND_KG = 180;
const FUEL_HOLDING_MIN = 30;
const FUEL_HOLDING_AGL_FT = 2500;

// Empty editor fields are automatic. An explicit zero is a manual load.
function plannedLoad(model, pax, cargoKg, maxPayload) {
    const mass = model?.mass || {};
    const seats = model?.performance?.paxMax || 0;
    const capacity = maxPayload ?? Math.max(0, (mass.mzfw || mass.mtow || 0) - (mass.oew || 0));
    const count = Math.max(0, Math.round(pax ?? seats * 0.8));
    const freight = cargoKg == null
        ? Math.max(1, Math.round(capacity * 0.8 - count * FUEL_PAX_WEIGHT_KG))
        : Math.max(0, Math.round(cargoKg));
    return {pax:count, cargoKg:freight};
}

function fuelIsaTempK(altFt) {
    const a = Math.max(0, altFt);
    if (a > 36089) return 216.65;
    return 288.15 - 0.0019812 * a;
}

function fuelIsaTempC(altFt) {
    return fuelIsaTempK(altFt) - 273.15;
}

function fuelTasForMach(mach, altFt, isaDevC) {
    const temp = Math.max(180, fuelIsaTempK(altFt) + (isaDevC || 0));
    const aMps = Math.sqrt(1.4 * 287.05287 * temp);
    return mach * aMps * 1.9438444924406;
}

function fuelIsaTasKt(iasKt, altFt) {
    const h = Math.max(0, altFt) * 0.3048;
    const temp = Math.max(288.15 - 0.0019812 * Math.min(h / 0.3048, 36089), 216.65);
    const pRatio = Math.pow(temp / 288.15, 5.25588);
    const rhoRatio = pRatio * (288.15 / temp);
    return iasKt / Math.sqrt(Math.max(rhoRatio, 0.02));
}

function fuelTableInterp(table, coords) {
    if (!table || !table.fuelKgH) return 0;
    const dims = table.dims;
    const brackets = [];
    const strides = new Array(dims.length);
    let stride = 1;
    for (let d = dims.length - 1; d >= 0; d--) {
        strides[d] = stride;
        stride *= table[dims[d]].length;
    }
    for (let d = 0; d < dims.length; d++) {
        const grid = table[dims[d]];
        let x = coords[dims[d]];
        if (!isFinite(x)) x = grid[0];
        let i0 = 0, i1 = 0, t = 0;
        if (x <= grid[0]) {
            i0 = i1 = 0;
        } else if (x >= grid[grid.length - 1]) {
            i0 = i1 = grid.length - 1;
        } else {
            for (let i = 1; i < grid.length; i++) {
                if (x <= grid[i]) {
                    i0 = i - 1; i1 = i;
                    t = (x - grid[i0]) / (grid[i1] - grid[i0]);
                    break;
                }
            }
        }
        brackets.push({ i0: i0, i1: i1, t: t });
    }
    let acc = 0;
    const vals = table.fuelKgH;
    const combos = 1 << dims.length;
    for (let mask = 0; mask < combos; mask++) {
        let weight = 1, idx = 0;
        for (let d = 0; d < dims.length; d++) {
            const hi = (mask >> d) & 1;
            weight *= hi ? brackets[d].t : (1 - brackets[d].t);
            idx += (hi ? brackets[d].i1 : brackets[d].i0) * strides[d];
        }
        if (weight !== 0) acc += vals[idx] * weight;
    }
    return acc;
}

// Approximate IAS by calibrated airspeed, using ISA pressure at the planned altitude.
function pressureRatio(ft) {
    return Math.pow(fuelIsaTempK(Math.min(ft, 36089)) / 288.15, 5.25588) *
        Math.exp(-Math.max(0, ft - 36089) / 20806);
}
function indicatedKt(tas, ft, isa = 0) {
    const mach = tas / fuelTasForMach(1, ft, isa);
    return 661.48 * Math.sqrt(5 * ((1 + pressureRatio(ft) * ((1 + .2 * mach ** 2) ** 3.5 - 1)) ** (1/3.5) - 1));
}
function trueKt(ias, ft, isa) {
    const q = (1 + .2 * (ias / 661.48) ** 2) ** 3.5 - 1;
    return fuelTasForMach(Math.sqrt(5 * ((1 + q / pressureRatio(ft)) ** (1/3.5) - 1)), ft, isa);
}
function restriction(lo, hi) {
    if (lo && hi) return lo === hi ? String(lo) : lo + '–' + hi;
    return lo ? '+' + lo : hi ? '-' + hi : '';
}

function climbLimit(model, mass) {
    const grid = model.cruiseTable.fl;
    const top = Math.min(grid[grid.length - 1], model.performance.ceilingFt / 100);
    // Conservative planning margin at high gross weights, not an AFM ceiling.
    return Math.floor(top - Math.max(0, mass / model.mass.mtow - .75) * 200);
}
function fuelOptimalFl(model, mass, nm) {
    const top = Math.min(climbLimit(model, mass), 220 + 180 * (1 - Math.exp(-nm / 420)));
    return Math.round(top / 10) * 10;
}

// Build each side outwards from the airport. Arrival distances run backwards.
function verticalSide(opts, peak, mass, up, floor, offset = 0, step = false) {
    const {model, isaDevC = 0, windKt = 0} = opts;
    const k = model.kinematics;
    const table = up ? model.climbTable : model.descentTable;
    const factor = up ? FUEL_CLIMB_TIME_FACTOR : FUEL_DESCENT_TIME_FACTOR;
    const vf = (up ? opts.climbVsFactor : opts.descentVsFactor) || 1;
    const points = [{ distNm: 0, altFt: floor }];
    let timeMin = 0, distNm = 0, fuelKg = 0;
    const limits = step ? [] : (opts.route || []).filter(w => w.procedure === (up ? 'out' : 'in'));
    const distance = w => up ? w.cumNm : opts.distanceNm - w.cumNm;
    // The vertical schedule remains a bounded approximation around the AeroX profile.
    const bias = Math.max(-1, Math.min(1, opts.ci / ciPolicy(model).nominal - 1));
    for (let low = floor; low < peak; low += 1000) {
        const high = Math.min(peak, low + 1000), ft = (low + high) / 2;
        const band = up ? (ft < 5000 ? 'climb_to_fl50' : ft < 15000 ? 'climb_to_fl150' :
            ft < 24000 ? 'climb_to_fl240' : 'mach_climb') :
            (ft > 24000 ? 'descent_to_fl240' : ft > 10000 ? 'descent_to_fl100' : 'approach');
        const rate = Math.abs(k[band + '_vs']) * vf;
        const baseIas = k[band + '_ias'] || indicatedKt(fuelTasForMach(k[band + '_mach'], ft, isaDevC), ft, isaDevC);
        let ias = baseIas + (ft > 10000 ? 8 * bias : 0);
        if (!up && ft - floor < 3000) ias = Math.min(ias, k.landing_ias + 15 + (ft - floor) / 35);
        let max = Math.min(model.performance.vmoKt, ft < 10000 ? 250 : Infinity), min = 0;
        const dt = (high - low) / rate * factor;
        const span = trueKt(ias, ft, isaDevC) * dt / 60;
        for (const w of limits) {
            const d = distance(w);
            if (d >= distNm && d <= distNm + span) {
                if (w.maxKt) max = Math.min(max, w.maxKt);
                if (w.minKt) min = Math.max(min, w.minKt);
            }
        }
        ias = Math.min(max, Math.max(min, ias));
        const tas = Math.min(trueKt(ias, ft, isaDevC), fuelTasForMach(model.performance.mmo, ft, isaDevC));
        const along = up ? offset + distNm : opts.distanceNm - distNm;
        const wind = opts.legs?.find(l => l.endNm >= along)?.wind ?? windKt;
        const gs = Math.max(80, tas + wind * Math.min(1, (ft - floor + 1000) / 12000));
        const flow = fuelTableInterp(table, {fl:ft/100, massKg:mass, isaDevC});
        const nm = gs * dt / 60;
        // Delay crossing an upper bound until its fix, accounting for level flight.
        for (const w of limits) {
            if (!w.maxFt || w.maxFt < low || w.maxFt >= high) continue;
            const delay = distance(w) - distNm - nm * (w.maxFt - low) / (high - low);
            if (delay > 0) {
                distNm += delay;
                timeMin += delay / gs * 60;
                fuelKg += delay / gs * flow;
                points.push({distNm, altFt:low, ias});
            }
        }
        timeMin += dt;
        distNm += nm;
        fuelKg += flow * dt / 60;
        points.push({distNm, altFt:high, ias:indicatedKt(tas, ft, isaDevC)});
    }
    return {points, distNm, timeMin, fuelKg};
}

function verticalPath(opts, fl, mass) {
    const dep = opts.depElevFt || 0, arr = opts.airportElevFt || 0;
    const floor = Math.max(dep, arr), total = opts.distanceNm;
    const build = peak => {
        const climb = verticalSide(opts, peak, mass, true, dep);
        const descent = verticalSide(opts, peak, mass, false, arr);
        return {climb, descent, peak};
    };
    let path = build(Math.max(fl * 100, floor));
    if (path.climb.distNm + path.descent.distNm > total) {
        let low = floor, high = path.peak;
        for (let i = 0; i < 12; i++) {
            const mid = (low + high) / 2, p = build(mid);
            if (p.climb.distNm + p.descent.distNm > total) high = mid;
            else low = mid;
        }
        path = build(low);
        path.short = true;
        // The airport elevation difference alone may require more than the entire route.
        const required = path.climb.distNm + path.descent.distNm;
        if (required > total) {
            path.infeasible = true;
            for (const side of [path.climb, path.descent]) {
                side.distNm *= total / required;
                for (const point of side.points) point.distNm *= total / required;
            }
        }
    }
    return path;
}

function mission(opts, fl, mass, path) {
    const {climb, descent, peak} = path;
    const start = climb.distNm, end = opts.distanceNm - descent.distNm;
    const perf = economicCruise(opts, peak / 100, mass, start, end);
    let hours = Math.max(0, end - start) / perf.gsKt;
    let burn = climb.fuelKg + descent.fuelKg + hours * perf.flow;
    let step = null, finalDescent = descent;
    const choice = opts.step;
    if (choice && choice.nm > start + 50 && choice.fl > fl && !path.short) {
        const first = economicCruise(opts, fl, mass, start, choice.nm);
        const firstHours = (choice.nm - start) / first.gsKt;
        const upper = {...opts, ...choice.weather};
        const laterMass = mass - (firstHours - hours / 2) * first.flow;
        const rise = verticalSide(upper, choice.fl * 100, laterMass, true, peak, choice.nm, true);
        const down = verticalSide(upper, choice.fl * 100, laterMass, false, opts.airportElevFt || 0);
        const from = choice.nm + rise.distNm, to = opts.distanceNm - down.distNm;
        if (to - from > 120 && choice.fl <= climbLimit(opts.model, laterMass)) {
            const second = economicCruise(upper, choice.fl, laterMass, from, to);
            const lastHours = (to - from) / second.gsKt;
            hours = firstHours + rise.timeMin / 60 + lastHours;
            burn = climb.fuelKg + first.flow * firstHours + rise.fuelKg + second.flow * lastHours + down.fuelKg;
            step = {...choice, endNm:from, mach:second.mach, tasKt:second.tasKt};
            finalDescent = down;
            Object.assign(perf, first);
        }
    }
    return {...perf, hours, burn, step, descent:finalDescent};
}

// Each CI/level trial uses the same diversion route. Reuse its profile for
// similar arrival masses without sharing results across weather snapshots.
const diversionProfiles = new WeakMap();
function diversionPlan(model, alternate, mass) {
    if (!alternate?.distanceNm) return null;
    let cache = diversionProfiles.get(alternate);
    if (!cache) diversionProfiles.set(alternate, cache = new Map());
    const weight = Math.round(mass / 50) * 50;
    if (cache.has(weight)) return cache.get(weight);
    const inputs = {...alternate, model, ci:0, step:null};
    const fl = Math.min(alternate.fl, climbLimit(model, weight));
    const path = verticalPath(inputs, fl, weight);
    const trip = mission(inputs, fl, weight, path);
    const result = { inputs, vertical:path, fl:Math.round(path.peak / 100), mach:trip.mach,
        isaDevC:inputs.isaDevC, tow:weight, tripFuel:trip.burn,
        airTimeMin:path.climb.timeMin + trip.hours*60 + path.descent.timeMin };
    cache.set(weight, result);
    return result;
}

function computeFuelPlan(opts) {
    const model = opts.model;
    if (!model) return null;
    opts = {...opts, ci: normalizeCi(model, opts.ci ?? referenceCi(model))};
    const massInfo = model.mass || {};
    const oew = massInfo.oew || 0;
    const isNum = v => typeof v === 'number' && isFinite(v);
    const optNum = (v, dflt) => isNum(v) ? v : dflt;
    let payload = Math.max(0, opts.pax || 0) * FUEL_PAX_WEIGHT_KG + Math.max(0, opts.cargoKg || 0);
    let zfw = oew + payload;
    if (isNum(opts.zfwOverrideKg) && opts.zfwOverrideKg > 0) {
        zfw = Math.max(oew, opts.zfwOverrideKg);
        payload = Math.max(0, zfw - oew);
    } else if (isNum(opts.payloadOverrideKg) && opts.payloadOverrideKg >= 0) {
        payload = Math.max(0, opts.payloadOverrideKg);
        zfw = oew + payload;
    }
    const taxiMin = Math.max(0, opts.taxiMin ?? FUEL_DEFAULT_TAXI_MIN);
    const apuMin = Math.max(0, opts.apuMin || 0);
    const idleKgH = (model.fuelModelParams && model.fuelModelParams.idleFuelFlowTotalKgPerHour) || 0;
    const taxiIdleFuel = idleKgH * taxiMin / 60;
    const apuFuel = FUEL_APU_KG_PER_HOUR * apuMin / 60;
    let taxiFuel = taxiIdleFuel + apuFuel;
    if (isNum(opts.taxiFuelOverrideKg) && opts.taxiFuelOverrideKg >= 0) {
        taxiFuel = Math.max(0, opts.taxiFuelOverrideKg);
    }
    const extraInputFuel = Math.max(0, opts.extraKg || 0);
    const melFuel = Math.max(0, optNum(opts.melKg, 0));
    const atcFuel = Math.max(0, optNum(opts.atcKg, 0));
    const wxxFuel = Math.max(0, optNum(opts.wxxKg, 0));
    const tankeringFuel = Math.max(0, optNum(opts.tankeringKg, 0));
    const extraRequired = melFuel + atcFuel + wxxFuel;
    const optional = (trip, reserves) => {
        if (arrivalOverride !== null) return Math.max(0, arrivalOverride - reserves - extraRequired);
        if (blockOverride !== null) return Math.max(0, blockOverride - taxiFuel - trip - reserves - extraRequired);
        return extraInputFuel + tankeringFuel;
    };
    const contOverride = isNum(opts.contingencyKg) ? Math.max(0, opts.contingencyKg) : null;
    const reserveOverride = isNum(opts.reserveKg) ? Math.max(0, opts.reserveKg) : null;
    const blockOverride = isNum(opts.blockFuelKg) ? Math.max(0, opts.blockFuelKg) : null;
    const arrivalOverride = isNum(opts.arrivalFuelKg) ? Math.max(0, opts.arrivalFuelKg) : null;
    const altnMin = Math.max(0, isFinite(opts.altnMin) ? opts.altnMin : 30);
    const elevFt = isFinite(opts.airportElevFt) ? opts.airportElevFt : 0;
    const holdingAltFt = elevFt + FUEL_HOLDING_AGL_FT;
    const isaDevC = opts.isaDevC || 0;
    const windKt = opts.windKt || 0;
    const climbVsFactor = isNum(opts.climbVsFactor) && opts.climbVsFactor > 0 ? opts.climbVsFactor : 1;
    const descentVsFactor = isNum(opts.descentVsFactor) && opts.descentVsFactor > 0 ? opts.descentVsFactor : 1;
    const cruiseMachFactor = isNum(opts.cruiseMachFactor) && opts.cruiseMachFactor > 0 ? opts.cruiseMachFactor : 1;
    const computeForFl = (fl) => {
        const cruiseFt = fl * 100;
        let mach, tasKt, gsKt;
        let tripFuel = 2500;
        let contingencyFuel = contOverride !== null ? contOverride : tripFuel * FUEL_CONTINGENCY_PCT;
        let alternateFuel = FUEL_GO_AROUND_KG;
        let holdingFuel = 0;
        let climb, descent, trip, alternatePlan, holdFlow;
        const path = verticalPath(opts, fl, zfw);
        let cruiseTimeH = 0, cruiseFlowKgH = 0, avgWeight = zfw;
        for (let it = 0; it < 12; it++) {
            const reserves = contingencyFuel + alternateFuel + holdingFuel;
            const extraFuelInput = extraRequired + optional(tripFuel, reserves);
            const landingW = zfw + reserves + extraFuelInput;
            alternatePlan = diversionPlan(model, opts.alternate, landingW - alternateFuel / 2);
            const newAltn = alternatePlan ? alternatePlan.tripFuel : altnMin > 0 ?
                FUEL_GO_AROUND_KG + fuelTableInterp(model.alternateTable, {massKg:landingW,isaDevC}) * altnMin / 60 : 0;
            holdFlow = fuelTableInterp(model.holdingTable, { altFt: holdingAltFt, massKg: landingW, isaDevC });
            const newHold = reserveOverride !== null ? reserveOverride : holdFlow * FUEL_HOLDING_MIN / 60;
            const landingW2 = zfw + contingencyFuel + newAltn + newHold + extraFuelInput;
            const takeoffW = zfw + tripFuel + contingencyFuel + newAltn + newHold + extraFuelInput;
            avgWeight = (takeoffW + landingW2) / 2;
            // Distances depend on speeds and wind. Re-evaluate the fuel at the iterated mass.
            const current = verticalPath(opts, path.peak / 100, avgWeight);
            climb = current.climb;
            trip = mission(opts, fl, avgWeight, current);
            descent = trip.descent;
            ({mach, tasKt, gsKt, flow:cruiseFlowKgH, hours:cruiseTimeH} = trip);
            const newTrip = trip.burn;
            const newCont = contOverride !== null ? contOverride : newTrip * FUEL_CONTINGENCY_PCT;
            const converged = Math.abs(newTrip - tripFuel) < 1 &&
                Math.abs(newAltn - alternateFuel) < 1 &&
                Math.abs(newHold - holdingFuel) < 1;
            tripFuel = newTrip;
            contingencyFuel = newCont;
            alternateFuel = newAltn;
            holdingFuel = newHold;
            if (converged) break;
        }
        const airTimeMin = climb.timeMin + cruiseTimeH * 60 + descent.timeMin;
        const taxiInMin = opts.taxiInMin ?? FUEL_DEFAULT_TAXI_IN_MIN;
        const blockTimeMin = airTimeMin + taxiMin + taxiInMin;
        const reserveSum = contingencyFuel + alternateFuel + holdingFuel;
        const minBlockFuel = tripFuel + taxiFuel + reserveSum + extraRequired;
        const extraOptional = optional(tripFuel, reserveSum);
        const extraEffective = extraRequired + extraOptional;
        const blockFuel = minBlockFuel + extraOptional;
        const arrivalFuel = reserveSum + extraEffective;
        const brakeReleaseFuel = blockFuel - taxiFuel;
        const tow = zfw + brakeReleaseFuel;
        const lw = zfw + arrivalFuel;
        const mzfw = massInfo.mzfw || massInfo.mtow;
        const maxZfwByWeight = Math.min(mzfw, massInfo.mtow - brakeReleaseFuel,
            massInfo.mlw - arrivalFuel);
        const maxPayload = Math.max(0, maxZfwByWeight - oew);
        return {
            vertical: {climb, descent}, step: trip.step, short: !!path.short, infeasible: !!path.infeasible,
            fl: Math.round(path.peak / 100), ci: opts.ci, mach: mach, tasKt: tasKt, cruiseGsKt: gsKt,
            climbTimeMin: climb.timeMin, cruiseTimeMin: cruiseTimeH * 60, descentTimeMin: descent.timeMin,
            airTimeMin, blockTimeMin, taxiMin, taxiInMin,
            cruiseFlowKgH: cruiseFlowKgH, avgWeight: avgWeight,
            tripFuel: tripFuel, taxiFuel: taxiFuel, taxiIdleFuel: taxiIdleFuel, apuFuel: apuFuel,
            contingencyFuel: contingencyFuel, alternateFuel: alternateFuel, holdingFuel: holdingFuel,
            extraFuel: extraEffective, blockFuel: blockFuel, arrivalFuel: arrivalFuel,
            extraRequired, extraOptional, minBlockFuel, minTakeoff:minBlockFuel - taxiFuel,
            alternatePlan, holdFlow, extraInputFuel: Math.max(0, extraOptional - tankeringFuel), melFuel: melFuel, atcFuel: atcFuel,
            wxxFuel: wxxFuel, tankeringFuel: Math.min(extraOptional, tankeringFuel),
            climbVsFactor: climbVsFactor, descentVsFactor: descentVsFactor, cruiseMachFactor: cruiseMachFactor,
            payload: payload, zfw: zfw, tow: tow, lw: lw, maxPayload: maxPayload,
            holdingAltFt: holdingAltFt, altnMin: alternatePlan?.airTimeMin ?? altnMin, windKt: windKt, isaDevC: isaDevC
        };
    };

    const tableFl = (model.cruiseTable && model.cruiseTable.fl) || [200, 390];
    const minFl = tableFl[0], maxFl = Math.min(tableFl[tableFl.length - 1], Math.floor(model.performance.ceilingFt / 100));
    const altOverrideFt = isNum(opts.cruiseAltFt) && opts.cruiseAltFt > 0 ? opts.cruiseAltFt : null;
    let fl, plan;
    if (altOverrideFt !== null) {
        fl = Math.max(minFl, Math.min(maxFl, Math.round(altOverrideFt / 100)));
        plan = computeForFl(fl);
    } else {
        fl = Math.max(minFl, Math.min(maxFl, 350));
        plan = computeForFl(fl);
        for (let k = 0; k < 4; k++) {
            const nextFl = Math.max(minFl, Math.min(maxFl, fuelOptimalFl(model, plan.avgWeight, opts.distanceNm)));
            if (nextFl === fl) break;
            fl = nextFl;
            plan = computeForFl(fl);
        }
    }
    return plan;
}

// Keep native FMC numbers in the UI and OFP. Convert only when costing time.
const FUEL_DEFAULT_TAXI_IN_MIN = 8;

function ciPolicy(model) {
    return model.costIndex;
}

function normalizeCi(model, value) {
    return Math.max(0, Math.min(ciPolicy(model).max, Math.round(Number(value) || 0)));
}

function kgPerHourPerCi(model) {
    // Boeing $/h divided by cents/lb gives units of 100 lb/h.
    return ciPolicy(model).unit === '100 lb/h' ? 100 * 0.45359237 : 60;
}

function referenceCi(model) {
    const p = ciPolicy(model);
    if (p.fuelPricePerKg > 0 && p.timeCostPerHour >= 0)
        return normalizeCi(model, p.timeCostPerHour / p.fuelPricePerKg / kgPerHourPerCi(model));
    return p.nominal;
}

function dispatchCost(plan, model, ci) {
    return plan.tripFuel + normalizeCi(model, ci) * kgPerHourPerCi(model) * plan.airTimeMin / 60;
}

function blockDuration(value) {
    const m = String(value || '').trim().match(/^(\d{1,2})(?::?(\d{2}))?$/);
    if (!m || Number(m[2]) >= 60) return null;
    return (60 * Number(m[1]) + Number(m[2] || 0)) || null;
}

// Only include the part of each wind sample between TOC and TOD.
function cruiseWinds(opts, start, end) {
    const winds = [];
    let offset = 0;
    for (const leg of opts.legs || []) {
        const nm = Math.min(end, offset + leg.nm) - Math.max(start, offset);
        if (nm > 0) winds.push({ nm, wind: leg.wind ?? opts.windKt ?? 0 });
        offset += leg.nm;
    }
    return winds;
}

function economicCruise(opts, fl, massKg, start, end) {
    const { model, ci = 0, isaDevC = 0 } = opts;
    const index = normalizeCi(model, ci);
    const timeKgH = index * kgPerHourPerCi(model);
    const grid = model.cruiseTable.mach;
    const maxIas = Math.min(model.performance.vmoKt, fl < 100 ? 250 : Infinity);
    const winds = cruiseWinds(opts, start, end);
    const sound = fuelTasForMach(1, fl * 100, isaDevC);
    const limit = Math.min(model.performance.mmo, grid[grid.length - 1],
        trueKt(maxIas, fl * 100, isaDevC) / sound);
    function evaluate(mach) {
        const tasKt = sound * mach;
        let nm = 0, hours = 0;
        for (const leg of winds) {
            nm += leg.nm;
            hours += leg.nm / Math.max(100, tasKt + leg.wind);
        }
        const gsKt = hours > 0 ? nm / hours : Math.max(100, tasKt + (opts.windKt || 0));
        const flow = fuelTableInterp(model.cruiseTable, { fl, mach, massKg, isaDevC });
        return { mach, tasKt, gsKt, flow, cost: (flow + timeKgH) / gsKt };
    }
    // Maximum CI selects the fastest speed allowed by the available envelope.
    if (limit <= grid[0] || index === ciPolicy(model).max) return evaluate(limit);
    const points = grid.filter(m => m <= limit).map(evaluate);
    if (points[points.length-1].mach < limit) points.push(evaluate(limit));
    let best = 0;
    for (let i = 1; i < points.length; ++i)
        if (points[i].cost < points[best].cost) best = i;
    // Refine the minimum of the sampled cost curve within its adjacent cells.
    const a = points[best - 1], b = points[best], c = points[best + 1];
    let mach = b.mach;
    if (a && c && Math.abs(c.mach + a.mach - 2*b.mach) < 1e-6) {
        const curvature = a.cost + c.cost - 2 * b.cost;
        if (curvature > 1e-10) mach += (c.mach - a.mach) * (a.cost - c.cost) / (4 * curvature);
    }
    mach = Math.round(mach * (opts.cruiseMachFactor || 1) * 1000) / 1000;
    return evaluate(Math.max(grid[0], Math.min(limit, mach)));
}

function routeLevels(opts, base) {
    const grid = opts.model.cruiseTable.fl;
    const limit = Math.min(grid[grid.length - 1], climbLimit(opts.model, base.avgWeight));
    const east = opts.course < 180;
    // Approximate domestic metric tracks and conventional odd/even levels elsewhere.
    const levels = opts.metric ? (east ? [217,236,256,276,291,311,331,351,371,391,411] :
        [207,226,246,266,281,301,321,341,361,381,401]) :
        Array.from({length:12}, (_,i) => (east ? 210 : 200) + i * 20);
    return levels.filter(fl => fl >= grid[0] && fl <= limit && fl <= base.fl + 30);
}

function dispatchLevels(opts, base) {
    const fixed = opts.cruiseAltFt || base.short || !Number.isFinite(opts.course);
    const levels = fixed ? [] : routeLevels(opts, base);
    const candidates = levels.sort((a,b) => Math.abs(a-base.fl) - Math.abs(b-base.fl)).slice(0,3);
    if (!candidates.length) candidates.push(base.fl);
    return {fixed,candidates};
}

async function optimizeDispatch(opts, base, sample, stale) {
    const {fixed,candidates} = dispatchLevels(opts,base);
    const plans = [];
    // Compare all alternatives at the same price of time, even if their schedule CIs differ.
    const priceCi = opts.manualCi ?? referenceCi(opts.model);
    const cost = p => dispatchCost(p, opts.model, priceCi);
    const late = p => opts.scheduledBlockMin && !Number.isFinite(opts.manualCi)
        ? Math.max(0, Math.round((p.blockTimeMin - opts.scheduledBlockMin) * 60)) : 0;
    const compare = (a,b) => late(a) - late(b) || cost(a) - cost(b);
    for (const fl of candidates) {
        if (stale()) return null;
        const wx = await sample(fl);
        if (stale()) return null;
        const p = solveDispatch(opts, {...base, fl}, wx);
        plans.push({p, wx});
    }
    const usable = plans.filter(x => x.wx.available);
    const pool = usable.length ? usable : plans;
    pool.sort((a,b) => compare(a.p,b.p));
    let best = pool[0];
    if (!fixed && opts.distanceNm >= 1200) {
        const cruise = (opts.route || []).filter(w => w.section === 'ENR' && !w.procedure &&
            w.cumNm >= opts.distanceNm * .35 && w.cumNm <= opts.distanceNm * .8);
        for (const lower of pool) {
            const higher = pool.find(x => x.p.fl === lower.p.fl + 20);
            if (!higher || !cruise.length) continue;
            const wx = higher.wx;
            const weather = {legs:wx.legs, windKt:wx.componentKt || 0, isaDevC:wx.isaDevC || 0};
            for (const fraction of [.5,.7]) {
                const delta = w => Math.abs(w.cumNm - opts.distanceNm * fraction);
                const fix = cruise.reduce((a,b) => delta(a) < delta(b) ? a : b);
                const step = {name:fix.name, nm:fix.cumNm, fl:higher.p.fl, weather};
                const p = solveDispatch({...opts, step}, {...base,fl:lower.p.fl}, lower.wx);
                if (p.step && late(p) <= late(best.p) && cost(p) < cost(best.p) - 5) best = {p, wx:lower.wx};
            }
        }
    }
    return best;
}

// Fuel limits the allowed payload, and the payload in turn affects fuel burn.
// Keep a complete dispatch for each trial so rounding or a level change cannot
// leave the displayed cargo out of sync with the computed weights.
async function dispatchWithLoad(opts, base, autoCargo, sample, stale) {
    let closest = null, error = Infinity, previous = null;
    const tried = new Set();
    for (let pass = 0; pass < 8; pass++) {
        const result = await optimizeDispatch(opts, base, sample, stale);
        if (!result || stale()) return null;
        result.autoBlockMin = Math.round(base.blockTimeMin);
        if (!autoCargo) return result;
        const {cargoKg} = plannedLoad(opts.model, opts.pax, null, result.p.maxPayload);
        const residual = cargoKg - opts.cargoKg;
        const diff = Math.abs(residual);
        if (diff < error || (diff === error && residual > 0)) {
            closest = result;
            error = diff;
        }
        if (!diff) break;
        tried.add(opts.cargoKg);
        // Interpolate between opposite errors to avoid oscillating on long routes.
        let next = cargoKg;
        if (previous && previous.residual * residual < 0) {
            const fraction = residual / (residual - previous.residual);
            const estimate = Math.round(opts.cargoKg + fraction * (previous.kg - opts.cargoKg));
            if (!tried.has(estimate)) next = estimate;
        }
        if (tried.has(next)) break;
        previous = {kg:opts.cargoKg, residual};
        opts = {...opts, cargoKg:next};
        base = baselinePlan(opts);
    }
    return closest;
}

function baselinePlan(opts) {
    const base = computeFuelPlan({ ...opts, ci: referenceCi(opts.model),
        legs: [], windKt: 0, isaDevC: 0 });
    base.scheduledBlockMin = opts.scheduledBlockMin || Math.round(base.blockTimeMin);
    return base;
}

function solveDispatch(opts, base, wx) {
    const policy = ciPolicy(opts.model);
    const target = base.scheduledBlockMin;
    const manual = Number.isFinite(opts.manualCi);
    const inputs = { ...opts, cruiseAltFt: base.short ? (opts.cruiseAltFt || 35000) : base.fl * 100,
        windKt: wx.componentKt || 0, legs: wx.legs, isaDevC: wx.isaDevC || 0 };
    const trial = ci => computeFuelPlan({ ...inputs, ci });
    let plan;
    // A still-air estimate is for display only. Wind affects ECON Mach, but
    // should not implicitly change the operator's price of time.
    if (manual || !opts.scheduledBlockMin) {
        plan = trial(manual ? normalizeCi(opts.model, opts.manualCi) : referenceCi(opts.model));
    } else {
        // Find the lowest CI meeting the target. At saturation use the fastest
        // attainable time, then back off to the first CI giving the same result.
        let low = 0, high = policy.autoMax;
        const slow = trial(low);
        if (slow.blockTimeMin <= target || slow.cruiseTimeMin === 0) {
            plan = slow;
        } else {
            plan = trial(high);
            const deadline = Math.max(target, plan.blockTimeMin) + 0.5 / 60;
            while (low < high) {
                const mid = Math.floor((low + high) / 2);
                const candidate = trial(mid);
                if (candidate.blockTimeMin <= deadline) {
                    high = mid;
                    plan = candidate;
                } else low = mid + 1;
            }
        }
    }
    plan.ciMode = manual ? 'MANUAL' : 'AUTO';
    plan.ciClamped = manual && plan.ci !== opts.manualCi;
    plan.scheduledBlockMin = target;
    plan.inputs = { ...inputs, ci: plan.ci };
    return plan;
}

async function flightImpacts(plan, weatherAt) {
    const rows = {};
    if (!plan || !plan.inputs) return rows;
    const opts = plan.inputs, model = opts.model;
    const grid = model.cruiseTable.fl;
    function add(key, overrides) {
        const p = computeFuelPlan({ ...opts, ...overrides, step: overrides.cruiseAltFt ? null : opts.step });
        if (overrides.cruiseAltFt && p.short) return;
        const seconds = Math.round(p.airTimeMin * 60);
        rows[key] = {
            time_enroute: seconds, time_difference: seconds - Math.round(plan.airTimeMin * 60),
            enroute_burn: Math.round(p.tripFuel), burn_difference: Math.round(p.tripFuel) - Math.round(plan.tripFuel),
            ramp_fuel: Math.round(p.blockFuel), initial_fl: p.fl, initial_tas: Math.round(p.tasKt),
            initial_mach: p.mach.toFixed(2), cost_index: p.ci
        };
    }
    for (const delta of [-60, -40, -20, 20, 40, 60]) {
        const fl = plan.fl + delta;
        if (fl < grid[0] || fl > grid[grid.length - 1] || fl * 100 > model.performance.ceilingFt) continue;
        const wx = await weatherAt(fl);
        if (plan.windCompKt != null && !wx.available) continue;
        add((delta < 0 ? 'minus_' : 'plus_') + Math.abs(delta * 100) + 'ft',
            { cruiseAltFt: fl * 100, windKt: wx.componentKt || 0, isaDevC: wx.isaDevC || 0, legs: wx.legs });
    }
    if (plan.ci > 0) add('lower_ci', { ci: 0 });
    const policy = ciPolicy(model);
    if (plan.ci < policy.max) add('higher_ci', { ci: Math.min(policy.max, Math.max(policy.autoMax, plan.ci + 10)) });
    if (plan.zfw + 1000 <= model.mass.mzfw) add('zfw_plus_1000', { zfwOverrideKg: plan.zfw + 1000 });
    if (plan.zfw - 1000 >= model.mass.oew) add('zfw_minus_1000', { zfwOverrideKg: plan.zfw - 1000 });
    return rows;
}

// Route ranking, the navigation log and the OFP use the same end-of-leg
// wind, constrained IAS and mid-leg altitude for the TAS/GS correction.
function airLegSpeed(a,b,weather,defaultTas,isaDevC) {
    const altitude = ((a.altFt || 0) + (b.altFt || 0)) / 2;
    const tas = b.ias ? trueKt(b.ias,altitude,b.isa ?? isaDevC) : defaultTas;
    const track = fuelBearingDeg(a.lat,a.lon,b.lat,b.lon);
    const angle = ((Number(weather?.wind_dir) || 0) - track) * Math.PI / 180;
    const comp = -(Number(weather?.wind_speed_kt) || 0) * Math.cos(angle);
    return {track,tas,comp,gs:Math.max(100,tas + comp)};
}

function airDistanceNm(legs) {
    return legs.reduce((sum,l)=>sum+(l.gs ? l.dist*l.tas/l.gs : 0),0);
}

function dispatchTimes(plan, departure) {
    const taxiOutSec = (plan?.taxiMin ?? 0) * 60;
    const taxiInSec = (plan?.taxiInMin ?? 0) * 60;
    const airSec = Math.round((plan?.airTimeMin || 0) * 60);
    const blockSec = airSec + taxiOutSec + taxiInSec;
    const scheduledSec = Math.round((plan?.scheduledBlockMin || 0) * 60) || blockSec;
    const scheduledAir = Math.max(0, scheduledSec - taxiOutSec - taxiInSec);
    const at = sec => departure == null ? '' : String(departure + sec);
    return { taxiOutSec, taxiInSec, airSec, blockSec, scheduledSec, scheduledAir,
        schedOut: at(0), schedOff: at(taxiOutSec), schedOn: at(scheduledSec - taxiInSec),
        schedIn: at(scheduledSec), estOn: at(taxiOutSec + airSec), estIn: at(blockSec) };
}

// Keep the original SM value for category thresholds and fractional displays.
function statuteMileVisibility(metar) {
    const obs = String(metar || '').split(/\s(?:TEMPO|BECMG|NOSIG|RMK)\b/i)[0];
    const match = obs.match(/(?:^|\s)([PM]?)(?:(?:(\d+)\s+)?(\d+)\/([1-9]\d*)|(\d+))SM(?=\s|=|$)/i);
    if (!match) return null;
    const [, prefix, whole, numerator, denominator, integer] = match;
    const miles = integer ? Number(integer) : Number(whole || 0) + Number(numerator) / Number(denominator);
    const limit = prefix.toUpperCase();
    const label = integer || (whole ? whole + ' ' : '') + numerator + '/' + denominator;
    return {miles, limit, label};
}

// Preserve the SDK report even when no wind group can be parsed.
function airportReport(raw, now = Date.now()) {
    const metar = String(raw || '').trim();
    const observation = metar.split(/\s(?:TEMPO|BECMG|NOSIG|RMK)\b/)[0];
    const fields = { metar, metar_time: '', metar_visibility: '', metar_ceiling: '', metar_category: '' };
    const stamp = observation.match(/\b(\d\d)(\d\d)(\d\d)Z\b/);
    if (stamp) {
        const date = new Date(now);
        const candidates = [-1, 0, 1].map(offset => Date.UTC(date.getUTCFullYear(),
            date.getUTCMonth() + offset, +stamp[1], +stamp[2], +stamp[3]))
            .filter(t => new Date(t).getUTCDate() === +stamp[1] && t <= now + 3600000);
        const latest = Math.max(...candidates);
        if (now - latest < 7 * 86400000) fields.metar_time = new Date(latest).toISOString().replace('.000Z', 'Z');
    }
    const vis = observation.match(/(?:^|\s)(\d{4})(?:NDV)?(?=\s|=|$)/);
    const cavok = /\bCAVOK\b/.test(observation);
    const sm = vis || cavok ? null : statuteMileVisibility(observation);
    if (vis || cavok) fields.metar_visibility = cavok ? 9999 : Number(vis[1]);
    else if (sm) fields.metar_visibility = Math.round(sm.miles * 1609.344);
    const layers = [...observation.matchAll(/\b(?:BKN|OVC|VV)(\d{3})/g)].map(m => Number(m[1]) * 100);
    if (layers.length) fields.metar_ceiling = Math.min(...layers);
    if (fields.metar_visibility !== '' && (layers.length || cavok || /\b(?:SKC|NSC|CLR|FEW\d{3}|SCT\d{3})\b/.test(observation))) {
        const miles = sm?.miles ?? fields.metar_visibility / 1609.344;
        const ft = fields.metar_ceiling === '' ? Infinity : fields.metar_ceiling;
        const below = threshold => miles < threshold || (miles === threshold && sm?.limit === 'M');
        fields.metar_category = ft < 500 || below(1) ? 'lifr' : ft < 1000 || below(3) ? 'ifr'
            : ft <= 3000 || miles < 5 || (miles === 5 && sm?.limit !== 'P') ? 'mvfr' : 'vfr';
    }
    return fields;
}
