#!/usr/bin/env python
"""Export fuel/performance lookup tables from the aerox package.

Run with the conda environment containing the AeroX dependencies, e.g.:
    D:\\anacoda\\envs\\aerox\\python.exe tools/export_aerox_fuel.py

Output: res/webmap/assets/fuel/<ICAO>.json and index.json
Tables are sampled from aerox.models.build_fuel_model (LGPL-3.0, see thirdparty/aerox-0.11/LICENSE).
"""

from __future__ import annotations

import json
import math
import sys
from dataclasses import replace
from pathlib import Path
from tempfile import TemporaryDirectory

import numpy as np

ROOT = Path(__file__).resolve().parents[1]
OUT_DIR = ROOT / "res" / "webmap" / "assets" / "fuel"
# Use the same aircraft and engine data as the repository, even if the
# Python environment also has a different version installed.
sys.path.insert(0, str(ROOT / "thirdparty" / "aerox-0.11" / "src"))
from aerox import aero, load_aircraft
from aerox.models import build_fuel_model
from aerox.models.drag import build_parabolic_polar
from aerox.models.fuel import MACH_EXPONENT, REFERENCE_MACH

LIMITS = json.loads(Path(__file__).with_name("aircraft_limits.json").read_text(encoding="utf8"))
FUEL_KG_PER_LITRE = 0.785
GP7270_SOURCE = "https://www.scribd.com/document/929996967/2018-Engine-Values-Book-EVB-2018-IBA"

# Borrow only effective TSFC. AeroX derives idle flow and reference thrust
# from the target engine. All airframes retain their own drag and kinematics.
TARGETS = [
    {"code": "BCS1", "borrow": ("A20N", "PW1127G-JM")},
    {"code": "BCS3", "borrow": ("A20N", "PW1127G-JM")},
    {"code": "A318", "engineVariant": "CFM56-5B9/3", "borrow": ("A319", None)},
    {"code": "A319"},
    {"code": "A320"},
    {"code": "A321"},
    {"code": "A19N", "engine": "LEAP-1A26", "borrow": ("A20N", "LEAP-1A26")},
    {"code": "A20N", "engine": "LEAP-1A26"},
    {"code": "A21N", "engine": "PW1133G-JM"},
    {"code": "A332"},
    {"code": "A333"},
    {"code": "A338", "borrow": ("A333", None), "speedLimitsFrom": "A339", "iata": "338"},
    {"code": "A339", "borrow": ("A333", None)},
    {"code": "A342", "engine": "CFM56-5C2", "borrow": ("A333", None)},
    {"code": "A343", "engine": "CFM56-5C4/P", "borrow": ("A333", None)},
    {"code": "A345", "borrow": ("A333", None)},
    {"code": "A346", "borrow": ("A333", None)},
    {"code": "A359"},
    {"code": "A35K", "borrow": ("A359", None)},
    # GP7270 cruise SFC at M0.85, lb/(lbf h), normalized to AeroX's M0.80.
    {"code": "A388", "cruiseSfc": 0.560, "sfcMach": 0.85, "sfcSource": GP7270_SOURCE},
    {"code": "B737"},
    {"code": "B738"},
    {"code": "B739"},
    {"code": "B37M", "borrow": ("A20N", "LEAP-1A26")},
    {"code": "B38M", "borrow": ("A20N", "LEAP-1A26")},
    {"code": "B39M", "engine": "LEAP-1B28", "borrow": ("A20N", "LEAP-1A26")},
    {"code": "B744"},
    {"code": "B748", "borrow": ("B789", None)},
    {"code": "B772", "name": "Boeing 777-200ER", "iata": "772"},
    {"code": "B77L", "engine": "GE90-115B", "borrow": ("B77W", "GE90-115B")},
    {"code": "B77W"},
    {"code": "B788", "borrow": ("B789", None)},
    {"code": "B789"},
    {"code": "B78X"},
]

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
    vals = [round(x, 3) for x in np.arange(lo, hi + 1e-9, 0.002)]
    if not any(abs(v - cruise) < 1e-6 for v in vals):
        vals.append(round(cruise, 3))
        vals.sort()
    return vals


def build_model(target):
    code = target["code"]
    ac = load_aircraft(code)
    limits = LIMITS["aircraft"].get(code, {})
    ac = replace(ac, mtow=limits.get("mtow", ac.mtow), mfc=limits.get("fuelLitres", ac.mfc),
                 mzfw=limits.get("mzfw", ac.mzfw))
    if "speedLimitsFrom" in target:
        ref = load_aircraft(target["speedLimitsFrom"])
        ac = replace(ac, vmo=ac.vmo or ref.vmo, mmo=ac.mmo or ref.mmo)
    if "engineVariant" in target:
        # The A318 airframe lists the generic CFM56-5B9. The engine table
        # stores the certified subvariants individually.
        variant = target["engineVariant"]
        if not variant.startswith(ac.engine.default + "/"):
            raise ValueError(f"{variant} does not match {ac.engine.default}")
        ac = replace(ac, engine=replace(ac.engine, default=variant))
    tsfc = borrowed = None
    if "borrow" in target:
        ref_code, ref_eng = target["borrow"]
        ref = build_fuel_model(ref_code, engine=ref_eng)
        tsfc = ref.tsfc
        borrowed = f"{ref_code}/{ref.calibration}"
    elif "cruiseSfc" in target:
        tsfc = (target["cruiseSfc"] / (9.80665 * 3600)
                * (REFERENCE_MACH / target["sfcMach"]) ** MACH_EXPONENT)
    model = build_fuel_model(ac, engine=target.get("engine"), tsfc=tsfc)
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
    return np.round(ff.reshape(fl.shape) * 3600.0, 2).ravel().tolist()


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
    profiles = json.loads(Path(__file__).with_name("ci_profiles.json").read_text(encoding="utf8"))["aircraft"]
    for target in TARGETS:
        p = profiles[target["code"]]
        if p["unit"] not in ("kg/min", "100 lb/h") or not 0 < p["nominal"] <= p["autoMax"] <= p["max"]:
            raise ValueError(f"Invalid CI settings for {target['code']}")
        if "timeCostPerHour" in p or "fuelPricePerKg" in p:
            if not (p.get("timeCostPerHour", -1) >= 0 and p.get("fuelPricePerKg", 0) > 0):
                raise ValueError(f"Invalid cost pair for {target['code']}")
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=OUT_DIR) as folder:
        export_tables(profiles, Path(folder))


def export_tables(profiles, folder):
    index = {"source": "aerox 0.11 (LGPL-3.0)", "aircraft": {}, "families": {
        "A220": ["BCS1", "BCS3"],
        "A320": ["A318", "A319", "A320", "A321", "A19N", "A20N", "A21N"],
        "A330": ["A332", "A333", "A338", "A339"],
        "A340": ["A342", "A343", "A345", "A346"],
        "A350": ["A359", "A35K"], "A380": ["A388"],
        "B737": ["B737", "B738", "B739", "B37M", "B38M", "B39M"],
        "B747": ["B744", "B748"], "B777": ["B772", "B77L", "B77W"],
        "B787": ["B788", "B789", "B78X"],
    }}
    empty = {"icao": "", "name": "", "iata": "", "engine": "", "empty": True,
             "costIndex": None, "mass": None, "performance": None, "kinematics": None,
             "cruiseTable": None, "climbTable": None, "descentTable": None,
             "holdingTable": None, "alternateTable": None}
    (folder / "EMPTY.json").write_text(json.dumps(empty, separators=(",", ":")), encoding="utf8")
    index["aircraft"]["EMPTY"] = {"name": "", "empty": True}
    for target in TARGETS:
        code = target["code"]
        limits = LIMITS["aircraft"].get(code, {})
        if not (limits.get("mzfw") or load_aircraft(code).mzfw):
            print(f"{code}: skipped, no documented maximum zero fuel weight")
            continue
        ac, model, borrowed = build_model(target)
        mzfw = ac.mzfw
        if not ac.oew < mzfw <= ac.mlw <= ac.mtow or not ac.mfc:
            raise ValueError(f"{code}: inconsistent aircraft limits")
        # AeroX stores litres. FlightMap and the OFP compare fuel mass in kg.
        capacity_kg = round(ac.mfc * FUEL_KG_PER_LITRE)
        source = LIMITS["sources"][limits["source"]] if "mzfw" in limits else "AeroX 0.11"
        wake = {"super": "J", "heavy": "H", "medium": "M", "light": "L"}[ac.icao_wtc]
        k = ac.kinematic
        masses = mass_grid(ac)
        machs = mach_grid(ac)
        max_fl = (int(ac.ceiling or 41000) // 100 // 10) * 10
        cruise_fls = list(range(200, max_fl + 1, 10))
        profile_fls = list(range(0, max_fl + 1, 10))
        climb, descent = build_phases(k)
        cruise_fuel = sample_cruise(model, cruise_fls, machs, masses, ISA_DEVS)
        climb_fuel = sample_climb_descent(model, ac, profile_fls, masses, ISA_DEVS, climb=True)
        descent_fuel = sample_climb_descent(model, ac, profile_fls, masses, ISA_DEVS, climb=False)
        holding_fuel = sample_holding(model, ac, masses, ISA_DEVS)
        alternate_fuel = sample_alternate(model, masses, ISA_DEVS)
        doc = {
            "icao": code,
            "costIndex": profiles[code],
            "name": target.get("name") or ac.aircraft or code,
            "iata": target.get("iata") or str(ac.iata or "").split("/")[0].strip(),
            "wakeCategory": wake,
            "engine": model.engine or ac.engine.default,
            "calibration": model.calibration,
            "calibrationBorrowedFrom": borrowed,
            "fuelEstimated": model.calibration is None,
            "tsfcSource": target.get("sfcSource") or borrowed or f"{code}/{model.calibration}",
            "fuelModelParams": {
                "tsfc": model.tsfc,
                "idleFuelFlowKgPerSec": model.idle_fuel_flow,
                "referenceThrustN": model.reference_thrust,
                "nEngines": model.n_engines,
                "idleFuelFlowTotalKgPerHour": round(model.n_engines * model.idle_fuel_flow * 3600.0, 1),
            },
            "mass": {
                "oew": ac.oew, "mtow": ac.mtow, "mlw": ac.mlw,
                "mzfw": mzfw, "mfc": capacity_kg, "fuelCapacityLitres": ac.mfc,
                "fuelDensityKgL": FUEL_KG_PER_LITRE,
                "mzfwEstimated": False, "mzfwSource": source,
                "weightVariant": limits.get("variant"),
            },
            "performance": {
                "cruiseMach": k.cruise_mach, "cruiseTasKt": k.cruise_tas,
                "cruiseRangeNm": k.cruise_range_nm,
                "vmoKt": ac.vmo, "mmo": ac.mmo, "ceilingFt": ac.ceiling,
                "speedLimitsFrom": target.get("speedLimitsFrom"),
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
        path = folder / f"{code}.json"
        path.write_text(json.dumps(doc, ensure_ascii=False, allow_nan=False, separators=(",", ":")), encoding="utf8")
        index["aircraft"][code] = {
            "name": doc["name"], "engine": doc["engine"], "calibration": doc["calibration"],
            "calibrationBorrowedFrom": borrowed, "fuelEstimated": doc["fuelEstimated"],
            "mzfwEstimated": False, "wakeCategory": wake,
            "cruiseMach": k.cruise_mach, "cruiseTasKt": k.cruise_tas,
            "mtow": ac.mtow, "mlw": ac.mlw, "mzfw": mzfw, "oew": ac.oew, "mfc": capacity_kg,
        }
        print(f"{code}: engine={doc['engine']} cal={doc['calibration']} borrowed={borrowed} "
              f"masses={len(masses)} machs={len(machs)} fls={len(cruise_fls)} "
              f"size={path.stat().st_size/1024:.1f}KB")
    for name, codes in index["families"].items():
        index["families"][name] = [code for code in codes if code in index["aircraft"]]
    (folder / "index.json").write_text(json.dumps(index, ensure_ascii=False, indent=1), encoding="utf8")
    for code in [*index["aircraft"], "index"]:
        (folder / f"{code}.json").replace(OUT_DIR / f"{code}.json")
    print(f"Exported {len(index['aircraft']) - 1} aircraft to {OUT_DIR}")


if __name__ == "__main__":
    main()
