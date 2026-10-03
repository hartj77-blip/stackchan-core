#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
# SPDX-License-Identifier: BSL-1.0
"""High-fidelity theme mockups at the robot's 320x240, with live desk data.

    mock.py ART_DIR FONTS_DIR OUT_DIR [DESK_URL]

Drawn the way the firmware will draw them: art from art.py blitted with
alpha, anti-aliased rounded shapes, gradients, 1 px lines, and (Terminal) a
CRT pass over the finished frame.
"""

import datetime
import json
import math
import sys
import urllib.request
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

W, H, S = 320, 240, 4
ART = FONTS = None
OV = CPU = PROB = None


def rgb(h):
    h = h.lstrip("#")
    return tuple(int(h[i:i + 2], 16) for i in (0, 2, 4))


def mix(a, b, t):
    return tuple(int(round(a[i] + (b[i] - a[i]) * t)) for i in range(3))


def col(c):
    return rgb(c) if isinstance(c, str) else c


def font(name, size):
    return ImageFont.truetype(str(FONTS / name), size)


def art(name):
    return Image.open(ART / name).convert("RGBA")


def last(vals):
    return next((v for v in reversed(vals) if v is not None), None)


class Canvas:
    def __init__(self, bg="#000000"):
        self.im = Image.new("RGBA", (W, H), col(bg) + (255,))
        self.d = ImageDraw.Draw(self.im)

    # ---- shapes ----
    def rect(self, x, y, w, h, c):
        if w > 0 and h > 0:
            self.d.rectangle([x, y, x + w - 1, y + h - 1], fill=col(c))

    def frame(self, x, y, w, h, c):
        self.d.rectangle([x, y, x + w - 1, y + h - 1], outline=col(c))

    def hline(self, x, y, w, c):
        self.rect(x, y, w, 1, c)

    def vline(self, x, y, h, c):
        self.rect(x, y, 1, h, c)

    def _mask(self, w, h, draw):
        m = Image.new("L", (w * S, h * S), 0)
        draw(ImageDraw.Draw(m))
        return m.resize((w, h), Image.Resampling.LANCZOS)

    def srrect(self, x, y, w, h, r, c, top_only=False):
        """Anti-aliased rounded rect (fillSmoothRoundRect)."""
        m = self._mask(w, h, lambda d: d.rounded_rectangle([0, 0, w * S - 1, (h + (r if top_only else 0)) * S - 1],
                                                              r * S, fill=255))
        self.im.paste(col(c) + (255,), (x, y), m)

    def srrect_grad(self, x, y, w, h, r, stops, top_only=False):
        m = self._mask(w, h, lambda d: d.rounded_rectangle([0, 0, w * S - 1, (h + (r if top_only else 0)) * S - 1],
                                                              r * S, fill=255))
        g = vgrad_img(w, h, stops)
        self.im.paste(g, (x, y), m)

    def scircle(self, cx, cy, r, c):
        d = int(r * 2 + 2)
        m = self._mask(d, d, lambda dr: dr.ellipse([S, S, (d - 1) * S, (d - 1) * S], fill=255))
        self.im.paste(col(c) + (255,), (int(cx - d / 2), int(cy - d / 2)), m)

    def pie(self, cx, cy, r, parts):
        """parts: [(fraction, colour)] clockwise from 12 o'clock (fillArc)."""
        d = r * 2 + 2
        start = -90.0
        for frac, c in parts:
            end = start + 360 * frac
            m = self._mask(d, d, lambda dr, s=start, e=end: dr.pieslice([S, S, (d - 1) * S, (d - 1) * S], s, e, fill=255))
            self.im.paste(col(c) + (255,), (cx - d // 2, cy - d // 2), m)
            start = end

    def vgrad(self, x, y, w, h, stops):
        self.im.paste(vgrad_img(w, h, stops), (x, y))

    def hgrad(self, x, y, w, h, stops):
        self.im.paste(vgrad_img(h, w, stops).transpose(Image.Transpose.TRANSPOSE), (x, y))

    def blit(self, img, x, y):
        if isinstance(img, str):
            img = art(img)
        self.im.alpha_composite(img, (int(x), int(y)))

    def blit9(self, name, x, y, w, cap=12):
        """Horizontal 3-slice: left cap | stretched middle | right cap."""
        img = art(name)
        ih = img.height
        self.blit(img.crop((0, 0, cap, ih)), x, y)
        mid = img.crop((cap, 0, cap + 1, ih)).resize((max(w - 2 * cap, 1), ih))
        self.blit(mid, x + cap, y)
        self.blit(img.crop((img.width - cap, 0, img.width, ih)), x + w - cap, y)

    # ---- text ----
    def text(self, s, x, y, f, c, anchor="lm", crisp=False, shadow=None):
        if crisp:
            self.d.fontmode = "1"
        if shadow:
            self.d.text((x + shadow[0], y + shadow[1]), s, font=f, fill=col(shadow[2]), anchor=anchor)
        self.d.text((x, y), s, font=f, fill=col(c), anchor=anchor)
        self.d.fontmode = "L"

    def tw(self, s, f):
        return self.d.textlength(s, font=f)

    def fit(self, s, f, w):
        if self.tw(s, f) <= w:
            return s
        while len(s) > 1 and self.tw(s + "...", f) > w:
            s = s[:-1]
        return s + "..."

    # ---- graphs ----
    def line_graph(self, vals, lo, hi, x, y, w, h, c, fill=None, width=1):
        n = len(vals)
        segs, pts = [], []
        for i, v in enumerate(vals):
            if v is None:
                if pts:
                    segs.append(pts)
                pts = []
                continue
            f = min(max((v - lo) / ((hi - lo) or 1), 0), 1)
            pts.append((x + i * (w - 1) / max(n - 1, 1), y + h - 1 - f * (h - 1)))
        if pts:
            segs.append(pts)
        for s in segs:
            if fill:
                for (ax, ay), (bx, _) in zip(s, s[1:] + [s[-1]]):
                    self.rect(int(ax), int(ay), max(int(bx) - int(ax), 1), int(y + h - ay), fill)
            if len(s) > 1:
                self.d.line(s, fill=col(c), width=width)

    def save(self, path):
        self.im.convert("RGB").save(path)


def vgrad_img(w, h, stops):
    stops = [(p, col(c)) for p, c in stops]
    a = np.zeros((h, w, 4), np.uint8)
    for y in range(h):
        t = y / max(h - 1, 1)
        for (p0, c0), (p1, c1) in zip(stops, stops[1:]):
            if t <= p1:
                k = 0 if p1 == p0 else (t - p0) / (p1 - p0)
                a[y, :, :3] = mix(c0, c1, k)
                break
        else:
            a[y, :, :3] = stops[-1][1]
    a[..., 3] = 255
    return Image.fromarray(a, "RGBA")


def clock():
    return "11:49"


def tiles():
    return {t["key"]: t for t in OV["tiles"]}


def level_word(lv):
    return {"ok": "All good", "warn": "Warning", "crit": "Problem"}.get(lv, "")


def services():
    rows = [r for r in PROB["rows"] if r["level"] != "section"]
    return rows


# =============================================================================
# AQUA
# =============================================================================

class Aqua:
    def __init__(self, graphite=False):
        self.g = graphite
        self.name = "graphite" if graphite else "aqua"
        self.f13 = font("DejaVuSans.ttf", 13)
        self.f11 = font("DejaVuSans.ttf", 11)
        self.f10 = font("DejaVuSans.ttf", 10)
        self.b13 = font("DejaVuSans-Bold.ttf", 13)
        self.b11 = font("DejaVuSans-Bold.ttf", 11)
        self.b22 = font("DejaVuSans-Bold.ttf", 22)
        self.pal = "graphite" if graphite else "blue"
        self.sel = "#7A8896" if graphite else "#3875D7"
        self.stripe = "#EEF0F2" if graphite else "#EDF3FE"
        self.lv = {"ok": "#3DBB2E", "warn": "#F29B1D", "crit": "#E2382F", "unknown": "#9A9A9A"}

    def light(self, which):
        """Window chrome: grey in Graphite."""
        return f"{'graphite' if self.g else 'aqua'}_light_{which}.png"

    def status(self, level):
        """Status dots keep their colour in Graphite: they carry meaning."""
        return f"aqua_light_{ {'ok': 'green', 'warn': 'yellow', 'crit': 'red'}.get(level, 'green') }.png"

    def pinstripe(self, c, y0=0, y1=H):
        for y in range(y0, y1):
            c.hline(0, y, W, "#ECECEC" if (y // 2) % 2 else "#F4F4F4")

    def titlebar(self, c, title, back=False, right=None):
        c.vgrad(0, 0, W, 24, [(0, "#F2F2F2"), (0.5, "#DDDDDD"), (1, "#C6C6C6")])
        c.hline(0, 0, W, "#FFFFFF")
        c.hline(0, 23, W, "#7F7F7F")
        c.blit(self.light("red"), 8, 5)
        c.blit(self.light("yellow" if back else "yellow"), 27, 5)
        c.blit(self.light("green"), 46, 5)
        if back:  # yellow carries a back chevron here
            c.d.polygon([(32, 12), (36, 9), (36, 15)], fill=(120, 70, 0))
        c.text(title, W // 2, 12, self.f13, "#000000", "mm", shadow=(0, 1, "#F6F6F6"))
        if right:
            word, lv = right
            w = int(c.tw(word, self.b11)) + 20
            c.blit9("aqua_capsule_clear.png", W - w - 8, 0, w)
            c.scircle(W - w + 1, 12, 3.5, self.lv[lv])
            c.text(word, W - w + 8, 12, self.b11, "#202020")

    def menubar(self, c, extra):
        c.vgrad(0, 0, W, 20, [(0, "#FFFFFF"), (1, "#E6E6E6")])
        c.hline(0, 20, W, "#9A9A9A")
        # our own mark: a small robot face
        c.srrect(8, 4, 13, 12, 3, "#1C1C1C")
        c.rect(11, 8, 2, 2, "#FFFFFF")
        c.rect(16, 8, 2, 2, "#FFFFFF")
        c.rect(12, 12, 5, 1, "#FFFFFF")
        c.text("Server Bot", 28, 10, self.b13, "#000000")
        c.text(extra, 112, 10, self.f13, "#000000")
        # menu extras: mic, battery, clock
        x = W - 8
        c.text(clock(), x, 10, self.f13, "#000000", "rm")
        x -= int(c.tw(clock(), self.f13)) + 10
        c.frame(x - 22, 5, 20, 10, "#202020")
        c.rect(x - 2, 8, 2, 4, "#202020")
        c.rect(x - 20, 7, 15, 6, "#202020")
        x -= 32
        c.srrect(x - 4, 4, 7, 9, 3, "#202020")  # microphone
        c.rect(x - 1, 13, 1, 3, "#202020")
        c.rect(x - 4, 16, 7, 1, "#202020")

    def screen_face(self):
        c = Canvas()
        self.pinstripe(c)
        # The face: dark on the light stripes.
        fg = "#1A1A1A"
        c.rect(80, 66, 32, 2, fg); c.rect(214, 71, 32, 2, fg)
        c.scircle(91, 95, 8, fg); c.scircle(231, 97, 8, fg)
        c.rect(118, 148, 90, 4, fg)
        self.menubar(c, "Pat to talk")
        # mini Dock with live tiles
        t = tiles()
        dx, dy, dw, dh = 62, 200, 196, 34
        c.blit("aqua_dock_mini.png", dx, dy)
        c.blit(self.status(OV["level"]), dx + 8, dy + 10)
        x = dx + 30
        # CPU meter
        c.srrect(x, dy + 7, 10, 20, 2, "#1E1E1E")
        v = float(t["cpu"]["value"] or 0)
        hh = max(int(18 * v / 100), 2)
        c.rect(x + 2, dy + 26 - hh, 6, hh, "#3DDC3D")
        c.text(t["cpu"]["value"] + "%", x + 14, dy + 17, self.b13, "#101010")
        x += 52
        # thermometer
        c.scircle(x + 5, dy + 23, 4.5, "#E2382F")
        c.srrect(x + 3, dy + 6, 5, 16, 2, "#E2382F")
        c.text(t["temp"]["value"] + "°", x + 14, dy + 17, self.b13, "#101010")
        x += 46
        # disk pie
        dv = t["disk"]["bar"]
        c.pie(x + 9, dy + 17, 9, [(dv, "#3A7DE0"), (1 - dv, "#3EC23E")])
        c.text(t["disk"]["value"] + "%", x + 22, dy + 17, self.b13, "#101010")
        return c

    def screen_launcher(self):
        c = Canvas()
        c.blit(Image.open(ART / ("graphite_desktop.jpg" if self.g else "aqua_desktop.jpg")).convert("RGBA"), 0, 0)
        self.menubar(c, "")
        # desktop shortcuts, top right (white labels with a dark halo)
        for i, (lab, ic) in enumerate((("Problems", "problems"), ("Glance", "glance"))):
            ix, iy = 262, 30 + i * 66
            img = art(f"aqua_icon_{ic}.png").resize((40, 40), Image.Resampling.LANCZOS)
            c.blit(img, ix + 4, iy)
            c.text(lab, ix + 24, iy + 48, self.b11, "#FFFFFF", "mm", shadow=(1, 1, "#00204A"))
        # Dock
        c.blit("aqua_dock.png", 8, 184)
        apps = [("Server", "server"), ("Glance", "glance"), ("Head", "head"), ("LEDs", "leds"), ("Settings", "settings")]
        for i, (lab, ic) in enumerate(apps):
            cx = 44 + i * 58
            img = art(f"aqua_icon_{ic}.png")  # 54x54 incl. shadow
            if i == 0:  # touched: magnified, with its label bubble
                big = img.resize((64, 64), Image.Resampling.LANCZOS)
                c.blit(big, cx - 30, 160)
                w = int(c.tw(lab, self.b13)) + 18
                c.srrect(cx - w // 2, 136, w, 20, 10, "#1E1E1E")
                c.text(lab, cx, 146, self.b13, "#FFFFFF", "mm")
                c.d.polygon([(cx - 3, 236), (cx + 3, 236), (cx, 232)], fill=(40, 40, 40))  # running
            else:
                c.blit(img, cx - 27, 180)
        return c

    def box(self, c, x, y, w, h, label):
        c.text(label, x + 2, y + 6, self.b11, "#262626")
        y += 13
        c.srrect(x, y, w, h - 13, 4, "#B4B4B4")
        c.srrect(x + 1, y + 1, w - 2, h - 15, 3, "#F7F7F7")
        c.hline(x + 3, y + 1, w - 6, "#D9D9D9")  # inner shadow: recessed
        return y

    def am_graph(self, c, vals, lo, hi, x, y, w, h, colour="#2BEA2B"):
        c.rect(x, y, w, h, "#000000")
        for gx in range(x + 8, x + w, 8):
            c.vline(gx, y, h, "#0B3A0B")
        c.line_graph(vals, lo, hi, x + 1, y + 1, w - 2, h - 2, colour, fill=mix(col(colour), (0, 0, 0), 0.55))

    def screen_overview(self):
        c = Canvas()
        self.pinstripe(c, 24, H)
        self.titlebar(c, "Server", right=(level_word(OV["level"]), OV["level"]))
        t = tiles()
        bw, bh = 100, 90
        pos = lambda i: (5 + (i % 3) * (bw + 5), 27 + (i // 3) * (bh + 2))
        # CPU
        x, y = pos(0); y = self.box(c, x, y, bw, bh, "CPU")
        c.text(t["cpu"]["value"] + "%", x + 8, y + 16, self.b22, "#101010")
        self.am_graph(c, t["cpu"]["spark"], 0, 100, x + 6, y + 34, bw - 12, 36)
        # TEMP
        x, y = pos(1); y = self.box(c, x, y, bw, bh, "Temperature")
        tv = t["temp"]
        c.text(tv["value"] + "°", x + 8, y + 16, self.b22, self.lv[tv["level"]] if tv["level"] != "ok" else "#101010")
        self.am_graph(c, tv["spark"], tv["lo"], tv["hi"], x + 6, y + 34, bw - 12, 36,
                      "#F2A21D" if tv["level"] != "ok" else "#2BEA2B")
        # MEMORY pie
        x, y = pos(2); y = self.box(c, x, y, bw, bh, "Memory")
        mv = float(t["mem"]["value"]) / 100
        c.pie(x + 30, y + 38, 24, [(mv * 0.45, "#E5453B"), (mv * 0.55, "#F0C428"), (1 - mv, "#3EC23E")])
        c.text(t["mem"]["value"] + "%", x + 60, y + 30, self.b13, "#101010")
        c.text("used", x + 60, y + 46, self.f10, "#5A5A5A")
        # NET
        x, y = pos(3); y = self.box(c, x, y, bw, bh, "Network")
        nv = t["net"]
        c.text(nv["value"], x + 8, y + 16, self.b22, "#101010")
        c.text("Mb/s", x + 12 + c.tw(nv["value"], self.b22), y + 20, self.f10, "#5A5A5A")
        self.am_graph(c, nv["spark"], 0, nv["hi"], x + 6, y + 34, bw - 12, 36, "#C46CF0")
        # DISK pie
        x, y = pos(4); y = self.box(c, x, y, bw, bh, "Disk")
        dv = t["disk"]["bar"]
        c.pie(x + 30, y + 38, 24, [(dv, "#3A7DE0"), (1 - dv, "#3EC23E")])
        c.text(t["disk"]["value"] + "%", x + 60, y + 30, self.b13, self.lv[t["disk"]["level"]] if t["disk"]["level"] != "ok" else "#101010")
        c.text(c.fit(t["disk"]["sub"], self.f10, bw - 62), x + 60, y + 46, self.f10, "#5A5A5A")
        # MEDIA list
        x, y = pos(5); y = self.box(c, x, y, bw, bh, "Media")
        rows = [("Jellyfin", "ok"), ("Plex", "ok"), ("Radio Pi", "crit"), ("Internet", "ok")]
        for i, (n, lv) in enumerate(rows):
            ry = y + 12 + i * 17
            if i % 2:
                c.rect(x + 2, ry - 8, bw - 4, 17, self.stripe)
            c.blit(self.status(lv), x + 6, ry - 7)
            c.text(n, x + 26, ry, self.f11, "#101010")
        # status line (Finder)
        c.vgrad(0, 220, W, 20, [(0, "#E2E2E2"), (1, "#C4C4C4")])
        c.hline(0, 220, W, "#8C8C8C")
        n = len(OV["problems"])
        msg = f"{n} problem{'s' if n != 1 else ''}  ·  {OV['problems'][0]}" if n else "Nothing wrong"
        c.text(c.fit(msg, self.f11, 290), W // 2, 230, self.f11, "#333333", "mm")
        return c

    def segmented(self, c, x, y, w, labels, sel):
        n = len(labels)
        c.blit9("aqua_capsule_clear.png", x, y, w)
        sw = w // n
        c.blit9(f"aqua_capsule_{self.pal}.png", x + sel * sw, y, sw + (2 if sel < n - 1 else 0))
        for i, lab in enumerate(labels):
            if 0 < i:
                c.vline(x + i * sw, y + 3, 18, "#9A9A9A")
            c.text(lab, x + i * sw + sw // 2, y + 12, self.f11, "#FFFFFF" if i == sel else "#1A1A1A", "mm",
                   shadow=(0, 1, "#1F4FA0") if i == sel else None)

    def list_header(self, c, y, cols):
        c.vgrad(0, y, W, 17, [(0, "#FFFFFF"), (1, "#DCDCDC")])
        c.hline(0, y + 16, W, "#9A9A9A")
        for x, lab in cols:
            if x > 0:
                c.vline(x - 4, y + 2, 13, "#B4B4B4")
            c.text(lab, x + 4, y + 8, self.f11, "#1A1A1A")

    def screen_cpu(self):
        c = Canvas("#FFFFFF")
        self.pinstripe(c, 24, 120)
        self.titlebar(c, "CPU", back=True)
        self.segmented(c, 40, 29, 240, ["1 Hour", "24 Hours", "7 Days"], 0)
        g = CPU["graphs"][0]["lines"][0]["values"]
        self.am_graph(c, g, 0, 100, 6, 58, 308, 84)
        v = last(g) or 0
        c.text(f"{v:.0f}%", 14, 74, self.b22, "#FFFFFF")
        c.text("CPU usage, last hour", 14, 94, self.f10, "#8FD88F")
        y = 148
        self.list_header(c, y, [(6, "Name"), (200, "Value")])
        rows = [(r["label"], r["value"]) for r in CPU["rows"]] + [("Temperature", tiles()["temp"]["value"] + " °C")]
        for i, (a, b) in enumerate(rows):
            ry = y + 17 + i * 19
            c.rect(0, ry, W, 19, "#FFFFFF" if i % 2 == 0 else self.stripe)
            c.text(a, 10, ry + 10, self.f13, "#101010")
            c.text(b, 204, ry + 10, self.f13, "#101010")
        return c

    def screen_problems(self):
        c = Canvas("#FFFFFF")
        self.titlebar(c, "Problems", back=True)
        self.list_header(c, 24, [(6, ""), (26, "Item"), (238, "Status")])
        rows = PROB["rows"]
        y = 41
        i = 0
        for r in rows[:10]:
            if r["level"] == "section":
                c.vgrad(0, y, W, 16, [(0, "#E9EEF6"), (1, "#D5DDEA")])
                c.text("Recent changes", 10, y + 8, self.b11, "#3A4A62")
                y += 16
                continue
            c.rect(0, y, W, 20, "#FFFFFF" if i % 2 == 0 else self.stripe)
            c.blit(self.status(r["level"]), 8, y + 3)
            c.text(c.fit(r["label"], self.f13, 200), 30, y + 10, self.f13, "#101010")
            c.text(r["value"], 242, y + 10, self.f11, "#4A4A4A")
            y += 20
            i += 1
        return c

    def screen_settings(self):
        c = Canvas()
        self.pinstripe(c, 24, H)
        self.titlebar(c, "Display", back=True)
        lx, cx = 112, 120
        rows_y = [44, 80, 106, 140, 172]
        f = self.f13
        # Theme pop-up
        c.text("Theme:", lx, rows_y[0], f, "#101010", "rm")
        c.blit9("aqua_capsule_clear.png", cx, rows_y[0] - 12, 150)
        c.blit("aqua_popup_" + ("graphite" if self.g else "blue") + ".png", cx + 130, rows_y[0] - 12)
        c.text("Aqua", cx + 12, rows_y[0], f, "#101010")
        # Brightness slider
        c.text("Brightness:", lx, rows_y[1], f, "#101010", "rm")
        c.srrect(cx, rows_y[1] - 3, 170, 6, 3, "#9C9C9C")
        c.srrect(cx + 1, rows_y[1] - 2, 168, 4, 2, "#E4E4E4")
        c.srrect(cx + 1, rows_y[1] - 2, 112, 4, 2, "#6FA6EE" if not self.g else "#A3AEB9")
        for k in range(9):
            c.vline(cx + 4 + k * 20, rows_y[1] + 11, 4, "#7A7A7A")
        c.blit("aqua_thumb_" + ("graphite" if self.g else "blue") + ".png", cx + 104, rows_y[1] - 12)
        # Checkbox
        c.blit("aqua_check_" + self.pal + ".png", cx, rows_y[2] - 8)
        c.text("Follow the room light", cx + 24, rows_y[2], f, "#101010")
        # Sleep pop-up
        c.text("Screen sleep:", lx, rows_y[3], f, "#101010", "rm")
        c.blit9("aqua_capsule_clear.png", cx, rows_y[3] - 12, 150)
        c.blit("aqua_popup_" + ("graphite" if self.g else "blue") + ".png", cx + 130, rows_y[3] - 12)
        c.text("30 minutes", cx + 12, rows_y[3], f, "#101010")
        # Clock radios
        c.text("Clock:", lx, rows_y[4], f, "#101010", "rm")
        c.blit("aqua_radio_" + self.pal + ".png", cx, rows_y[4] - 8)
        c.text("24-hour", cx + 22, rows_y[4], f, "#101010")
        c.blit("aqua_radio_off.png", cx + 92, rows_y[4] - 8)
        c.text("12-hour", cx + 114, rows_y[4], f, "#101010")
        # Default button (pulses on the robot)
        c.blit9("aqua_capsule_" + self.pal + ".png", 222, 204, 88)
        c.text("Done", 266, 216, self.f13, "#FFFFFF" if not self.g else "#101010", "mm",
               shadow=(0, 1, "#1F4FA0") if not self.g else None)
        return c


# =============================================================================
# LUNA
# =============================================================================

class Luna:
    name = "luna"
    beige = "#ECE9D8"

    def __init__(self):
        self.t11 = font("DejaVuSansCondensed.ttf", 11)
        self.t13 = font("DejaVuSansCondensed.ttf", 13)
        self.tb11 = font("DejaVuSansCondensed-Bold.ttf", 11)
        self.tb13 = font("DejaVuSansCondensed-Bold.ttf", 13)
        self.tb20 = font("DejaVuSansCondensed-Bold.ttf", 20)
        self.title = font("FiraSans-Bold.ttf", 14)
        self.lv = {"ok": "#1E8E1E", "warn": "#C46A00", "crit": "#D21F1F", "unknown": "#666666"}

    def t(self, c, s, x, y, f, colr="#000000", anchor="lm"):
        c.text(s, x, y, f, colr, anchor, crisp=True)

    def window(self, c, title, icon="server", back=False, body=None):
        c.rect(0, 0, W, H, body or self.beige)
        # title bar: XP.css gradient, rounded top corners
        stops = [(0, "#0997FF"), (0.08, "#0053EE"), (0.4, "#0050EE"), (0.88, "#0066FF"), (0.95, "#005BFF"),
                 (0.96, "#003DD7"), (1, "#003DD7")]
        c.srrect_grad(0, 0, W, 27, 7, stops, top_only=True)
        c.blit(art(f"luna_icon_{icon}_s.png").resize((18, 18), Image.Resampling.LANCZOS), 4, 4)
        c.text(title, 26, 13, self.title, "#FFFFFF", shadow=(1, 1, "#0F1089"))
        x = W - 25
        c.blit("luna_cap_close.png", x, 3)
        if back:
            c.blit("luna_cap_back.png", x - 24, 3)
        # frame: thin blue sides and bottom
        for i, colr in enumerate(("#0831D9", "#166AEE", "#0831D9")):
            c.vline(i, 27, H - 27, colr)
            c.vline(W - 1 - i, 27, H - 27, colr)
            c.hline(0, H - 1 - i, W, colr)

    def tm_graph(self, c, vals, lo, hi, x, y, w, h):
        c.rect(x, y, w, h, "#000000")
        for gx in range(x, x + w, 12):
            c.vline(gx, y, h, "#008040")
        for gy in range(y + h - 1, y, -12):
            c.hline(x, gy, w, "#008040")
        c.line_graph(vals, lo, hi, x + 1, y + 1, w - 2, h - 2, "#00FF00")

    def taskbar(self, c, stats_button=True):
        y = H - 30
        c.vgrad(0, y, W, 30, [(0, "#3F8CF3"), (0.08, "#2A6FE7"), (0.5, "#245EDC"), (0.92, "#1D50C5"), (1, "#1941A5")])
        c.blit("luna_start.png", 0, y)
        if stats_button:
            t = tiles()
            c.srrect(84, y + 4, 150, 22, 3, "#1B48B8")
            c.srrect_grad(85, y + 5, 148, 20, 2, [(0, "#3C7AE8"), (1, "#2257C9")])
            c.scircle(96, y + 15, 4, {"crit": "#FF4B3B", "warn": "#FFB52E"}.get(OV["level"], "#4CD04C"))
            self.t(c, f"CPU {t['cpu']['value']}%  {t['temp']['value']}°C  Disk {t['disk']['value']}%", 104, y + 15,
                   self.t11, "#FFFFFF")
        # tray
        c.vgrad(240, y, 80, 30, [(0, "#18BBFF"), (0.1, "#0F9DF3"), (1, "#0B78D7")])
        c.vline(240, y, 30, "#1042AF")
        c.vline(241, y, 30, "#3FC0FF")
        # tray icons: mic + battery
        c.srrect(250, y + 9, 6, 9, 3, "#FFFFFF")
        c.rect(252, y + 18, 2, 3, "#FFFFFF")
        c.frame(262, y + 10, 14, 9, "#FFFFFF")
        c.rect(276, y + 12, 2, 5, "#FFFFFF")
        c.rect(264, y + 12, 9, 5, "#7CFC7C")
        self.t(c, clock(), 300, y + 15, self.t11, "#FFFFFF", "mm")

    def screen_face(self):
        c = Canvas("#004E98")
        fg = "#FFFFFF"
        c.rect(80, 66, 32, 2, fg); c.rect(214, 71, 32, 2, fg)
        c.scircle(91, 95, 8, fg); c.scircle(231, 97, 8, fg)
        c.rect(118, 148, 90, 4, fg)
        self.taskbar(c)
        # balloon tip from the tray (while it listens)
        bx, by, bw, bh = 128, 150, 186, 46
        c.srrect(bx, by, bw, bh, 7, "#000000")
        c.srrect(bx + 1, by + 1, bw - 2, bh - 2, 6, "#FFFFE1")
        c.d.polygon([(bx + bw - 44, by + bh - 1), (bx + bw - 30, by + bh - 1), (bx + bw - 50, by + bh + 12)],
                    fill=rgb("#FFFFE1"), outline=(0, 0, 0))
        c.rect(bx + bw - 43, by + bh - 2, 12, 2, "#FFFFE1")
        c.scircle(bx + 14, by + 14, 7, "#2F6BD8")
        self.t(c, "i", bx + 14, by + 14, self.tb11, "#FFFFFF", "mm")
        self.t(c, "Server Bot", bx + 27, by + 14, self.tb11)
        self.t(c, "Pat my head to talk.", bx + 10, by + 32, self.t11)
        self.t(c, "x", bx + bw - 12, by + 12, self.t11, "#555555", "mm")
        return c

    def screen_launcher(self):
        c = Canvas()
        c.blit(Image.open(ART / "luna_desktop.jpg").convert("RGBA"), 0, 0)
        self.taskbar(c, stats_button=False)
        mx, my, mw = 0, 6, 236
        mh = H - 30 - my
        c.srrect(mx, my, mw, mh, 6, "#0A3FB8", top_only=True)
        # header
        c.srrect_grad(mx + 1, my + 1, mw - 2, 40, 5, [(0, "#3C86F5"), (0.15, "#1C66E1"), (1, "#0F4BC7")], top_only=True)
        c.srrect(mx + 6, my + 5, 32, 32, 3, "#FFFFFF")
        c.rect(mx + 8, my + 7, 28, 28, "#1A1A1A")
        c.rect(mx + 13, my + 16, 4, 4, "#FFFFFF"); c.rect(mx + 27, my + 16, 4, 4, "#FFFFFF")
        c.rect(mx + 15, my + 27, 14, 2, "#FFFFFF")
        c.text("Server Bot", mx + 46, my + 21, self.title, "#FFFFFF", shadow=(1, 1, "#0B2A7A"))
        c.hgrad(mx + 1, my + 41, mw - 2, 2, [(0, "#0F4BC7"), (0.5, "#F8A040"), (1, "#0F4BC7")])
        # left column: pinned apps
        lx, ly, lw = mx + 2, my + 43, 136
        body_h = mh - 43 - 34
        c.rect(lx, ly, lw, body_h, "#FFFFFF")
        apps = [("Server", "server", "dashboards"), ("Glance", "glance", level_word(OV["level"])),
                ("Head", "head", "Locked"), ("LEDs", "leds", "light bars"), ("Settings", "settings", "this robot")]
        for i, (lab, ic, sub) in enumerate(apps):
            y = ly + 2 + i * 25
            if i == 0:
                c.rect(lx + 2, y, lw - 4, 24, "#316AC5")
            c.blit(f"luna_icon_{ic}_s.png", lx + 5, y + 2)
            self.t(c, lab, lx + 30, y + 8, self.tb11, "#FFFFFF" if i == 0 else "#000000")
            self.t(c, sub, lx + 30, y + 19, self.t11, "#DCE6F8" if i == 0 else "#7A7A7A")
        # right column
        rx = lx + lw
        rw = mw - 3 - lw
        c.rect(rx, ly, rw, body_h, "#D3E5FA")
        c.vline(rx, ly, body_h, "#95BDEE")
        for i, (lab, ic, bold) in enumerate((("My Server", "server", True), ("Glance", "glance", False),
                                              ("Problems", "problems", False))):
            y = ly + 6 + i * 26
            c.blit(f"luna_icon_{ic}_s.png", rx + 4, y)
            self.t(c, lab, rx + 28, y + 11, self.tb11 if bold else self.t11, "#0A246A")
        c.hline(rx + 6, ly + 84, rw - 12, "#95BDEE")
        # footer: Log Off / Turn Off
        fy = my + mh - 34
        c.vgrad(mx + 1, fy, mw - 2, 34, [(0, "#3C86F5"), (1, "#0F4BC7")])
        c.srrect(mx + 112, fy + 9, 16, 16, 3, "#E8A33A")
        self.t(c, "Log Off", mx + 132, fy + 17, self.t11, "#FFFFFF")
        c.srrect(mx + 176, fy + 9, 16, 16, 3, "#D9452B")
        c.rect(mx + 183, fy + 11, 2, 7, "#FFFFFF")
        self.t(c, "Off", mx + 196, fy + 17, self.t11, "#FFFFFF")
        return c

    def panel(self, c, x, y, w, h, title):
        c.srrect(x, y, w, 20, 3, "#FFFFFF", top_only=True)
        c.hgrad(x, y + 2, w, 18, [(0, "#FFFFFF"), (1, "#C6D3F7")])
        c.srrect_grad(x, y, w, 3, 3, [(0, "#FFFFFF"), (1, "#FFFFFF")], top_only=True)
        self.t(c, title, x + 7, y + 11, self.tb11, "#215DC6")
        c.blit(art("luna_chevron.png").resize((16, 16), Image.Resampling.LANCZOS), x + w - 19, y + 2)
        c.rect(x, y + 20, w, h - 20, "#D6DFF7")
        c.frame(x, y + 20, w, h - 20, "#FFFFFF")
        return y + 20

    def screen_overview(self):
        c = Canvas()
        self.window(c, "Server", "server")
        c.vgrad(3, 27, W - 6, H - 27 - 23, [(0, "#7BA2E7"), (1, "#6375D6")])
        t = tiles()
        pw, ph = 98, 92
        for i, key in enumerate(("cpu", "temp", "mem", "net", "disk", "media")):
            tl = t[key]
            x = 8 + (i % 3) * (pw + 4)
            y = 31 + (i // 3) * (ph + 2)
            title = {"cpu": "CPU", "temp": "Temperature", "mem": "Memory", "net": "Network", "disk": "Disk",
                     "media": "Media"}[key]
            by = self.panel(c, x, y, pw, ph, title)
            unit = tl["unit"].replace("Mb/s", " Mb/s")
            colr = self.lv[tl["level"]] if tl["level"] in ("warn", "crit") else "#000000"
            self.t(c, tl["value"], x + 6, by + 14, self.tb20, colr)
            self.t(c, unit, x + 10 + c.tw(tl["value"], self.tb20), by + 17, self.t11, "#3A3A3A")
            if "bar" in tl:
                bx, bb, bw = x + 6, by + 36, pw - 12
                c.srrect(bx, bb, bw, 15, 3, "#686868")
                c.srrect(bx + 1, bb + 1, bw - 2, 13, 2, "#FFFFFF")
                for k in range(int((bw - 6) * tl["bar"]) // 9):
                    c.vgrad(bx + 3 + k * 9, bb + 3, 7, 9, [(0, "#B9F0B9"), (0.45, "#3CC43C"), (1, "#1E9E1E")])
                self.t(c, tl["sub"], x + 6, by + 62, self.t11, "#3A3A3A")
            elif key == "media":
                for k, (n, lv) in enumerate((("Jellyfin", "ok"), ("Plex", "ok"), ("Radio Pi", "crit"))):
                    ry = by + 34 + k * 14
                    icon = "luna_check_on.png" if lv == "ok" else None
                    if icon:
                        c.blit(icon, x + 6, ry - 6)
                    else:
                        c.scircle(x + 12, ry, 6, "#D9351E")
                        self.t(c, "x", x + 12, ry - 1, self.tb11, "#FFFFFF", "mm")
                    self.t(c, n, x + 24, ry, self.t11)
            else:
                self.tm_graph(c, tl["spark"], tl["lo"], tl["hi"], x + 6, by + 30, pw - 12, 36)
        # status bar
        y = H - 23
        c.rect(3, y, W - 6, 20, self.beige)
        c.hline(3, y, W - 6, "#FFFFFF")
        c.rect(5, y + 2, W - 10, 17, "#ECE9D8")
        c.hline(5, y + 2, W - 10, "#ACA899")
        c.vline(5, y + 2, 17, "#ACA899")
        c.scircle(14, y + 10, 6, "#D9351E")
        self.t(c, "x", 14, y + 9, self.tb11, "#FFFFFF", "mm")
        msg = "   |   ".join(OV["problems"]) or "Nothing wrong"
        self.t(c, c.fit(msg, self.t11, 280), 25, y + 10, self.t11)
        return c

    def tabs(self, c, x, y, labels, sel):
        for i, lab in enumerate(labels):
            w = int(c.tw(lab, self.t11)) + 16
            top = y if i == sel else y + 2
            c.srrect(x, top, w, 22 - (top - y), 3, "#919B9C", top_only=True)
            c.srrect(x + 1, top + 1, w - 2, 21 - (top - y), 2, "#FCFCFE" if i == sel else "#F4F3EE", top_only=True)
            if i == sel:
                c.srrect(x + 1, top, w - 2, 3, 2, "#E68B2C", top_only=True)
                c.hline(x + 1, top + 2, w - 2, "#FFC83C")
            self.t(c, lab, x + w // 2, y + 12, self.t11, "#000000", "mm")
            x += w

    def groupbox(self, c, x, y, w, h, label):
        c.srrect(x, y + 6, w, h - 6, 3, "#D0D0BF")
        c.srrect(x + 1, y + 7, w - 2, h - 8, 3, "#FCFCFE")
        lw = int(c.tw(label, self.t11)) + 6
        c.rect(x + 6, y, lw, 12, "#FCFCFE")
        self.t(c, label, x + 9, y + 6, self.t11, "#0046D5")

    def screen_cpu(self):
        c = Canvas()
        self.window(c, "Task Manager - CPU", "server", back=True)
        # menu bar
        x = 8
        for m in ("File", "Options", "View", "Help"):
            self.t(c, m, x, 36, self.t11)
            x += int(c.tw(m, self.t11)) + 12
        self.tabs(c, 6, 46, ["1 hour", "24 hours", "7 days"], 0)
        c.rect(6, 68, W - 12, H - 68 - 26, "#FCFCFE")
        c.frame(6, 67, W - 12, H - 67 - 25, "#919B9C")
        g = CPU["graphs"][0]["lines"][0]["values"]
        v = last(g) or 0
        self.groupbox(c, 12, 72, 70, 92, "CPU Usage")
        c.rect(20, 88, 54, 70, "#000000")
        n = int(round(v / 100 * 14))
        for k in range(14):
            yy = 140 - k * 4
            on = k < n
            c.rect(27, yy, 18, 3, "#00FF00" if on else "#005A00")
            c.rect(47, yy, 18, 3, "#00FF00" if on else "#005A00")
        self.t(c, f"{v:.0f} %", 47, 150, self.t11, "#00FF00", "mm")
        self.groupbox(c, 88, 72, 222, 92, "CPU Usage History")
        self.tm_graph(c, g, 0, 100, 96, 88, 206, 70)
        self.groupbox(c, 12, 166, 298, 44, "Totals")
        rows = CPU["rows"]
        self.t(c, "Load (1/5/15)", 22, 184, self.t11)
        self.t(c, rows[0]["value"], 196, 184, self.t11, "#000000", "rm")
        self.t(c, "CPUs", 214, 184, self.t11)
        self.t(c, rows[1]["value"], 300, 184, self.t11, "#000000", "rm")
        self.t(c, "Temperature", 22, 199, self.t11)
        self.t(c, tiles()["temp"]["value"] + " °C", 196, 199, self.t11, "#000000", "rm")
        # status bar
        y = H - 22
        c.hline(3, y, W - 6, "#FFFFFF")
        for i, s in enumerate((f"CPUs: {rows[1]['value']}", f"CPU Usage: {v:.0f}%", f"Load: {rows[0]['value'].split(' / ')[1]}")):
            fx = 5 + i * 104
            c.rect(fx, y + 3, 100, 15, "#ECE9D8")
            c.hline(fx, y + 3, 100, "#ACA899")
            c.vline(fx, y + 3, 15, "#ACA899")
            self.t(c, s, fx + 4, y + 10, self.t11)
        return c

    def screen_problems(self):
        c = Canvas()
        self.window(c, "Event Viewer - Problems", "problems", back=True)
        c.rect(3, 27, W - 6, H - 30, "#FFFFFF")
        cols = [(6, "Type"), (70, "Item"), (250, "Time")]
        y = 28
        c.vgrad(3, y, W - 6, 18, [(0, "#FFFFFF"), (0.8, "#EBEADB"), (1, "#D6D2C2")])
        c.hline(3, y + 17, W - 6, "#E2A548")
        for x, lab in cols:
            if x > 6:
                c.vline(x - 4, y + 3, 12, "#C7C5B2")
            self.t(c, lab, x + 2, y + 9, self.t11)
        y += 19
        recent_time = ""
        for i, r in enumerate([r for r in PROB["rows"] if r["level"] != "section"][:9]):
            sel = i == 0
            if sel:
                c.rect(3, y, W - 6, 18, "#316AC5")
            txt = "#FFFFFF" if sel else "#000000"
            lv = r["level"]
            if lv == "crit":
                c.scircle(14, y + 9, 6, "#D9351E")
                self.t(c, "x", 14, y + 8, self.tb11, "#FFFFFF", "mm")
            elif lv == "warn":
                c.d.polygon([(14, y + 2), (21, y + 15), (7, y + 15)], fill=rgb("#F2C200"), outline=(120, 90, 0))
                self.t(c, "!", 14, y + 10, self.tb11, "#000000", "mm")
            else:
                c.scircle(14, y + 9, 6, "#2F6BD8")
                self.t(c, "i", 14, y + 9, self.tb11, "#FFFFFF", "mm")
            word = {"crit": "Error", "warn": "Warning", "ok": "Information"}.get(lv, "")
            self.t(c, word, 24, y + 9, self.t11, txt)
            label = r["label"]
            when = ""
            if label[:3] in ("Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"):
                when, label = label[4:9], label[10:]
            self.t(c, c.fit(label, self.t11, 172), 76, y + 9, self.t11, txt)
            self.t(c, when or "now", 256, y + 9, self.t11, txt)
            y += 18
        return c

    def button(self, c, x, y, w, h, label, default=False):
        c.srrect(x, y, w, h, 3, "#003C74")
        c.srrect_grad(x + 1, y + 1, w - 2, h - 2, 2, [(0, "#FFFFFF"), (0.85, "#ECEBE6"), (1, "#D6D0C5")])
        if default:
            c.srrect(x + 1, y + 1, w - 2, h - 2, 2, "#6A93D6")
            c.srrect_grad(x + 3, y + 3, w - 6, h - 6, 1, [(0, "#FFFFFF"), (0.85, "#ECEBE6"), (1, "#D6D0C5")])
        self.t(c, label, x + w // 2, y + h // 2, self.t11, "#000000", "mm")

    def screen_settings(self):
        c = Canvas()
        self.window(c, "Display Properties", "settings", back=True)
        self.tabs(c, 6, 32, ["Themes", "Desktop", "Screen Saver", "Settings"], 0)
        c.rect(6, 54, W - 12, 146, "#FCFCFE")
        c.frame(6, 53, W - 12, 148, "#919B9C")
        self.t(c, "Theme:", 16, 68, self.t11)
        c.rect(16, 76, 200, 21, "#FFFFFF")
        c.frame(16, 76, 200, 21, "#7F9DB9")
        self.t(c, "Luna", 22, 86, self.t11)
        c.srrect_grad(197, 78, 17, 17, 2, [(0, "#C2D6FC"), (1, "#8FB0F0")])
        c.d.polygon([(201, 84), (210, 84), (205.5, 89)], fill=rgb("#4D6185"))
        self.t(c, "Brightness:", 16, 114, self.t11)
        self.t(c, "Less", 86, 114, self.t11, "#000000", "mm")
        c.rect(104, 112, 150, 2, "#9D9C99")
        c.hline(104, 114, 150, "#FFFFFF")
        for k in range(11):
            c.vline(104 + k * 15, 122, 4, "#A0A0A0")
        c.srrect(196, 103, 11, 19, 2, "#1C5180")
        c.srrect_grad(197, 104, 9, 17, 1, [(0, "#FFFFFF"), (0.7, "#F2F2EE"), (1, "#21A121")])
        self.t(c, "More", 272, 114, self.t11, "#000000", "mm")
        c.blit("luna_check_on.png", 16, 134)
        self.t(c, "Follow the room light", 36, 140, self.t11)
        self.t(c, "Clock:", 16, 164, self.t11)
        c.blit("luna_radio_on.png", 64, 158)
        self.t(c, "24-hour", 82, 164, self.t11)
        c.blit("luna_radio_off.png", 144, 158)
        self.t(c, "12-hour", 162, 164, self.t11)
        self.t(c, "Screen sleep after", 16, 186, self.t11)
        c.rect(118, 177, 44, 19, "#FFFFFF")
        c.frame(118, 177, 44, 19, "#7F9DB9")
        self.t(c, "30", 124, 186, self.t11)
        self.t(c, "minutes", 168, 186, self.t11)
        self.button(c, 166, 207, 68, 25, "OK", default=True)
        self.button(c, 240, 207, 68, 25, "Cancel")
        return c


# =============================================================================
# TERMINAL (btop on a CRT)
# =============================================================================

class Term:
    """btop in a terminal on a phosphor CRT, kept believable: soft P1 green,
    clean box strokes, blank where there's no data, a light CRT touch."""
    name = "terminal"
    bg, fg, dim, faint, title = "#060B07", "#4FE57A", "#2C7A44", "#10301A", "#C9F7D3"
    amber, red = "#E8A33C", "#E8564A"
    X0, Y0 = 4, 0  # inset so the rounded screen edge never clips text; 39 columns x 15 rows

    def __init__(self):
        self.f = font("unscii-16.ttf", 16)
        self.f2 = font("unscii-16.ttf", 32)

    def px(self, col_, row):
        return self.X0 + col_ * 8, self.Y0 + row * 16

    def t(self, c, s, col_, row, colr=None, big=False):
        x, y = self.px(col_, row)
        c.text(s, x, y, self.f2 if big else self.f, colr or self.fg, "lt", crisp=True)

    def heat(self, f):
        a, b, r = rgb(self.fg), rgb(self.amber), rgb(self.red)
        return mix(a, b, f * 2) if f < 0.5 else mix(b, r, (f - 0.5) * 2)

    def box(self, c, x, y, w, h, title, colr=None, right=None, num=None):
        """A btop box: 1 px strokes through the cell centres, rounded corners,
        the title in a gap in the top border."""
        colr = col(colr or self.dim)
        x0, y0 = self.px(x, y)
        x0 += 4; y0 += 8
        x1, y1 = self.px(x + w - 1, y + h - 1)
        x1 += 3; y1 += 8
        c.d.rounded_rectangle([x0, y0, x1, y1], 4, outline=colr, width=1)
        label = (num or "") + title
        tx, _ = self.px(x + 1, y)
        c.rect(tx, y0 - 1, len(label) * 8 + 8, 3, self.bg)
        self.t(c, label, x + 1.5, y, self.title)
        if right:
            rx, _ = self.px(x + w - 1 - len(right), y)
            c.rect(rx - 4, y0 - 1, len(right) * 8 + 4, 3, self.bg)
            self.t(c, right, x + w - 1 - len(right), y, colr)

    def braille(self, c, vals, lo, hi, x, y, wcells, hcells):
        """Braille dots, 2x4 per cell, coloured by height; nothing where there's no data."""
        dots_w, dots_h = wcells * 2, hcells * 4
        n = len(vals)
        bx, by = self.px(x, y)
        for i in range(dots_w):
            chunk = [v for v in vals[int(i * n / dots_w):int((i + 1) * n / dots_w)] if v is not None]
            if not chunk:
                continue
            f = min(max((max(chunk) - lo) / ((hi - lo) or 1), 0), 1)
            h = int(round(f * dots_h))
            for k in range(h):
                c.rect(bx + i * 4 + 1, by + hcells * 16 - 3 - k * 4, 2, 2, self.heat(k / max(dots_h - 1, 1)))

    def meter(self, c, frac, x, y, cells):
        n = int(round(frac * cells))
        for i in range(cells):
            self.t(c, "■", x + i, y, self.heat(i / max(cells - 1, 1)) if i < n else self.faint)

    def crt(self, c):
        """A light touch: faint glow, soft scanlines, slightly darker corners."""
        a = np.asarray(c.im.convert("RGB")).astype(np.float32)
        glow = np.asarray(c.im.convert("RGB").filter(ImageFilter.GaussianBlur(1.4))).astype(np.float32)
        a = np.clip(a + glow * 0.3, 0, 255)
        a[1::2] *= 0.84
        y, x = np.mgrid[0:H, 0:W]
        vign = 1 - 0.22 * (((x - W / 2) / (W / 2)) ** 4 + ((y - H / 2) / (H / 2)) ** 4)
        a *= np.clip(vign, 0.6, 1)[..., None]
        im = Image.fromarray(a.astype(np.uint8), "RGB").convert("RGBA")
        m = Image.new("L", (W * S, H * S), 0)
        ImageDraw.Draw(m).rounded_rectangle([0, 0, W * S - 1, H * S - 1], 10 * S, fill=255)
        out = Image.new("RGBA", (W, H), (0, 0, 0, 255))
        out.paste(im, (0, 0), m.resize((W, H), Image.Resampling.LANCZOS))
        c.im = out
        c.d = ImageDraw.Draw(c.im)
        return c

    def prompt(self, c, path, cmd):
        self.t(c, "jj@serverbot", 0, 0, self.fg)
        self.t(c, ":" + path, 12, 0, self.dim)
        self.t(c, "$ " + cmd, 13 + len(path), 0, self.title)
        cx, cy = self.px(16 + len(path) + len(cmd), 0)
        c.rect(cx, cy + 3, 8, 12, self.fg)

    def screen_face(self):
        c = Canvas(self.bg)
        fg = self.fg
        c.rect(80, 66, 32, 2, fg); c.rect(214, 71, 32, 2, fg)
        c.scircle(91, 95, 8, fg); c.scircle(231, 97, 8, fg)
        c.rect(118, 148, 90, 4, fg)
        self.t(c, "jj@serverbot", 0, 0, self.dim)
        self.t(c, "pat to talk", 15, 0, self.fg)
        self.t(c, "bat 93%", 32, 0, self.dim)
        # tmux status line: a dim bar, the session tag in the health colour
        t = tiles()
        lvl = OV["level"]
        y = self.Y0 + 14 * 16
        c.rect(0, y, W, 16, self.faint)
        tag = self.red if lvl == "crit" else self.amber if lvl == "warn" else self.fg
        self.t(c, "[srv]", 0, 14, tag)
        self.t(c, f"cpu {t['cpu']['value']}%  {t['temp']['value']}°c  disk {t['disk']['value']}%", 6, 14, self.fg)
        self.t(c, clock(), 34, 14, self.title)
        return self.crt(c)

    def screen_launcher(self):
        c = Canvas(self.bg)
        self.prompt(c, "~", "apps")
        self.box(c, 0, 1, 39, 13, "apps", right="5")
        apps = [("server", "dashboards"), ("glance", level_word(OV["level"]).lower()), ("head", "locked"),
                ("leds", "light bars"), ("settings", "this robot")]
        sup = "¹²³⁴⁵"
        for i, (a, sub) in enumerate(apps):
            row = 3 + i * 2
            if i == 0:
                x, y = self.px(1, row)
                c.rect(x, y, 37 * 8, 16, self.faint)
                self.t(c, ">", 1, row, self.title)
            self.t(c, sup[i], 2, row, self.dim)
            self.t(c, a, 4, row, self.title if i == 0 else self.fg)
            self.t(c, sub, 15, row, self.dim)
        self.t(c, "tap", 0, 14, self.fg); self.t(c, " open  ", 3, 14, self.dim)
        self.t(c, "swipe", 10, 14, self.fg); self.t(c, " more  ", 15, 14, self.dim)
        self.t(c, "x", 22, 14, self.fg); self.t(c, " face", 23, 14, self.dim)
        return self.crt(c)

    def screen_overview(self):
        c = Canvas(self.bg)
        self.prompt(c, "~", "btop")
        t = tiles()
        cells = [("cpu", "¹"), ("temp", "²"), ("mem", "³"), ("net", "⁴"), ("disk", "⁵"), ("media", "⁶")]
        for i, (k, num) in enumerate(cells):
            tl = t[k]
            x, y, w = (i % 3) * 13, 1 + (i // 3) * 6, 13
            colr = self.red if tl["level"] == "crit" else self.amber if tl["level"] == "warn" else None
            self.box(c, x, y, w, 6, k, colr=colr or self.dim, num=num)
            unit = {"°C": "°c", "Mb/s": "mb/s"}.get(tl["unit"], tl["unit"])
            self.t(c, tl["value"], x + 1, y + 1, colr or self.title, big=True)
            self.t(c, unit, x + 1 + len(tl["value"]) * 2, y + 2, self.dim)
            if "bar" in tl:
                self.meter(c, tl["bar"], x + 1, y + 4, w - 2)
            elif k == "media":
                self.t(c, tl["sub"][:w - 2].lower(), x + 1, y + 4, self.dim)
            elif tl.get("spark"):
                self.braille(c, tl["spark"][-30:], tl["lo"], tl["hi"], x + 1, y + 3, w - 2, 2)
        msg = OV["problems"][0].lower() if OV["problems"] else "nothing wrong"
        self.t(c, "!" if OV["problems"] else " ", 0, 14, self.red)
        self.t(c, msg[:36], 2, 14, self.red if OV["problems"] else self.dim)
        more = len(OV["problems"]) - 1
        if more > 0:
            self.t(c, f"+{more}", 36, 14, self.dim)
        return self.crt(c)

    def screen_cpu(self):
        c = Canvas(self.bg)
        self.prompt(c, "~", "btop -p cpu")
        g = CPU["graphs"][0]["lines"][0]["values"]
        v = last(g) or 0
        self.box(c, 0, 1, 39, 10, "cpu", num="¹", right="1h 24h 7d")
        rx, ry = self.px(29, 1)
        c.rect(rx - 2, ry + 1, 2 * 8 + 4, 14, self.faint)
        self.t(c, "1h", 29, 1, self.title)
        self.braille(c, g, 0, 100, 1, 2, 37, 6)
        self.t(c, f"{v:.0f}%", 2, 2, self.title, big=True)
        self.t(c, "cpu", 1, 8, self.dim); self.meter(c, v / 100, 6, 8, 24); self.t(c, f"{v:3.0f}%", 34, 8, self.title)
        tv = tiles()["temp"]
        tf = (float(tv["value"]) - 20) / 80
        self.t(c, "temp", 1, 9, self.dim); self.meter(c, tf, 6, 9, 24); self.t(c, f"{tv['value']:>3}°", 34, 9, self.title)
        load = CPU["rows"][0]["value"].split(" / ")
        self.box(c, 0, 11, 39, 3, "load", num="²")
        self.t(c, f"{load[0]}  {load[1]}  {load[2]}", 1, 12, self.title)
        self.t(c, f"1m 5m 15m   cpus {CPU['rows'][1]['value']}", 17, 12, self.dim)
        self.t(c, "<-", 0, 14, self.fg); self.t(c, " back   ", 2, 14, self.dim)
        self.t(c, "tap range", 10, 14, self.fg); self.t(c, " to change", 19, 14, self.dim)
        return self.crt(c)

    def screen_problems(self):
        c = Canvas(self.bg)
        self.prompt(c, "~", "alerts")
        self.box(c, 0, 1, 39, 14, "alerts", num="¹")
        row = 2
        for r in PROB["rows"]:
            if row > 13:
                break
            if r["level"] == "section":
                x, y = self.px(1, row)
                c.rect(x, y + 8, 37 * 8, 1, self.faint)
                c.rect(x + 8, y + 2, 7 * 8, 12, self.bg)
                self.t(c, "recent", 2, row, self.dim)
                row += 1
                continue
            lv = r["level"]
            colr = self.red if lv == "crit" else self.amber if lv == "warn" else self.dim
            self.t(c, "!" if lv == "crit" else "▲" if lv == "warn" else "·", 1, row, colr)
            self.t(c, r["label"].lower()[:28], 3, row, self.fg if lv != "ok" else self.dim)
            self.t(c, r["value"][:7], 31, row, colr)
            row += 1
        return self.crt(c)

    def screen_settings(self):
        c = Canvas(self.bg)
        self.prompt(c, "~", "btop --options")
        self.box(c, 1, 1, 37, 13, "options")
        x = 3
        for i, tab in enumerate(("display", "voice", "head")):
            if i == 0:
                px_, py_ = self.px(x, 2)
                c.rect(px_ - 2, py_ + 1, len(tab) * 8 + 4, 14, self.faint)
            self.t(c, tab, x, 2, self.title if i == 0 else self.dim)
            x += len(tab) + 2
        rows = [("theme", "terminal"), ("brightness", "60%"), ("room light", "on"), ("sleep", "30 min"), ("clock", "24h")]
        for i, (k, v) in enumerate(rows):
            row = 4 + i * 2
            if i == 0:
                px_, py_ = self.px(2, row)
                c.rect(px_, py_, 35 * 8, 16, self.faint)
                self.t(c, ">", 2, row, self.title)
            self.t(c, k, 4, row, self.title if i == 0 else self.fg)
            self.t(c, "◀", 17, row, self.dim)
            self.t(c, v, 19, row, self.title)
            self.t(c, "▶", 20 + len(v), row, self.dim)
            if k == "brightness":
                self.meter(c, 0.6, 26, row, 10)
        self.t(c, "tap", 1, 14, self.fg); self.t(c, " ◀ ▶ to change  ", 4, 14, self.dim)
        self.t(c, "<-", 21, 14, self.fg); self.t(c, " back", 23, 14, self.dim)
        return self.crt(c)


SCREENS = ["face", "launcher", "overview", "cpu", "problems", "settings"]


def main():
    global ART, FONTS, OV, CPU, PROB
    ART, FONTS, out = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3])
    desk = sys.argv[4] if len(sys.argv) > 4 else "http://127.0.0.1:8098"
    get = lambda p: json.load(urllib.request.urlopen(desk + p, timeout=10))
    OV, CPU, PROB = get("/api/dash"), get("/api/dash/cpu?range=1h&points=150"), get("/api/dash/problems")
    out.mkdir(parents=True, exist_ok=True)
    for th in (Aqua(), Aqua(graphite=True), Luna(), Term()):
        for s in SCREENS:
            fn = getattr(th, "screen_" + s, None)
            if fn:
                fn().save(out / f"{th.name}_{s}.png")
    print("mockups in", out)


if __name__ == "__main__":
    main()
