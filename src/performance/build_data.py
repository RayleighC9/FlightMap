"""Offline export. No simulator files or network needed. Requires PyYAML."""
import csv
import json
import re
import shutil
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
AERO = ROOT / "thirdparty/aerox-0.11"
DATA = AERO / "src/aerox/data"
OPT = ROOT / "thirdparty/OPT_737-master"
OUT = HERE / "data"


def aircraft():
    import yaml
    with (DATA / "engines/engines.csv").open(encoding="utf-8-sig", newline="") as f:
        thrust = {e["name"]: int(float(e["max_thrust"])) for e in csv.DictReader(f)
                  if e["max_thrust"]}
    # Restrict to known airframe/engine families. Static thrust is per engine.
    extra = {"A318": ["CFM56-5B9/P"], "A319": ["CFM56-5B7/P"],
             "A20N": ["LEAP-1A26/26E1"], "B772": ["GE90-90B", "PW4090", "Trent 892"]}
    # Boeing 777X ACAP section 1.3 supplies equivalent thrust, not an
    # installed thrust curve. Expose it only in the experimental provider.
    thrust["GE9X-105B1A"] = round(105000 * 4.448221615)
    types = ("A318 A319 A19N A320 A20N A321 A21N A332 A333 A338 A339 "
             "B733 B734 B735 B736 B737 B738 B739 B37M B38M B39M B3XM "
             "B772 B773 B77L B77W B77F B778 B779").split()
    for code in types:
        if code == "B77F":
            # EASA IM.A.003 section 6. Lower bound is a model cutoff, not OEW.
            yield dict(icao=code, name="Boeing 777F", minKg=175000, maxKg=347814,
                       area=427.8, span=64.8,
                       engines={e: thrust[e] for e in ("GE90-110B1", "GE90-115B")},
                       source="EASA IM.A.003 + AeroX 0.11")
            continue
        if code == "A19N":
            r = json.loads((ROOT / "res/webmap/assets/fuel/A19N.json").read_text(encoding="utf8"))
            yield dict(icao=code, name="Airbus A319neo", minKg=r["mass"]["oew"],
                       maxKg=r["mass"]["mtow"], area=r["performance"]["wingAreaM2"],
                       span=r["performance"]["wingSpanM"], engines={"LEAP-1A26": thrust["LEAP-1A26/26E1"]},
                       source="FlightMap A19N + AeroX 0.11")
            continue
        file = DATA / f"aircraft/yml/turbofan/{code.lower()}.yml"
        r = yaml.safe_load(file.read_text(encoding="utf8"))
        names = [r["engine"]["default"], *extra.get(code, []), *r["engine"]["options"]]
        if code == "B773":
            names = ["Trent 892", "PW4090", "GE90-90B"]
        if code == "B77L":
            names = ["GE90-110B1", "GE90-115B"]
        engines = {name: thrust[name] for name in names if name in thrust}
        if not engines:
            raise ValueError(code)
        minimum = 200000 if code == "B778" else r["oew"]
        source = "AeroX 0.11 + Boeing 777X BET" if code in ("B778", "B779") else "AeroX 0.11"
        yield dict(icao=code, name={"B77L": "Boeing 777-200LR", "B772": "Boeing 777-200/ER",
                                    "A320": "Airbus A320"}.get(code, r["aircraft"]),
                   minKg=minimum, maxKg=r["mtow"], area=r["wing"]["area"],
                   span=r["wing"]["span"], engines=engines, source=source)


def opt_tables(mode):
    # Read numeric initializers only. Keep null cells and signed corrections.
    text = (OPT / f"OPTCore/PerformanceCalculation/Data/TOPerf{mode}.cs").read_text(encoding="utf-8-sig")

    def table(key):
        body = re.search(r"\b" + key + r"\s*=\s*new\(\)\s*\{(.*?)\};", text, re.S)
        if not body:
            raise ValueError(key)
        rows = {}
        for row in body[1].splitlines():
            if not row.strip().startswith("{"):
                continue
            fields = [None if x == "null" else int(x) for x in re.findall(r"-?\d+|null", row)]
            x, values = fields[0], fields[1:]
            if key.startswith("Flaps"):
                if len(values) != 3:
                    raise ValueError(row)
                rows[x] = values
            else:
                rows[x] = dict(zip(values[::2], values[1::2], strict=True))
        if not rows:
            raise ValueError(key)
        return rows

    return {"base": {flap: table(f"Flaps{flap}VSpeeds") for flap in (1, 5, 10, 15, 25)},
            "alt": [table("DensAltCorr" + v) for v in ("V1", "Vr", "V2")],
            "slope": table("SlopeCorr"), "wind": table("WindCorr"), "mcg": table("Vmcg")}


def export_runways():
    # Index both ends. Never resolve an ambiguous identifier by CSV row order.
    lengths = {}
    with (OPT / "OPTCore/AirfieldsData/Data/runways.csv").open(encoding="utf-8-sig", newline="") as f:
        for row in csv.DictReader(f):
            airport = row["airport_ident"].strip().upper()
            feet = row["length_ft"].strip()
            if not airport or row["closed"] != "0" or not feet.isdigit() or not 0 < int(feet) <= 32808:
                continue
            for field in ("le_ident", "he_ident"):
                end = re.fullmatch(r"(\d{1,2})([A-Z]?)", row[field].strip().upper())
                if end and 1 <= int(end[1]) <= 36:
                    key = (airport, end[1].zfill(2) + end[2])
                    lengths.setdefault(key, set()).add(int(feet))
    index = {}
    for (airport, end), values in sorted(lengths.items()):
        if len(values) == 1:
            index.setdefault(airport, {})[end] = next(iter(values))
    write("runways.js", "FlightMapRunwayFeet", index, "OPT_737 runways.csv · length_ft")


def write(name, var, rows, license_name):
    body = json.dumps(rows, ensure_ascii=False, allow_nan=False, separators=(",", ":"))
    (OUT / name).write_text(f"// Generated by build_data.py · {license_name}\n"
                            f"globalThis.{var} = {body};\n", encoding="utf8")


if __name__ == "__main__":
    OUT.mkdir(exist_ok=True)
    export_runways()
    write("aircraft.js", "FlightMapAirframes", list(aircraft()), "AeroX 0.11 · LGPL-3.0-only")
    write("opt737.js", "FlightMapOpt737", {m.upper(): opt_tables(m) for m in ("Max", "24K", "22K")},
          "OPT_737 · MIT")
    shutil.copyfile(AERO / "LICENSE", OUT / "LICENSE-AeroX.txt")
    shutil.copyfile(OPT / "LICENSE.txt", OUT / "LICENSE-OPT_737.txt")
