// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <cstdint>

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/task.h>

// RAM budget helpers. Internal RAM is for DMA and flash-writing code only
// (see CLAUDE.md "RAM budget"): every other task gets its stack in PSRAM.
namespace stackchan::app {

// A task whose stack lives in PSRAM. Such a task must never write flash
// (NVS, OTA, SPIFFS) itself — the cache is off during the write and the
// stack would vanish — and must not DMA from stack buffers. Returns false
// if the task couldn't be created.
inline bool spawn_task(TaskFunction_t fn, const char* name, std::uint32_t stack_bytes, void* arg,
                       UBaseType_t prio, BaseType_t core = tskNO_AFFINITY, TaskHandle_t* out = nullptr)
{
    TaskHandle_t h = nullptr;
    const BaseType_t ok = xTaskCreatePinnedToCoreWithCaps(fn, name, stack_bytes, arg, prio, &h, core,
                                                          MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (ok != pdPASS) {
        ESP_LOGE("task", "could not create %s (%u B PSRAM stack)", name, static_cast<unsigned>(stack_bytes));
        return false;
    }
    if (out != nullptr) *out = h;
    return true;
}

// One log line of the internal/DMA heap, tagged with a boot stage, so the
// boot log shows where internal RAM goes.
inline void heap_checkpoint(const char* stage)
{
    ESP_LOGI("heap", "@%s: INT free=%u largest=%u  DMA largest=%u", stage,
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_DMA)));
}

} // namespace stackchan::app
