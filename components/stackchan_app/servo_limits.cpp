// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0

#include "servo_limits.hpp"

#include <cstdio>

#include <algorithm>

#include <cJSON.h>

namespace stackchan::app {

namespace {

void apply_u16(const cJSON* root, const char* key, std::uint16_t& out)
{
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(root, key);
    if (cJSON_IsNumber(item)) {
        const int v = item->valueint;
        if (v >= 0 && v <= 1023) out = static_cast<std::uint16_t>(v);
    }
}

void apply_int(const cJSON* root, const char* key, int& out)
{
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(root, key);
    if (cJSON_IsNumber(item)) out = item->valueint;
}

} // namespace

ServoLimits parse_servo_limits(std::string_view json)
{
    ServoLimits l;
    if (json.empty()) return l;
    cJSON* root = cJSON_ParseWithLength(json.data(), json.size());
    if (root == nullptr) return l;
    apply_u16(root, "yaw_zero", l.yaw_zero);
    apply_int(root, "yaw_min", l.yaw_min_deg);
    apply_int(root, "yaw_max", l.yaw_max_deg);
    apply_u16(root, "pitch_zero", l.pitch_zero);
    apply_int(root, "pitch_min", l.pitch_min_deg);
    apply_int(root, "pitch_max", l.pitch_max_deg);
    cJSON_Delete(root);
    // The upstream port's defaults saved verbatim (yaw ±40, pitch -10..25)
    // mean "never calibrated": use today's defaults instead of the old pitch
    // range that runs into the end stop.
    if (l.yaw_zero == 460 && l.pitch_zero == 620 && l.yaw_min_deg == -40 && l.yaw_max_deg == 40 &&
        l.pitch_min_deg == -10 && l.pitch_max_deg == 25) {
        return ServoLimits{};
    }
    return sanitize(l);
}

ServoLimits sanitize(ServoLimits l)
{
    if (l.yaw_min_deg > l.yaw_max_deg) std::swap(l.yaw_min_deg, l.yaw_max_deg);
    if (l.pitch_min_deg > l.pitch_max_deg) std::swap(l.pitch_min_deg, l.pitch_max_deg);
    l.yaw_min_deg = std::clamp(l.yaw_min_deg, kYawHardMinDeg, kYawHardMaxDeg);
    l.yaw_max_deg = std::clamp(l.yaw_max_deg, kYawHardMinDeg, kYawHardMaxDeg);
    // Older saves (and the upstream port's defaults) had pitch -10..25: below
    // the head's lowest pose, into the end stop.
    l.pitch_min_deg = std::clamp(l.pitch_min_deg, kPitchHardMinDeg, kPitchHardMaxDeg);
    l.pitch_max_deg = std::clamp(l.pitch_max_deg, kPitchHardMinDeg, kPitchHardMaxDeg);
    if (l.pitch_max_deg - l.pitch_min_deg < 10) l.pitch_max_deg = std::min(kPitchHardMaxDeg, l.pitch_min_deg + 10);
    if (l.yaw_zero > 1000) l.yaw_zero = 460;
    if (l.pitch_zero > 1000) l.pitch_zero = 620;
    return l;
}

float clamp_deg(float deg, int lo, int hi) noexcept
{
    const float flo = static_cast<float>(lo);
    const float fhi = static_cast<float>(hi);
    if (deg < flo) return flo;
    if (deg > fhi) return fhi;
    return deg;
}

std::string format_servo_limits(const ServoLimits& l)
{
    char buf[192];
    std::snprintf(buf, sizeof(buf),
                  "{\"yaw_zero\":%u,\"yaw_min\":%d,\"yaw_max\":%d,"
                  "\"pitch_zero\":%u,\"pitch_min\":%d,\"pitch_max\":%d}",
                  static_cast<unsigned>(l.yaw_zero), l.yaw_min_deg, l.yaw_max_deg,
                  static_cast<unsigned>(l.pitch_zero), l.pitch_min_deg, l.pitch_max_deg);
    return std::string(buf);
}

} // namespace stackchan::app
