#!/usr/bin/env python
"""Export fuel/performance lookup tables from the aerox package.

Run with the conda environment that has `aerox` installed, e.g.:
    D:\\anacoda\\envs\\aerox\\python.exe tools/export_aerox_fuel.py

Output: res/webmap/assets/fuel/<ICAO>.json and index.json
Tables are sampled from aerox.models.build_fuel_model (LGPL-3.0, see aerox-0.11/LICENSE).
"""

from __future__ import annotations

import json
import math
from pathlib import Path

import numpy as np

from aerox import aero, load_aircraft
from aerox.models import build_fuel_model
from aerox.models.drag import build_parabolic_polar
from aerox.models.fuel import available_fuel_models

ROOT = Path(__file__).resolve().parents[1]
OUT_DIR = ROOT / "res" / "webmap" / "assets" / "fuel"

# Requested aircraft with chosen engine and calibration handling.
# `borrow` duplicates the calibrated TSFC/idle flow from another aerox calibration
# when the type itself has no calibration (marked as estimated in the output).
TARGETS = [
    {"code": "A19N", "engine": "LEAP-1A26", "borrow": ("A20N", "LEAP-1A26")},
    {"code": "A20N", "engine": "LEAP-1A26"},
    {"code": "A21N", "engine": "PW1133G-JM"},
    {"code": "A332"},
    {"code": "A333"},
    {"code": "A342", "engine": "CFM56-5C2", "tsfc": 1.645182730807296e-05, "borrowLabel": "A333/mixed"},
    {"code": "A343", "engine": "CFM56-5C4/P", "tsfc": 1.645182730807296e-05, "borrowLabel": "A333/mixed"},
    {"code": "B738"},
    {"code": "B77W"},
    {"code": "B77L", "engine": "GE90-115B", "tsfc": 1.5748855002519558e-05, "borrowLabel": "B77W/ge90_115b"},
]

# MZFW values missing (null) in aerox records; filled with typical published values.
MZFW_ESTIMATES = {
    "A19N": 60300,
    "A20N": 64300,
    "A21N": 75600,
    "A332": 170000,
    "A333": 175000,
    "A342": 169000,
    "A343": 178000,
    "B738": 62731,
    "B77W": 237682,
    "B77L": 209106,
}

ISA_DEVS = [-20, -10, 0, 10, 20]
HOLDING_ALT_FT = list(range(0, 20001, 500))
ALTN_SPEED_KT = 220
ALTN_ALT_FT = 11000


def kin_dict(ac):
    k = ac.kinematic
    out = {}
    for name in dir(k):
        if name.startswith("_"):
            continue
        val = getattr(k, name)
        if callable(val):
            continue
        if isinstance(val, (int, float, str, bool)) or val is None:
            out[name] = val
    return out


def mass_grid(ac):
    step = 2000 if ac.mtow <= 120000 else 5000
    start = int(ac.oew // step) * step
    if start < ac.oew:
        start += step
    if start > ac.mtow:
        start = int(ac.oew)
    vals = list(range(start, int(ac.mtow) + 1, step))
    if not vals or vals[-1] < ac.mtow:
        vals.append(int(ac.mtow))
    return vals


def mach_grid(ac):
    cruise = float(ac.kinematic.cruise_mach or 0.78)
    mmo = float(ac.mmo or 0.85)
    lo = max(0.50, round((cruise - 0.06) * 100) / 100)
    hi = min(mmo, round((cruise + 0.06) * 100) / 100)
    vals = [round(x, 2) for x in np.arange(lo, hi + 1e-9, 0.01)]
    if not any(abs(v - cruise) < 1e-6 for v in vals):
        vals.append(round(cruise, 2))
        vals.sort()
    return vals


def build_model(target):
    code = target["code"]
    ac = load_aircraft(code)
    tsfc = target.get("tsfc")
    borrowed = target.get("borrowLabel")
    if "borrow" in target:
        ref_code, ref_eng = target["borrow"]
        ref = build_fuel_model(ref_code, engine=ref_eng)
        tsfc = ref.tsfc
        borrowed = f"{ref_code}/{ref.calibration}"
    model = build_fuel_model(code, engine=target.get("engine"), tsfc=tsfc)
    return ac, model, borrowed


def sample_cruise(model, fls, machs, masses, dts):
    fl, mach, mass, dt = np.meshgrid(fls, machs, masses, dts, indexing="ij")
    h = fl * 100.0 * 0.3048
    with np.errstate(all="ignore"):
        ff = model.fuel_flow(
            mach=mach.ravel(),
            h=h.ravel(),
            mass=mass.ravel(),
            dT=dt.ravel(),
        )
    return np.round(ff.reshape(fl.shape) * 3600.0, 1).ravel().tolist()


def phase_speed_vs(k, fl, climb=True):
    """Return (is_mach, speed, vs_fpm) for the given flight level."""
    if climb:
        if fl < 50:
            return False, k.climb_to_fl50_ias, k.climb_to_fl50_vs
        if fl < 150:
            return False, k.climb_to_fl150_ias, k.climb_to_fl150_vs
        if fl < 240:
            return False, k.climb_to_fl240_ias, k.climb_to_fl240_vs
        return True, k.mach_climb_mach, k.mach_climb_vs
    if fl > 240:
        return True, k.descent_to_fl240_mach, k.descent_to_fl240_vs
    if fl > 100:
        return False, k.descent_to_fl100_ias, k.descent_to_fl100_vs
    return False, k.approach_ias, k.approach_vs


def sample_holding(model, ac, masses, dts):
    """Level fuel flow at green-dot (min drag) speed for the given altitude grid."""
    polar = build_parabolic_polar(ac)
    cl_opt = math.sqrt(polar.cd0 / polar.k) if polar.k > 0 else 0.7
    area = ac.wing.area
    mass_arr = np.repeat(np.asarray(masses, dtype=float), len(dts))
    dt_arr = np.tile(np.asarray(dts, dtype=float), len(masses))
    out = []
    for alt_ft in HOLDING_ALT_FT:
        h = alt_ft * 0.3048
        h_arr = np.full(len(mass_arr), h, dtype=float)
        rho = aero.atmos(h_arr, dt_arr)[1]
        tas = np.sqrt(2.0 * mass_arr * aero.g0 / (rho * area * cl_opt))
        ff = model.fuel_flow(tas=tas, h=h_arr, mass=mass_arr, dT=dt_arr)
        out.extend(np.round(np.asarray(ff) * 3600.0, 1).tolist())
    return out


def sample_alternate(model, masses, dts):
    """Level fuel flow at 220 kt and FL110 (11000 ft)."""
    mass_arr = np.repeat(np.asarray(masses, dtype=float), len(dts))
    dt_arr = np.tile(np.asarray(dts, dtype=float), len(masses))
    h = ALTN_ALT_FT * 0.3048
    h_arr = np.full(len(mass_arr), h, dtype=float)
    tas = np.full(len(mass_arr), ALTN_SPEED_KT * 0.514444, dtype=float)
    ff = model.fuel_flow(tas=tas, h=h_arr, mass=mass_arr, dT=dt_arr)
    return np.round(np.asarray(ff) * 3600.0, 1).tolist()


def sample_climb_descent(model, ac, fls, masses, dts, climb=True):
    k = ac.kinematic
    mass_len = len(masses)
    dt_len = len(dts)
    out = []
    for fl in fls:
        h = fl * 100.0 * 0.3048
        is_mach, speed, vs_fpm = phase_speed_vs(k, fl, climb=climb)
        h_arr = np.full(mass_len * dt_len, h, dtype=float)
        mass_arr = np.repeat(np.asarray(masses, dtype=float), dt_len)
        dt_arr = np.tile(np.asarray(dts, dtype=float), mass_len)
        vs = vs_fpm * 0.00508 * (1.0 if climb else -1.0)
        if is_mach:
            ff = model.fuel_flow(
                mach=np.full(mass_len * dt_len, float(speed)),
                h=h_arr, mass=mass_arr, vs=vs, dT=dt_arr,
            )
        else:
            cas_mps = float(speed) * 0.514444
            tas = aero.cas2tas(cas_mps, h_arr, dt_arr)
            ff = model.fuel_flow(
                tas=tas, h=h_arr, mass=mass_arr, vs=vs, dT=dt_arr,
            )
        out.extend(np.round(np.asarray(ff) * 3600.0, 1).tolist())
    return out


def build_phases(k):
    climb = [
        {"fromFt": 0, "toFt": 5000, "speedType": "ias", "speed": k.climb_to_fl50_ias, "vsFpm": k.climb_to_fl50_vs},
        {"fromFt": 5000, "toFt": 15000, "speedType": "ias", "speed": k.climb_to_fl150_ias, "vsFpm": k.climb_to_fl150_vs},
        {"fromFt": 15000, "toFt": 24000, "speedType": "ias", "speed": k.climb_to_fl240_ias, "vsFpm": k.climb_to_fl240_vs},
        {"fromFt": 24000, "toFt": None, "speedType": "mach", "speed": k.mach_climb_mach, "vsFpm": k.mach_climb_vs},
    ]
    descent = [
        {"fromFt": None, "toFt": 24000, "speedType": "mach", "speed": k.descent_to_fl240_mach, "vsFpm": k.descent_to_fl240_vs},
        {"fromFt": 24000, "toFt": 10000, "speedType": "ias", "speed": k.descent_to_fl100_ias, "vsFpm": k.descent_to_fl100_vs},
        {"fromFt": 10000, "toFt": 0, "speedType": "ias", "speed": k.approach_ias, "vsFpm": k.approach_vs},
    ]
    return climb, descent


def main():
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    index = {"source": "aerox 0.11 (LGPL-3.0)", "aircraft": {}, "families": {"A330": ["A332", "A333"], "A340": ["A342", "A343"]}}
    for target in TARGETS:
        code = target["code"]
        ac, model, borrowed = build_model(target)
        k = ac.kinematic
        masses = mass_grid(ac)
        machs = mach_grid(ac)
        max_fl = (int(ac.ceiling or 41000) // 100 // 10) * 10
        cruise_fls = list(range(200, max_fl + 1, 10))
        profile_fls = list(range(0, max_fl + 1, 10))
        mzfw = ac.mzfw if ac.mzfw is not None else MZFW_ESTIMATES.get(code)
        mzfw_est = ac.mzfw is None and mzfw is not None
        climb, descent = build_phases(k)
        cruise_fuel = sample_cruise(model, cruise_fls, machs, masses, ISA_DEVS)
        climb_fuel = sample_climb_descent(model, ac, profile_fls, masses, ISA_DEVS, climb=True)
        descent_fuel = sample_climb_descent(model, ac, profile_fls, masses, ISA_DEVS, climb=False)
        holding_fuel = sample_holding(model, ac, masses, ISA_DEVS)
        alternate_fuel = sample_alternate(model, masses, ISA_DEVS)
        doc = {
            "icao": code,
            "name": getattr(ac, "aircraft", None) or getattr(ac, "name", None) or code,
            "iata": getattr(ac, "iata", None),
            "engine": model.engine,
            "calibration": model.calibration,
            "calibrationBorrowedFrom": borrowed,
            "fuelModelParams": {
                "tsfc": model.tsfc,
                "idleFuelFlowKgPerSec": model.idle_fuel_flow,
                "referenceThrustN": model.reference_thrust,
                "nEngines": model.n_engines,
                "idleFuelFlowTotalKgPerHour": round(model.n_engines * model.idle_fuel_flow * 3600.0, 1),
            },
            "mass": {
                "oew": ac.oew, "mtow": ac.mtow, "mlw": ac.mlw,
                "mzfw": mzfw, "mfc": ac.mfc,
                "mzfwEstimated": mzfw_est,
            },
            "performance": {
                "cruiseMach": k.cruise_mach, "cruiseTasKt": k.cruise_tas,
                "cruiseRangeNm": k.cruise_range_nm,
                "vmoKt": ac.vmo, "mmo": ac.mmo, "ceilingFt": ac.ceiling,
                "paxMax": getattr(ac.pax, "max", None) if getattr(ac, "pax", None) else None,
                "wingAreaM2": getattr(ac.wing, "area", None), "wingSpanM": getattr(ac.wing, "span", None),
            },
            "kinematics": kin_dict(ac),
            "climbPhases": climb,
            "descentPhases": descent,
            "cruiseTable": {
                "dims": ["fl", "mach", "massKg", "isaDevC"],
                "fl": cruise_fls, "mach": machs, "massKg": masses, "isaDevC": ISA_DEVS,
                "fuelKgH": cruise_fuel,
            },
            "climbTable": {
                "dims": ["fl", "massKg", "isaDevC"],
                "fl": profile_fls, "massKg": masses, "isaDevC": ISA_DEVS,
                "fuelKgH": climb_fuel,
            },
            "descentTable": {
                "dims": ["fl", "massKg", "isaDevC"],
                "fl": profile_fls, "massKg": masses, "isaDevC": ISA_DEVS,
                "fuelKgH": descent_fuel,
            },
            "holdingTable": {
                "dims": ["altFt", "massKg", "isaDevC"],
                "notes": "Level fuel flow at green-dot (min drag) speed, clean config",
                "altFt": HOLDING_ALT_FT, "massKg": masses, "isaDevC": ISA_DEVS,
                "fuelKgH": holding_fuel,
            },
            "alternateTable": {
                "dims": ["massKg", "isaDevC"],
                "notes": "Level fuel flow at 220 kt, FL110 (11000 ft)",
                "speedKt": ALTN_SPEED_KT, "altFt": ALTN_ALT_FT,
                "massKg": masses, "isaDevC": ISA_DEVS,
                "fuelKgH": alternate_fuel,
            },
        }
        path = OUT_DIR / f"{code}.json"
        path.write_text(json.dumps(doc, ensure_ascii=False, separators=(",", ":")), encoding="utf8")
        index["aircraft"][code] = {
            "name": doc["name"], "engine": doc["engine"], "calibration": doc["calibration"],
            "calibrationBorrowedFrom": borrowed,
            "cruiseMach": k.cruise_mach, "cruiseTasKt": k.cruise_tas,
            "mtow": ac.mtow, "mlw": ac.mlw, "mzfw": mzfw, "oew": ac.oew, "mfc": ac.mfc,
        }
        print(f"{code}: engine={doc['engine']} cal={doc['calibration']} borrowed={borrowed} "
              f"masses={len(masses)} machs={len(machs)} fls={len(cruise_fls)} "
              f"size={path.stat().st_size/1024:.1f}KB")
    (OUT_DIR / "index.json").write_text(json.dumps(index, ensure_ascii=False, indent=1), encoding="utf8")
    print("Index written:", OUT_DIR / "index.json")


if __name__ == "__main__":
    main()
