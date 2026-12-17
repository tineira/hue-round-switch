#pragma once

// Battery life on the wall (TIN-1774 phase 1): which power saving applies on this loop pass.
// Pure (no hardware calls), so the host tests check every condition; power.h fills PowerIn from
// the firmware's state and carries out PowerOut.
//
// Core 3.3.12 is built without power management (no CONFIG_PM_ENABLE, no tickless idle), so the
// chip never light-sleeps on its own. The levers that work without a core rebuild:
// - Wi-Fi modem sleep (MIN_MODEM): the radio wakes for each DTIM beacon. Only while the screen is
//   dark, so a person at the switch never waits for a beacon.
// - The loop waits instead of spinning while the screen is dark (core 1 otherwise runs flat out).
// - CPU at 80 MHz while the screen is dark.
// - Manual light sleep in slices of up to 1 s, behind POWER_LIGHT_SLEEP (off in the product build
//   until a board test shows that Wi-Fi survives it).
// On USB (a computer is connected) and without a battery: none of it, as before.

#include <stdint.h>

struct PowerIn {
  bool usbHost;          // a USB host seen in the last few seconds (debounced)
  bool battery;          // the battery pin reads a cell (not "no battery")
  bool forceBattery;     // POWER_ON_USB build: save power on USB too (to measure with logs)
  bool screenDark;       // backlight off (asleep after the timeout, or a quiet boot)
  bool quietBoot;        // the screen is dark because of a quiet boot
  bool wifiUp;           // associated with an IP
  bool wifiJoining;      // the join state machine joins or scans
  bool usbWifiBusy;      // Improv scans or joins
  bool updating;         // an update over Wi-Fi (its screen, download or restart)
  bool otaWaiting;       // the running image waits for its confirmation
  bool touch;            // a finger on the glass, the touch INT low, or a gesture in flight
  bool consoleBusy;      // a console call in flight or queued
  uint8_t hueBits;       // what keeps the Hue worker busy (POWER_HUE_*), 0 when idle
  uint32_t hueDueInMs;   // ms until the Hue link's next probe (1 if due now); 0: no deadline
  bool battEmpty;        // "Charge battery" comes next
  bool lightSleepBuilt;  // POWER_LIGHT_SLEEP
  bool modemOnly;        // POWER_MODEM_ONLY: a measuring build with Wi-Fi power saving alone
};

// The Hue worker's parts that keep light sleep off (hue_job.h hueJobBusyBits). Each is read
// separately so the debug readout can say which one held the switch awake.
enum : uint8_t {
  POWER_HUE_PASS = 1,    // inside a pass (a request, a link step, a snapshot)
  POWER_HUE_QUEUED = 2,  // a user or refresh job queued, or a user job running
  POWER_HUE_SNAP = 4,    // a register snapshot asked for and not built yet
  POWER_HUE_LINK = 8,    // the link is in setup or pairing (an unreachable Bridge's probe is a
                         // deadline instead: hueDueInMs)
};

enum PowerWait : uint8_t {
  POWER_WAIT_NONE = 0,  // the loop runs at once again
  POWER_WAIT_LOOP,      // the loop task waits kPowerLoopWaitMs (the CPU idles)
  POWER_WAIT_SLEEP,     // manual light sleep, up to kPowerSliceMs
};

struct PowerOut {
  bool onBattery;
  bool modemSleep;  // Wi-Fi MIN_MODEM (else NONE)
  bool slowCpu;     // 80 MHz (else 240 MHz)
  PowerWait wait;
  uint32_t sliceMs;  // POWER_WAIT_SLEEP: the longest slice (kPowerSliceMs, or less to a deadline)
};

static const uint32_t kPowerLoopWaitMs = 20;    // the loop's wait while dark
static const uint32_t kPowerSliceMs = 1000;     // one light sleep, at most (beacon timeout is 6 s)
static const uint32_t kPowerMinSliceMs = 50;    // a deadline nearer than this: wait, don't sleep
static const uint32_t kPowerUsbHoldMs = 3000;   // a USB host counts this long after its last frame
static const uint32_t kPowerCpuSlowMhz = 80;    // lowest that keeps Wi-Fi and the 80 MHz APB
static const uint32_t kPowerCpuFullMhz = 240;

inline PowerOut powerDecide(const PowerIn &in) {
  PowerOut o = {false, false, false, POWER_WAIT_NONE, 0};
  o.onBattery = in.battery && (!in.usbHost || in.forceBattery);
  if (!o.onBattery || !in.screenDark) {
    return o;
  }
  // The radio is needed in full while it joins, scans, takes an Improv network or downloads.
  const bool radioOwned = in.wifiJoining || in.usbWifiBusy || in.updating;
  o.modemSleep = in.wifiUp && !radioOwned;
  if (in.modemOnly) {
    return o;  // the measuring level "modem sleep only": full CPU, no wait, no light sleep
  }
  o.slowCpu = !in.updating && !in.usbWifiBusy && !in.touch;
  if (in.touch || in.usbWifiBusy || in.updating) {
    return o;
  }
  o.wait = POWER_WAIT_LOOP;
  // Light sleep stops every task for the slice: only with nothing in flight, on a network that
  // is up and not changing, and never in the way of an update's confirmation or "Charge battery".
  // A Bridge probe that is due soon (an unreachable Bridge) holds it too; a later one only
  // shortens the slice, so the switch wakes in time for it (TIN-1792).
  const bool hueDueSoon = in.hueDueInMs != 0 && in.hueDueInMs < kPowerMinSliceMs;
  if (in.lightSleepBuilt && !in.quietBoot && in.wifiUp && !in.wifiJoining && !in.consoleBusy && in.hueBits == 0 &&
      !hueDueSoon && !in.otaWaiting && !in.battEmpty) {
    o.wait = POWER_WAIT_SLEEP;
    o.sliceMs = (in.hueDueInMs != 0 && in.hueDueInMs < kPowerSliceMs) ? in.hueDueInMs : kPowerSliceMs;
  }
  return o;
}

// ---------------------------------------------------------------- awake windows (TIN-1792)
// After each slice the chip stays awake a while before the next one, so the tasks that the slice
// froze catch up: the Wi-Fi driver hears a beacon, IDLE0 runs (task watchdog), a computer on USB
// can see the port. How long depends on what woke it:
// - the timer: kPowerAwakeMs, at least one beacon interval (102.4 ms) with room to spare, so a
//   beacon is heard even if the Wi-Fi MAC never wakes the chip on its own;
// - the Wi-Fi MAC: kPowerAwakeWifiMs, the driver's own active time after traffic in modem sleep
//   (CONFIG_ESP_WIFI_SLP_DEFAULT_MIN_ACTIVE_TIME 50 ms, core 3.3.12 sdkconfig). It was 1.5 s, which
//   capped light sleep at a few % if the MAC wakes the chip at every DTIM beacon;
// - a touch: kPowerAwakeLongMs (a person is there; the screen wakes anyway);
// - a refused sleep or another cause: kPowerAwakeWifiMs, then it tries again;
// - and kPowerAwakeLongMs once every kPowerLongEveryMs whatever the cause (it was every 10th
//   slice), for a computer plugged in while the screen is dark.
enum PowerWake : uint8_t {
  POWER_WAKE_TIMER = 0,
  POWER_WAKE_TOUCH,
  POWER_WAKE_WIFI,
  POWER_WAKE_OTHER,
  POWER_WAKE_REFUSED,  // esp_light_sleep_start() did not sleep
};

static const uint32_t kPowerAwakeMs = 200;
static const uint32_t kPowerAwakeWifiMs = 50;
static const uint32_t kPowerAwakeLongMs = 1500;  // battery.h's kBattHostWaitMs
static const uint32_t kPowerLongEveryMs = 30000;

struct PowerAwake {
  uint32_t ms;
  uint8_t win;  // PowerWin, defined below
};

// *lastLongMs: when the last long window began (0: never). Updated when this one is long.
inline PowerAwake powerAwakeAfter(PowerWake wake, uint32_t nowMs, uint32_t *lastLongMs);


// ---------------------------------------------------------------- debug readout (TIN-1792)
// Why a loop pass, dark on battery, did not light-sleep: the first gate that held, in
// powerDecide's order, then the awake window after a slice. The debug build adds each pass's time
// to its reason, so the readout says where the dark time went. Codes are two letters (Ready, log).

enum PowerWin : uint8_t {
  POWER_WIN_NONE = 0,
  POWER_WIN_SLICE,  // the short window after a slice that ended on its timer
  POWER_WIN_EVERY,  // the long window that comes round now and then (IDLE0, a computer's USB)
  POWER_WIN_WIFI,   // after the Wi-Fi MAC woke the chip
  POWER_WIN_TOUCH,  // after the touch INT woke the chip
  POWER_WIN_OTHER,  // after another wake, or a sleep the chip refused
};

enum PowerWhy : uint8_t {
  POWER_WHY_SLEPT = 0,   // "sl" in light sleep
  POWER_WHY_MODEM_ONLY,  // "mo" a POWER_MODEM_ONLY build (no wait, no light sleep)
  POWER_WHY_TOUCH,       // "tc" a finger, the touch INT low, or a gesture in flight
  POWER_WHY_USB_WIFI,    // "ub" Improv scans or joins
  POWER_WHY_UPDATING,    // "up" an update over Wi-Fi
  POWER_WHY_NOT_BUILT,   // "nb" POWER_LIGHT_SLEEP 0 (the loop only waits)
  POWER_WHY_QUIET,       // "qb" a quiet boot keeps the screen dark
  POWER_WHY_WIFI_DOWN,   // "wd" no network
  POWER_WHY_JOINING,     // "jn" the join state machine joins or scans
  POWER_WHY_CONSOLE,     // "cn" a console call in flight or queued
  POWER_WHY_HUE_PASS,    // "hp" the Hue worker inside a pass
  POWER_WHY_HUE_QUEUED,  // "hq" a Hue job queued or a user job running
  POWER_WHY_HUE_SNAP,    // "hs" a register snapshot pending
  POWER_WHY_HUE_LINK,    // "hl" the Hue link not READY
  POWER_WHY_HUE_DUE,     // "hd" the Hue link's next probe is due within a slice's minimum
  POWER_WHY_OTA_WAIT,    // "ot" the running image waits for its confirmation
  POWER_WHY_EMPTY,       // "be" "Charge battery" comes next
  POWER_WHY_WIN_SLICE,   // "aw" awake window after a timer slice
  POWER_WHY_WIN_EVERY,   // "al" the long window that comes round
  POWER_WHY_WIN_WIFI,    // "ww" awake window after a Wi-Fi wake
  POWER_WHY_WIN_TOUCH,   // "wt" awake window after a touch wake
  POWER_WHY_WIN_OTHER,   // "wo" awake window after another wake or a refused sleep
  POWER_WHY_REFUSED,     // "rf" esp_light_sleep_start() did not sleep
  POWER_WHY_LOOP,        // "lp" the loop pass itself, before a slice
  POWER_WHY_COUNT
};

static const char *const kPowerWhyCode[POWER_WHY_COUNT] = {
    "sl", "mo", "tc", "ub", "up", "nb", "qb", "wd", "jn", "cn", "hp", "hq",
    "hs", "hl", "hd", "ot", "be", "aw", "al", "ww", "wt", "wo", "rf", "lp"};

inline PowerAwake powerAwakeAfter(PowerWake wake, uint32_t nowMs, uint32_t *lastLongMs) {
  const bool due = *lastLongMs == 0 || nowMs - *lastLongMs >= kPowerLongEveryMs;
  if (wake == POWER_WAKE_TOUCH || due) {
    *lastLongMs = nowMs ? nowMs : 1;
    return {kPowerAwakeLongMs, static_cast<uint8_t>(wake == POWER_WAKE_TOUCH ? POWER_WIN_TOUCH : POWER_WIN_EVERY)};
  }
  switch (wake) {
    case POWER_WAKE_TIMER:
      return {kPowerAwakeMs, POWER_WIN_SLICE};
    case POWER_WAKE_WIFI:
      return {kPowerAwakeWifiMs, POWER_WIN_WIFI};
    default:
      return {kPowerAwakeWifiMs, POWER_WIN_OTHER};
  }
}

inline PowerWhy powerWhyWin(PowerWin w) {
  switch (w) {
    case POWER_WIN_SLICE:
      return POWER_WHY_WIN_SLICE;
    case POWER_WIN_EVERY:
      return POWER_WHY_WIN_EVERY;
    case POWER_WIN_WIFI:
      return POWER_WHY_WIN_WIFI;
    case POWER_WIN_TOUCH:
      return POWER_WHY_WIN_TOUCH;
    default:
      return POWER_WHY_WIN_OTHER;
  }
}

// For a pass dark on battery: why it did not light-sleep, or POWER_WHY_SLEPT when powerDecide
// chose light sleep and no awake window held it. The order is powerDecide's, so the reason given
// is a gate that really held. win: the awake window still running (POWER_WIN_NONE if none).
inline PowerWhy powerWhy(const PowerIn &in, PowerWin win) {
  if (in.modemOnly) return POWER_WHY_MODEM_ONLY;
  if (in.touch) return POWER_WHY_TOUCH;
  if (in.usbWifiBusy) return POWER_WHY_USB_WIFI;
  if (in.updating) return POWER_WHY_UPDATING;
  if (!in.lightSleepBuilt) return POWER_WHY_NOT_BUILT;
  if (in.quietBoot) return POWER_WHY_QUIET;
  if (!in.wifiUp) return POWER_WHY_WIFI_DOWN;
  if (in.wifiJoining) return POWER_WHY_JOINING;
  if (in.consoleBusy) return POWER_WHY_CONSOLE;
  if (in.hueBits & POWER_HUE_PASS) return POWER_WHY_HUE_PASS;
  if (in.hueBits & POWER_HUE_QUEUED) return POWER_WHY_HUE_QUEUED;
  if (in.hueBits & POWER_HUE_SNAP) return POWER_WHY_HUE_SNAP;
  if (in.hueBits & POWER_HUE_LINK) return POWER_WHY_HUE_LINK;
  if (in.hueDueInMs != 0 && in.hueDueInMs < kPowerMinSliceMs) return POWER_WHY_HUE_DUE;
  if (in.otaWaiting) return POWER_WHY_OTA_WAIT;
  if (in.battEmpty) return POWER_WHY_EMPTY;
  if (win != POWER_WIN_NONE) return powerWhyWin(win);
  return POWER_WHY_SLEPT;
}

// Time per reason, dark on battery. add: one pass's time, split into the part spent asleep and
// the rest (the pass's own reason; a pass that slept gives its rest to POWER_WHY_LOOP).
struct PowerWhyTimes {
  uint64_t us[POWER_WHY_COUNT];
};

inline void powerWhyAdd(PowerWhyTimes *t, PowerWhy why, uint64_t passUs, uint64_t sleptUs) {
  if (sleptUs > passUs) {
    sleptUs = passUs;
  }
  t->us[POWER_WHY_SLEPT] += sleptUs;
  const PowerWhy rest = (why == POWER_WHY_SLEPT || sleptUs > 0) ? POWER_WHY_LOOP : why;
  t->us[rest] += passUs - sleptUs;
}

inline uint64_t powerWhyTotal(const PowerWhyTimes &t) {
  uint64_t sum = 0;
  for (int i = 0; i < POWER_WHY_COUNT; i++) {
    sum += t.us[i];
  }
  return sum;
}

inline int powerWhyPct(const PowerWhyTimes &t, int why) {
  const uint64_t total = powerWhyTotal(t);
  return total ? static_cast<int>(t.us[why] * 100ULL / total) : 0;
}

// The reasons other than sleep, largest first: out[0..n) (fewer if fewer have any time).
inline int powerWhyTop(const PowerWhyTimes &t, PowerWhy *out, int n) {
  int got = 0;
  bool used[POWER_WHY_COUNT] = {};
  used[POWER_WHY_SLEPT] = true;
  while (got < n) {
    int best = -1;
    for (int i = 0; i < POWER_WHY_COUNT; i++) {
      if (!used[i] && t.us[i] > 0 && (best < 0 || t.us[i] > t.us[best])) {
        best = i;
      }
    }
    if (best < 0) {
      break;
    }
    used[best] = true;
    out[got++] = static_cast<PowerWhy>(best);
  }
  return got;
}

// Debug readout on Ready (SERIAL_DEBUG 1): Wi-Fi drops since boot (connected, then down; a roam,
// a driver restart or an access point reboot counts too) and, in POWER_LIGHT_SLEEP builds, the
// share of the dark time on battery spent in light sleep, and the two reasons that held it awake
// most, with their shares (since the switch went on battery). Written by the loop once a minute.
inline int gPowerDbgWifiDrops = 0;
inline int gPowerDbgSleepPct = 0;
inline uint8_t gPowerDbgTopWhy[2] = {POWER_WHY_COUNT, POWER_WHY_COUNT};  // COUNT: none
inline int gPowerDbgTopPct[2] = {0, 0};

// A USB host is "seen" while frames arrive, and for kPowerUsbHoldMs after (the core's check reads
// the start-of-frame counter and can miss one now and then).
struct PowerUsbSeen {
  bool ever;
  uint32_t lastMs;
};

inline bool powerUsbHost(PowerUsbSeen *s, bool pluggedNow, uint32_t nowMs) {
  if (pluggedNow) {
    s->ever = true;
    s->lastMs = nowMs;
    return true;
  }
  return s->ever && nowMs - s->lastMs < kPowerUsbHoldMs;
}

// Debug readout: the draw estimated from the battery level's fall while on battery. pctPerHour10
// is tenths of a percent per hour; capMah the cell. -1: not enough data yet (under 10 minutes, or
// the level did not move).
inline int powerEstMa(int startPct, int nowPct, uint32_t elapsedMs, int capMah) {
  if (elapsedMs < 10UL * 60UL * 1000UL || startPct < 0 || nowPct < 0 || nowPct > startPct) {
    return -1;
  }
  const uint64_t dropPctMs = static_cast<uint64_t>(startPct - nowPct) * 3600000ULL;
  // mA = (pct dropped / 100) * capMah / hours
  return static_cast<int>(dropPctMs * static_cast<uint64_t>(capMah) / (100ULL * elapsedMs));
}
