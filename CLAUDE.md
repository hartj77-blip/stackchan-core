# stackchan-core — working conventions

Shared firmware core for the three Stack-chan tiers (see [README](README.md)):
**Gemini** (base, `~/stackchan-gemini`), **Roombot** (mid,
`~/stackchan-roombot`) and **Server Bot** (top, `~/stackchan-serverbot`,
firmware in `firmware/`). Each pulls this repo in as the `core/` submodule.

## Rules

- **Nothing tier-specific in here.** No desk, hub, Hue, media or server
  code, names or Kconfig. A tier plugs its extras in through the core's
  hooks (registries, callbacks), never by the core including a tier header.
- **A core change must build in every tier that uses it.** After changing
  something here, bump the submodule in each tier and run its `make build`.
  If a tier isn't moved to the new core yet, say so in its commit.
- **`partitions.csv` is the one table** all three use, so the same robot
  swaps firmware over Wi-Fi. Changing it needs a USB flash on every tier.
- **NVS keys in `config_service` are shared on purpose** (Wi-Fi, Gemini key,
  servo calibration, `ui_theme`). Tier-only settings go in the tier's own
  NVS namespace. Never renumber stored enums. **Never erase flash.**
- **This repo is public.** No IPs, hostnames, keys, tokens or personal
  paths in committed files.
- License headers, code style, RAM budget and hardware gotchas are as in
  each tier's firmware CLAUDE.md (BSL-1.0; your own SPDX line on new files,
  never Kenta IDA's; C++20, `tl::expected`, `.clang-format`).
- After `git submodule update`, re-run `tools/apply-m5-patches.sh`
  (M5Unified shows dirty afterwards; that's expected).
