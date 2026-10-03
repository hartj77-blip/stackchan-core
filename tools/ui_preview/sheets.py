#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
# SPDX-License-Identifier: BSL-1.0
"""PPM shots -> PNG, plus contact sheets: one per screen (the four themes
side by side) and one per theme (every screen)."""
import sys
from pathlib import Path
from PIL import Image

out = Path(sys.argv[1])
THEMES = ["default", "aqua", "luna", "terminal"]
shots = {}
for p in sorted(out.glob("*.ppm")):
    screen, theme = p.stem.split("__")
    im = Image.open(p).convert("RGB")
    im.save(p.with_suffix(".png"))
    p.unlink()
    shots.setdefault(screen, {})[theme] = im
for screen, by in shots.items():
    sheet = Image.new("RGB", (4 * 324, 244), (60, 60, 60))
    for i, t in enumerate(THEMES):
        if t in by:
            sheet.paste(by[t], (i * 324 + 2, 2))
    sheet.save(out / f"sheet_{screen}.png")
names = sorted(shots)
for t in THEMES:
    cols = 4
    rows = (len(names) + cols - 1) // cols
    sheet = Image.new("RGB", (cols * 324, rows * 244), (60, 60, 60))
    for i, n in enumerate(names):
        if t in shots[n]:
            sheet.paste(shots[n][t], ((i % cols) * 324 + 2, (i // cols) * 244 + 2))
    sheet.save(out / f"theme_{t}.png")
print(f"{len(names)} screens x {len(THEMES)} themes -> {out}")
