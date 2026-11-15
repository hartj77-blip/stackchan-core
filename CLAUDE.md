# stackchan-core — working conventions

Shared firmware core for the three Stack-chan tiers (see [README](README.md)):
**Gemini** (base, `stackchan-gemini`), **Roombot** (mid,
`stackchan-roombot`) and **Server Bot** (top, `stackchan-serverbot`,
firmware in `firmware/`); the checkouts sit next to this one. Each pulls this repo in as the `core/` submodule.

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
- License: BSL-1.0. Files from upstream keep Kenta IDA's SPDX header;
  **never add that line to a file you wrote** — put your own name on it.
  Vendored / submodule components keep their own licenses (NOTICE).
- After `git submodule update`, re-run `tools/apply-m5-patches.sh`
  (M5Unified shows dirty afterwards; that's expected).

## Code style

- **C++20.** Every component's `CMakeLists.txt` declares
  `target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_20)`.
- **Errors propagate as `tl::expected`** (`#include <tl/expected.hpp>`), not
  exceptions. C++20 has no `std::expected`, hence the backport.
- Optional values are `std::optional`.
- **Non-null by-reference parameters are `T&`, not pointers.** Raw pointers are
  non-owning views only; ownership is `std::unique_ptr` / `std::shared_ptr`.
- Heap byte buffers are `std::vector<std::uint8_t>`; fixed-size stack buffers
  are `std::array<std::uint8_t, N>`.
- Integers come from `<cstdint>` (`std::uint32_t`, …); array indices are
  `std::size_t`.
- Formatting: [.clang-format](.clang-format) — LLVM-derived, 4-space, 120 cols.
- Use M5Unified rather than Arduino `Wire` / `Serial`.

## Component boundaries

| Component | Responsibility |
|---|---|
| `components/board` | CoreS3 HW init (`M5.begin()` + PY32 servo power, Si12T, LED strips) |
| `components/scs_servo` | SCS0009 driver + trapezoidal `PathGenerator` |
| `components/avatar` | Face rendering + animation (breath / saccade / blink, 6 expressions) |
| `components/avatar_vm` | `.avdsl` face-DSL compiler + bytecode VM |
| `components/conversation` | Gemini Live WebSocket client |
| `components/config_service` | BLE GATT settings (NimBLE) |
| `components/wifi_config_service` | HTTP settings server, mDNS, OTA, `/mcp/*` |
| `components/jtts` | Built-in robotic voice |
| `components/flash_assets` | Memory-maps read-only blobs (fonts) from the `assets` partition |
| `components/ui_theme` | UI themes (`ui::Skin`): Default, Aqua, Luna, Terminal |
| `components/stackchan_app` | Boot + task startup (render / servo / conversation / LED), `SharedState`, screens, HUD, launcher, tools, remote API, tier hooks |
| `components/stackchan_media` | Opt-in: media engine + providers, the player screen, SD music (`sd_music.hpp`) |
| `components/stackchan_nfc` | Opt-in: NFC cards (engine + the cards app) |
| a tier's `main/` | Its `app_main` (tier hooks) and its own screens, tools, routes |

Avatar and servo logic stay in their own components — don't pull them into
`stackchan_app`.

## Things that will bite you

**Servo power sequencing.** The board boots with `set_servo_power(false)`
(PY32 @ 0x6F pin 0 low). After `set_servo_power(true)` you must **wait 200 ms**
before touching `ScsBus` — the servos do not answer until the bus rail is up.
`app_main` waits 1.5 s at boot because SCS0009 needs about a second before it
answers PING.

**The servo and audio rails are shared.** Moving the head during speech sags
the rail enough to glitch playback, so `servo_task` refuses to move while
`SharedState::servo_masked` is set. Don't work around it.

**Mic and speaker share I2S1.** Only one can own the bus. Conversation audio
is half-duplex for this reason; the mic is muted while a reply plays.

**The LED task and the LCD share an I2C mutex.** There is a known lgfx
priority-disinherit race — see `core/docs/known_issues.md`.
`kLedTaskDisabledForDebug` in `stackchan_app/robot.cpp` turns the task off while
investigating.

## Hardware constants

- Internal I2C: AXP2101 `0x34`, touch `0x38`, PY32 IO expander **`0x6F`**
  (pin 0 = servo VM enable), Si12T head touch `0x68`
- Servo bus: **UART1**, TX GPIO6, RX GPIO7, **1 Mbps**, 8N1
  - Yaw ID 1 (zero_pos 460), Pitch ID 2 (zero_pos 620)
  - 1 step ≈ 0.3125° (`deg = (raw - zero) * 5 / 16`)
- M5 base LEDs: 12 × WS2812 in **two bars of 6 along the base's sides, not a
  ring**: 0-5 the robot's left bar, back to face end; 6-11 its right bar, face
  end to back (checked on the robot). Driven **by the PY32** (not a GPIO):
  RGB565-LE RAM at `0x30`, count + refresh bit in `0x24`, and PY32 **pin 13**
  must be a push-pull output with pull-up or the ring stays dark (M5's
  StackChan-BSP `io_expander_init`). Works with the servo rail off.
- Nekomimi WS2812 chain (Takao base only): GPIO9, 18 LEDs (9 per ear)

## RAM budget

Internal RAM (~260 KB after boot) is what runs out on this board — PSRAM
(8 MB) never does. When it runs out, TLS fails first (`esp-aes: Failed to
allocate memory`: the AES DMA path needs ~3.2 KB *contiguous DMA-capable*
RAM), then task creation, then HTTP connects. So:

1. **Internal RAM is for DMA and flash-writing code only.** New tasks use
   `spawn_task()` (`stackchan_app/task_util.hpp`, PSRAM stack) unless they write flash
   (NVS/OTA — cache is off during the write) or are hot enough that PSRAM
   stack latency shows (render). A plain `xTaskCreate` gets a comment saying why.
   Self-deleting WithCaps tasks end with `vTaskDeleteWithCaps(nullptr)`.
2. **Budget:** steady INT free ≥ 60 KB and DMA-largest ≥ 32 KB with a
   Gemini session running. Check with `GET /api/<tier>/diag` (per-region
   free/largest/min and every task's stack location + high-water mark) and
   the `heap: @<stage>` boot checkpoints.
3. **No per-feature polling tasks.** Blocking jobs go on the worker; a tier's
   server pushes through one long-poll (Server Bot: the desk's `/api/events`).
4. **The PC does the heavy lifting** (colour maths, transcoding, JSON
   trimming); the device renders.
5. **Radios only when needed** (Bluetooth on-demand).

Measured (2026-09-26), INT free KB: before the diet boot-ready 16.5 /
steady ~25 / low-water 23 B / DMA-largest ~4-8; after: ready ~176,
steady ~130-140, low-water ~121 KB, DMA-largest 35-45 KB. Bluetooth costs
~39 KB while on. Not done (not worth it yet): the esp_websocket_client task
(6 KB, managed component has no caps option) and speaker DMA 16 → 8 buffers
(jitter margin, untested by ear).

## Testing without USB

- `GET /api/<tier>/log`: the last 24 KB of ESP_LOG output (`log_ring`,
  PSRAM). Use it before guessing; the robot usually has no cable.
- `GET /api/<tier>/diag`: heap, every task's stack, reset reason, the last
  tool calls. Reset reason 6 = task watchdog; a crash before
  `esp_ota_mark_app_valid_cancel_rollback` (first lines of `run()`) makes
  the bootloader roll back to the other slot, so check which tier answers.
- Tiers: Gemini and Roombot have no remote token by default; Server Bot's
  routes need its desk token.

## The internal I2C bus

Touch, the power chip, the PY32 (LEDs, servo power), the LTR-553, the IMU,
the Si12T, the NFC reader, the audio codec and the camera's SCCB all share
it. lgfx's `m5::In_I2C` and the IDF i2c_master driver (the camera) don't
lock each other: while `SharedState::i2c_quiet` is set (camera setup),
**nothing may touch the bus**. demo_loop checks it first thing, *before*
`M5.update()` (2026-10-03: checking after it broke the camera); the LED
task skips `show()`; Roombot's NFC poll skips. A new periodic I2C user
must check it too.

## The photo component (`components/stackchan_photo`)

Opt-in (`photo::init`): the camera, microSD and the photo booth, plus
`/api/<tier>/sd` and `camera.raw`. A tier using it adds the camera / FATFS
lines from its README to `sdkconfig.defaults.cores3`; Server Bot excludes it
(`EXCLUDE_COMPONENTS`). The camera needs DMA-largest >= 20 KB to start.

## Media and SD music (`components/stackchan_media`)

- The engine (`media_player.*`) plays whatever a **provider** (`media_source.hpp`)
  pushes: mono PCM at <= 24 kHz (the clock), MJPEG frames, cues. Providers by
  ref prefix: `sd:` here, Roombot's hub as the default (""). A provider that
  says `pause_in_place()` (a file) keeps the item open while paused; a stream
  is closed and reopened at the position.
- SD music (`sd_provider.cpp`, `sd_tags.cpp`, `sd_m4a.cpp`): MP3 (Xing TOC seek),
  M4A / M4B AAC via its own sample-table reader (each frame gets an ADTS
  header for the AAC decoder; seeks and audiobook resumes jump), FLAC (headers,
  then a byte jump), Ogg (granule bisection), WAV; ALAC goes through the simple
  decoder (decode-and-drop seeks). Everything is mixed to mono and halved to
  <= 24 kHz. Files > 20 min resume where left (`/sd/music/.resume`) and get
  -15 / +30 skips.
- **M4A must be index-first** (`moov` before `mdat`); `tools/sd_push.py` fixes
  that with ffmpeg on the way up. Cards copied by a reader aren't fixed.
- Covers: embedded (APIC / PICTURE / covr) else `cover|folder|front.jpg` in
  the folder; scaled once and cached as small JPEGs in `/sd/music/.covers`
  (finding one is slow: seconds on the SPI bus shared with the LCD).
  TJpgDec needs baseline JPEGs with 1x1 / 2x1 / 2x2 luma sampling.
- The card reads at ~0.3 MB/s and takes Wi-Fi uploads at ~0.15 MB/s (PSRAM
  buffers aren't DMA-able, so the SD driver goes a sector at a time). Plenty for
  playback; use a card reader for a big library.
- Decoders: `sdkconfig.defaults` of a tier using it turns the unused ones off
  (`CONFIG_AUDIO_DECODER_*`), else every registered decoder is linked.
- Test: POST `/api/<tier>/play {"ref":"sd:/sd/music/..."}`, `/control`, GET
  `status` → `media` (frames_* tell a slow renderer from a late stream).

## NFC cards (`components/stackchan_nfc`)

- One poll task (250 ms, skips while `i2c_quiet`); actions are JSON
  (`nfc_cards.hpp` lists the core's kinds). Cards are written as
  `stackchan:{...}`; `roombot:{...}` cards still read.
- A tier adds kinds / UID links / lists with `nfc::Hooks`; `run` is asked
  first, so it can take over a core kind (Roombot plays hub refs, `shuffle`
  shuffles the hub's library). Its `choices` show in the cards app's More list.
- Combo cards are `{"a":"seq","s":[...]}` (speech steps run last; four steps
  at most from the UIs). **My cards** are the user's own actions, kept in NVS
  (`nfc::saved / save / remove`, 24 at most); `{"a":"my","i":id}` runs one,
  and an action too big for the tag is written as that reference.
- The web page has three tabs: **Control** (opens there), **NFC cards**,
  **Setup** (what can't be set on the robot: Wi-Fi, keys, persona, OTA; a
  robot with no Gemini key opens there). With a remote token the page shows
  Connect: `POST /api/pair` puts Allow / No on the robot's screen
  (`PairScreen`, `remote.cpp`) and a tap on Allow hands the page the token
  (`GET /api/pair?id=`): no typing, and physical presence is the proof.
- The **Control** tab drives the whole robot: its
  screen live (`screenshot.bmp`, `tap`, `swipe`), `GET / POST robot` (the
  assistant / speak / always-listening switches, voice volume, brightness,
  face, dance / wave, say / ask / listen), `head`, the media `control`
  route and `open`. A new switch or level belongs in `h_robot_get/post`
  (`remote.cpp`) and `rcShow` / `rcInit` in the page.
- No source edits to customise: the web page's **NFC Cards** section
  (`wifi_config_service/web/settings_wifi.html`) builds, tries, writes and
  saves cards through `GET / POST /api/<tier>/nfc` (`nfc_remote.hpp`). The
  page learns the tier from `GET /api/tier` (no token) and asks for the
  remote token when one is set. New card kinds need: `run` + `describe_one`
  in `nfc_cards.cpp`, a list entry in `nfc_screen.cpp`, a kind in the page.

## Theme art

`tools/theme_art/art.py` draws every skin piece and icon from scratch;
`pack_art.py` writes `components/ui_theme/art/theme_art.cpp`. Regenerating
is byte-for-byte reproducible (fonts from `fetch_fonts.sh`), so a new icon
is: add its `kind` to `icon()` and `ICONS`, run both, check a contact sheet.

## Themed app screens and the PC preview

A theme is more than a header: each skin lays out the player, clock,
camera, photos, tiles and list rows itself (`Skin::player()` etc.;
Default's look is in `skin_common.cpp`, the others in `<theme>_apps.cpp`).
Same features in every theme, different layouts, so **screens take their
tap targets from the hits the skin fills in**, never from their own
constants. A picture a screen draws (cover, photo, camera) goes through
`skin().picture()` (Terminal re-inks it). The night clock is the base
`Skin::clock()` (dark red) in every theme.

`make -C tools/ui_preview shots` renders every theme x screen from the
real skin code on the PC (contact sheets in `tools/ui_preview/build/out`).
Look there first; flash only to check on the device. Add a shot to
`preview.cpp` when a skin gains a screen.

On the robot, `tools/ui_tour.py OUT` (STACKCHAN_HOST set) screenshots every
screen in every theme through the remote API without saving anything (the
theme switch isn't saved; it only taps Settings home tiles) and runs the
navigation checks against `/status`'s `screens` depth; `--nav-only` for just
those. Restores the theme it found.

## The robot app (`components/stackchan_app`)

Each tier's `app_main` calls `stackchan::app::run(hooks)` (`tier.hpp`); the hooks and registries are
listed in the README. Moved here from Server Bot's notes (the routes are `/api/<tier>/*`):

- **Borrowing the speaker:** anything that makes sound outside a conversation
  turn goes through `audio_owner::acquire/release` (`SharedState::audio_hold`);
  the conversation task drops to `Local::Paused` and releases I2S. Voice tools
  that start playback must return an `after_reply` action instead of playing
  directly, or they cut off the spoken answer.
- **No flash writes from PSRAM stacks.** The worker (`worker::submit`, and so every voice
  tool) has a PSRAM stack; NVS writes there assert. Hand them to
  `settings::save_later` (drained by `settings::tick` on demo_loop).
- The device's settings server has `/api/<tier>/*` (see `remote.hpp`),
  including `screenshot.bmp`, `tap`/`swipe`, and `tool` to run a voice tool
  without speaking — the way to test UI and tools without touching the device.
  `open` also takes `settings`, `quick`, `head` and `launcher` (every
  `open` starts from the face: close_all first); `tap`/`swipe` go through
  `input.cpp`, the finger's own router (`swipe {x, y, dx, dy}`: x, y = start);
  `drag {points}` is a live press-move-release; `head {mode, preset, yaw,
  pitch}` drives the head.
- **Screen framework** (`screens.hpp`): header is `kBarH` 40, lay content out
  from `kContentY` (never a literal). `Header{title, back, close, action}` —
  root pages close, sub-pages get back (and close = `close_all`). A screen
  takes live touch with `wants_drag(x, y)` + `on_press/on_drag/on_release`
  (sliders, the head pad), or claims it once the finger moves with
  `claims_drag(x0, y0, dx, dy)` (so taps there stay taps); `idle_close_ms()` pops just that
  screen (the one below starts its own timer). Widgets:
  `draw_switch`, `draw_slider`/`slider_frac`, `draw_segmented`/`hit_segment`.
- **Settings** (`settings_screen.*`, replaced the old tabbed `device_ui`):
  pages of `Row`s (toggle / choice / slider / buttons / link / info); add a
  setting as one Row. Home is tiles (Assistant, Head, Connections, Display,
  About). All live and saved at once — nothing reboots. Each page is its
  own screen on the stack (Back = the page before); a `pick` row (Theme,
  Screen sleep) opens a chooser instead of cycling. The **gear** every theme
  draws on the face (`HudHits::quick`) opens `quick_panel` (AI,
  Speak, Bluetooth, head mode, brightness, All settings); both use the
  `settings::set_*` setters. NVS adds `head_mode`, `day_bl`, `night_clk`.
  Display has Hours 12 | 24 (NVS `clk_24h`, used by the HUD clock).
- The assistant switches, saved at once (no Apply):
  - **AI assistant** (NVS key still `openai_enabled`, `SharedState::voice_enabled`).
    Off → the conversation task hangs up, frees the I2S bus and reports
    Disabled, keeping `conversation_active` set so demo_loop's babble demo
    stays off. The task always starts now.
  - **Speak replies** (`speak_replies`, NVS `speak`). Off → reply audio
    chunks are dropped; the output transcript still shows in the balloon,
    tools still run, and ResponseDone (nothing buffered) returns to
    listening.
  - **Always listening** (`listen_always`, NVS `listen_all`, default off) —
    the **listen gate**. Off: the session stays connected (no reconnect
    per turn) but mic audio only goes up while `listen_until_ms` is ahead;
    otherwise the status is `ConvStatus::Standby` ("PAT TO TALK"). A pat
    (demo_loop: quiet, then firm on 3 polls, let go within 1.5 s) or a pet
    stroke sets `listen_request`; the conversation task opens 8 s with cues
    (balloon, chime at 3/5 voice volume, green ring glow unless the ring is
    Off, perk-up only in head mode Random). A reply opens an 8 s follow-up.
    Speech well above the tracked room noise floor (room ~70-150) extends
    it, capped 30 s. Typed prompts (`/prompt`) bypass it.
    Screens with `wants_head_touch` keep the sensor. Test:
    `POST /api/<tier>/listen` (= a pat; `{"always": bool}` sets the
    switch); `/status` has `listen_ms_left`.
  Web/BLE "apply" merge from fresh NVS (`store::load()`), not the boot
  snapshot, so they don't undo these. `/api/<tier>/diag` shows `saved` vs
  `live` for both.
- **Navigation (one model, every theme):** the face is home. A horizontal
  swipe anywhere on it opens the launcher, which is a screen at the bottom
  of the stack (30 s idle; steps aside for the assistant). An app opened
  from it sits on top: header **Back** (top-left, only when `show_back()`)
  runs `screens::back()` (the screen's `on_back()` for its own levels, else
  pop), **Close** (top-right) is `close_all()`, the face. A rightward swipe
  from the left edge (`kEdgeBackW` 24 px) is Back on every screen, before
  the screen sees it; other swipes keep their meaning (tracks, pages).
  `input.cpp` is the one router (demo_loop's finger and the remote API).
  The face hint is `ui::kFaceHint` (after boot and the first wake of a day).
- Launcher: the skin lays it out (Default: a card grid sized to the app
  count, 3 x 3 up to 9, 4 x 3 up to 12, then pages; Aqua: a Dock; Luna: a
  start menu; Terminal: a boxed list). `AppDef::icon` names the art. Apps today: Server, Glance, Head, LEDs, Settings; Jobs,
  Approve and Reports arrive with the later phases. On/off features (AI,
  Bluetooth) live in Settings, not as tiles. `AppDef::status` gives a card a
  live line; it runs on the render task, so no I/O.
- **Head** (`head.*`, `head_screen.*`): modes Off / Random / Locked, saved.
  **Every pose goes through `head::set_pose(yaw, pitch, Source)`** — never
  write `target_*_deg` directly. Random looks + pet wobble only in Random;
  choreographies (dance, wave) in Random or Locked and must
  restore the pose; the assistant is refused when Locked; a User move
  locks. `head::tick` (demo_loop) powers the servo rail live — the servo
  task always runs and idles while `servo_powered` is false — and never
  switches it while audio is held. Limits are live (`head::limits()`).
  `srv_en` is still the master for the web/BLE pages (false loads as Off).
  Up / right signs are `kPitchUpSign` / `kYawRightSign` in head.cpp (+ yaw =
  the robot's own right / viewer's left on this base, checked by eye).
  **Home points** (Head app > Home, NVS `head_homes` "r:y,p;w:y,p"): Rest =
  boot pose and where it goes on falling asleep (no Random glances while
  asleep); Wake = where it looks when it wakes. `head::go_home`
  is a Choreo move and stays. Remote: `head {save_home|go_home: rest|wake}`.
- **Servo geometry follows M5's official firmware** (github.com/m5stack/StackChan,
  `firmware/main/hal/hal_servo.cpp`): zero 460 / 620, 0.3125°/step, raw goals
  0..1000. **Pitch 0 is the lowest pose (level); it can't look down** — hard
  bounds pitch 3..87°, yaw ±128° (`servo_limits.hpp`, `sanitize()`), and M5
  warns end-stop stalls damage the servo. Each unit's real floor differs
  (this one rests at +13°): Settings > Head > Calibrate, let it rest, Pitch
  Min, Save. Torque relaxes only once the Moving register (66) reads 0.
  Old saved upstream defaults (±40, -10..25) load as today's defaults.
- **Speech balloon** (`core/components/avatar/balloon.cpp`): text that doesn't fit
  one line word-wraps onto up to 4 lines (the panel grows over the mouth) and
  pages through the rest, ~65 ms/byte per page (min 2.5 s), with an "n/m"
  mark. Small panels (AtomS3R) still marquee. Remote test:
  `POST /api/<tier>/balloon {"text", "hold_ms"}`.
- **UI themes** (`components/ui_theme`, every tier):
  Default, Aqua (Mac OS X), Luna (Windows XP), Terminal (btop on a CRT).
  A theme is a `ui::Skin`: screens keep data and touch, fill plain view
  structs (`OverviewView`, `PageView`, `AppView`, `HudView`) and the skin
  draws them; the shared widgets in `screens.cpp` (header, button, switch,
  slider, segmented) and the header hit areas delegate to it (Default keeps
  its old code path). **Use skin tokens (`ui::skin().ink()/font()`), never
  colour literals, in new screens.** Settings > Display > Theme (a
  chooser; NVS `ui_theme` in the shared config store), `POST
  /api/<tier>/theme {"name", "dark"}`; Aqua goes Graphite at night /
  quiet hours (`ui::set_dark`). The face takes the skin's colours unless the
  face config sets its own. Fonts are generated LVGL C
  (`tools/theme_art/make_fonts.sh`, through `lgfx::LVGLfont`); art is drawn
  by `tools/theme_art/art.py` and packed into the app image by
  `pack_art.py` (BGRA for `pushAlphaImage`, JPEG for desktops). **`ui::Rgb`
  is 4 bytes on purpose:** a 3-byte struct constant landed in a literal
  pool in flash and was read with a 16-bit load, which the S3 instruction
  bus refuses (LoadStoreError panic). `GET /api/<tier>/diag` has
  `reset_reason`; `/coredump` serves a dump when a debug build enables
  `CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH` (that build hung after the dump
  instead of rebooting; don't leave it on). Older screens (quick panel,
  head, LEDs, card prompt, legend, colour wheel) theme through
  `screens::tc(cv, ink, default)` / `screens::tf(font, default)`, which keep
  Default's literal colours. Skins: Aqua's traffic lights all close (too
  small to tell apart), its back is a gel capsule; Luna's header action
  lives on a toolbar / tab strip under the title bar; Terminal's CRT pass
  (`finish()`) runs once per repaint on the frame buffer. Test a theme
  without saving: `POST /api/<tier>/theme {"name": "luna"}`
  (`"dark": true` holds Aqua in Graphite). Desktop icons / start-menu places
  come from the tier (`launcher::register_place`); Aqua shows two, Luna three.
  The list launchers (Default, Terminal) leave out a place with the same
  name as an app. Two apps sharing an icon need an `AppDef::id` each.
- The LEDs launcher tile opens `led_screen` (pattern / colour / brightness,
  saved to NVS on each tap) instead of cycling patterns.
- **Inner life** (`life.*`): energy (time of day, battery), arousal (recent
  contact; talking holds it up), social (hours alone), mood, health, asleep
  (night + 10 min quiet; wakes on contact), plus moments (blush on a pet,
  perk-up on a voice after a quiet spell, a sigh when lonely). Events come
  in through `life::note()` (pet from the Si12T stroke, screen touch, a
  voice well above room noise); `life::tick()` runs in demo_loop. It's meant
  to drive the face and head too (next phases) — **show state, not events**:
  nothing should flash. `POST /api/<tier>/life {event|hour}` to test;
  `GET /api/<tier>/leds` shows the state and the 12 colours.
- **LED ring** (`led_task.cpp`, `led_modes.hpp`, `led_screen.cpp`): the
  default effect is **Alive** (10): a warm breath whose rate follows arousal
  and depth follows energy, paler / cooler when lonely or unwell, embers
  asleep, gradual waking; Liveliness (Calm / Normal / Expressive) scales it.
  Manual effects (numbers are stored and sent by the web/BLE pages — never
  renumber) draw from a colour theme; output goes through a gamma curve.
  Music-reactive spectrum work is parked on branch `led-spectrum-parked`
  (the user found it distracting). Heartbeat is kept for alerts (not offered as an effect).
  A tier's own effect (`led::set_tier_effect`, Server Bot's ring language)
  replaces Alive as the first tile and draws while it's enabled; it saves
  its on/off in the tier's own NVS, never in `led_mode`.
- Bluetooth is **on-demand** (`bluetooth.cpp`): off at boot; on via the
  Settings / quick-panel switch (`request(kForever)`: stays on until switched
  off, ~39 KB internal RAM while on), `POST /api/<tier>/bluetooth {"minutes":
  n}`, or no Wi-Fi 30 s after boot; timed requests go off again after the
  time runs out with no phone connected. `config::ble_start/ble_stop` must run on an internal-stack task
  (demo_loop ticks it).
- **Senses** (`senses.*`, ticked from demo_loop, no task): LTR-553 at
  internal I2C 0x23 (lux, proximity vs a learnt empty level, "dark for",
  "lights came on") and the BMI270 via `M5.Imu` at ~100 Hz (picked up,
  shaken, on its side vs the upright learnt at the first settled gravity,
  double knock). Nothing is judged while `servo_powered`. Reactions go to
  `life::note` (Presence / Handled / Shaken) plus a face that is put back
  only if unchanged. **Anything that
  restores the normal backlight uses `senses::day_level()`**, not
  `day_backlight` (auto brightness scales it by room light and backs off 10
  min after a hand-set level). Test: `GET /api/<tier>/sensors`,
  `POST /api/<tier>/senses {event}`. The lux scale is uncalibrated (the
  sensor sits behind the glass); thresholds are first guesses.
- **Assistant tools** (`tools.cpp`: the body tools; a tier adds a `tools::Set`;
  `open_app` and `set_led_ring` list this firmware's apps and effects): tool schemas go to Gemini as
  `parameters` with uppercase types (`gemini_live_client.cpp`
  `uppercase_types`): the native-audio Live models ignore
  `parametersJsonSchema` and then guess argument names. No integer `enum`s
  (string only). Handlers also accept the usual guesses (`any_arg`).
  `GET /api/<tier>/diag` → `tool_calls` shows the last 10 calls. Tools
  never approve anything: approvals are a tap on the robot (phase 5).
