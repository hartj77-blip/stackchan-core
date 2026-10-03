#pragma once
#include <M5GFX.h>
#include "avatar/canvas.hpp"
namespace stackchan::avatar {
class HostCanvas final : public RichCanvas {
public:
    HostCanvas() = default;

    // Allocate the full-screen sprite. Standalone (no display parent) + explicit
    // target on present, to dodge the CoreS3 GPIO35 MISO/DC read hang. Returns
    // false if PSRAM couldn't satisfy the allocation.
    bool begin(std::int32_t w, std::int32_t h)
    {
        sprite_.setColorDepth(16);
        sprite_.setPsram(true);
        return sprite_.createSprite(w, h) != nullptr;
    }

    std::int32_t width() const override { return sprite_.width(); }
    std::int32_t height() const override { return sprite_.height(); }

    void fillScreen(std::uint16_t color) override { sprite_.fillScreen(color); }
    void fillRect(std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h,
                  std::uint16_t color) override
    {
        sprite_.fillRect(x, y, w, h, color);
    }
    void fillCircle(std::int32_t x, std::int32_t y, std::int32_t r, std::uint16_t color) override
    {
        sprite_.fillCircle(x, y, r, color);
    }
    void fillTriangle(std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1,
                      std::int32_t x2, std::int32_t y2, std::uint16_t color) override
    {
        sprite_.fillTriangle(x0, y0, x1, y1, x2, y2, color);
    }

    void begin_group(std::int32_t, std::int32_t, std::int32_t, std::int32_t) override {}
    void end_group() override {}
    void begin_frame(std::uint16_t bg) override { sprite_.fillScreen(bg); }
    void end_frame() override {}
    void end_frame_rect(std::int32_t, std::int32_t, std::int32_t, std::int32_t) override {}
    void request_full_repaint() override {}

    std::uint16_t color565(std::uint8_t r, std::uint8_t g, std::uint8_t b) override
    {
        return sprite_.color565(r, g, b);
    }
    void fillRoundRect(std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h,
                       std::int32_t r, std::uint16_t color) override
    {
        sprite_.fillRoundRect(x, y, w, h, r, color);
    }
    void drawRoundRect(std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h,
                       std::int32_t r, std::uint16_t color) override
    {
        sprite_.drawRoundRect(x, y, w, h, r, color);
    }
    void setTextColor(std::uint16_t fg) override { sprite_.setTextColor(fg); }
    void setTextColor(std::uint16_t fg, std::uint16_t bg) override { sprite_.setTextColor(fg, bg); }
    void setFont(const lgfx::IFont* font) override { sprite_.setFont(font); }
    void setTextSize(float size) override { sprite_.setTextSize(size); }
    void setTextDatum(lgfx::textdatum_t datum) override { sprite_.setTextDatum(datum); }
    void drawString(const char* str, std::int32_t x, std::int32_t y) override
    {
        sprite_.drawString(str, x, y);
    }
    std::int32_t textWidth(const char* str) override { return sprite_.textWidth(str); }
    void setClipRect(std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h) override
    {
        sprite_.setClipRect(x, y, w, h);
    }
    void clearClipRect() override { sprite_.clearClipRect(); }
    bool drawJpg(const std::uint8_t* data, std::size_t len, std::int32_t x, std::int32_t y) override
    {
        return sprite_.drawJpg(data, static_cast<std::uint32_t>(len), x, y);
    }
    void pushImage565(std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h,
                      const std::uint16_t* swapped) override
    {
        sprite_.pushImage(x, y, w, h, reinterpret_cast<const lgfx::swap565_t*>(swapped));
    }
    bool drawPng(const std::uint8_t* data, std::size_t len, std::int32_t x, std::int32_t y, float scale) override
    {
        return sprite_.drawPng(data, len, x, y, 0, 0, 0, 0, scale, scale);
    }
    bool drawJpgScaled(const std::uint8_t* data, std::size_t len, std::int32_t x, std::int32_t y,
                       std::int32_t max_w, std::int32_t max_h, float scale) override
    {
        return sprite_.drawJpg(data, static_cast<std::uint32_t>(len), x, y, max_w, max_h, 0, 0, scale, scale);
    }
    const std::uint16_t* framebuffer() const override
    {
        return static_cast<const std::uint16_t*>(const_cast<lgfx::LGFX_Sprite&>(sprite_).getBuffer());
    }
    std::uint16_t* framebuffer_mut() override { return static_cast<std::uint16_t*>(sprite_.getBuffer()); }

    void drawFastHLine(std::int32_t x, std::int32_t y, std::int32_t w, std::uint16_t color) override
    {
        sprite_.drawFastHLine(x, y, w, color);
    }
    void drawFastVLine(std::int32_t x, std::int32_t y, std::int32_t h, std::uint16_t color) override
    {
        sprite_.drawFastVLine(x, y, h, color);
    }
    void drawRect(std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h, std::uint16_t color) override
    {
        sprite_.drawRect(x, y, w, h, color);
    }
    void drawLine(std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1, std::uint16_t color) override
    {
        sprite_.drawLine(x0, y0, x1, y1, color);
    }
    void drawWideLine(std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1, float r,
                      std::uint16_t color) override
    {
        sprite_.drawWideLine(x0, y0, x1, y1, r, color);
    }
    void fillSmoothRoundRect(std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h, std::int32_t r,
                             std::uint16_t color) override
    {
        sprite_.fillSmoothRoundRect(x, y, w, h, r, color);
    }
    void fillSmoothCircle(std::int32_t x, std::int32_t y, std::int32_t r, std::uint16_t color) override
    {
        sprite_.fillSmoothCircle(x, y, r, color);
    }
    void fillArc(std::int32_t x, std::int32_t y, std::int32_t r0, std::int32_t r1, float angle0, float angle1,
                 std::uint16_t color) override
    {
        sprite_.fillArc(x, y, r0, r1, angle0, angle1, color);
    }
    void pushAlphaImage(std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h,
                        const std::uint8_t* bgra) override
    {
        sprite_.pushAlphaImage(x, y, w, h, reinterpret_cast<const lgfx::argb8888_t*>(bgra));
    }

private:
    lgfx::LGFX_Sprite sprite_;
};


}
