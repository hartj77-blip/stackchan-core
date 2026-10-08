#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
# SPDX-License-Identifier: BSL-1.0
"""Screenshot every screen on the robot in each theme, and check the navigation.

    tools/ui_tour.py OUT_DIR [--themes default,aqua,luna,terminal] [--apps clock,lights,...]
    tools/ui_tour.py OUT_DIR --nav-only        just the navigation checks

It drives the robot through its remote API (/api/<tier>/...), the same router a
finger goes through, and leaves it as it found it:

  - themes are switched with POST theme {"name"}, which isn't saved; the theme
    that was showing comes back at the end;
  - it never taps anything that saves a setting or acts on the world: no
    Settings rows (only the home tiles, which open pages), no LED colours, no
    light scenes, no Bedtime, no Shuffle / Continue, no alarm Test or Delete;
  - apps open with POST open {"app"}, which starts from the face.

For each theme it saves PNGs (OUT_DIR/<theme>/NN_name.png) and a contact sheet
(OUT_DIR/sheet_<theme>.png), then runs the navigation checks and prints
PASS / FAIL for each:

  - a face swipe opens the launcher; an app opened from it sits on top; edge
    Back returns to the launcher; edge Back again is the face
  - Settings: a home tile opens its page; edge Back returns home
  - an app opened with POST open leaves nothing hidden under it

Environment:
    STACKCHAN_HOST   the robot's address (required)
    STACKCHAN_TIER   gemini / roombot / serverbot (default: ask the robot)
    STACKCHAN_TOKEN  the remote token, if the firmware has one

Needs Pillow (PNG and the sheets). Media that's playing keeps playing.
"""

import argparse
import io
import json
import os
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

HOST = os.environ.get("STACKCHAN_HOST", "")
TOKEN = os.environ.get("STACKCHAN_TOKEN", "")
TIERS = ("gemini", "roombot", "serverbot")
THEMES = ("default", "aqua", "luna", "terminal")

# Apps to open in each theme, by tier (launcher ids). Left out on purpose:
# bedtime (turns the lights off), shuffle / continue (start playback).
APPS = {
    "gemini": ["music", "head", "leds", "settings", "photobooth", "nfc"],
    "roombot": ["clock", "calendar", "media", "weather", "lights", "emotes", "photobooth", "nfc", "head", "leds",
                "settings"],
    "serverbot": ["server", "glance", "head", "leds", "settings"],
}

# Where content starts under each theme's header (Skin::content_y()) and the
# first launcher entry, for the taps the checks need.
CONTENT_Y = {"default": 44, "aqua": 40, "luna": 39, "terminal": 18}
FIRST_APP = {"default": (54, 80), "aqua": (38, 165), "luna": (70, 58), "terminal": (100, 56)}

_tier = os.environ.get("STACKCHAN_TIER", "")


def headers(extra=None):
    h = dict(extra or {})
    if TOKEN:
        h["Authorization"] = f"Bearer {TOKEN}"
    return h


def tier():
    global _tier
    if _tier:
        return _tier
    for t in TIERS:
        try:
            with urllib.request.urlopen(urllib.request.Request(f"http://{HOST}/api/{t}/diag", headers=headers()),
                                        timeout=5):
                _tier = t
                return t
        except urllib.error.HTTPError as e:
            if e.code in (401, 403):
                sys.exit(f"{HOST} runs {t} and wants a token: set STACKCHAN_TOKEN")
        except OSError:
            pass
    sys.exit(f"no Stack-chan answering at {HOST}")


def call(method, path, body=None, timeout=15):
    data = json.dumps(body).encode() if body is not None else None
    req = urllib.request.Request(f"http://{HOST}/api/{tier()}/{path}", data=data, method=method,
                                 headers=headers({"Content-Type": "application/json"} if data else None))
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return r.read()


def status():
    return json.loads(call("GET", "status"))


def post(path, body, settle=0.6):
    call("POST", path, body)
    time.sleep(settle)


def tap(x, y):
    post("tap", {"x": x, "y": y})


def swipe(x, y, dx, dy=0):
    post("swipe", {"x": x, "y": y, "dx": dx, "dy": dy})


def edge_back():
    swipe(5, 120, 120)


def face():
    post("open", {"app": "face"}, 0.4)


def shot():
    from PIL import Image

    return Image.open(io.BytesIO(call("GET", "screenshot.bmp", timeout=20))).convert("RGB")


class Tour:
    def __init__(self, out, theme):
        self.dir = Path(out) / theme
        self.dir.mkdir(parents=True, exist_ok=True)
        self.n = 0
        self.saved = []

    def save(self, name):
        self.n += 1
        img = shot()
        path = self.dir / f"{self.n:02d}_{name}.png"
        img.save(path)
        self.saved.append((name, img))
        return img


def sheet(out, theme, saved):
    from PIL import Image, ImageDraw

    cols = 4
    rows = (len(saved) + cols - 1) // cols
    w, h, lab = 320, 240, 18
    sheet_img = Image.new("RGB", (cols * (w + 4), rows * (h + lab + 4)), (40, 40, 40))
    d = ImageDraw.Draw(sheet_img)
    for i, (name, img) in enumerate(saved):
        x, y = (i % cols) * (w + 4), (i // cols) * (h + lab + 4)
        d.text((x + 4, y + 3), name, fill=(220, 220, 220))
        sheet_img.paste(img, (x, y + lab))
    path = Path(out) / f"sheet_{theme}.png"
    sheet_img.save(path)
    return path


def tour(out, theme, apps):
    t = Tour(out, theme)
    face()
    t.save("face")
    # The launcher: every page, until a swipe comes back to the first.
    swipe(160, 120, -120)
    first = t.save("launcher_p1")
    for p in range(2, 8):
        swipe(200, 120, -120)
        if list(shot().getdata())[::97] == list(first.getdata())[::97]:
            break
        t.save(f"launcher_p{p}")
    face()
    post("open", {"app": "quick"})
    t.save("quick")
    post("open", {"app": "settings"})
    t.save("settings")
    cy = CONTENT_Y[theme]
    for i in range(6):  # the home tiles: they only open pages
        tap(6 + (i % 2) * 157 + 75, cy + (i // 2) * 64 + 30)
        t.save(f"settings_{i}")
        edge_back()
    for app in apps:
        try:
            post("open", {"app": app}, 1.5)
        except urllib.error.HTTPError as e:
            print(f"  {app}: {e.code} (not on this firmware?)")
            continue
        t.save(app)
    face()
    return t.saved


def check(name, ok, detail=""):
    print(f"  {'PASS' if ok else 'FAIL'}  {name}{'  (' + detail + ')' if detail and not ok else ''}")
    return ok


def nav_checks(theme):
    ok = True
    face()
    swipe(160, 120, 120)  # either direction opens the launcher
    s = status()
    ok &= check("face swipe opens the launcher", s.get("screens") == 1, f"screens={s.get('screens')}")
    tap(*FIRST_APP[theme])
    s = status()
    ok &= check("an app from the launcher sits on top of it", s.get("screens", 0) >= 2, f"screens={s.get('screens')}")
    edge_back()
    s = status()
    ok &= check("edge Back returns to the launcher", s.get("screens") == 1, f"screens={s.get('screens')}")
    edge_back()
    s = status()
    ok &= check("edge Back on the launcher is the face", s.get("screens") == 0, f"screens={s.get('screens')}")
    post("open", {"app": "settings"})
    tap(81, CONTENT_Y[theme] + 30)  # the first home tile
    s = status()
    ok &= check("a Settings tile opens its page", s.get("screens") == 2, f"screens={s.get('screens')}")
    edge_back()
    s = status()
    ok &= check("edge Back returns to Settings home", s.get("screens") == 1, f"screens={s.get('screens')}")
    face()
    swipe(160, 120, -120)
    post("open", {"app": "leds"})
    s = status()
    ok &= check("open from the launcher leaves nothing under", s.get("screens") == 1, f"screens={s.get('screens')}")
    face()
    return ok


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("out")
    ap.add_argument("--themes", default=",".join(THEMES))
    ap.add_argument("--apps", default="")
    ap.add_argument("--nav-only", action="store_true")
    a = ap.parse_args()
    if not HOST:
        sys.exit("set STACKCHAN_HOST to the robot's address")
    themes = [t.strip().lower() for t in a.themes.split(",") if t.strip()]
    apps = [x for x in a.apps.split(",") if x] or APPS.get(tier(), [])
    was = status().get("theme", "")
    print(f"{HOST}: {tier()}, showing {was or '?'}")
    all_ok = True
    try:
        for theme in themes:
            post("theme", {"name": theme}, 0.8)
            print(f"{theme}:")
            if not a.nav_only:
                saved = tour(a.out, theme, apps)
                print(f"  {len(saved)} screens -> {sheet(a.out, theme, saved)}")
            all_ok &= nav_checks(theme)
    finally:
        face()
        if was:
            post("theme", {"name": was}, 0.3)  # a plain switch: the clock decides Graphite again
            print(f"theme back to {was}")
    sys.exit(0 if all_ok else 1)


if __name__ == "__main__":
    main()
