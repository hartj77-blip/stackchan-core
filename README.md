# Stack-chan core

The shared firmware core of three Stack-chan firmwares for the M5Stack
CoreS3 (ESP-IDF 5.4, C++20). Each firmware pulls this repo in as a git
submodule at `core/` and adds its own extras on top.

| Tier | Firmware | Adds on top of the core |
|---|---|---|
| Base | **Stackchan Gemini** | Nothing server-side: the face, Gemini Live voice and every sensor/actuator on the robot |
| Mid | **Stackchan Roombot** | Bedroom apps: clock, alarms, calendar, Hue lights, media, photo booth, a PC hub |
| Top | **Stackchan Server Bot** | A home-server coworker: dashboards, ring language, ID cards, a server-side desk |

The tiers share a base; they are not strict supersets of each other (RAM
on the CoreS3 doesn't allow one image with everything).

## What's here

`components/`:

| Component | Responsibility |
|---|---|
| `board` | CoreS3 HW init (`M5.begin()` + PY32 servo power, Si12T, LED strips) |
| `scs_servo` | SCS0009 driver + trapezoidal `PathGenerator` |
| `avatar` | Face rendering + animation, speech balloon |
| `avatar_vm` | `.avdsl` face-DSL compiler + bytecode VM, the canvas interface |
| `conversation` | Gemini Live WebSocket client |
| `config_service` | Shared NVS settings + BLE GATT settings |
| `wifi_config_service` | HTTP settings server, mDNS, OTA, app routes |
| `jtts` | Built-in robotic voice |
| `flash_assets` | Memory-maps read-only blobs from the `assets` partition |
| `ui_theme` | UI themes: Default, Aqua, Luna, Terminal (`ui::Skin`) |
| `stackchan_app` | The robot itself: boot (`stackchan::app::run`), face HUD, screens framework, settings, quick panel, launcher, head, LEDs, inner life, senses, Gemini conversation + body tools, the worker, the remote API |
| `M5Unit-NFC`, `M5UnitUnified`, `M5Utility`, `M5HAL` | Vendored M5 NFC stack (ST25R3916) |
| `M5Unified`, `M5GFX`, `tl_expected` | Upstream submodules |

Also `partitions.csv` (the one table all three firmwares use, so the same
robot can swap firmware over Wi-Fi), `patches/` + `tools/apply-m5-patches.sh`
and `tools/pack_assets.py`.

## Using it from a firmware

```sh
git submodule add ../stackchan-core.git core     # next to the firmware repo
git submodule update --init --recursive
core/tools/apply-m5-patches.sh
```

and in the firmware's top-level `CMakeLists.txt`, before `project()`:

```cmake
set(EXTRA_COMPONENT_DIRS ${CMAKE_CURRENT_LIST_DIR}/core/components)
```

and after `project()` (lets the NFC stack use M5Unified's I2C bus):

```cmake
if(TARGET __idf_M5UnitUnified AND TARGET __idf_M5Unified)
    target_link_libraries(__idf_M5UnitUnified PRIVATE __idf_M5Unified)
endif()
```

`partitions.csv` in the firmware is a symlink to `core/partitions.csv`.
The firmware's `main` component `REQUIRES stackchan_app`, and its
`app_main` hands the core its hooks (`stackchan_app/tier.hpp`):

```cpp
extern "C" void app_main()
{
    stackchan::app::tier::Hooks hooks;
    hooks.name = "gemini";        // remote API at /api/gemini/*
    hooks.init = my_init;         // register apps, places, tools, routes...
    stackchan::app::run(hooks);   // never returns
}
```

What a tier can plug in:

| Hook | Where |
|---|---|
| Apps, desktop / start-menu places | `launcher::register_app`, `register_place` |
| Assistant tools + instructions | `tools::add` (`tools.hpp`) |
| Its own LED effect (first tile in LEDs) | `led::set_tier_effect` (`led_fx.hpp`) |
| Remote routes, status fields | `remote::add_route`, `set_status_extra` |
| HUD stats strip + countdown chip | `Hooks::hud`, `chip_active`, `chip_tap`, `strip_tap` |
| Per-frame work, quiet hours | `Hooks::tick`, `Hooks::quiet` |
| Blocking jobs (HTTP...) | `worker::submit` |

## License

Boost Software License 1.0 ([LICENSE](LICENSE)); see [NOTICE](NOTICE) for
the upstream (stackchan-idf by Kenta IDA) and bundled licenses.
