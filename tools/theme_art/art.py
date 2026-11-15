#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
# SPDX-License-Identifier: BSL-1.0
"""Theme art for the UI themes: every bitmap is drawn here, from scratch.

    art.py OUT_DIR

The Aqua- and Luna-style themes need gloss the robot can't compute per frame
(gel highlights, glows, soft edges), so it is rendered once here, 4x
supersampled, and the firmware blits it. Everything is original artwork: no
Apple or Microsoft logos, icons, wallpapers or fonts.

Output: PNG with alpha for skins and icons, JPEG for full-screen backgrounds.
The mockup renderer (mock.py) uses the same files, so the mockups are what
ships.
"""

import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

S = 4  # supersampling


def rgb(h, a=255):
    h = h.lstrip("#")
    return tuple(int(h[i:i + 2], 16) for i in (0, 2, 4)) + (a,)


def lerp(a, b, t):
    return tuple(int(round(a[i] + (b[i] - a[i]) * t)) for i in range(len(a)))


def stops_at(stops, t):
    """Colour at t (0..1) along [(pos, colour), ...]."""
    for (p0, c0), (p1, c1) in zip(stops, stops[1:]):
        if t <= p1:
            return lerp(c0, c1, 0 if p1 == p0 else (t - p0) / (p1 - p0))
    return stops[-1][1]


def vgrad(w, h, stops):
    im = Image.new("RGBA", (w, h))
    px = im.load()
    for y in range(h):
        c = stops_at(stops, y / max(h - 1, 1))
        for x in range(w):
            px[x, y] = c
    return im


def hgrad(w, h, stops):
    return vgrad(h, w, stops).transpose(Image.Transpose.ROTATE_270).transpose(Image.Transpose.FLIP_LEFT_RIGHT)


def mask_rrect(w, h, r, inset=0):
    m = Image.new("L", (w * S, h * S), 0)
    ImageDraw.Draw(m).rounded_rectangle([inset * S, inset * S, (w - inset) * S - 1, (h - inset) * S - 1],
                                        max(r - inset, 0) * S, fill=255)
    return m


def mask_ellipse(w, h, box):
    m = Image.new("L", (w * S, h * S), 0)
    ImageDraw.Draw(m).ellipse([v * S for v in box], fill=255)
    return m


def down(im, w, h):
    return im.resize((w, h), Image.Resampling.LANCZOS)


def layer(fill_im, mask_big, w, h):
    """A fill (any size, stretched) cut by a supersampled mask, at 1x."""
    f = fill_im.resize((w * S, h * S), Image.Resampling.BILINEAR)
    out = Image.new("RGBA", (w * S, h * S), (0, 0, 0, 0))
    out.paste(f, (0, 0), mask_big)
    return down(out, w, h)


def over(base, top, xy=(0, 0)):
    base.alpha_composite(top, xy)
    return base


def shadow(im, radius=1.5, alpha=0.45, dy=1):
    """A soft drop shadow under im's alpha (expands the canvas by 3 px)."""
    pad = 3
    w, h = im.size
    out = Image.new("RGBA", (w + 2 * pad, h + 2 * pad), (0, 0, 0, 0))
    a = im.getchannel("A").point(lambda v: int(v * alpha))
    sh = Image.new("RGBA", im.size, (0, 0, 0, 255))
    sh.putalpha(a)
    tmp = Image.new("RGBA", out.size, (0, 0, 0, 0))
    tmp.paste(sh, (pad, pad + dy))
    out = Image.alpha_composite(out, tmp.filter(ImageFilter.GaussianBlur(radius)))
    out.alpha_composite(im, (pad, pad))
    return out


# =============================================================================
# Aqua-style gel
# =============================================================================

AQUA_BLUE = {"rim": rgb("#1F4FA0"), "top0": rgb("#BFE0FF"), "top1": rgb("#6FAEF2"),
             "low0": rgb("#2F7FE6"), "low1": rgb("#9BD6FF")}
AQUA_GRAPHITE = {"rim": rgb("#5A626C"), "top0": rgb("#E6EAEE"), "top1": rgb("#A9B2BC"),
                 "low0": rgb("#7E8893"), "low1": rgb("#C9D1D9")}
AQUA_CLEAR = {"rim": rgb("#8A8A8A"), "top0": rgb("#FFFFFF"), "top1": rgb("#EDEDED"),
              "low0": rgb("#D9D9D9"), "low1": rgb("#FFFFFF")}


def gel_capsule(w, h, pal, r=None):
    """The lickable capsule: dark rim, lower glow, upper specular band."""
    r = h // 2 if r is None else r
    body = vgrad(8, 64, [(0, pal["top1"]), (0.5, pal["low0"]), (1, pal["low1"])])
    im = layer(Image.new("RGBA", (1, 1), pal["rim"]), mask_rrect(w, h, r), w, h)
    over(im, layer(body, mask_rrect(w, h, r, 1), w, h))
    # Specular band: the top ~45%, inset, white fading down.
    spec = vgrad(8, 64, [(0, pal["top0"][:3] + (235,)), (1, pal["top0"][:3] + (40,))])
    m = Image.new("L", (w * S, h * S), 0)
    ImageDraw.Draw(m).rounded_rectangle([int(2.5 * S), int(1.5 * S), w * S - int(2.5 * S) - 1, int(h * 0.48 * S)],
                                        int(max(r - 2, 1) * S), fill=255)
    over(im, layer(spec, m, w, h))
    return im


def gel_circle(d, base, rim, graphite=False):
    """A traffic light / radio knob: a glossy sphere-ish disc."""
    im = layer(Image.new("RGBA", (1, 1), rim), mask_ellipse(d, d, (0, 0, d, d)), d, d)
    body = vgrad(8, 64, [(0, lerp(base, (0, 0, 0, 255), 0.25)), (0.55, base), (1, lerp(base, (255, 255, 255, 255), 0.45))])
    over(im, layer(body, mask_ellipse(d, d, (1, 1, d - 1, d - 1)), d, d))
    hi = vgrad(8, 64, [(0, (255, 255, 255, 230)), (1, (255, 255, 255, 30))])
    over(im, layer(hi, mask_ellipse(d, d, (d * 0.2, d * 0.08, d * 0.8, d * 0.5)), d, d))
    return im


def aqua_check(d, on, pal):
    im = gel_capsule(d, d, pal if on else AQUA_CLEAR, r=3)
    if on:
        m = Image.new("L", (d * S, d * S), 0)
        ImageDraw.Draw(m).line([(d * 0.24 * S, d * 0.52 * S), (d * 0.44 * S, d * 0.74 * S), (d * 0.8 * S, d * 0.22 * S)],
                               fill=255, width=int(2.2 * S), joint="curve")
        over(im, layer(Image.new("RGBA", (1, 1), rgb("#0B1E3F")), m, d, d))
    return im


def aqua_slider_thumb(w=17, h=20, pal=AQUA_BLUE):
    """The pointed (directional) Aqua slider knob."""
    m = Image.new("L", (w * S, h * S), 0)
    pts = [(1, 1), (w - 1, 1), (w - 1, h * 0.6), (w / 2, h - 1), (1, h * 0.6)]
    ImageDraw.Draw(m).polygon([(x * S, y * S) for x, y in pts], fill=255)
    rim = layer(Image.new("RGBA", (1, 1), pal["rim"]), m, w, h)
    m2 = Image.new("L", (w * S, h * S), 0)
    pts2 = [(2, 2), (w - 2, 2), (w - 2, h * 0.6 - 0.5), (w / 2, h - 2.5), (2, h * 0.6 - 0.5)]
    ImageDraw.Draw(m2).polygon([(x * S, y * S) for x, y in pts2], fill=255)
    body = vgrad(8, 64, [(0, pal["top1"]), (0.55, pal["low0"]), (1, pal["low1"])])
    over(rim, layer(body, m2, w, h))
    hi = vgrad(8, 64, [(0, (255, 255, 255, 220)), (1, (255, 255, 255, 30))])
    over(rim, layer(hi, mask_rrect(w, h, 3, 3).crop((0, 0, w * S, int(h * 0.45 * S))).resize((w * S, h * S)), w, h)
         if False else layer(hi, mask_ellipse(w, h, (3, 2.5, w - 3, h * 0.42)), w, h))
    return rim


def aqua_popup_cap(h=24, w=20, pal=AQUA_BLUE):
    """Right end of a pop-up button: blue gel with the double triangle."""
    im = gel_capsule(w * 2, h, pal).crop((w, 0, w * 2, h))
    d = ImageDraw.Draw(im)
    cx = w // 2 - 1
    d.polygon([(cx - 4, h // 2 - 2), (cx + 4, h // 2 - 2), (cx, h // 2 - 7)], fill=(255, 255, 255, 255))
    d.polygon([(cx - 4, h // 2 + 2), (cx + 4, h // 2 + 2), (cx, h // 2 + 7)], fill=(255, 255, 255, 255))
    return im


def dock_shelf(w=304, h=52):
    """Tiger-style glass shelf: translucent white, bright rim, inner sheen."""
    im = layer(Image.new("RGBA", (1, 1), (255, 255, 255, 150)), mask_rrect(w, h, 10), w, h)
    over(im, layer(vgrad(8, 64, [(0, (255, 255, 255, 120)), (0.5, (230, 240, 255, 60)), (1, (200, 215, 235, 90))]),
                   mask_rrect(w, h, 10, 1), w, h))
    edge = Image.new("L", (w * S, h * S), 0)
    ImageDraw.Draw(edge).rounded_rectangle([0, 0, w * S - 1, h * S - 1], 10 * S, outline=255, width=S)
    over(im, layer(Image.new("RGBA", (1, 1), (255, 255, 255, 230)), edge, w, h))
    return im


def aqua_swirl(w=320, h=240, graphite=False):
    """An original Aqua-era desktop: deep blue with soft light ribbons."""
    y, x = np.mgrid[0:h, 0:w].astype(np.float32)
    if graphite:
        c0, c1 = np.array([58, 64, 72]), np.array([150, 158, 168])
    else:
        c0, c1 = np.array([10, 40, 120]), np.array([70, 150, 235])
    t = np.clip((y / h) * 0.7 + (x / w) * 0.3, 0, 1)[..., None]
    img = c0 * (1 - t) + c1 * t
    for k, (amp, ph, wid, a) in enumerate([(38, 0.0, 26, 0.55), (30, 1.7, 16, 0.4), (46, 3.1, 40, 0.25)]):
        centre = h * 0.55 + amp * np.sin(x / w * 2.4 * math.pi + ph) - k * 18
        band = np.exp(-((y - centre) / wid) ** 2)[..., None]
        img = img + (np.array([255, 255, 255]) - img) * band * a
    vign = 1 - 0.35 * (((x - w / 2) / w) ** 2 + ((y - h / 2) / h) ** 2)[..., None] * 2
    img = np.clip(img * vign, 0, 255).astype(np.uint8)
    return Image.fromarray(img, "RGB").filter(ImageFilter.GaussianBlur(0.6))


# =============================================================================
# Luna-style
# =============================================================================

def luna_caption(kind, d=21):
    """Title-bar buttons: white-bordered rounded squares; close is red."""
    if kind == "close":
        stops = [(0, rgb("#F0A08A")), (0.1, rgb("#E2704F")), (0.5, rgb("#D2502B")), (1, rgb("#B13A13"))]
    else:
        stops = [(0, rgb("#A9C6FF")), (0.1, rgb("#4D8AF7")), (0.5, rgb("#2C6DF0")), (1, rgb("#1B4FD3"))]
    im = layer(Image.new("RGBA", (1, 1), (255, 255, 255, 255)), mask_rrect(d, d, 3), d, d)
    over(im, layer(vgrad(8, 64, stops), mask_rrect(d, d, 3, 1), d, d))
    m = Image.new("L", (d * S, d * S), 0)
    dr = ImageDraw.Draw(m)
    if kind == "close":
        dr.line([(6 * S, 6 * S), (d * S - 6 * S, d * S - 6 * S)], fill=255, width=int(2.4 * S))
        dr.line([(d * S - 6 * S, 6 * S), (6 * S, d * S - 6 * S)], fill=255, width=int(2.4 * S))
    elif kind == "back":
        dr.polygon([(6 * S, d * S / 2), (12 * S, 5 * S), (12 * S, d * S - 5 * S)], fill=255)
        dr.rectangle([11 * S, d * S / 2 - 2 * S, 16 * S, d * S / 2 + 2 * S], fill=255)
    else:  # minimize
        dr.rectangle([6 * S, 13 * S, 12 * S, 16 * S], fill=255)
    over(im, layer(Image.new("RGBA", (1, 1), (255, 255, 255, 255)), m, d, d))
    return im


def luna_start(w=78, h=30, font_path=None):
    """The green start button: flat left, round right, a big italic white "start"."""
    m = Image.new("L", (w * S, h * S), 0)
    ImageDraw.Draw(m).rounded_rectangle([-20 * S, 0, w * S - 1, h * S - 1], 14 * S, fill=255)
    im = layer(vgrad(8, 64, [(0, rgb("#8FD38F")), (0.12, rgb("#4DAA4D")), (0.55, rgb("#3A933A")), (1, rgb("#2B7A2B"))]),
               m, w, h)
    # A soft inner shine along the top edge.
    hi = vgrad(8, 64, [(0, (255, 255, 255, 110)), (1, (255, 255, 255, 0))])
    over(im, layer(hi, mask_rrect(w, h // 2, 10, 1), w, h // 2))
    # Italic bold "start": shear the text (Luna's label has no logo of ours).
    f = ImageFont.truetype(font_path, 19 * 2)
    t = Image.new("RGBA", (w * 2, h * 2), (0, 0, 0, 0))
    td = ImageDraw.Draw(t)
    td.text((w + 3, h + 3), "start", font=f, fill=(15, 50, 15, 190), anchor="mm")
    td.text((w, h), "start", font=f, fill=(255, 255, 255, 255), anchor="mm")
    t = t.transform(t.size, Image.Transform.AFFINE, (1, 0.24, -7, 0, 1, 0), Image.Resampling.BICUBIC)
    over(im, t.resize((w, h), Image.Resampling.LANCZOS), (-3, 0))
    return im


def luna_chevron(d=18, up=True):
    """Task-pane header button: white disc, blue double chevron."""
    im = layer(Image.new("RGBA", (1, 1), rgb("#9CB2E8")), mask_ellipse(d, d, (0, 0, d, d)), d, d)
    over(im, layer(vgrad(8, 64, [(0, rgb("#FFFFFF")), (1, rgb("#DCE5F9"))]), mask_ellipse(d, d, (1, 1, d - 1, d - 1)), d, d))
    m = Image.new("L", (d * S, d * S), 0)
    dr = ImageDraw.Draw(m)
    for k in (0, 4):
        y0 = (6 + k) if up else (11 - k)
        y1 = y0 + (-3 if up else 3)
        dr.line([(5 * S, (y0 + 2) * S), (9 * S, (y1 + 2) * S), (13 * S, (y0 + 2) * S)], fill=255, width=int(1.6 * S))
    over(im, layer(Image.new("RGBA", (1, 1), rgb("#215DC6")), m, d, d))
    return im


def luna_check(d=13, on=True):
    im = Image.new("RGBA", (d, d), rgb("#1C5180"))
    over(im, vgrad(d - 2, d - 2, [(0, rgb("#DCDCD7")), (1, rgb("#FFFFFF"))]), (1, 1))
    if on:
        dr = ImageDraw.Draw(im)
        dr.line([(3, 6), (5, 9), (10, 3)], fill=rgb("#21A121"), width=2)
    return im


def luna_radio(d=13, on=True):
    im = layer(Image.new("RGBA", (1, 1), rgb("#1C5180")), mask_ellipse(d, d, (0, 0, d, d)), d, d)
    over(im, layer(vgrad(8, 64, [(0, rgb("#DCDCD7")), (1, rgb("#FFFFFF"))]), mask_ellipse(d, d, (1, 1, d - 1, d - 1)), d, d))
    if on:
        over(im, layer(vgrad(8, 64, [(0, rgb("#7CE07C")), (1, rgb("#1C9B1C"))]), mask_ellipse(d, d, (3.5, 3.5, d - 3.5, d - 3.5)), d, d))
    return im


def luna_desktop(w=320, h=240):
    """An original rolling hill under a blue sky with soft clouds."""
    y, x = np.mgrid[0:h, 0:w].astype(np.float32)
    sky0, sky1 = np.array([28, 92, 214]), np.array([150, 200, 250])
    t = np.clip(y / (h * 0.75), 0, 1)[..., None]
    img = sky0 * (1 - t) + sky1 * t
    rng = np.random.default_rng(7)
    for _ in range(9):
        cx, cy = rng.uniform(0, w), rng.uniform(15, 110)
        rx, ry = rng.uniform(30, 70), rng.uniform(8, 16)
        cloud = np.exp(-(((x - cx) / rx) ** 2 + ((y - cy) / ry) ** 2))[..., None]
        img = img + (255 - img) * cloud * 0.55
    ridge = h * 0.62 - 30 * np.sin((x + 60) / w * math.pi * 0.9) + 6 * np.sin(x / 23)
    hill = (y > ridge)[..., None]
    depth = np.clip((y - ridge) / (h - ridge.min()), 0, 1)[..., None]
    light = np.clip(1 - np.abs(x - w * 0.35) / w, 0, 1)[..., None]
    grass = np.array([118, 190, 58]) * (1 - depth) + np.array([40, 110, 20]) * depth
    grass = grass * (0.85 + 0.25 * light)
    img = np.where(hill, grass, img)
    return Image.fromarray(np.clip(img, 0, 255).astype(np.uint8), "RGB").filter(ImageFilter.GaussianBlur(0.8))


# =============================================================================
# Media players and the camera
# =============================================================================

def brushed_metal(w=320, h=240, graphite=False):
    """iTunes-era brushed metal: fine horizontal streaks over a soft vertical light."""
    rng = np.random.default_rng(11)
    base = np.linspace(200, 168, h)[:, None] if not graphite else np.linspace(150, 118, h)[:, None]
    streak = rng.normal(0, 1, (h, w * 3)).astype(np.float32)
    k = np.ones(61, np.float32) / 61
    streak = np.apply_along_axis(lambda r: np.convolve(r, k, mode="same"), 1, streak)[:, w:2 * w]
    fine = rng.normal(0, 1, (h, w)).astype(np.float32) * 1.2
    v = base + streak * 22 + fine
    tint = np.array([1.0, 1.0, 1.02]) if not graphite else np.array([0.97, 0.99, 1.03])
    img = np.clip(v[..., None] * tint, 0, 255).astype(np.uint8)
    return Image.fromarray(img, "RGB")


def metal_button(d):
    """A round iTunes transport button: dark rim, brushed-light body, top sheen."""
    im = layer(Image.new("RGBA", (1, 1), rgb("#4E4E4E")), mask_ellipse(d, d, (0, 0, d, d)), d, d)
    over(im, layer(vgrad(8, 64, [(0, rgb("#FFFFFF")), (0.5, rgb("#E2E2E2")), (1, rgb("#A9A9A9"))]),
                   mask_ellipse(d, d, (1, 1, d - 1, d - 1)), d, d))
    over(im, layer(vgrad(8, 64, [(0, rgb("#C9C9C9")), (1, rgb("#F7F7F7"))]),
                   mask_ellipse(d, d, (d * 0.1, d * 0.1, d * 0.9, d * 0.9)), d, d))
    over(im, layer(vgrad(8, 64, [(0, (255, 255, 255, 230)), (1, (255, 255, 255, 0))]),
                   mask_ellipse(d, d, (d * 0.2, d * 0.12, d * 0.8, d * 0.5)), d, d))
    return shadow(im, radius=1.4, alpha=0.45, dy=1)


def shutter_button(d):
    """Photo Booth's red shutter: a red gel button in a metal ring."""
    im = layer(Image.new("RGBA", (1, 1), rgb("#5A5A5A")), mask_ellipse(d, d, (0, 0, d, d)), d, d)
    over(im, layer(vgrad(8, 64, [(0, rgb("#F4F4F4")), (1, rgb("#A8A8A8"))]), mask_ellipse(d, d, (1, 1, d - 1, d - 1)), d, d))
    i = 5
    red = gel_circle(d - 2 * i, rgb("#E5352B"), rgb("#7A1410"))
    over(im, red, (i, i))
    return shadow(im, radius=1.6, alpha=0.5, dy=2)


def wmp_orb(d, big):
    """Windows Media Player-era transport orbs: a glossy blue play, dark round skips."""
    rim = rgb("#C9D6EA") if big else rgb("#8C9BB5")
    im = layer(Image.new("RGBA", (1, 1), rgb("#0A1B3D")), mask_ellipse(d, d, (0, 0, d, d)), d, d)
    over(im, layer(vgrad(8, 64, [(0, rim), (1, lerp(rim, (40, 60, 100, 255), 0.6))]),
                   mask_ellipse(d, d, (1, 1, d - 1, d - 1)), d, d))
    body = ([(0, rgb("#7FD3FF")), (0.5, rgb("#1F8FE0")), (1, rgb("#0B4FA8"))] if big else
            [(0, rgb("#5A6E94")), (0.5, rgb("#24345A")), (1, rgb("#121C36"))])
    inset = 3 if big else 2.5
    over(im, layer(vgrad(8, 64, body), mask_ellipse(d, d, (inset, inset, d - inset, d - inset)), d, d))
    glow = vgrad(8, 64, [(0, (120, 230, 255, 0)), (1, (120, 230, 255, 140 if big else 50))])
    over(im, layer(glow, mask_ellipse(d, d, (d * 0.2, d * 0.5, d * 0.8, d * 0.95)), d, d))
    over(im, layer(vgrad(8, 64, [(0, (255, 255, 255, 220)), (1, (255, 255, 255, 10))]),
                   mask_ellipse(d, d, (d * 0.22, d * 0.1, d * 0.78, d * 0.46)), d, d))
    return shadow(im, radius=1.2, alpha=0.5, dy=1)


# =============================================================================
# Icons: the same objects, in two styles
# =============================================================================

def icon(kind, d, style):
    """style "aqua": glossy, soft, photo-like; "luna": bold outline, warm, flat-lit."""
    W = H = d * S
    im = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    dr = ImageDraw.Draw(im)
    k = W / 48
    out = (30, 40, 60, 255) if style == "luna" else None
    ow = int(1.6 * S) if style == "luna" else 0

    def rr(box, r, fill, outline=None):
        dr.rounded_rectangle([v * k for v in box], r * k, fill=fill, outline=outline or out, width=ow)

    def el(box, fill, outline=None):
        dr.ellipse([v * k for v in box], fill=fill, outline=outline or out, width=ow)

    if kind == "server":
        body = (205, 210, 220, 255) if style == "aqua" else (190, 200, 215, 255)
        rr((10, 4, 38, 44), 4, body)
        for i in range(3):
            y = 9 + i * 11
            rr((13, y, 35, y + 8), 2, (60, 66, 80, 255) if style == "aqua" else (70, 80, 100, 255))
            el((29, y + 2.5, 32, y + 5.5), (90, 230, 120, 255), outline=(0, 0, 0, 0))
            dr.rectangle([15 * k, (y + 3.5) * k, 25 * k, (y + 4.5) * k], fill=(140, 150, 170, 255))
    elif kind == "glance":
        el((5, 5, 43, 43), (25, 40, 70, 255) if style == "aqua" else (30, 70, 160, 255))
        cols = [(80, 220, 160), (80, 220, 160), (255, 170, 40), (80, 220, 160), (255, 70, 60), (80, 220, 160),
                (80, 220, 160), (80, 220, 160), (80, 220, 160)]
        for i, c in enumerate(cols):
            cx, cy = 15 + (i % 3) * 9, 15 + (i // 3) * 9
            el((cx - 3, cy - 3, cx + 3, cy + 3), c + (255,), outline=(0, 0, 0, 0))
    elif kind == "head":
        rr((7, 8, 41, 40), 8, (248, 248, 250, 255))
        el((15, 18, 20, 23), (30, 30, 35, 255), outline=(0, 0, 0, 0))
        el((28, 18, 33, 23), (30, 30, 35, 255), outline=(0, 0, 0, 0))
        dr.rectangle([18 * k, 30 * k, 30 * k, 32 * k], fill=(30, 30, 35, 255))
        el((10, 26, 14, 29), (255, 150, 160, 200), outline=(0, 0, 0, 0))
        el((34, 26, 38, 29), (255, 150, 160, 200), outline=(0, 0, 0, 0))
    elif kind == "leds":
        rr((6, 30, 42, 42), 3, (70, 75, 90, 255))
        for i, c in enumerate([(80, 220, 160), (80, 200, 255), (255, 200, 60), (255, 90, 140), (170, 120, 255)]):
            x = 9 + i * 6.6
            el((x, 33, x + 5, 38), c + (255,), outline=(0, 0, 0, 0))
        el((14, 4, 34, 24), (255, 230, 120, 255))
        rr((19, 22, 29, 29), 2, (180, 185, 195, 255))
    elif kind == "settings":
        cx = cy = 24
        teeth = 10
        pts = []
        for i in range(teeth * 2):
            a = i * math.pi / teeth
            r = 19 if i % 2 == 0 else 15
            pts.append(((cx + r * math.cos(a)) * k, (cy + r * math.sin(a)) * k))
        dr.polygon(pts, fill=(150, 156, 168, 255) if style == "aqua" else (120, 130, 150, 255), outline=out, width=ow)
        el((15, 15, 33, 33), (190, 195, 205, 255))
        el((20, 20, 28, 28), (70, 75, 90, 255))
    elif kind == "problems":
        dr.polygon([(24 * k, 5 * k), (44 * k, 41 * k), (4 * k, 41 * k)], fill=(250, 190, 40, 255), outline=out, width=ow)
        dr.rectangle([22 * k, 16 * k, 26 * k, 30 * k], fill=(40, 30, 10, 255))
        dr.rectangle([22 * k, 33 * k, 26 * k, 37 * k], fill=(40, 30, 10, 255))
    # ---- Roombot's apps ----
    elif kind == "clock":
        el((5, 5, 43, 43), (245, 245, 248, 255) if style == "aqua" else (250, 250, 250, 255),
           outline=(70, 75, 90, 255) if style == "aqua" else None)
        for i in range(12):
            a = i * math.pi / 6
            r0 = 15 if i % 3 else 13
            dr.line([((24 + r0 * math.cos(a)) * k, (24 + r0 * math.sin(a)) * k),
                     ((24 + 17 * math.cos(a)) * k, (24 + 17 * math.sin(a)) * k)], fill=(90, 95, 110, 255),
                    width=max(1, int(1.2 * k)))
        dr.line([(24 * k, 24 * k), (24 * k, 12 * k)], fill=(30, 30, 35, 255), width=int(2.4 * k))  # 12
        dr.line([(24 * k, 24 * k), (33 * k, 27 * k)], fill=(30, 30, 35, 255), width=int(2.4 * k))  # ~4
        el((22, 22, 26, 26), (220, 60, 50, 255), outline=(0, 0, 0, 0))
    elif kind == "lights":
        el((11, 3, 37, 29), (255, 214, 90, 255))
        rr((17, 26, 31, 34), 2, (255, 214, 90, 255))
        for i in range(3):
            y = 34 + i * 3.4
            rr((17, y, 31, y + 3), 1.5, (170, 176, 188, 255))
        dr.line([(24 * k, 28 * k), (24 * k, 16 * k)], fill=(200, 140, 30, 255), width=int(1.4 * k))
    elif kind == "calendar":
        rr((6, 8, 42, 43), 5, (250, 250, 252, 255))
        rr((6, 8, 42, 19), 5, (225, 70, 60, 255))
        dr.rectangle([6 * k, 14 * k, 42 * k, 19 * k], fill=(225, 70, 60, 255))
        for x in (14, 34):
            rr((x - 2, 4, x + 2, 12), 2, (110, 115, 128, 255))
        for i in range(9):
            cx, cy = 13 + (i % 3) * 11, 24 + (i // 3) * 6.5
            rr((cx - 3, cy - 2, cx + 3, cy + 2), 1, (90, 140, 220, 255) if i == 4 else (200, 204, 214, 255),
               outline=(0, 0, 0, 0))
    elif kind == "media":
        rr((4, 9, 44, 39), 6, (40, 46, 64, 255) if style == "aqua" else (50, 70, 140, 255))
        dr.polygon([(19 * k, 15 * k), (19 * k, 33 * k), (34 * k, 24 * k)], fill=(255, 255, 255, 255))
    elif kind == "weather":
        el((6, 6, 28, 28), (255, 200, 50, 255))
        cloud = (245, 247, 252, 255) if style == "aqua" else (235, 240, 250, 255)
        el((14, 20, 32, 38), cloud)
        el((24, 15, 44, 37), cloud)
        rr((10, 28, 44, 41), 6.5, cloud)
    elif kind == "bedtime":
        el((7, 6, 41, 40), (255, 222, 120, 255))
        # Cut the crescent: a transparent disc (ImageDraw replaces, no blend).
        dr.ellipse([16 * k, 0 * k, 48 * k, 32 * k], fill=(0, 0, 0, 0))
        for x, y in ((38, 31), (43, 22), (32, 41)):
            el((x - 2, y - 2, x + 2, y + 2), (255, 236, 160, 255), outline=(0, 0, 0, 0))
    elif kind == "emotes":
        el((5, 5, 43, 43), (255, 205, 70, 255))
        el((15, 16, 20, 23), (60, 40, 20, 255), outline=(0, 0, 0, 0))
        el((28, 16, 33, 23), (60, 40, 20, 255), outline=(0, 0, 0, 0))
        dr.chord([13 * k, 20 * k, 35 * k, 37 * k], 0, 180, fill=(170, 50, 40, 255))
    elif kind == "photobooth":
        rr((4, 13, 44, 41), 6, (70, 76, 92, 255) if style == "aqua" else (90, 95, 115, 255))
        rr((14, 8, 26, 15), 2, (70, 76, 92, 255) if style == "aqua" else (90, 95, 115, 255))
        el((14, 17, 34, 37), (215, 222, 235, 255))
        el((18, 21, 30, 33), (40, 70, 130, 255), outline=(0, 0, 0, 0))
        el((21, 23, 25, 27), (220, 235, 255, 255), outline=(0, 0, 0, 0))
        el((36, 17, 40, 21), (255, 120, 150, 255), outline=(0, 0, 0, 0))
    elif kind == "nfc":
        rr((7, 9, 41, 39), 5, (240, 150, 60, 255))
        for i, r in enumerate((5, 9.5, 14)):
            dr.arc([(17 - r) * k, (24 - r) * k, (17 + r) * k, (24 + r) * k], -50, 50, fill=(255, 255, 255, 255),
                   width=int(2.2 * k))
        el((15, 22, 19, 26), (255, 255, 255, 255), outline=(0, 0, 0, 0))
    # ---- the media library ----
    elif kind == "media_continue":
        el((5, 5, 43, 43), (60, 140, 230, 255) if style == "aqua" else (40, 120, 220, 255))
        dr.arc([12 * k, 12 * k, 36 * k, 36 * k], 40, 330, fill=(255, 255, 255, 255), width=int(3.2 * k))
        dr.polygon([(33 * k, 9 * k), (40 * k, 18 * k), (30 * k, 19 * k)], fill=(255, 255, 255, 255))
        dr.polygon([(21 * k, 18 * k), (21 * k, 30 * k), (30 * k, 24 * k)], fill=(255, 255, 255, 255))
    elif kind == "media_movies":
        rr((5, 18, 43, 42), 3, (50, 52, 60, 255))
        dr.polygon([(5 * k, 12 * k), (41 * k, 4 * k), (43 * k, 11 * k), (7 * k, 19 * k)], fill=(50, 52, 60, 255),
                   outline=out, width=ow)
        for i in range(4):
            x = 10 + i * 9
            dr.polygon([((x) * k, (11 - i * 2) * k), ((x + 4) * k, (10 - i * 2) * k), ((x + 7) * k, (16.5 - i * 2) * k),
                        ((x + 3) * k, (17.5 - i * 2) * k)], fill=(245, 245, 245, 255))
        rr((9, 23, 39, 38), 1, (230, 230, 235, 255), outline=(0, 0, 0, 0))
        for i in range(3):
            dr.rectangle([12 * k, (26 + i * 4) * k, (24 + (i % 2) * 8) * k, (27.5 + i * 4) * k], fill=(90, 95, 110, 255))
    elif kind == "media_tv":
        rr((4, 10, 44, 40), 5, (70, 74, 86, 255) if style == "aqua" else (90, 80, 70, 255))
        rr((8, 14, 36, 36), 3, (90, 170, 240, 255), outline=(0, 0, 0, 0))
        dr.ellipse([12 * k, 16 * k, 30 * k, 26 * k], fill=(170, 220, 255, 255))
        el((38, 16, 42, 20), (220, 220, 225, 255), outline=(0, 0, 0, 0))
        el((38, 24, 42, 28), (220, 220, 225, 255), outline=(0, 0, 0, 0))
        dr.line([(16 * k, 9 * k), (10 * k, 2 * k)], fill=(70, 74, 86, 255), width=int(1.6 * k))
        dr.line([(24 * k, 9 * k), (32 * k, 2 * k)], fill=(70, 74, 86, 255), width=int(1.6 * k))
        rr((14, 40, 34, 44), 1.5, (70, 74, 86, 255))
    elif kind == "media_anime":
        pts = []
        for i in range(10):
            a = -math.pi / 2 + i * math.pi / 5
            r = 20 if i % 2 == 0 else 9
            pts.append(((24 + r * math.cos(a)) * k, (25 + r * math.sin(a)) * k))
        dr.polygon(pts, fill=(255, 120, 180, 255), outline=out, width=ow)
        el((19, 20, 23, 26), (255, 255, 255, 255), outline=(0, 0, 0, 0))
        el((26, 20, 30, 26), (255, 255, 255, 255), outline=(0, 0, 0, 0))
        el((20, 21, 22, 24), (60, 30, 60, 255), outline=(0, 0, 0, 0))
        el((27, 21, 29, 24), (60, 30, 60, 255), outline=(0, 0, 0, 0))
        for x, y in ((40, 8), (8, 40), (42, 38)):
            el((x - 2, y - 2, x + 2, y + 2), (255, 230, 120, 255), outline=(0, 0, 0, 0))
    elif kind == "media_videos":
        rr((4, 14, 32, 36), 5, (60, 64, 76, 255) if style == "aqua" else (70, 90, 130, 255))
        dr.polygon([(32 * k, 21 * k), (44 * k, 14 * k), (44 * k, 36 * k), (32 * k, 29 * k)], fill=(60, 64, 76, 255) if style == "aqua" else (70, 90, 130, 255), outline=out, width=ow)
        el((8, 18, 18, 28), (200, 210, 225, 255))
        el((11, 21, 15, 25), (40, 70, 130, 255), outline=(0, 0, 0, 0))
        el((24, 18, 28, 22), (240, 70, 60, 255), outline=(0, 0, 0, 0))
    elif kind == "media_music":
        el((4, 4, 44, 44), (235, 238, 245, 255) if style == "aqua" else (250, 250, 252, 255),
           outline=(150, 155, 170, 255) if style == "aqua" else None)
        el((18, 18, 30, 30), (180, 185, 200, 255), outline=(0, 0, 0, 0))
        el((22, 22, 26, 26), (255, 255, 255, 255), outline=(0, 0, 0, 0))
        dr.arc([8 * k, 8 * k, 40 * k, 40 * k], 200, 250, fill=(255, 255, 255, 255), width=int(2 * k))
        note = (40, 110, 220, 255) if style == "aqua" else (120, 60, 200, 255)
        el((14, 30, 22, 37), note, outline=(0, 0, 0, 0))
        el((28, 27, 36, 34), note, outline=(0, 0, 0, 0))
        dr.polygon([(20 * k, 33 * k), (22 * k, 33 * k), (22 * k, 14 * k), (20 * k, 14 * k)], fill=note)
        dr.polygon([(34 * k, 30 * k), (36 * k, 30 * k), (36 * k, 11 * k), (34 * k, 11 * k)], fill=note)
        dr.polygon([(20 * k, 14 * k), (36 * k, 11 * k), (36 * k, 16 * k), (20 * k, 19 * k)], fill=note)
    elif kind == "media_audiobooks":
        dr.polygon([(4 * k, 12 * k), (24 * k, 16 * k), (44 * k, 12 * k), (44 * k, 40 * k), (24 * k, 44 * k), (4 * k, 40 * k)],
                   fill=(235, 140, 40, 255), outline=out, width=ow)
        dr.polygon([(7 * k, 13 * k), (23 * k, 17 * k), (23 * k, 41 * k), (7 * k, 37 * k)], fill=(255, 250, 240, 255))
        dr.polygon([(25 * k, 17 * k), (41 * k, 13 * k), (41 * k, 37 * k), (25 * k, 41 * k)], fill=(255, 250, 240, 255))
        for i in range(4):
            y = 21 + i * 4.5
            dr.line([(10 * k, y * k), (20 * k, (y + 2) * k)], fill=(190, 180, 160, 255), width=max(1, int(k)))
            dr.line([(28 * k, (y + 2) * k), (38 * k, y * k)], fill=(190, 180, 160, 255), width=max(1, int(k)))
        dr.arc([10 * k, 0 * k, 38 * k, 26 * k], 180, 360, fill=(60, 60, 70, 255), width=int(2.6 * k))
        rr((7, 9, 13, 19), 2, (60, 60, 70, 255))
        rr((35, 9, 41, 19), 2, (60, 60, 70, 255))
    elif kind == "media_podcasts":
        el((4, 4, 44, 44), (150, 70, 200, 255) if style == "aqua" else (130, 60, 190, 255))
        rr((19, 10, 29, 28), 5, (255, 255, 255, 255), outline=(0, 0, 0, 0))
        dr.arc([14 * k, 14 * k, 34 * k, 32 * k], 0, 180, fill=(255, 255, 255, 255), width=int(2.2 * k))
        dr.rectangle([23 * k, 32 * k, 25 * k, 37 * k], fill=(255, 255, 255, 255))
        dr.rectangle([18 * k, 37 * k, 30 * k, 39 * k], fill=(255, 255, 255, 255))
        for r in (17, 21):
            dr.arc([(24 - r) * k, (21 - r) * k, (24 + r) * k, (21 + r) * k], -40, 40, fill=(255, 255, 255, 170),
                   width=int(1.8 * k))
            dr.arc([(24 - r) * k, (21 - r) * k, (24 + r) * k, (21 + r) * k], 140, 220, fill=(255, 255, 255, 170),
                   width=int(1.8 * k))
    elif kind == "media_shuffle":
        rr((4, 4, 44, 44), 9, (60, 180, 90, 255) if style == "aqua" else (50, 160, 70, 255))
        w2 = int(3.6 * k)
        dr.line([(11 * k, 15 * k), (19 * k, 15 * k), (29 * k, 33 * k), (35 * k, 33 * k)], fill=(255, 255, 255, 255), width=w2)
        dr.line([(11 * k, 33 * k), (19 * k, 33 * k), (29 * k, 15 * k), (35 * k, 15 * k)], fill=(255, 255, 255, 255), width=w2)
        dr.polygon([(34 * k, 9 * k), (41 * k, 15 * k), (34 * k, 21 * k)], fill=(255, 255, 255, 255))
        dr.polygon([(34 * k, 27 * k), (41 * k, 33 * k), (34 * k, 39 * k)], fill=(255, 255, 255, 255))
    elif kind == "media_folder":
        col = (110, 160, 230, 255) if style == "aqua" else (245, 200, 80, 255)
        rr((4, 8, 22, 16), 3, col)
        rr((4, 12, 44, 40), 3, col)
        rr((4, 17, 44, 40), 3, lerp(col, (255, 255, 255, 255), 0.25))
    im = down(im, d, d)
    if style == "aqua":
        # Gloss: a soft white sheen over the top half, inside the shape.
        a = im.getchannel("A")
        sheen = vgrad(d, d, [(0, (255, 255, 255, 120)), (0.45, (255, 255, 255, 25)), (0.5, (255, 255, 255, 0)),
                             (1, (255, 255, 255, 0))])
        sheen.putalpha(ImageChops.multiply(sheen.getchannel("A"), a))
        im.alpha_composite(sheen)
        im = shadow(im, radius=1.6, alpha=0.5, dy=2)
    else:
        im = shadow(im, radius=1.0, alpha=0.35, dy=1)
    return im


MEDIA_ICONS = ["media_continue", "media_movies", "media_tv", "media_anime", "media_videos", "media_music",
               "media_audiobooks", "media_podcasts", "media_shuffle", "media_folder"]
ICONS = ["server", "glance", "head", "leds", "settings", "problems",
         # Roombot's apps
         "clock", "lights", "calendar", "media", "weather", "bedtime", "emotes", "photobooth", "nfc",
         # The base tier's Videos and Now Playing (drawn as the library's videos / continue icons)
         "videos", "player"]
ICON_ALIAS = {"videos": "media_videos", "player": "media_continue"}


def main(out_dir, fonts_dir):
    out = Path(out_dir)
    out.mkdir(parents=True, exist_ok=True)
    f = Path(fonts_dir)
    # Aqua
    for name, col in (("red", "#E8443A"), ("yellow", "#F2B530"), ("green", "#53C22B")):
        gel_circle(14, rgb(col), lerp(rgb(col), (0, 0, 0, 255), 0.45)).save(out / f"aqua_light_{name}.png")
        gel_circle(14, rgb("#9AA5B1"), rgb("#5A626C")).save(out / f"graphite_light_{name}.png")
    for pal_name, pal in (("blue", AQUA_BLUE), ("clear", AQUA_CLEAR), ("graphite", AQUA_GRAPHITE)):
        gel_capsule(48, 24, pal).save(out / f"aqua_capsule_{pal_name}.png")  # 9-slice: 12 | mid | 12
        aqua_check(16, True, pal).save(out / f"aqua_check_{pal_name}.png")
        gel_circle(16, pal["low0"], pal["rim"]).save(out / f"aqua_radio_{pal_name}.png")
    aqua_check(16, False, AQUA_CLEAR).save(out / "aqua_check_off.png")
    gel_circle(16, rgb("#F4F4F4"), rgb("#8A8A8A")).save(out / "aqua_radio_off.png")
    aqua_slider_thumb().save(out / "aqua_thumb_blue.png")
    aqua_slider_thumb(pal=AQUA_GRAPHITE).save(out / "aqua_thumb_graphite.png")
    aqua_popup_cap().save(out / "aqua_popup_blue.png")
    aqua_popup_cap(pal=AQUA_GRAPHITE).save(out / "aqua_popup_graphite.png")
    dock_shelf().save(out / "aqua_dock.png")
    dock_shelf(196, 34).save(out / "aqua_dock_mini.png")
    aqua_swirl().save(out / "aqua_desktop.jpg", quality=90)
    aqua_swirl(graphite=True).save(out / "graphite_desktop.jpg", quality=90)
    # Luna
    for k in ("close", "min", "back"):
        luna_caption(k).save(out / f"luna_cap_{k}.png")
    luna_start(font_path=str(f / "DejaVuSans-Bold.ttf")).save(out / "luna_start.png")
    luna_chevron().save(out / "luna_chevron.png")
    luna_check(on=True).save(out / "luna_check_on.png")
    luna_check(on=False).save(out / "luna_check_off.png")
    luna_radio(on=True).save(out / "luna_radio_on.png")
    luna_radio(on=False).save(out / "luna_radio_off.png")
    luna_desktop().save(out / "luna_desktop.jpg", quality=90)
    # Icons
    for kind in ICONS:
        icon(ICON_ALIAS.get(kind, kind), 48, "aqua").save(out / f"aqua_icon_{kind}.png")
        icon(ICON_ALIAS.get(kind, kind), 20, "luna").save(out / f"luna_icon_{kind}_s.png")
    # Media players, the camera
    brushed_metal().save(out / "aqua_metal.jpg", quality=88)
    brushed_metal(graphite=True).save(out / "graphite_metal.jpg", quality=88)
    metal_button(46).save(out / "aqua_round_s.png")
    metal_button(60).save(out / "aqua_round_l.png")
    shutter_button(58).save(out / "aqua_shutter.png")
    wmp_orb(58, True).save(out / "luna_orb_play.png")
    wmp_orb(40, False).save(out / "luna_orb_skip.png")
    # The media library: Finder / Explorer icon sizes, and Luna's title-bar size.
    for kind in MEDIA_ICONS:
        icon(kind, 36, "aqua").save(out / f"aqua_icon_{kind}_m.png")
        icon(kind, 32, "luna").save(out / f"luna_icon_{kind}_m.png")
    for kind in ["media_music", "media_folder"]:
        icon(kind, 20, "luna").save(out / f"luna_icon_{kind}_s.png")
    print("art:", len(list(out.iterdir())), "files in", out)


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else "fonts")
