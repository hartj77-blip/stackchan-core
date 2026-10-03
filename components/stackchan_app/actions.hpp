// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include "shared_state.hpp"

// Short scripted choreographies (servo poses + LEDs + balloon) shared by the
// NFC tag dispatcher and the on-device app launcher. The sync functions block
// for the duration of the routine (a few seconds) — call them from a worker
// task, never from the render task. The *_async variants spawn a one-shot
// task; only one choreography runs at a time (a second request is dropped).
namespace stackchan::app::actions {

void dance(SharedState& state);
void hello(SharedState& state);
// Attention alert (timer expiry etc.): red heartbeat LEDs + head shake for a
// few seconds, then restore. Purely visual/physical — it works even while a
// conversation backend holds the half-duplex I2S bus and speech can't play.
void alert(SharedState& state);

bool dance_async(SharedState& state);
bool hello_async(SharedState& state);
bool alert_async(SharedState& state);

} // namespace stackchan::app::actions
