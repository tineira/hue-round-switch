# hue-round-switch

Wi‑Fi Hue switch for the **Seeed XIAO ESP32-S3** + **Round Display** (1.28" circle, GC9A01). Talks local Clip v2 to the Bridge. Not Zigbee.

Same console as `hue-simple-switch`: [hue.tineira.com](https://hue.tineira.com). This product is **touched on the screen**, not wired to digital pins.

The contract this firmware implements lives in the console repo: `hue-switch-console/docs/device-api.md`, `docs/usb-protocol.md` (the USB side), `docs/definitions.md`, and the pages contract in `docs/round-pages.md`.

## Tabletop enclosure

Use the [T4 R4.2 enclosure](hardware/enclosure/T4-R4.2/) for new prints.
The antenna slot now sits behind the paired posts. Reuse your R4 cover with the body-only print.
The guide links to the STL files, printer-specific G-code, 3D viewer and assembly instructions.

## Setup

What to buy and how the three parts go together (no soldering): the build guide at [hue.tineira.com/how-to](https://hue.tineira.com/how-to?product=round#build).

1. **Product:** flash and provision from Chrome on [hue.tineira.com → Setup](https://hue.tineira.com/setup) (USB, no Arduino). Improv saves the 2.4 GHz network and `HUESET` stores the token/url in NVS `console`. None of that is compiled in.
2. **Development:** copy `config.example.h` to `config.h` (only `SERIAL_DEBUG`). Provision the XIAO once from the console; `arduino-cli upload` does not erase NVS, so the network and token survive every flash.
3. The XIAO finds the Bridge over mDNS and can pair the Hue key (screen: *Press the Bridge button*). Both are kept in flash.
4. It registers with the console (`POST /api/device/register`) with `"product": "round"` and `channels: []`, and asks for its config (`GET /api/device/config`: `pages[]`, recipes per `pageId`, `dim`).
5. In the console, edit the **pages** (group, tap or left and right taps, double tap, theme). A tap does **not** wait for Vercel: NVS → Bridge. The ring dims according to `pages[].dim` (`group` or `lights`).

Arduino IDE: open `hue-round-switch.ino`, board **XIAO_ESP32S3**, PSRAM **OPI**, USB CDC on boot **Enabled**. The IDE needs the core below: add its index URL in **Preferences > Additional boards manager URLs** and install **esp32** `3.3.12-pm1`.

### Core

The `xiao-s3` profile in `sketch.yaml` pins **`esp32:esp32 3.3.12-pm1`** from [tineira/esp32-arduino-pm](https://github.com/tineira/esp32-arduino-pm) (since 0.14.0). It is Arduino-ESP32 3.3.12 with one change: its ESP32-S3 libraries are rebuilt with power management and tickless idle (`CONFIG_PM_ENABLE`, `CONFIG_FREERTOS_USE_TICKLESS_IDLE`). Everything else in its index (the platform, the compilers, esptool) is Espressif's 3.3.12 release, with Espressif's URLs and checksums. arduino-cli installs it from the profile by itself.

Why: these options are compiled into the core's libraries, so a sketch cannot turn them on. Without them the chip never light-sleeps on its own, and the Round drew about 37 mA on the wall with 0.13.0; with them, about 10 mA (TIN-1793's night on the wall). The core repo's README lists the exact options, the pins and how a release is built and checked.

The firmware does not build on stock 3.3.12: `pm_lock.h` stops the build with an error. When Arduino-ESP32 moves, the core repo publishes a new `-pm` release first; then `sketch.yaml`, `THIRD_PARTY.json` (`scripts/check-credits.py` checks the version, the index URL and the credit) and one night on the wall.

In the Arduino IDE, the Boards Manager offers stock `3.3.12` as an update of `3.3.12-pm1` (a pre-release sorts lower). Do not accept it.

arduino-cli:

```
arduino-cli compile --profile xiao-s3 .
arduino-cli upload  --profile xiao-s3 -p COMx .
```

`scripts/build-firmware.ps1` runs the same compile and puts the outputs (`hue-round-switch.ino.bin`, `.bootloader.bin`, `.partitions.bin`, `.merged.bin`, `.elf`, `.map`) in `build/esp32.esp32.XIAO_ESP32S3`. It copies `config.example.h` to `config.h` if there is none. `-SerialDebug 0|1` overrides `config.h` for one build.

### Remote build (maintainer)

`scripts/remote-build.ps1` compiles on a build PC, so a build does not slow down this one, and copies the outputs back into `build/esp32.esp32.XIAO_ESP32S3`:

```
pwsh -NoProfile -File scripts/remote-build.ps1               # the last commit
pwsh -NoProfile -File scripts/remote-build.ps1 -WorkingTree  # uncommitted changes too
pwsh -NoProfile -File scripts/remote-build.ps1 -SerialDebug 1                      # a debug build (USB logs, readout on Ready)
pwsh -NoProfile -File scripts/remote-build.ps1 -SerialDebug 1 -ExtraDefines BATT_DBG_MV=1  # the battery calibration readout
```

`-ExtraDefines NAME=VALUE,...` (both scripts) adds preprocessor defines for one build (for example `BATT_DBG_MV=1`, `ui.h`). Never in a release.

- Hosts, in order (`$BuildHosts` at the top of the script): `inv-build` (LAN, 20 threads / 31 GB), then `zenbooktom-build` (Tailscale, 8 GB). They are SSH aliases in `~/.ssh/config` with key auth. A host that does not answer within 5 s is skipped. `-HostAlias <alias>` uses only that host.
- What is sent: the last commit (or, with `-WorkingTree`, a snapshot of the tracked and new, not ignored files) to the bare repo `D:/hue-build/hue-round-switch.git` on the build PC. `config.h` is not sent; the build uses this PC's `SERIAL_DEBUG` (`-SerialDebug` to choose). Git LFS files (the enclosure under `hardware/`) are not sent either: the push skips the LFS upload and the build PC checks out their pointer files, which the firmware build never reads.
- There it builds in `D:\hue-build\work\<name>\hue-round-switch`, where `<name>` is the folder that holds this sketch folder (the worktree's branch folder). It runs `scripts/build-firmware.ps1`, so a remote build is the local build.
- One Round build at a time per PC (lock `D:\hue-build\hue-round-switch.lock`). It can run beside a `hue-simple-switch` build and beside GigaDash's builds on `inv-build`: they have their own locks and folders. Installs into the shared Hue data folder (below) take `D:\hue-build\install.lock`, which both Hue firmwares' scripts hold while the profile is not installed yet, so two installs never run at once. If every PC is busy, it waits for the first one; `-NoWait` exits with code 3 instead. Code 4: no PC reachable.
- Arduino data folder: `D:\a15h` on each PC (shared by the Hue firmwares, apart from GigaDash's), set for the build process only (`ARDUINO_DIRECTORIES_DATA`); arduino-cli's own config is not changed. The short path keeps GCC's include paths under Windows' 260 characters. The first build in it downloads the core of `sketch.yaml` (Core, above) and its libraries. A new `sketch.yaml` is a new profile: the next build installs it by itself (the profile marker is a hash of `sketch.yaml`).
- Times on `inv-build`: about 3.5 min for the first build in a new data folder (it downloads the core), about 25 s after that. The image is a few bytes larger or smaller than a local build of the same commit: the core's assert and log messages hold the Arduino data folder's path.

Display library: `GFX Library for Arduino` 1.6.8, pinned in `sketch.yaml` (arduino-cli installs it; with the IDE, use the Library Manager). This sketch does not use TFT_eSPI.

On the Round Display v1.1, the backlight slide switch (`D6`) must be **ON**. The XIAO's USB-C points away from the circle.

## Power

The Round runs on USB-C or on a **3.7 V single-cell LiPo** plugged into the Round Display's battery connector (JST 1.25). On the wall the battery is the main power; charge it over USB-C now and then.

- **Check the polarity before you plug the battery in.** Match the battery's red and black wires to the **+** and **−** marks next to the connector on the board. Battery plugs are not wired the same way by every seller.
- The Round Display's **power switch** connects the battery to the XIAO. OFF: the switch runs only on USB, and the battery is not used.
- The Round Display charges the battery from USB-C by itself (its own charge chip, a few tens of mA). The firmware cannot see or change charging; on USB the level reads full.
- The firmware reads the battery level on `D0`. On v1.1 that pin is connected only while the **backlight slide switch** (`D6`) is **ON**, which is required anyway.
- At 20% and below a small battery shows above the page name, red at 10%. At 3% (on battery or a charger; not with a computer connected) the screen shows *Charge battery* and the switch goes to sleep with the screen dark. A touch shows the message again. Every minute it checks the battery: back at 8% or more (on USB), it starts again by itself, within about a minute.
- **Low battery and you want to set it up or flash it? Plug it into your computer and touch the screen.** With a computer connected (a USB host; a plain charger or power bank does not count) the switch runs normally at any level, since USB powers it and charges the battery: it starts normally instead of stopping at *Charge battery*, and while it runs it does not stop. While it sleeps in *Charge battery*, nothing can wake it when USB is plugged in, so touch the screen: it shows *Charge battery*, sees the computer and restarts normally (with no touch, the check every minute does the same). Unplugged with the battery at 3% or less, it shows *Charge battery* and sleeps after about 2 s. Asleep, the USB port does not answer (`arduino-cli upload` fails on Windows with "Could not open COM4 ... A device attached to the system is not functioning", and Setup cannot reach it). Fallbacks: slide the Round Display's **power switch** OFF with USB-C plugged in (at the next wake the pin reads no battery, under 1000 mV, so it restarts and runs on USB), or hold **BOOT** while you tap **RESET**.
- **Saving power on battery** (`power.h`, `power_policy.h`, `pm_lock.h`; 0.13.0, light sleep since 0.14.0). On battery (no computer connected, and the pin reads a cell) and while the screen is dark: Wi-Fi power saving (since 0.16.0 the radio wakes for about every tenth beacon: each join asks the access point for listen interval 10, `wifi_listen.h`; it wakes for each beacon while a Hue or console request runs, and when the access point only took the default interval, which the join cycle falls back to while joins fail), the CPU at 40 MHz, and light sleep between beacons whenever nothing is in flight. Light sleep comes from the core's power management (Core, above): the chip sleeps by itself when every task waits, unless something holds a power management lock. The main loop holds its locks while the screen is lit, on USB, during a touch, Improv, a Wi-Fi join, an update and its confirmation, and before *Charge battery*; the Hue worker and the console calls hold theirs while they run; the battery reading holds them for the ADC. A touch wakes the switch and takes full speed before the page is drawn. On USB, or with the power switch OFF, nothing changes. Light sleep switches the chip's USB port off (ESP-IDF does this on the S3, which has no USB wake), so a computer plugged into a sleeping switch may not see it until a touch wakes it. In the 0.14.0 board test, Windows found a dark switch by itself three times out of three (it catches the switch awake between sleeps); the documented way stays: if the computer does not find it, touch the screen. A short awake window every 20 s was tried in 0.14.0's review and removed: Windows began to recognize the port in the window, the switch slept again mid-way, and Windows showed *USB device not recognized* without retrying. Once the computer sends USB frames, the switch counts as on USB and does not sleep. Debug builds log a `power:` line every minute (time asleep, sleeps and wake causes, Wi-Fi drops, the draw estimated from the level's fall) and show `87% w0 s93 u121 p8` on Ready: the level, Wi-Fi drops since boot, the % of the time on battery spent in light sleep, minutes since boot, and (since 0.18.0) the transmit power cap in whole dBm. Since 0.16.0 a second row above it, `b540 f71 t234 l10 q-52` (Fill look only): the minutes of the last battery run (from the unplug), its Wi-Fi and timer wakes per minute, the listen interval of the current association and (since 0.18.0) the received signal in dBm; the `power: battery run` log line has the same values.
- **Transmit power follows the signal** (`wifi_tx.h`; 0.18.0, TIN-1972). On battery, a Round can lose the access point at full transmit power: the supply dips during each burst (a bench board dropped 14 times in 79 minutes at full power and none in 17 hours capped at 8.5 dBm). So the switch transmits only as strong as it needs: 8.5 dBm while the received signal is -60 dBm or better, 14 dBm down to -70 dBm, full power (20 dBm) below that. A weaker signal raises the cap at once; a stronger one lowers it only 3 dB past the boundary. A Wi-Fi drop, or the first Bridge or console request that gets no answer after one that did, raises the cap one level for 30 minutes (then one level down per 30 quiet minutes), since the received signal does not tell whether the access point hears the switch. The switch also learns what its battery can give: two drops within an hour on battery, while it transmits above what the signal asks for, with a reason that says the access point stopped hearing it (ESP-IDF reasons 2, 6, 7 and 34), are likely the supply, not the signal, so the most it uses on battery comes down to one level below the level that dropped. A lost beacon, a network that is gone or an idle kick never lower it; an access point that restarts its radio can answer with 6 or 7 too, which the give-way below repairs. The limit gives way when it is in the way: a failure while held at it, with a signal that asks for more, lifts it one level at once, and three failures held at it within 30 minutes of the first (at most one a minute) lift it too; if at least two of those three were drops, less power did not help, so the limit goes back to full and is not learned again for 24 hours. While the Bridge and the console both get no answer, a failed request counts again once a minute and the power does not come down. It also tries one level more after 24 hours without such drops (a charged or new battery gets its power back), and starts at full power at every restart. A supply that fails at the very level the signal asks for is not learned: lowering the power there would lose the access point anyway. On USB from a computer the limit does not apply (a plain charger counts as battery). **Finding the closer access point** (`wifi_join.h`; 0.18.0): the Round is portable, so it tunes the shared join rules (console issue #101's starting values, for wall switches: -75 dBm, a look every 15 minutes). Below -70 dBm it looks every 3 minutes, doubling up to 15 while it finds nothing better. It samples the signal once a second and smooths it; when that has been 10 dB below the best it held (for 10 s) on this connection, for 20 s (someone carried it), it looks within about a minute, then 2, 4, 8 and 15 minutes apart while nothing better shows, after which that level is the new normal. A scan stopped by a touch or a request, or a refused move back to the same access point, keeps the fall pending. It moves only to an access point at least 10 dB stronger, and looks only after 30 s without a touch, except after a request to the Bridge that got no answer, within a minute of a touch, while the signal is poor or fallen (0.18.2): then it looks at once, at most once per 20 s, judged on the current signal, and neither touches nor requests in flight stop that look or the move after it, since those presses fail anyway. Never during an update over Wi-Fi or its confirmation. A config poll with no answer, a 5xx, 408 or 429 is tried again after 1 minute, doubling up to the normal interval, counted from the end of the failed poll (`poll_retry.h`); any other answer keeps the normal interval. Debug builds log the reason of every Wi-Fi disconnect, failed joins included. Each access point has its own floor (0.18.1): once joined, the cap comes straight from the new signal, and the floor is the one that access point learned before (the last four are kept), less one level per 30 quiet minutes, or zero for a new one; a join that only got through at a raised power starts there. A request that fails within 20 s of joining started on the old connection (a move cuts it) and raises nothing. Debug builds show `F1 C2` in row 1 after `p` (the floor and ceiling levels) and add a third row on Fill pages, `d0 m2 r8`: the report's drops, the links that ended with reason 8 (the switch's own moves, mostly), and the last disconnect reason. A join runs at the power the access point's scanned signal asks for, one level more for each failed join to it, and at full power only when the signal is unknown (a hidden network, setup over USB): a bench Round was refused by a -47 dBm access point at full power (reason 4), even on USB, and joined it at once at 8.5 dBm. The cap follows the signal once the switch has an IP and no join or USB setup is running, and is checked every 10 s on a network. Every config poll also reports the signal, the Wi-Fi drops since start, the last drop's reason and the up time (`wifi_report.h`), and the transmit power in use with the battery's limit when there is one (`wifi_tx.h`): the console's `docs/device-api.md`, "Wi-Fi report". The console shows them on the switch's details and the Networks page. It also carries the time on each access point (`wifi_ap_time.h`; 0.19.0, console contract #124): a random number for this start, the access point in use, the seconds and signal sum on each one (six, the rest added up as `other`) and the seconds without Wi-Fi, all since the start. Only the last three bytes of a BSSID are kept and sent. The clock is the 64-bit time since the start, which runs on in light sleep, and the time is counted when the loop runs anyway (at least once a second in the dark), at the signal known before; nothing wakes for it. The dark switch stays on its network, so darkness does not count as time without Wi-Fi. The totals are in RAM: the restart after an hour without a network and the one that ends "Charge battery" (the only time the switch turns its Wi-Fi off to save the battery) begin them again, and the time since the last poll before them is not reported. HUECLR clears them too and picks a new random number, so a switch set up in another home without a restart reports nothing from the old one. Since 0.21.0 a charge removes the learned limit: the battery must read at least 10 points above the level where it was learned (100% when learned at 90% or more) for 30 minutes in a row; by the level alone, because the switch cannot see a charger. And while there is a limit and the signal is -60 dBm or better, the switch stays at 8.5 dBm until three failures within 30 minutes, or a join that only got through at more power, say that access point does not hear it; then a failure raises it there as usual for a day.
- The level comes from the cell voltage on a curve measured in a full discharge at the switch's own draw (`kBattCurve` in `battery_level.h`; measure it again when the draw changes). The pin reads about half the cell (the Round's 470K + 470K divider); `kBattPinPerCell` holds the measured ratio. To recalibrate: flash a debug build with the calibration readout (`-SerialDebug 1 -ExtraDefines BATT_DBG_MV=1`), run the switch on battery, read the pin mV on Ready (or in the log, `battery: pin ... mV`), measure the cell with a multimeter right after you disconnect it, and set `kBattPinPerCell` to pin mV divided by cell mV (for example 1995 / 4020 = 0.4963).

`config.h` is not committed.

## Release

A push to `main` **is a release**. `.github/workflows/firmware.yml` builds the product image (`SERIAL_DEBUG` 0), checks `THIRD_PARTY.json` against `sketch.yaml`, and uploads the four installer parts to the console (`POST <console>/api/firmware/round`, where `<console>` is the `CONSOLE_UPLOAD_URL` repository variable, `https://hue.tineira.com` when unset) with this version's `CHANGELOG.md` entry as release notes and `THIRD_PARTY.json` as credits. The console's USB installer then offers that build to every Round plugged in over USB. A missing token (on this repo) or notes, a credits mismatch, or an upload error fails the run. The workflow also keeps the `usb-installer` GitHub Release as a download link. Pushes that change only docs (`*.md`, `docs/`) or the enclosure files (`hardware/`) do not run it, except `CHANGELOG.md`, which re-sends the notes. To skip any other push, put `[skip ci]` in its commit message.

- `FIRMWARE_VERSION` in `hue-round-switch.ino` is the version the console shows. Bump it for any change a board should pick up, and add a `### X.Y.Z — YYYY-MM-DD` entry at the top of this repo's `CHANGELOG.md` in the same commit (not the console's `docs/changelog.md`). A push without a bump re-sends the notes only (`409 version_exists` warning).
- [`THIRD_PARTY.json`](THIRD_PARTY.json) credits the core, ESP-IDF and every library linked into the image; the console shows it on `/credits`. `scripts/check-credits.py` fails the pull request check and the release run if the core or any library pinned in `sketch.yaml` is missing from it or has a different version. Update it in the same commit as any core or library bump.
- Image layout and offsets: [`docs/firmware-artifacts.md`](docs/firmware-artifacts.md).
- The pipeline needs the `FIRMWARE_UPLOAD_TOKEN` secret in this repo. Setup, rotation and troubleshooting: the console repo's `README.md`, "Firmware release pipeline".

### Building from a fork

A fork builds the same image and can upload it to its own console (see the self-hosting guide, `docs/self-hosting.md` in the console repo):

1. Pick a long random value and set it as `FIRMWARE_UPLOAD_TOKEN` in your console's environment.
2. In your fork, under **Settings → Secrets and variables → Actions**, add the repository **variable** `CONSOLE_UPLOAD_URL` with your console's origin (for example `https://hue.example.org`, no trailing path) and the repository **secret** `FIRMWARE_UPLOAD_TOKEN` with the same value.
3. Push to `main` (or run `firmware-binaries` by hand). The release waits in your console's `/admin` until you make it current.

Without the secret, a fork's run still builds the image, checks the credits and keeps the `usb-installer` release, and skips the upload with a notice. On `tineira/hue-round-switch` a missing secret fails the run.

## Safety

The Round is a low-voltage build: it runs on USB-C or a 3.7 V single-cell LiPo. A LiPo can swell, burn or catch fire if it is punctured, short-circuited, plugged in the wrong way round or charged when damaged: check the polarity against the board's + and − marks, use a cell with a protection circuit, and do not use a swollen or damaged cell. Never connect any of its pins to anything that is or was on mains. Soldering and USB power can still cause burns or damage. Status: built by the maintainer, one installation. The design and firmware are provided as is, without warranty, as the license says. Read the [Safety notice](https://hue.tineira.com/safety) before you build.

## Contributing

See [`CONTRIBUTING.md`](CONTRIBUTING.md). Bugs and ideas go in GitHub issues.

Open work: GitHub issues.

## Sponsor

The console and the switch firmwares are free and stay that way. If they are useful
to you, you can [sponsor the project on GitHub](https://github.com/sponsors/tineira).
Sponsorship helps pay for development and does not unlock anything.

## License

Copyright (c) 2026 Tomas Neira and contributors. [MIT](LICENSE), except the
enclosure designs in `hardware/` (meshes, slicer project, G-code, viewer and previews),
which are [CERN-OHL-P-2.0](hardware/LICENSE). Their generator scripts (`*.py`) are software
and stay MIT.

The image also links open-source components under their own licenses, listed in
[`THIRD_PARTY.json`](THIRD_PARTY.json). The Arduino-ESP32 core is LGPL-2.1-or-later:
because this firmware's source is public, you can rebuild it against a modified core. The core
it builds on ([tineira/esp32-arduino-pm](https://github.com/tineira/esp32-arduino-pm)) is itself
such a rebuild, and its scripts are public too.

The console this firmware talks to, [`hue-switch-console`](https://github.com/tineira/hue-switch-console),
is AGPL-3.0; it also holds the device contract (`docs/device-api.md`).

Not affiliated with or endorsed by Signify. Philips Hue is a trademark of Signify.
