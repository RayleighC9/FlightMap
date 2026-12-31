"""Convert one local eAIP CSV release into the offline web route catalogue."""
import csv
import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def export():
    data = {}
    for path in sorted((ROOT / "thirdparty/eAIP").glob("*.csv")):
        with path.open(encoding="utf-8-sig", newline="") as source:
            reader = csv.reader(source)
            title, fields = next(reader)[0], next(reader)
            effective = re.search(r"EFF(\d{12})UTC", title)[1]
            cycle = re.search(r"Nr(\d{4})", path.stem)[1]
            if data.setdefault("effectiveUtc", effective) != effective or data.setdefault("cycle", cycle) != cycle:
                raise ValueError("Use a single eAIP release")
            kind = {"Destination AD": "outbound", "Departure AD": "inbound"}.get(fields[1],
                    "transit" if title.startswith("Overflying") else "regional")
            records = data.setdefault(kind, [])
            for row in reader:
                if not row or not row[0].strip():
                    continue
                code = row[0].strip()
                ports = row[1].split() if kind in ("inbound", "outbound") else []
                for route in row[2 if ports else 1].split("/"):
                    via = " ".join(route.upper().split())
                    if via:
                        records.append([code, ports, via])
    for key in ("outbound", "inbound", "regional", "transit"):
        if not data.get(key):
            raise ValueError("Missing " + key)
    output = ROOT / "res/webmap/assets/eaip-routes.json"
    output.write_text(json.dumps(data, ensure_ascii=False, separators=(",", ":")), encoding="utf-8")


if __name__ == "__main__":
    export()
