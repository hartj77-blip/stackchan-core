// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <functional>

// One background worker (PSRAM stack) for jobs that block: HTTP calls to a
// tier's server, assistant tools. Jobs run one at a time, in order. Never
// write flash from a job (cache is off during the write and the stack is in
// PSRAM): hand that to settings::save_later.
namespace stackchan::app::worker {

void init();

// Queue a job. Returns false if the queue is full (or init() hasn't run).
bool submit(std::function<void()> job);

} // namespace stackchan::app::worker
