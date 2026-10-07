// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <string>

// Shared between the SD music files (not for tiers).
namespace stackchan::app::sd_music::detail {

// Registers the decoders and the "sd:" provider with the engine.
void register_provider();
// Names in the order a person expects: any case, "2" before "10".
bool natural_less(const std::string& a, const std::string& b);

} // namespace stackchan::app::sd_music::detail
