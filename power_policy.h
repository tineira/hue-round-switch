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
  bool hueBusy;          // the Hue worker runs, has a job queued, or waits for a link deadline
  bool battEmpty;        // "Charge battery" comes next
  bool lightSleepBuilt;  // POWER_LIGHT_SLEEP
  bool modemOnly;        // POWER_MODEM_ONLY: a measuring build with Wi-Fi power saving alone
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
};

static const uint32_t kPowerLoopWaitMs = 20;    // the loop's wait while dark
static const uint32_t kPowerSliceMs = 1000;     // one light sleep, at most (beacon timeout is 6 s)
static const uint32_t kPowerUsbHoldMs = 3000;   // a USB host counts this long after its last frame
static const uint32_t kPowerCpuSlowMhz = 80;    // lowest that keeps Wi-Fi and the 80 MHz APB
static const uint32_t kPowerCpuFullMhz = 240;

inline PowerOut powerDecide(const PowerIn &in) {
  PowerOut o = {false, false, false, POWER_WAIT_NONE};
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
  if (in.lightSleepBuilt && !in.quietBoot && in.wifiUp && !in.wifiJoining && !in.consoleBusy && !in.hueBusy &&
      !in.otaWaiting && !in.battEmpty) {
    o.wait = POWER_WAIT_SLEEP;
  }
  return o;
}

// PM core spike (TIN-1793, POWER_PM 1): the same decision, carried out with power management
// locks instead of setCpuFrequencyMhz() and manual slices. The IDF light-sleeps by itself when
// every task is blocked and no lock is held.
// - cpuMax (ESP_PM_CPU_FREQ_MAX): the loop needs full speed (screen lit, touch, USB, an update,
//   Improv). Released: the CPU runs at kPowerPmMinMhz when awake.
// - awake (ESP_PM_NO_LIGHT_SLEEP): the loop forbids light sleep (anything but POWER_WAIT_SLEEP).
// - waitMs: how the loop task waits at the end of the pass. In POWER_WAIT_SLEEP it blocks up to
//   kPowerPmWaitMs (a touch wakes it at once), so the chip can sleep the whole time.
static const uint32_t kPowerPmMaxMhz = 240;   // as the lit screen runs today
static const uint32_t kPowerPmMinMhz = 40;    // the XTAL, undivided (the PM accepts down to 10)
static const uint32_t kPowerPmWaitMs = 1000;  // the loop's longest block while it may sleep

struct PowerPmPlan {
  bool cpuMax;
  bool awake;
  uint32_t waitMs;  // 0: no wait
  bool touchWake;   // arm the touch INT as a wake source and an interrupt for the wait
};

inline PowerPmPlan powerPmPlan(const PowerOut &o) {
  PowerPmPlan p = {true, true, 0, false};
  p.cpuMax = !o.slowCpu;
  switch (o.wait) {
    case POWER_WAIT_NONE:
      break;
    case POWER_WAIT_LOOP:
      p.waitMs = kPowerLoopWaitMs;
      break;
    case POWER_WAIT_SLEEP:
      p.cpuMax = false;
      p.awake = false;
      p.waitMs = kPowerPmWaitMs;
      p.touchWake = true;
      break;
  }
  return p;
}

// USB listen window (POWER_PM builds; as hue-round-switch#40, TIN-1797): light sleep turns the USB
// port off, so a computer plugged into a sleeping switch never sees it. Every
// kPowerUsbListenEveryMs the loop stays awake for kPowerUsbListenMs, long enough for a host to see
// the port (attach debounce 100 ms, then a reset) and start sending frames; from then on the USB
// host counts. Cost: about 2.5% of the time awake.
static const uint32_t kPowerUsbListenEveryMs = 20000;
static const uint32_t kPowerUsbListenMs = 500;

// The window over a plan that may sleep (p.awake false): inside the window the loop holds its
// no-sleep lock and polls every kPowerLoopWaitMs; outside it, the block ends at the next window.
// nowMs: millis(), read right before the block. A plan that holds the awake lock is returned as is.
inline PowerPmPlan powerPmUsbListen(PowerPmPlan p, uint32_t nowMs) {
  if (p.awake) {
    return p;
  }
  const uint32_t phase = nowMs % kPowerUsbListenEveryMs;
  if (phase < kPowerUsbListenMs) {
    p.awake = true;
    p.waitMs = kPowerLoopWaitMs;
    p.touchWake = false;
    return p;
  }
  const uint32_t untilNext = kPowerUsbListenEveryMs - phase;
  if (untilNext < p.waitMs) {
    p.waitMs = untilNext;
  }
  return p;
}

// Debug readout (POWER_PM builds): % of the time on battery spent in light sleep. -1: not on
// battery yet.
inline int powerPmSleepPct(uint64_t sleptUs, uint64_t onBatteryUs) {
  if (onBatteryUs == 0) {
    return -1;
  }
  const uint64_t pct = sleptUs * 100ULL / onBatteryUs;
  return pct > 100 ? 100 : static_cast<int>(pct);
}

// Debug readout on Ready (SERIAL_DEBUG 1): Wi-Fi drops since boot (connected, then down; a roam,
// a driver restart or an access point reboot counts too) and, in POWER_LIGHT_SLEEP builds, the
// share of the last minute spent in light sleep. Written by the loop.
inline int gPowerDbgWifiDrops = 0;
inline int gPowerDbgSleepPct = 0;
// TIN-1798 (POWER_PM debug builds): light sleeps per minute since the switch went on battery (-1:
// not on battery, or under a minute), and the access point's DTIM period and beacon interval in
// TU from one of its beacons (0: not read yet; wifi_beacon.h).
inline int gPowerDbgWakesPerMin = -1;
// Average light sleep in ms since the battery run started (the Ready line's " a", TIN-1798);
// -1 before any sleep.
inline int gPowerDbgAvgSleepMs = -1;
inline int gPowerDbgDtim = 0;
inline int gPowerDbgBeaconTu = 0;
// The last console poll (console job, read by the loop's serial line): millis() at its end (0:
// none yet), how long the GET took, its HTTP code.
inline volatile uint32_t gPowerDbgPollEndMs = 0;
inline volatile uint32_t gPowerDbgPollRttMs = 0;
inline volatile int gPowerDbgPollCode = 0;

// Light sleeps per minute over onBatteryUs. -1: under a minute.
inline int powerPmWakesPerMin(uint32_t sleeps, uint64_t onBatteryUs) {
  if (onBatteryUs < 60000000ULL) {
    return -1;
  }
  return static_cast<int>(static_cast<uint64_t>(sleeps) * 60000000ULL / onBatteryUs);
}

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
