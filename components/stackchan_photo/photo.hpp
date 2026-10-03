// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include "shared_state.hpp"

// The camera, the microSD card and the photo booth, for a tier that wants
// them (Gemini, Roombot). Opt-in: the camera driver costs internal RAM while
// it runs, so Server Bot leaves this component out (EXCLUDE_COMPONENTS).
// A tier using it also needs the camera / FATFS lines in its
// sdkconfig.defaults.cores3 (see this component's README).
namespace stackchan::app::photo {

// Tier init: mounts the card (no card is fine), sets up the booth and adds
// the remote routes /api/<tier>/sd (GET / POST / DELETE ?path=/sd/...) and
// /api/<tier>/camera.raw. The tier registers the Photo Booth app itself
// (photobooth_ui::open / status).
void init(SharedState& state);

} // namespace stackchan::app::photo
