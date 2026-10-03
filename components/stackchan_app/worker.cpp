// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "worker.hpp"

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/queue.h>
#include <freertos/task.h>

namespace stackchan::app::worker {

namespace {

constexpr const char* kTag = "worker";

QueueHandle_t g_jobs = nullptr;

void run(void*)
{
    for (;;) {
        std::function<void()>* job = nullptr;
        if (xQueueReceive(g_jobs, &job, portMAX_DELAY) == pdTRUE && job != nullptr) {
            (*job)();
            delete job;
        }
    }
}

} // namespace

void init()
{
    if (g_jobs != nullptr) return;
    g_jobs = xQueueCreate(16, sizeof(std::function<void()>*));
    // PSRAM stack: internal RAM is scarce once TLS is up, and jobs never
    // touch flash (a PSRAM-stacked task must not write NVS).
    xTaskCreatePinnedToCoreWithCaps(run, "worker", 8192, nullptr, 3, nullptr, 0, MALLOC_CAP_SPIRAM);
}

bool submit(std::function<void()> job)
{
    if (g_jobs == nullptr) return false;
    auto* p = new std::function<void()>(std::move(job));
    if (xQueueSend(g_jobs, &p, 0) != pdTRUE) {
        delete p;
        ESP_LOGW(kTag, "job queue full, dropping");
        return false;
    }
    return true;
}

} // namespace stackchan::app::worker
