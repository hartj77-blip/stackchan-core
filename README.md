# Stack-chan core

The shared firmware core of three Stack-chan firmwares for the M5Stack
CoreS3 (ESP-IDF 5.4, C++20). Each firmware pulls this repo in as a git
submodule at `core/` and adds its own extras on top.

| Tier | Firmware | Adds on top of the core |
|---|---|---|
| Base | **Stackchan Gemini** | Nothing server-side: the face, Gemini Live voice and every sensor/actuator on the robot, music from the SD card, NFC cards |
| Mid | **Stackchan Roombot** | Bedroom apps: clock, alarms, calendar, Hue lights, media, photo booth, a PC hub |
| Top | **Stackchan Server Bot** | A home-server coworker: dashboards, ring language, ID cards, a server-side desk |

The tiers share a base; they are not strict supersets of each other (RAM
on the CoreS3 doesn't allow one image with everything).

## What the robot looks like

The core provides the whole robot UI; every tier shares it. Screens are
320 x 240, and these are renders of the real skin code on a PC
(`make -C tools/ui_preview shots`; needs g++, python3 + Pillow and the
M5GFX submodule). Title bars show the tier's name.

![The face in all four themes](docs/images/themes-face.png)

| | |
|---|---|
| ![Face](docs/images/face.png) | ![Quick panel](docs/images/quick-panel.png) |
| The face is home: breathing, blinking, a speech balloon, status and clock. | Quick panel (the gear): AI, Speak, Bluetooth, head mode, brightness. |
| ![Settings](docs/images/settings.png) | ![Player](docs/images/player.png) |
| Settings: pages of rows, saved at once. | The media player (`stackchan_media`). |
| ![Camera](docs/images/camera.png) | ![Stickers](docs/images/stickers.png) |
| Camera (`stackchan_photo`). | Photo booth stickers. |

![Settings in all four themes](docs/images/themes-settings.png)

## What the core gives every tier

- **Face and inner life:** six expressions, saccades, a speech balloon;
  energy, mood, loneliness and sleep drive the face, head and lights.
- **Gemini Live voice** with body tools (lights, gestures, volume,
  brightness, opening apps, time, web search), a pat-to-talk listen gate,
  or always listening.
- **Navigation:** swipe the face for the launcher; gear = quick panel;
  Back / Close in every header; swipe from the left edge = Back.
- **Core apps:** Head (Off / Random / Locked, calibration, home poses), LEDs
  (Alive + manual effects), Settings (Assistant, Head, Connections,
  Display, About); opt-in Music, Videos, Now Playing, Photo Booth and NFC
  cards.
- **Four themes:** Default, Aqua, Luna, Terminal.
- **Senses:** light, proximity, pick-up, shake, side, knock, head touch.
- **Web page + remote API** at `http://<robot-ip>/` (Control, NFC cards and
  Setup tabs) and `/api/<tier>/*`; Wi-Fi/BLE setup; OTA updates.

## Installing and running a robot

The core isn't built on its own: build a tier. For the base robot, follow
[stackchan-gemini](https://github.com/hartj77-blip/stackchan-gemini): clone
with `--recursive`, run `core/tools/apply-m5-patches.sh`, put the Wi-Fi and
Gemini key in `sdkconfig.defaults.local`, then `make build && make flash`
(first time over USB, later `make update HOST=<ip>` over Wi-Fi). Needs
ESP-IDF 5.4. Never erase flash: Wi-Fi, keys and servo calibration live in
NVS. When you change the core, bump the submodule in each tier and build it.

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
| `stackchan_app` | The robot itself: boot (`stackchan::app::run`), face HUD, screens framework, settings, quick panel, launcher, head, LEDs, inner life, senses, Gemini conversation + body tools, the worker, the remote API, the remote log |
| `stackchan_photo` | Opt-in: the camera (GC0308), microSD and the photo booth (`photo::init`); see its README for the sdkconfig lines. Server Bot excludes it |
| `stackchan_media` | Opt-in: the media player for every tier (`media::init`): the engine with pluggable providers (`media_source.hpp`), the themed player screen, `media_control`, POST `play` / `control`; and music and videos from the SD card (`sd_music::init`): MP3, M4A / M4B, FLAC, WAV, Ogg Vorbis / Opus from `/sd/music`, MJPEG AVI videos from `/sd/videos` (`tools/sd_push.py` converts any video), the Music and Videos apps, `play_media`. Needs `stackchan_photo` |
| `stackchan_nfc` | Opt-in: NFC cards (`nfc::init`, `nfc_ui::init`): tap a card, the robot plays music or a video, changes lights / face / volume, dances, opens an app, says or asks something, or several at once; the NFC cards app and the web page's NFC Cards section (`/api/<tier>/nfc`) make them, and keep the user's own (My cards). Hooks for a tier's own card kinds and UID-linked cards. Not with a tier that polls the reader itself (Server Bot) |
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
| Apps, desktop / start-menu places | `launcher::register_app`, `register_place` (give each an `icon`: the art has server, glance, head, leds, settings, problems, clock, lights, calendar, media, weather, bedtime, emotes, photobooth, nfc) |
| Assistant tools + instructions | `tools::add` (`tools.hpp`); a tool named like a core one replaces it |
| Settings rows and pages | `settings::page(Section)`, `find_row`, `open_page`, the Row builders (`settings_screen.hpp`) |
| Its own LED effect (first tile in LEDs) | `led::set_tier_effect` (`led_fx.hpp`) |
| Remote routes, status fields | `remote::add_route`, `set_status_extra` |
| HUD strip (server stats, or a line: now playing, weather) + countdown chip | `Hooks::hud` (`HudView::line`), `chip_active`, `chip_tap`, `strip_tap` |
| Name in title bars / Terminal prompt | `Hooks::title`, `Hooks::name` |
| Per-frame work, quiet hours | `Hooks::tick`, `Hooks::quiet` |
| What the tier is doing | `Hooks::busy`, `owns_backlight`, `keep_awake`, `knock`, `quiet_glow`, `listen_opened` |
| Blocking jobs (HTTP...) | `worker::submit` |
| Borrow the speaker ring (media playback) | `app::speaker_buffers()`, under `audio_owner` |
| Its own media (a PC library, a stream) | a `media::Provider` (`media_source.hpp`) via `media::register_provider(prefix)`; "" = the default for refs no one else claims |
| Sleep timer in the player's More page | `media::Hooks::sleep_minutes` / `set_sleep` (`media::init`) |
| Its own card kinds, UID-linked cards, cards-app lists | `nfc::Hooks` (`nfc::init`) |
| Idle behaviour | `app::last_touch_ms()` |

The tiers today: Gemini
([stackchan-gemini](https://github.com/hartj77-blip/stackchan-gemini), base:
the core + the photo booth, SD-card music and NFC cards; start there to
build a robot), Roombot (mid: the bedroom apps and a PC hub) and Server Bot
(top: the desk). The same robot swaps between them over Wi-Fi
(`script/ota_wifi.py` in each).

## License

Boost Software License 1.0 ([LICENSE](LICENSE)); see [NOTICE](NOTICE) for
the upstream (stackchan-idf by Kenta IDA) and bundled licenses.
