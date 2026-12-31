"""Compare FlightMap ECON speeds against an independent fine AeroX Mach sweep.

Run with the same Python environment as tools/export_aerox_fuel.py and Node.
This checks interpolation and units, not aircraft FMS fidelity.
"""
import json
from pathlib import Path
import subprocess
import sys

import numpy as np

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from export_aerox_fuel import TARGETS, build_model, mach_grid


def reference_cases():
    for target in TARGETS:
        code = target["code"]
        aircraft, model, _ = build_model(target)
        grid = mach_grid(aircraft)
        mach = np.linspace(grid[0], grid[-1], round((grid[-1]-grid[0])*10000)+1)
        for fl, load, dev in [(310, .72, -7), (345, .84, 6), (350, .8, 0), (370, .76, 10)]:
            height = fl * 30.48
            mass = load * aircraft.mtow
            sound = (1.4*287.05287*(max(216.65, 288.15-.0065*height)+dev))**.5 * 3600/1852
            flow = model.fuel_flow(mach=mach, h=np.full_like(mach, height),
                                   mass=np.full_like(mach, mass), dT=np.full_like(mach, dev))*3600
            for wind in [-45, 0, 45]:
                for ci in [0, 10, 30, 80, 150]:
                    time_cost = ci * (45.359237 if code.startswith("B") else 60)
                    best = np.argmin((flow+time_cost)/(mach*sound+wind))
                    yield dict(code=code, fl=fl, mass=mass, ci=ci, windKt=wind,
                               isaDevC=dev, reference=float(mach[best]))


if __name__ == "__main__":
    cases = list(reference_cases())
    js = """
    const fs=require('fs'), vm=require('vm'), env=vm.createContext({});
    vm.runInContext(fs.readFileSync('res/webmap/js/flightPlan.js','utf8'),env);
    const rows=JSON.parse(fs.readFileSync(0,'utf8'));
    console.log(JSON.stringify(rows.map(r=>{
        const model=require('./res/webmap/assets/fuel/'+r.code+'.json');
        return env.economicCruise({...r,model},r.fl,r.mass,0,500).mach;
    })));
    """
    actual = json.loads(subprocess.check_output(["node", "-e", js], cwd=ROOT,
                                                input=json.dumps(cases), text=True))
    assert len(actual) == len(cases)
    errors = np.abs(np.array(actual)-[r["reference"] for r in cases])
    print(f"{len(cases)} cases: mean {errors.mean():.5f}, max {errors.max():.5f} Mach")
    worst = int(errors.argmax())
    print("Largest difference:", cases[worst], actual[worst])
    assert errors.max() <= .003
