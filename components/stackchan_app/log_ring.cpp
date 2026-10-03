// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "log_ring.hpp"

#include <cstdarg>
#include <cstdio>

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>

namespace stackchan::app::log_ring {

namespace {

constexpr std::size_t kSize = 24 * 1024;
char* g_buf = nullptr; // PSRAM ring
std::size_t g_head = 0; // next write
bool g_wrapped = false;
portMUX_TYPE g_lock = portMUX_INITIALIZER_UNLOCKED;
vprintf_like_t g_prev = nullptr;

int hook(const char* fmt, va_list args)
{
    // Format once into a small stack buffer (log lines are short), then copy
    // into the ring under a spinlock; the serial port gets the same text.
    char line[160]; // small: every task that logs pays it on its stack (longer lines are cut here, not on serial)
    va_list copy;
    va_copy(copy, args);
    const int n = std::vsnprintf(line, sizeof(line), fmt, copy);
    va_end(copy);
    if (n > 0 && g_buf != nullptr) {
        const std::size_t len = static_cast<std::size_t>(n) < sizeof(line) ? static_cast<std::size_t>(n) : sizeof(line) - 1;
        portENTER_CRITICAL_SAFE(&g_lock);
        for (std::size_t i = 0; i < len; ++i) {
            g_buf[g_head] = line[i];
            if (++g_head == kSize) {
                g_head = 0;
                g_wrapped = true;
            }
        }
        portEXIT_CRITICAL_SAFE(&g_lock);
    }
    return g_prev != nullptr ? g_prev(fmt, args) : std::vprintf(fmt, args);
}

} // namespace

void init()
{
    if (g_buf != nullptr) return;
    g_buf = static_cast<char*>(heap_caps_malloc(kSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (g_buf == nullptr) return;
    g_prev = esp_log_set_vprintf(hook);
}

std::string text()
{
    std::string out;
    if (g_buf == nullptr) return out;
    portENTER_CRITICAL_SAFE(&g_lock);
    const std::size_t head = g_head;
    const bool wrapped = g_wrapped;
    portEXIT_CRITICAL_SAFE(&g_lock);
    // A copy without the lock: a line written meanwhile may come out torn.
    if (wrapped) out.append(g_buf + head, kSize - head);
    out.append(g_buf, head);
    return out;
}

} // namespace stackchan::app::log_ring
