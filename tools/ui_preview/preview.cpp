// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

// Every theme x screen with sample data, as PPM: preview OUT_DIR (run from
// assets/, which holds the sample pictures). sheets.py turns them into PNGs.

#include <cstdio>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <vector>

#include "host_canvas.hpp"
#include "ui_theme/theme.hpp"

using namespace stackchan;
using ui::Rect;

namespace {

std::string g_out;

std::vector<std::uint8_t> file(const char* name)
{
    std::ifstream f(name, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

void save(avatar::HostCanvas& cv, const std::string& name)
{
    const std::uint16_t* fb = cv.framebuffer();
    FILE* f = std::fopen((g_out + "/" + name + ".ppm").c_str(), "wb");
    if (f == nullptr) return;
    std::fprintf(f, "P6 320 240 255\n");
    for (int i = 0; i < 320 * 240; ++i) {
        const std::uint16_t p = std::uint16_t((fb[i] >> 8) | (fb[i] << 8));
        std::fputc(((p >> 11) & 31) << 3, f);
        std::fputc(((p >> 5) & 63) << 2, f);
        std::fputc((p & 31) << 3, f);
    }
    std::fclose(f);
}

void face(avatar::HostCanvas& cv, const ui::Skin& s)
{
    cv.fillScreen(ui::c565(cv, s.face_bg()));
    const auto fg = ui::c565(cv, s.face_fg());
    cv.fillCircle(90, 100, 9, fg);
    cv.fillCircle(230, 100, 9, fg);
    cv.fillRect(80, 68, 32, 3, fg);
    cv.fillRect(214, 72, 32, 3, fg);
    cv.fillRect(120, 150, 90, 4, fg);
}

std::tm sample_time(int h, int m)
{
    std::tm t{};
    t.tm_hour = h;
    t.tm_min = m;
    t.tm_wday = 6;
    t.tm_mday = 3;
    t.tm_mon = 9;
    t.tm_year = 126;
    return t;
}

} // namespace

int main(int argc, char** argv)
{
    g_out = argc > 1 ? argv[1] : ".";
    avatar::HostCanvas cv;
    cv.begin(320, 240);
    const auto cover = file("cover.jpg");
    const auto camera = file("camera.jpg");
    std::vector<std::vector<std::uint8_t>> thumbs;
    for (int i = 0; i < 6; ++i) thumbs.push_back(file(("thumb" + std::to_string(i) + ".jpg").c_str()));

    const char* themes[] = {"default", "aqua", "luna", "terminal"};
    for (int th = 0; th < 4; ++th) {
        ui::set_theme(ui::ThemeId(th));
        ui::set_product("Roombot", "roombot");
        const ui::Skin& s = ui::skin();
        auto shot = [&](const char* name, const std::function<void()>& draw) {
            draw();
            s.finish(cv);
            save(cv, std::string(name) + "__" + themes[th]);
        };

        auto character = [&](int expr, float mouth, bool listening, float eye) {
            ui::FaceView fv;
            fv.expression = expr;
            fv.mouth_open = mouth;
            fv.listening = listening;
            fv.eye_open = eye;
            fv.gaze_x = 0.4f;
            fv.now_ms = 12345;
            if (!s.face(cv, fv)) face(cv, s);
        };
        shot("17_face_happy_talking", [&] { character(1, 0.8f, false, 1); });
        shot("18_face_angry", [&] { character(3, 0, false, 1); });
        shot("19_face_sad_listening", [&] { character(2, 0, true, 1); });
        shot("20_face_doubt", [&] { character(4, 0, false, 1); });
        shot("21_face_sleepy_blink", [&] { character(5, 0, false, 0.1f); });
        shot("01_face", [&] {
            character(0, 0, false, 1);
            ui::HudView hv;
            hv.status = "PAT TO TALK";
            std::snprintf(hv.clock, sizeof(hv.clock), "4:53");
            hv.battery = 92;
            hv.line = "Ball And Chain";
            hv.line_icon = ui::HudView::LineIcon::Playing;
            ui::HudHits hh;
            s.hud(cv, hv, hh);
        });
        shot("02_launcher", [&] {
            std::vector<ui::AppView> apps = {{"Clock", "alarms", "Alarm 4:45", 0, "clock"},
                                             {"Lights", "on", "On 100%", 0, "lights"},
                                             {"Calendar", "what's on", "", 0, "calendar"},
                                             {"Media", "library", "Paused", 0, "media"},
                                             {"Weather", "", "71 F", 0, "weather"}};
            std::vector<ui::PlaceView> places = {{"alarms", "Alarms", "clock"}, {"gallery", "Photos", "photobooth"},
                                                 {"player", "Now Playing", "media"}};
            ui::LauncherHits lh;
            s.launcher(cv, apps, places, 0, lh);
        });
        shot("03_widgets", [&] {
            s.background(cv);
            s.header(cv, ui::HeaderSpec{"Settings", true, true, "New", ui::Level::Unknown, "settings"});
            const int y = s.content_y();
            s.button(cv, 10, y + 6, 145, 44, "Button", false);
            s.button(cv, 165, y + 6, 145, 44, "Primary", true);
            s.toggle(cv, 10, y + 64, true);
            s.slider(cv, 80, y + 64, 230, 30, 0.6f, "60%");
            const char* seg[] = {"Off", "Random", "Locked"};
            s.segmented(cv, 10, y + 110, 300, 34, seg, 3, 2);
            s.row(cv, 0, y + 152, 320, 34, 0);
        });
        shot("04_media", [&] {
            s.background(cv);
            s.header(cv, ui::HeaderSpec{"Media", false, true, nullptr, ui::Level::Unknown, "media"});
            const char* labels[] = {"Continue", "Movies", "TV", "Anime", "Videos", "Music", "Audiobooks", "Podcasts", "Shuffle"};
            const char* icons[] = {"media_continue", "media_movies", "media_tv", "media_anime", "media_videos",
                                   "media_music", "media_audiobooks", "media_podcasts", "media_shuffle"};
            const int top = s.content_y(), h = (240 - top - 2 - 8) / 3;
            for (int i = 0; i < 9; ++i) {
                ui::TileSpec t;
                t.label = labels[i];
                t.icon = icons[i];
                s.tile(cv, Rect{4 + (i % 3) * 105, top + (i / 3) * (h + 4), 101, h}, t);
            }
        });
        shot("05_browser", [&] {
            s.background(cv);
            s.header(cv, ui::HeaderSpec{"Revelator", true, true, nullptr, ui::Level::Unknown, "media"});
            const int top = s.content_y() - 2;
            const char* names[] = {"Come See About Me", "Don't Let Me Slide", "Made Up Mind", "Ball And Chain"};
            for (int i = 0; i < 4; ++i) {
                ui::ListRowSpec r;
                r.title = names[i];
                r.sub = i == 1 ? "Tedeschi Trucks Band - 4:12" : "";
                r.index = i;
                r.thumb = 44;
                r.dim = i == 0;
                r.progress = i == 2 ? 0.4f : -1;
                const Rect rr{0, top + i * 49, 320, 49};
                s.list_row(cv, rr, r);
                cv.setClipRect(6, rr.y + 3, 44, 44);
                cv.drawJpg(cover.data(), cover.size(), 6, rr.y + 3);
                cv.clearClipRect();
            }
            ui::ListRowSpec f;
            f.title = "Disc 2";
            f.chevron = true;
            f.index = 4;
            s.list_row(cv, Rect{0, top + 4 * 49, 320, 49}, f);
        });
        auto player = [&](bool paused, bool scrub, bool video) {
            if (video) cv.drawJpg(camera.data(), camera.size(), 0, 0);
            ui::PlayerView v;
            v.header = "Track 1 of 200  -  Sleep 14m";
            v.title = "Ball And Chain";
            v.artist = "Tedeschi Trucks Band";
            v.info = paused ? "Paused" : "Revelator";
            v.info_level = paused ? ui::Level::Warn : ui::Level::Ok;
            v.pos_ms = 80000;
            v.dur_ms = 237000;
            v.controls[1] = paused ? ui::Glyph::Play : ui::Glyph::Pause;
            v.volume = 70;
            v.favorite = true;
            v.has_back = true;
            v.scrubbing = scrub;
            v.video = video;
            v.cover = cover.data();
            v.cover_len = cover.size();
            ui::PlayerHits h;
            s.player(cv, v, h);
        };
        shot("06_player", [&] { player(true, false, false); });
        shot("22_level", [&] {
            player(false, false, false);
            if (!s.level(cv, false, 65)) cv.fillRect(250, 50, 60, 140, cv.color565(40, 40, 40));
        });
        // The player's sheets (Roombot's media_screens.cpp draws the same).
        auto level_rows = [&](Rect in, int n) {
            const ui::Rgb fg = s.ink(ui::Ink::Text);
            const int rh = (in.h - (n - 1) * 8) / n;
            for (int r = 0; r < n; ++r) {
                const int y = in.y + r * (rh + 8), sw = in.w - 2 * (64 + 8), sx = in.x + 72;
                s.button(cv, in.x, y, 64, rh, "", false);
                s.glyph(cv, ui::Glyph::Minus, in.x + 32, y + rh / 2, 24, fg);
                s.button(cv, in.x + in.w - 64, y, 64, rh, "", false);
                s.glyph(cv, ui::Glyph::Plus, in.x + in.w - 32, y + rh / 2, 24, fg);
                cv.setFont(s.font(ui::Font::Bold));
                cv.setTextColor(ui::c565(cv, fg));
                cv.setTextDatum(lgfx::textdatum_t::middle_center);
                cv.drawString(r == 0 ? "Volume  70%" : "Screen  45%", sx + sw / 2, y + rh / 2 - 13);
                s.slider(cv, sx, y + rh / 2 + 2, sw, std::min(26, rh / 2 - 4), r == 0 ? 0.7f : 0.45f, "");
            }
            cv.setTextDatum(lgfx::textdatum_t::top_left);
        };
        shot("23_sheet_volume", [&] {
            player(false, false, false);
            level_rows(s.sheet(cv, Rect{4, 240 - 4 - 110, 312, 110}, "Volume"), 1);
        });
        shot("24_sheet_volume_video", [&] {
            player(false, false, true);
            level_rows(s.sheet(cv, Rect{4, 240 - 4 - 168, 312, 168}, "Volume and screen"), 2);
        });
        shot("25_sheet_details", [&] {
            player(false, false, false);
            const Rect in = s.sheet(cv, Rect{4, 240 - 4 - 146, 312, 146}, "Details");
            const char* rows[][2] = {{"Artist", "Tedeschi Trucks Band"}, {"Album", "Revelator"},
                                     {"Year", "2011  -  Track 4"}, {"Played", "12 times"}, {"Format", "flac  1024 kbps  44.1 kHz"}};
            const Rect heart{in.x + in.w - 60, in.y + (in.h - 60) / 2, 60, 60};
            cv.setFont(s.font(ui::Font::Body));
            cv.setTextDatum(lgfx::textdatum_t::middle_left);
            const int pitch = std::min(22, in.h / 5);
            for (int i = 0; i < 5; ++i) {
                const int y = in.y + pitch / 2 + i * pitch;
                cv.setTextColor(ui::c565(cv, s.ink(ui::Ink::Dim)));
                cv.drawString(rows[i][0], in.x + 2, y);
                cv.setTextColor(ui::c565(cv, s.ink(ui::Ink::Text)));
                cv.drawString(rows[i][1], in.x + 64, y);
            }
            s.button(cv, heart.x, heart.y, 60, 60, "", false); // not a favourite yet: the outline
            s.glyph(cv, ui::Glyph::HeartOff, heart.x + 30, heart.y + 30, 30, s.ink(ui::Ink::Text), s.ink(ui::Ink::Surface));
            cv.setTextDatum(lgfx::textdatum_t::top_left);
        });
        shot("07_player_scrub", [&] { player(false, true, false); });
        shot("08_player_video", [&] { player(false, false, true); });
        auto clock = [&](bool analog, bool night, bool ambient) {
            ui::ClockView v;
            v.t = sample_time(night ? 23 : 16, 54);
            v.analog = analog;
            v.night = night;
            v.ambient = ambient;
            v.line = "Dentist Friday at 3";
            v.alarm = "Mon 5:30 AM";
            v.weather_w = 46;
            ui::ClockHits h;
            s.clock(cv, v, h);
            if (h.weather.w > 0) {
                cv.fillRect(h.weather.x, h.weather.y, h.weather.w, h.weather.h, ui::c565(cv, h.weather_bg));
                cv.fillCircle(h.weather.x + 8, h.weather.y + h.weather.h / 2, 6, cv.color565(255, 200, 40));
                cv.setFont(&fonts::Font2);
                cv.setTextColor(ui::c565(cv, h.weather_fg));
                cv.setTextDatum(lgfx::textdatum_t::middle_left);
                cv.drawString("71\xB0", h.weather.x + 18, h.weather.y + h.weather.h / 2);
            }
        };
        shot("09_clock", [&] { clock(false, false, false); });
        shot("10_clock_analog", [&] { clock(true, false, false); });
        shot("11_clock_night", [&] { clock(false, true, true); });
        shot("12_camera", [&] {
            cv.drawJpg(camera.data(), camera.size(), 0, 0);
            s.picture(cv, Rect{0, 0, 320, 240});
            ui::CameraView v;
            v.live = true;
            ui::CameraHits h;
            s.camera(cv, v, h);
        });
        shot("13_camera_count", [&] {
            cv.drawJpg(camera.data(), camera.size(), 0, 0);
            s.picture(cv, Rect{0, 0, 320, 240});
            ui::CameraView v;
            v.live = true;
            v.countdown = 2;
            ui::CameraHits h;
            s.camera(cv, v, h);
        });
        shot("14_gallery", [&] {
            std::vector<std::string> names = {"IMG_20260928_185403.jpg", "IMG_20260928_185428.jpg", "IMG_20260928_192409.jpg",
                                              "IMG_20260928_192431.jpg", "IMG_20261003_164135.jpg", "IMG_20261003_170001.jpg"};
            ui::GalleryView v;
            v.title = "Photos (8)";
            v.back = true;
            v.count = 6;
            v.pages = 2;
            v.names = &names;
            ui::GalleryHits h;
            s.gallery(cv, v, h);
            for (int i = 0; i < 6; ++i) {
                const Rect r = h.image[i];
                if (r.w == 0) continue;
                cv.drawJpg(thumbs[i].data(), thumbs[i].size(), r.x, r.y);
                s.picture(cv, r);
            }
        });
        shot("15_stickers", [&] {
            cv.drawJpg(camera.data(), camera.size(), 0, 0);
            s.picture(cv, Rect{0, 0, 320, 240});
            s.button(cv, 6, 6, 92, 36, "Retake", false);
            s.button(cv, 222, 6, 92, 36, "Save", true);
            s.toolbar(cv, Rect{0, 182, 320, 58});
            const char* tools[] = {"Smaller", "Bigger", "Remove", "Done"};
            for (int i = 0; i < 4; ++i) s.button(cv, 6 + i * 78, 189, 72, 44, tools[i], i == 3);
            s.notice(cv, "Saved to the SD card!");
        });
        shot("16_tiles", [&] {
            s.background(cv);
            s.header(cv, ui::HeaderSpec{"More", true, true, nullptr, ui::Level::Unknown, "media"});
            const int y0 = s.content_y() + 2;
            struct T {
                const char* l;
                ui::Glyph g;
                bool sel, dis, danger;
            } ts[] = {{"Favourited", ui::Glyph::Heart, true, false, false}, {"Sleep 30m", ui::Glyph::Moon, true, false, false},
                      {"Previous", ui::Glyph::Prev, false, false, false},  {"Next", ui::Glyph::Next, false, true, false},
                      {"Details", ui::Glyph::Info, false, false, false},   {"Stop", ui::Glyph::Stop, false, false, true}};
            for (int i = 0; i < 6; ++i) {
                ui::TileSpec t;
                t.label = ts[i].l;
                t.glyph = ts[i].g;
                t.selected = ts[i].sel;
                t.enabled = !ts[i].dis;
                t.danger = ts[i].danger;
                s.tile(cv, Rect{6 + (i % 2) * 157, y0 + (i / 2) * 62, 151, 56}, t);
            }
        });
    }
    return 0;
}
