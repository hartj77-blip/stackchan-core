// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <cstddef>
#include <cstdint>

#include <M5GFX.h> // lgfx::IFont / lgfx::textdatum_t (real header, or the WASM shim)

namespace stackchan::avatar {

// Abstract drawing surface the avatar renders through. Method names mirror
// LovyanGFX so the element draw code reads the same regardless of strategy.
//
// Two concrete strategies implement this (see canvas_m5gfx.hpp):
//   - BufferedCanvas: composes the whole frame into one full-screen sprite and
//     pushes it once (needs PSRAM). Today's behaviour.
//   - DirectCanvas:   draws cheap primitives straight to the panel and composes
//     multi-primitive elements via a small bounding-box scratch sprite (no
//     full-screen buffer — for PSRAM-less devices).
//
// This base declares only the primitives the *face* code uses, so it stays
// satisfiable by the Emscripten/WASM shim (which is not a LovyanGFX). The
// richer text/round-rect surface used by the balloon / UI / gauge is RichCanvas
// below (firmware only). Coordinates are int32 to match LovyanGFX; colours are
// RGB565.
class Canvas {
public:
    virtual ~Canvas() = default;

    virtual std::int32_t width() const = 0;
    virtual std::int32_t height() const = 0;

    virtual void fillScreen(std::uint16_t color) = 0;
    virtual void fillRect(std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h,
                          std::uint16_t color) = 0;
    virtual void fillCircle(std::int32_t x, std::int32_t y, std::int32_t r, std::uint16_t color) = 0;
    virtual void fillTriangle(std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1,
                              std::int32_t x2, std::int32_t y2, std::uint16_t color) = 0;

    // --- Rendering-strategy hooks (no-ops for the buffered strategy) --------
    // Group a multi-primitive element so the direct strategy can composite it
    // off-screen into the bounding box (x,y,w,h) and blit once (no flicker /
    // partial draws). Calls between begin/end use absolute coordinates.
    virtual void begin_group(std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h) = 0;
    virtual void end_group() = 0;

    // Frame boundaries. begin_frame clears the background (buffered: fillScreen
    // the whole sprite; direct: only on a pending full repaint). end_frame
    // presents (buffered: pushSprite; direct: no-op — already on the panel).
    virtual void begin_frame(std::uint16_t bg) = 0;
    virtual void end_frame() = 0;
    // Direct strategy: force a full-screen clear + repaint on the next frame
    // (e.g. expression / layout change, or returning from the on-device UI).
    // No-op for the buffered strategy (it clears every frame anyway).
    virtual void request_full_repaint() = 0;
};

// Adds the text / rounded-rect / colour helpers used by the balloon, the
// on-device UI and the battery gauge. Firmware only — not used by the WASM
// preview (which never compiles balloon.cpp / device_ui.cpp), so the shim need
// not satisfy it.
class RichCanvas : public Canvas {
public:
    virtual std::uint16_t color565(std::uint8_t r, std::uint8_t g, std::uint8_t b) = 0;

    virtual void fillRoundRect(std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h,
                               std::int32_t r, std::uint16_t color) = 0;
    virtual void drawRoundRect(std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h,
                               std::int32_t r, std::uint16_t color) = 0;

    virtual void setTextColor(std::uint16_t fg) = 0;
    virtual void setTextColor(std::uint16_t fg, std::uint16_t bg) = 0;
    virtual void setFont(const lgfx::IFont* font) = 0;
    virtual void setTextSize(float size) = 0;
    virtual void setTextDatum(lgfx::textdatum_t datum) = 0;
    virtual void drawString(const char* str, std::int32_t x, std::int32_t y) = 0;
    virtual std::int32_t textWidth(const char* str) = 0;
    virtual void setClipRect(std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h) = 0;
    virtual void clearClipRect() = 0;
    // Decode a baseline JPEG at (x, y). Thumbnails and video
    // frames; returns false if unsupported or the data doesn't decode.
    virtual bool drawJpg(const std::uint8_t* /*data*/, std::size_t /*len*/, std::int32_t /*x*/,
                         std::int32_t /*y*/)
    {
        return false;
    }
    // Photo booth: a raw RGB565 image (byte-swapped, as the camera and lgfx
    // sprites store it), a PNG with alpha (stickers) and a scaled JPEG
    // (gallery). Buffered canvas only; no-op / false elsewhere.
    virtual void pushImage565(std::int32_t /*x*/, std::int32_t /*y*/, std::int32_t /*w*/, std::int32_t /*h*/,
                              const std::uint16_t* /*swapped*/)
    {
    }
    virtual bool drawPng(const std::uint8_t* /*data*/, std::size_t /*len*/, std::int32_t /*x*/, std::int32_t /*y*/,
                         float /*scale*/)
    {
        return false;
    }
    virtual bool drawJpgScaled(const std::uint8_t* /*data*/, std::size_t /*len*/, std::int32_t /*x*/,
                               std::int32_t /*y*/, std::int32_t /*max_w*/, std::int32_t /*max_h*/, float /*scale*/)
    {
        return false;
    }
    // Whole-frame RGB565 (byte-swapped, as lgfx sprites store it) when the
    // canvas is buffered, for screenshots. nullptr for direct-to-panel.
    virtual const std::uint16_t* framebuffer() const { return nullptr; }
    // The same, writable, for whole-frame passes (the Terminal theme's CRT look).
    virtual std::uint16_t* framebuffer_mut() { return nullptr; }

    // ---- UI-theme primitives (lgfx names). The defaults fall back to what
    // every canvas has; BufferedCanvas uses lgfx's anti-aliased versions. ----
    virtual void drawFastHLine(std::int32_t x, std::int32_t y, std::int32_t w, std::uint16_t color)
    {
        fillRect(x, y, w, 1, color);
    }
    virtual void drawFastVLine(std::int32_t x, std::int32_t y, std::int32_t h, std::uint16_t color)
    {
        fillRect(x, y, 1, h, color);
    }
    virtual void drawRect(std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h, std::uint16_t color)
    {
        drawFastHLine(x, y, w, color);
        drawFastHLine(x, y + h - 1, w, color);
        drawFastVLine(x, y, h, color);
        drawFastVLine(x + w - 1, y, h, color);
    }
    virtual void drawLine(std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1, std::uint16_t color)
    {
        // Plain DDA through fillRect; good enough for the fallback.
        const std::int32_t dx = x1 - x0, dy = y1 - y0;
        const std::int32_t n = (dx < 0 ? -dx : dx) > (dy < 0 ? -dy : dy) ? (dx < 0 ? -dx : dx) : (dy < 0 ? -dy : dy);
        for (std::int32_t i = 0; i <= n; ++i) {
            fillRect(x0 + (n ? dx * i / n : 0), y0 + (n ? dy * i / n : 0), 1, 1, color);
        }
    }
    virtual void drawWideLine(std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1, float /*r*/,
                              std::uint16_t color)
    {
        drawLine(x0, y0, x1, y1, color);
    }
    virtual void fillSmoothRoundRect(std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h, std::int32_t r,
                                     std::uint16_t color)
    {
        fillRoundRect(x, y, w, h, r, color);
    }
    virtual void fillSmoothCircle(std::int32_t x, std::int32_t y, std::int32_t r, std::uint16_t color)
    {
        fillCircle(x, y, r, color);
    }
    // A ring or pie slice: radii r0..r1, angles in degrees, 0 = 3 o'clock, clockwise.
    virtual void fillArc(std::int32_t /*x*/, std::int32_t /*y*/, std::int32_t /*r0*/, std::int32_t /*r1*/,
                         float /*angle0*/, float /*angle1*/, std::uint16_t /*color*/)
    {
    }
    // A straight-alpha image, 4 bytes per pixel in memory order B, G, R, A
    // (lgfx::argb8888_t), blended over what's there.
    virtual void pushAlphaImage(std::int32_t /*x*/, std::int32_t /*y*/, std::int32_t /*w*/, std::int32_t /*h*/,
                                const std::uint8_t* /*bgra*/)
    {
    }
    // Like end_frame(), but only this rectangle needs to reach the panel.
    virtual void end_frame_rect(std::int32_t /*x*/, std::int32_t /*y*/, std::int32_t /*w*/, std::int32_t /*h*/)
    {
        end_frame();
    }
};

} // namespace stackchan::avatar
