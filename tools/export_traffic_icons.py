#!/usr/bin/env python3
"""Export top-view traffic silhouette icons from the aerox aircraft geometry.

Development-only tool: run with the conda `aerox` environment, e.g.
    D:/anacoda/envs/aerox/python.exe tools/export_traffic_icons.py

Writes white-on-transparent PNG icons (64x64) to
res/webmap/assets/traffic_icons/<icao>.png plus index.json listing the
available ICAO type codes. The frontend tints the white silhouettes with CSS.
"""

import json
import struct
import zlib
from pathlib import Path

import numpy as np
from aerox import get_available_aircraft, load_aircraft, plot

ROOT = Path(__file__).resolve().parent.parent
OUT_DIR = ROOT / "res" / "webmap" / "assets" / "traffic_icons"
OUT_SIZE = 64
SUPERSAMPLE = 4
PAD_FRAC = 0.05


def write_png_rgba(path: Path, rgba: np.ndarray) -> None:
    h, w, _ = rgba.shape
    raw = b"".join(b"\x00" + rgba[y].tobytes() for y in range(h))

    def chunk(tag: bytes, data: bytes) -> bytes:
        return (
            struct.pack(">I", len(data))
            + tag
            + data
            + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
        )

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 9))
    png += chunk(b"IEND", b"")
    path.write_bytes(png)


def render_top_mask(aircraft) -> np.ndarray:
    size = OUT_SIZE * SUPERSAMPLE
    geometry = plot.aircraft_geometry(aircraft, coarse=True)
    pts = geometry.points()
    min_x, max_x = float(pts[:, 0].min()), float(pts[:, 0].max())
    min_y, max_y = float(pts[:, 1].min()), float(pts[:, 1].max())
    length = max(max_x - min_x, 1e-3)
    span = max(max_y - min_y, 1e-3)
    pad = size * PAD_FRAC
    scale = (size - 2.0 * pad) / max(length, span)
    cx = (min_x + max_x) / 2.0
    cy = (min_y + max_y) / 2.0

    mask = np.zeros((size, size), dtype=bool)
    for part in geometry.parts:
        for face in part.faces:
            if face.shape[0] < 3:
                continue
            # Top projection: x = longitudinal (nose up on the icon), y = lateral
            xs = size / 2.0 + (face[:, 1] - cy) * scale
            ys = size / 2.0 + (face[:, 0] - cx) * scale
            area2 = float(np.sum(xs * np.roll(ys, -1) - np.roll(xs, -1) * ys))
            if abs(area2) < 1e-9:
                continue
            if area2 < 0:
                xs = xs[::-1]
                ys = ys[::-1]
            x0 = max(0, int(np.floor(xs.min())))
            x1 = min(size - 1, int(np.ceil(xs.max())))
            y0 = max(0, int(np.floor(ys.min())))
            y1 = min(size - 1, int(np.ceil(ys.max())))
            if x1 < x0 or y1 < y0:
                continue
            gx, gy = np.meshgrid(
                np.arange(x0, x1 + 1) + 0.5, np.arange(y0, y1 + 1) + 0.5
            )
            inside = np.ones(gx.shape, dtype=bool)
            n = len(xs)
            for i in range(n):
                j = (i + 1) % n
                ex = xs[j] - xs[i]
                ey = ys[j] - ys[i]
                inside &= (ex * (gy - ys[i]) - ey * (gx - xs[i])) >= -1e-9
            mask[y0 : y1 + 1, x0 : x1 + 1] |= inside

    alpha = mask.reshape(OUT_SIZE, SUPERSAMPLE, OUT_SIZE, SUPERSAMPLE).mean(
        axis=(1, 3)
    )
    a8 = np.clip(np.round(alpha * 255), 0, 255).astype(np.uint8)
    rgba = np.zeros((OUT_SIZE, OUT_SIZE, 4), dtype=np.uint8)
    rgba[..., :3] = 255
    rgba[..., 3] = a8
    return rgba


def main() -> None:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    codes = sorted(get_available_aircraft())
    available = []
    for code in codes:
        try:
            aircraft = load_aircraft(code)
            rgba = render_top_mask(aircraft)
        except Exception as exc:  # skip aircraft without usable geometry
            print(f"skip {code}: {exc}")
            continue
        write_png_rgba(OUT_DIR / f"{code.lower()}.png", rgba)
        available.append(code)
    (OUT_DIR / "index.json").write_text(
        json.dumps(available, indent=2) + "\n", encoding="utf-8"
    )
    print(f"wrote {len(available)} icons to {OUT_DIR}")


if __name__ == "__main__":
    main()
