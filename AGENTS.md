# hue-round-switch

Wi-Fi wall switch firmware for Seeed XIAO ESP32-S3 + Round Display. Calls the Philips Hue local API. Not Zigbee.

Same console as `hue-simple-switch` (`https://hue.tineira.com`). This board is a **different product**: tap on the circle, not digital wall contacts.

## Contract

This firmware is one of several switches for one console. The console repo [`hue-switch-console`](https://github.com/tineira/hue-switch-console) owns the contract. Local checkout paths on the maintainer's machine are in `AGENTS.local.md` (gitignored) when it exists; read it to find the sibling repos.

- `docs/device-api.md`: endpoints, auth, payloads, error codes. Authoritative.
- `docs/usb-protocol.md`: the USB side (Improv, `HUESET`, `HUEGET`, `HUEPAIR`, `HUECLR`), the NVS the console writes, flashing. `usb_setup.h` implements it.
- `docs/definitions.md`: product model (recipes, channels, pages).
- `docs/round-pages.md`: Round pages behavior and their poll fields (this repo's `docs/pages-requirements.md` points there).
- `docs/changelog.md`: the console's own release notes. This firmware's notes live in this repo's `CHANGELOG.md`.
- `CHANGELOG.md` (this repo): the release notes CI uploads. A bullet that starts with `Important: ` is shown first on the console's Setup before an update; use it only for something the person must know or do around the update (console `README.md`, "Firmware release pipeline").
- Cross-repo contract changes are proposed as a "Contract change" issue in the console repo; this repo's part is an issue here.

Rules:

- Do not change what this firmware sends to or expects from the console (endpoints, JSON fields, error handling, NVS keys the console writes over USB) unless the console's contract docs or an approved "Contract change" issue in the console repo say so. If the work needs a protocol change, stop and propose it for the console repo; do not invent it here.
- When working from a contract change, do only this repo's issue. The console ships first and stays backward compatible, so boards already on the wall keep working.
- Read the console docs from its checkout (or GitHub); do not copy them into this tree.
- The other switch firmwares (`hue-round-switch`, `hue-simple-switch`, and any later ones) implement the same contract. Do not edit them from this repo. If behavior both should share differs, say so.

## Parallel sessions

Several Claude sessions can work in this repo at once, and they share the checkout in the sketchbook. A branch switch there moves every session's work onto that branch.

- Before every commit, run `git branch --show-current` and confirm it is the branch you mean.
- Do not switch branches, reset or stash in the shared checkout. Do work on another branch in its own worktree, with the folder named like the sketch so arduino-cli still compiles: `git worktree add ../worktrees/<branch>/hue-round-switch -b <branch> origin/main`. Remove it with `git worktree remove` once the branch is merged.
- If you find commits on your branch that are not yours, do not push it. Tell the user.

## Hardware

- Board: Seeed Studio XIAO ESP32-S3 (not Sense, not Plus, unless the user says otherwise)
- Arduino IDE board name: `XIAO_ESP32S3`
- FQBN: `esp32:esp32:XIAO_ESP32S3`
- Core: **`esp32:esp32 3.3.12-pm1`** from [tineira/esp32-arduino-pm](https://github.com/tineira/esp32-arduino-pm), pinned by the `sketch.yaml` profile with its `platform_index_url`: Arduino-ESP32 3.3.12 with the ESP32-S3 libraries rebuilt with power management and tickless idle, so the chip light-sleeps on its own (about 10 mA on the wall instead of 37 mA). The firmware does not build on stock 3.3.12 (`pm_lock.h`). A core update is a new `-pm` release there first (README, "Core").
- Flash: 8 MB, PSRAM: 8 MB OPI. Default 8 MB partition (3 MB APP). USB CDC on boot: Enabled. USB Mode: **Hardware CDC and JTAG** (same COM for flash; DTR reset works without BOOT). Closing Serial Monitor resets the S3 (silicon). `Serial.begin` always (Improv + `HUESET`). `SERIAL_DEBUG` in `config.h`: 0 = no USB logs (product); 1 = USB logs (dev; mixes with Improv).
- Display: Seeed Studio Round Display for XIAO — 1.28" 240×240 GC9A01, capacitive touch CHSC6X (I2C `0x2E`, INT `D7`). Backlight `D6` (v1.1 slide switch must be ON).
- Wi-Fi: 2.4 GHz only.

This sketch lives in the Arduino IDE sketchbook (`arduino-cli config get directories.user`). The sketchbook folder itself is **not** a git repo. This sketch does not use TFT_eSPI; do not edit another project's TFT_eSPI `User_Setup` for it.

## Secrets

- `config.h` (gitignored) holds only `SERIAL_DEBUG`. No Wi-Fi, console URL, or token is compiled in, in dev or product. Wi-Fi is Arduino STA (Improv), token/url are NVS `console` (`HUESET`), both written by the console over USB. Uploads do not erase NVS, so a board provisioned once keeps them across dev flashes.
- Bridge IP, Hue application key, and recipes are not in `config.h`. Discover / pair / NVS / console poll.
- `config.example.h` is the template that is committed.
- Never put SSID, passwords, or Hue keys in the `.ino` or in git.

If `config.h` is missing: `copy config.example.h config.h` and edit it.

## Build (arduino-cli)

arduino-cli installs the profile's core (`3.3.12-pm1`, from its `platform_index_url`) and libraries by itself.

Graphics library: **GFX Library for Arduino** (`Arduino_GFX`), pinned in `sketch.yaml`. With the IDE, install it in this sketchbook's `libraries` folder.

```
arduino-cli compile --profile xiao-s3 .
arduino-cli upload  --profile xiao-s3 -p COMx .
arduino-cli monitor -p COMx -c baudrate=115200
```

`scripts/build-firmware.ps1` is that compile with outputs in `build/esp32.esp32.XIAO_ESP32S3`. To build on a build PC instead and copy the outputs back: `scripts/remote-build.ps1` (`-WorkingTree` for uncommitted changes; README, "Remote build"). Never change arduino-cli's global config on a build PC.

Host tests: `bash tests/host/run.sh` (g++, no board) builds `tests/host/test_json.cpp` against `json_util.h`, `pages.h` and `recipes.h` (with `page_target.h`), `tests/host/test_restart_offer.cpp` against `restart_offer.h`, `tests/host/test_font.cpp` against `font.h`, the atlases and `status_text.h` (the glyph walk and its clipping, bad UTF-8, every status screen inside its ring), `tests/host/test_fill_dim.cpp` against `fill_dim.h` (the Fill dim level mapping), `tests/host/test_sides.cpp` against `tap_sides.h`, `cmd_queue.h` and `two_lights.h` (a page with two lights: side of a tap, double tap also across the middle, which waiting command a newer one replaces, one answer per light), `tests/host/test_side_state.cpp` against `side_state.h` (each light's on/off, level and confirmed state: commands, answers, reads, the page memory, the ring's level), `tests/host/test_sea.cpp` against `sea.h` (the Fill face of a page with two sides: the waves against the console's formula, each light's own motion and when it stops, a drag on one side, the colours of the 20 themes, and that a partial repaint gives the same pixels as a full one), `tests/host/test_power.cpp` against `power_policy.h` (when power saving applies, and the power management locks that carry it out), `tests/host/test_wifi_tx.cpp` against `wifi_report.h`, `wifi_tx.h` and `poll_retry.h` (the Wi-Fi report's drop rule and query, the transmit power levels: thresholds, hysteresis, the floor after a failure and its way down, the battery ceiling, and the retry of a failed config poll), `tests/host/test_wifi_ap_time.cpp` against `wifi_ap_time.h` (the seconds and signal per access point and without Wi-Fi: moves, drops, more than six access points, the clock, the query), and the Wi-Fi tests against `wifi_list.h` and `wifi_join.h`, with minimal Arduino stubs in `tests/host/stubs/` (`String`, `Stream`, an in-memory `Preferences`). `build.yml` runs it inside the `compile` job. Extend the stubs only as far as a header under test needs; do not include hardware headers there.

Replace `COMx` with the XIAO port (`arduino-cli board list`, typically COM4 on HWCDC). First flash on a new S3 may need BOOT held while plugging USB. After HWCDC is on the chip, later uploads use DTR on that same COM — no BOOT.

Releases: a push to `main` runs `.github/workflows/firmware.yml`. It builds with `SERIAL_DEBUG` 0 and uploads the four installer parts to the console (`POST <console>/api/firmware/round`, where `<console>` is the `CONSOLE_UPLOAD_URL` repository variable or `https://hue.tineira.com` when unset; secret `FIRMWARE_UPLOAD_TOKEN`) with this version's `CHANGELOG.md` entry as the notes; the console serves `/install` and `/changelog` from that upload. A failed upload (missing token or notes, any error) fails the run; only on a fork (`github.repository` is not `tineira/hue-round-switch`) does a missing token skip the upload with a notice instead. Same bins and version again: no change. Different bins under the same version (`409 version_exists`, e.g. a `CHANGELOG.md`-only push): a warning, the notes are updated but the bins are not, so bump `FIRMWARE_VERSION` to ship new bins. The run also refreshes the `usb-installer` GitHub release as a download link. Pushes that change only docs (`*.md`, `docs/`) or the enclosure files (`hardware/`) do not run it, except `CHANGELOG.md`, which re-sends the notes. To skip any other push, put `[skip ci]` in its commit message. The tag counts anywhere in the message, body included: never write it out unless you mean it (describe it as "the skip tag").

Updates over Wi-Fi (0.6.0+; wire: console `docs/device-api.md`, design history: console `docs/archive/specs/ota-round.md`): `ota.h`. The poll's `ota` offer is downloaded in the console task into the inactive app slot, checked (length, sha256) and confirmed after the new image's first successful poll (`verifyRollbackLater()` in the `.ino`). NVS namespace `ota` (`dl`, `try`) is the firmware's own, never written over USB. A debug build reporting a version above the current release, plus **Downgrade** on Switches, tests the whole path without a release.

Battery level report (0.21.0+; contract tineira/hue-switch-console#126): `battery_level.h`. The loop publishes the level of the low-battery sign (`gBattReportPct`), and every config poll sends it as `battery`; left out with no battery read or with a computer on USB. A charger sends no USB frames, so on one the level reads high.

TLS memory (0.20.2+, `tls_mem.h`): mbedTLS blocks of 8 KB or more (two record buffers of about 16 KB per session) go to PSRAM, the rest to internal RAM; without PSRAM everything stays internal. Lowest free internal RAM with the Bridge and the console connected at once, on a Round with 44 lights: about 3.6 KB before, 67 KB now. Request times are the same.

Memory for an update (0.20.1+): once the loop accepts the update, the console task holds the hueJob worker (`hueWorkerHold`): it closes the kept-alive Bridge connection and makes no request until the restart, or until `hueWorkerRelease` after a failure. Before 0.20.2 the Bridge connection and the download did not fit together in the internal RAM (64,652 bytes free with the connection open, 103,012 closed, 81,920 needed); it stays for the fallback and to keep the air free. Lowest during a download in 0.20.2: 80,264.

Restart from the console (0.20.0+; contract tineira/hue-switch-console#125): `restart_offer.h` (the same file as in `hue-simple-switch`). A poll's `200` may carry `restart` with the `boot` that poll sent. The console task hands it to the loop after the poll's work; the loop restarts (`restartTick`, the `.ino`) once no touch (10 s with the screen on), Bridge request, console request, config hand-over, update, scan, join or the first 90 s of pairing is under way, and only while `boot` is still this start's. With `ota` in the same answer it is dropped only when that update was started now; one held back after a failure, or that the loop declined, does not stop it. The next whole answer without it withdraws it. A dark screen stays dark: `gWifiRtcMarker` = `kWifiRtcDark`, a second value next to the outage restart's, so the join cycle does not take it for an outage.

A page's targets (0.20.0+, `page_target.h`): when a poll changes what the active page's gestures or ring act on, `uiTargetConfigTick` forgets the page's state and drops the reads on their way, so the first tap asks the Bridge. A list the Bridge cut short (`JsonDataSink::complete()`) fails the snapshot, so the console keeps its last complete one.

Credits: `THIRD_PARTY.json` (repo root) lists what is linked into the image, with name, version, license and URL: the Arduino-ESP32 core, the ESP-IDF it bundles, every library under `libraries:` in `sketch.yaml`, and the Figtree font the text atlases are rendered from. The upload sends it as `credits`, and the console shows it on `/credits`. `scripts/check-credits.py` checks that the core and every library pinned in `sketch.yaml` appear there with the same version; the pull request check (`build.yml`) and the release (`firmware.yml`) both run it and fail otherwise; update it in the same commit that changes `sketch.yaml`, with the license read from the component's own files.

Text: antialiased Figtree (OFL-1.1), stored as 4-bit alpha glyph atlases in `font_figtree.h`, generated by `scripts/gen-font.py` (Python + Pillow) from the Figtree TTFs, which are not committed; the header comment gives the source commit and the command. Which atlas each text uses and where it sits is set in `text_style.h`: the generator builds exactly the atlases that file names, so a size change is an edit there plus one regenerate. `display.h` blends the glyphs into the canvas; the built-in GFX font is not used.

Changelog: when `FIRMWARE_VERSION` changes, add a `### X.Y.Z — YYYY-MM-DD` heading at the top of this repo's `CHANGELOG.md` in the same commit (not in the console's `docs/changelog.md`; the console still owns the contract docs above). Without an entry the console rejects the upload. Write each bullet as what changed for the person using the switch (what they see or can now do), not how the code changed: no function names, macros, USB command names, NVS keys, or GPIO numbers. Example: "The switch remembers the Wi-Fi network you saved during setup after it restarts." Not: "Reconnect stored Wi-Fi through the Arduino STA API."

## Arduino IDE 2.3.10

- File → Open this folder (`hue-round-switch.ino`)
- Board: `XIAO_ESP32S3` (esp32)
- PSRAM: OPI PSRAM. USB CDC on boot: Enabled. USB Mode: Hardware CDC and JTAG. Flash: 8 MB. `SERIAL_DEBUG` in `config.h`.
- Core: add the index URL from `sketch.yaml` in Preferences > Additional boards manager URLs and install esp32 `3.3.12-pm1` (README, "Core"). Do not accept the stock `3.3.12` "update".
- Libraries: Arduino_GFX from this sketchbook. Not LVGL. Not TFT_eSPI.

## Pages (not GPIO)

Screen, not wall contacts. Register with `"product": "round"` and `"channels": []`. Do not invent a `c1` / gpio `0` placeholder. `c1` is only old-device migration on the console; this firmware does not send it.

Physical BOOT (GPIO 0, hold 3 s) is Hue re-pair, not a recipe. Do not `pinMode` it as a maintained contact.

Each page has a tap (`short`), or a tap per side (`left` and `right`, one light each: console issue #120), and an optional double-tap (`double_click`; with sides, two quick touches on one side, or on both within `kDoubleTapNearPx` of each other), plus a dimmer ring from poll `pages[].dim` (§8.2): `null` (no ring), `{ mode: "group", rid }` (grouped_light), or `{ mode: "lights", rids }` (child lights). The ring is **not** “the same target as the recipe.” Finger position on the arc is 1–100, PUT on release. CHSC6X coords are often 0–127 and must be scaled to 240.

On the Fill face there is no ring: a vertical drag dims. A Fill page with `left` and `right` draws one wave per light (`sea.h`), and the drag dims only the light of the side where the finger went down. The older pair on Fill (`short` and `double_click` on two lights) draws the split Classic face.

Recipes are assigned in the web console, not on the circle.

## Code conventions

- Arduino `.ino` + small `.h` files; no PlatformIO unless asked
- English everywhere: identifiers, comments, docs, specs, README, commit messages. Translate Spanish you touch
- Screen copy in **English**
- Hue API: local HTTPS Clip v2, not the cloud
- `setInsecure()` only against the Hue Bridge. Verify TLS to `hue.tineira.com`
- Do not impersonate Hue accessories or use Zigbee on this sketch
- Do not put this sketch inside `hue-simple-switch`
- `docs/` describes how this firmware works today. No `docs/specs/`, `docs/plans/`, `docs/prototypes/` or `docs/design/`: a contract change is a console issue, other specs live in the maintainer's internal tracker, and open work is GitHub issues. `docs/archive/` is frozen history, never added to.
- Scratch notes (`docs/_audit-*.md`, `docs/_review-*.md`) are not docs. Delete them once used. Do not commit them.
