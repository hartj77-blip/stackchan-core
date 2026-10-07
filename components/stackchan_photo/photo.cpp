// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "photo.hpp"

#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <cJSON.h>
#include <esp_http_server.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "camera.hpp"
#include "photobooth_screen.hpp"
#include "remote.hpp"
#include "sd_card.hpp"

namespace stackchan::app::photo {

namespace {

using remote::bad;
using remote::ok;
using remote::send_json;

// ---- SD card: /api/<tier>/sd?path=/sd/... --------------------------------------
// GET a folder -> JSON listing (+ free space); GET a file -> its bytes.
// POST a file (body = bytes, parent folders made); DELETE a file or folder.
// Lets the PC push music and sticker packs and pull photos without taking
// the card out (core tools/sd_push.py).

std::string url_decode(const char* s)
{
    std::string out;
    for (; *s != '\0'; ++s) {
        if (*s == '%' && std::isxdigit(static_cast<unsigned char>(s[1])) &&
            std::isxdigit(static_cast<unsigned char>(s[2]))) {
            const char hex[3] = {s[1], s[2], 0};
            out.push_back(static_cast<char>(std::strtol(hex, nullptr, 16)));
            s += 2;
        } else {
            out.push_back(*s == '+' ? ' ' : *s);
        }
    }
    return out;
}

// The ?path= argument, checked to be under /sd; empty if missing or unsafe.
std::string sd_path_arg(httpd_req_t* req)
{
    const std::size_t qlen = httpd_req_get_url_query_len(req);
    if (qlen == 0 || qlen > 600) return {};
    std::string q(qlen + 1, '\0');
    char raw[512];
    if (httpd_req_get_url_query_str(req, q.data(), q.size()) != ESP_OK ||
        httpd_query_key_value(q.c_str(), "path", raw, sizeof(raw)) != ESP_OK) {
        return {};
    }
    std::string path = url_decode(raw);
    while (path.size() > 3 && path.back() == '/') path.pop_back();
    return sd::safe_path(path) ? path : std::string{};
}

bool ensure_card()
{
    return sd::mounted() || sd::mount().has_value();
}

const char* mime_for(const std::string& path)
{
    auto ends = [&](const char* ext) {
        const std::size_t n = std::strlen(ext);
        return path.size() >= n && strcasecmp(path.c_str() + path.size() - n, ext) == 0;
    };
    if (ends(".jpg") || ends(".jpeg")) return "image/jpeg";
    if (ends(".png")) return "image/png";
    if (ends(".json")) return "application/json";
    if (ends(".txt")) return "text/plain";
    if (ends(".mp3")) return "audio/mpeg";
    if (ends(".m4a") || ends(".aac")) return "audio/mp4";
    if (ends(".flac")) return "audio/flac";
    if (ends(".wav")) return "audio/wav";
    if (ends(".ogg") || ends(".opus")) return "audio/ogg";
    return "application/octet-stream";
}

esp_err_t h_sd_get(httpd_req_t* req)
{
    const std::string path = sd_path_arg(req);
    if (path.empty()) return bad(req, "path=/sd/... required");
    if (!ensure_card()) return bad(req, "no SD card");
    struct stat st{};
    if (stat(path.c_str(), &st) != 0) {
        httpd_resp_set_status(req, "404 Not Found");
        return httpd_resp_sendstr(req, "not found");
    }
    if (S_ISDIR(st.st_mode)) {
        auto l = sd::list(path);
        if (!l) return bad(req, sd::describe(l.error()));
        cJSON* r = cJSON_CreateObject();
        cJSON_AddStringToObject(r, "path", path.c_str());
        cJSON_AddStringToObject(r, "card", sd::summary().c_str());
        cJSON* arr = cJSON_AddArrayToObject(r, "entries");
        for (const auto& e : *l) {
            cJSON* o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "name", e.name.c_str());
            cJSON_AddBoolToObject(o, "dir", e.dir);
            cJSON_AddNumberToObject(o, "size", e.size);
            cJSON_AddItemToArray(arr, o);
        }
        return send_json(req, r);
    }
    FILE* f = std::fopen(path.c_str(), "rb");
    if (f == nullptr) return bad(req, "can't open");
    httpd_resp_set_type(req, mime_for(path));
    std::vector<char> buf(8192);
    esp_err_t err = ESP_OK;
    for (;;) {
        const std::size_t n = std::fread(buf.data(), 1, buf.size(), f);
        if (n == 0) break;
        if ((err = httpd_resp_send_chunk(req, buf.data(), static_cast<ssize_t>(n))) != ESP_OK) break;
    }
    std::fclose(f);
    if (err == ESP_OK) err = httpd_resp_send_chunk(req, nullptr, 0);
    return err;
}

esp_err_t h_sd_put(httpd_req_t* req)
{
    const std::string path = sd_path_arg(req);
    if (path.empty()) return bad(req, "path=/sd/... required");
    // Streamed to the card 8 KB at a time, so a whole album track fits; FAT32
    // tops out just under 4 GB a file.
    if (req->content_len <= 0 || req->content_len > 0xFFFF0000u) return bad(req, "body: 1 B .. 4 GB");
    if (!ensure_card()) return bad(req, "no SD card");
    if (const auto slash = path.rfind('/'); slash != std::string::npos && slash > 3) {
        if (!sd::make_dirs(path.substr(0, slash))) return bad(req, "can't make the folder");
    }
    const std::string part = path + ".part";
    FILE* f = std::fopen(part.c_str(), "wb");
    if (f == nullptr) return bad(req, "can't create the file");
    std::vector<char> buf(8192);
    std::size_t left = req->content_len;
    bool good = true;
    while (left > 0 && good) {
        const int r = httpd_req_recv(req, buf.data(), std::min(left, buf.size()));
        if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (r <= 0) {
            good = false;
            break;
        }
        good = std::fwrite(buf.data(), 1, static_cast<std::size_t>(r), f) == static_cast<std::size_t>(r);
        left -= static_cast<std::size_t>(r);
    }
    std::fclose(f);
    if (good) {
        unlink(path.c_str());
        good = rename(part.c_str(), path.c_str()) == 0;
    }
    if (!good) {
        unlink(part.c_str());
        return bad(req, "write failed (card full?)");
    }
    if (path.rfind(sd::kStickers, 0) == 0) photobooth_ui::reload_stickers();
    sd::refresh_summary();
    return ok(req);
}

esp_err_t h_sd_delete(httpd_req_t* req)
{
    const std::string path = sd_path_arg(req);
    if (path.empty() || path == sd::kRoot) return bad(req, "path=/sd/... required");
    if (!ensure_card()) return bad(req, "no SD card");
    if (auto r = sd::remove(path); !r) return bad(req, sd::describe(r.error()));
    if (path.rfind(sd::kStickers, 0) == 0) photobooth_ui::reload_stickers();
    sd::refresh_summary();
    return ok(req);
}


// GET /api/<tier>/camera.raw?psram=1&size=vga|qvga|qqvga&fmt=rgb565|yuv|gray
// &skip=5&reg=-1 — one raw frame straight from the driver (diagnostics).
// Frame details come back in the X-Cam header as JSON.
esp_err_t h_camera_raw(httpd_req_t* req)
{
    camera::RawOptions opt;
    std::array<char, 160> q{};
    if (httpd_req_get_url_query_str(req, q.data(), q.size()) == ESP_OK) {
        std::array<char, 16> v{};
        if (httpd_query_key_value(q.data(), "psram", v.data(), v.size()) == ESP_OK) opt.psram_dma = v[0] != '0';
        if (httpd_query_key_value(q.data(), "size", v.data(), v.size()) == ESP_OK) {
            const std::string sz{v.data()};
            opt.size = sz == "qqvga" ? FRAMESIZE_QQVGA : sz == "qvga" ? FRAMESIZE_QVGA : FRAMESIZE_VGA;
        }
        if (httpd_query_key_value(q.data(), "fmt", v.data(), v.size()) == ESP_OK) {
            const std::string f{v.data()};
            opt.format = f == "yuv" ? PIXFORMAT_YUV422 : f == "gray" ? PIXFORMAT_GRAYSCALE : PIXFORMAT_RGB565;
        }
        if (httpd_query_key_value(q.data(), "skip", v.data(), v.size()) == ESP_OK) opt.skip = std::atoi(v.data());
        if (httpd_query_key_value(q.data(), "reg", v.data(), v.size()) == ESP_OK) opt.reg = static_cast<int>(std::strtol(v.data(), nullptr, 0));
        if (httpd_query_key_value(q.data(), "set", v.data(), v.size()) == ESP_OK) { // "0x28:0x11"
            char* end = nullptr;
            opt.set_reg = static_cast<int>(std::strtol(v.data(), &end, 0));
            if (end != nullptr && *end == ':') opt.set_val = static_cast<int>(std::strtol(end + 1, nullptr, 0));
        }
    }
    std::vector<std::uint8_t> px;
    camera::RawInfo info;
    const std::string err = camera::grab_raw(opt, px, info);
    std::array<char, 200> hdr{};
    std::snprintf(hdr.data(), hdr.size(),
                  "{\"w\":%d,\"h\":%d,\"format\":%d,\"frames\":%d,\"ms\":%u,\"pid\":%d,\"reg\":%d,\"len\":%u}",
                  info.width, info.height, info.format, info.frames, static_cast<unsigned>(info.ms), info.pid,
                  info.reg_value, static_cast<unsigned>(px.size()));
    httpd_resp_set_hdr(req, "X-Cam", hdr.data());
    if (!err.empty()) {
        httpd_resp_set_status(req, "503 Service Unavailable");
        return httpd_resp_sendstr(req, err.c_str());
    }
    httpd_resp_set_type(req, "application/octet-stream");
    constexpr std::size_t kChunk = 8192;
    for (std::size_t off = 0; off < px.size(); off += kChunk) {
        const std::size_t n = std::min(kChunk, px.size() - off);
        if (httpd_resp_send_chunk(req, reinterpret_cast<const char*>(px.data() + off), n) != ESP_OK) return ESP_FAIL;
    }
    return httpd_resp_send_chunk(req, nullptr, 0);
}

} // namespace

void init(SharedState& state)
{
    // The microSD card: general media storage (photo booth shots, sticker
    // packs, scratch). No card is fine; the booth retries when opened.
    (void)sd::mount();
    photobooth_ui::init(state);
    remote::add_route({"sd", HTTP_GET, h_sd_get});
    remote::add_route({"sd", HTTP_POST, h_sd_put});
    remote::add_route({"sd", HTTP_DELETE, h_sd_delete});
    remote::add_route({"camera.raw", HTTP_GET, h_camera_raw});
}

} // namespace stackchan::app::photo
