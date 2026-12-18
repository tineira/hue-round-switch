#pragma once

// Battery life on the wall (TIN-1774, 0.14.0 TIN-1797): which power saving applies on this loop
// pass, and the power management locks that carry it out. Pure (no hardware calls), so the host
// tests check every condition; power.h fills PowerIn from the firmware's state and carries out
// powerPmPlan(powerDecide(in)).
//
// The core (3.3.12-pm1) has power management and tickless idle: the IDF light-sleeps by itself
// whenever every task is blocked and no task holds a lock (pm_lock.h). The levers:
// - Wi-Fi modem sleep (MIN_MODEM): the radio wakes for each DTIM beacon. Only while the screen is
//   dark, so a person at the switch never waits for a beacon. It is also what lets the chip
//   light-sleep between beacons while it stays on the network.
// - The CPU at kPowerPmMinMhz while dark and every task waits (the loop gives up its full speed
//   lock; the IDF itself holds full speed on a core while any task runs there).
// - Light sleep: the loop gives up its no-sleep lock and blocks for up to kPowerPmWaitMs. Only
//   on battery, dark, on a network that is up and not changing, with nothing in flight.
// - A USB listen window (powerPmUsbListen): light sleep turns the USB port off (its pull-up), so a
//   computer plugged into a sleeping switch never sees it. Every kPowerUsbListenEveryMs the loop
//   stays awake for kPowerUsbListenMs, long enough for a computer to see the port and start
//   sending frames; from then on the USB host counts and nothing sleeps.
// On USB (a computer is connected) and without a battery: none of it, as before 0.13.0.

#include <stdint.h>

struct PowerIn {
  bool usbHost;      // a USB host seen in the last few seconds (debounced)
  bool battery;      // the battery pin reads a cell (not "no battery")
  bool screenDark;   // backlight off (asleep after the timeout, or a quiet boot)
  bool quietBoot;    // the screen is dark because of a quiet boot
  bool wifiUp;       // associated with an IP
  bool wifiJoining;  // the join state machine joins or scans (backup rotation included)
  bool usbWifiBusy;  // Improv scans or joins
  bool updating;     // an update over Wi-Fi (its screen, download or restart)
  bool otaWaiting;   // the running image waits for its confirmation
  bool touch;        // a finger on the glass, the touch INT low, or a gesture in flight
  bool consoleBusy;  // a console call in flight or queued
  bool hueBusy;      // the Hue worker runs, has a job queued, or sets up or pairs the link
  bool battEmpty;    // "Charge battery" comes next
};

enum PowerWait : uint8_t {
  POWER_WAIT_NONE = 0,  // the loop runs at once again
  POWER_WAIT_LOOP,      // the loop task waits kPowerLoopWaitMs (the CPU idles, no light sleep)
  POWER_WAIT_SLEEP,     // the loop blocks up to kPowerPmWaitMs and the chip may light-sleep
};

struct PowerOut {
  bool onBattery;
  bool modemSleep;  // Wi-Fi MIN_MODEM (else NONE)
  bool slowCpu;     // kPowerPmMinMhz allowed (else full speed held)
  PowerWait wait;
};

static const uint32_t kPowerLoopWaitMs = 20;   // the loop's wait while dark and busy
static const uint32_t kPowerUsbHoldMs = 3000;  // a USB host counts this long after its last frame
static const uint32_t kPowerCpuFullMhz = 240;
static const uint32_t kPowerPmMaxMhz = kPowerCpuFullMhz;  // as the lit screen ran in 0.13.0
static const uint32_t kPowerPmMinMhz = 40;                // the XTAL, undivided (the PM accepts down to 10)
static const uint32_t kPowerPmWaitMs = 1000;              // the loop's longest block while it may sleep
// USB 2.0: a host waits at least 100 ms after it sees a device (attach debounce), then resets the
// port (10-50 ms) and starts sending frames. 500 ms leaves room for a slow host. Cost: about
// 2.5% of the time awake without sleep (about 0.5 mA at about 20 mA awake and idle).
static const uint32_t kPowerUsbListenEveryMs = 20000;
static const uint32_t kPowerUsbListenMs = 500;

inline PowerOut powerDecide(const PowerIn &in) {
  PowerOut o = {false, false, false, POWER_WAIT_NONE};
  o.onBattery = in.battery && !in.usbHost;
  if (!o.onBattery || !in.screenDark) {
    return o;
  }
  // The radio is needed in full while it joins, scans, takes an Improv network or downloads.
  const bool radioOwned = in.wifiJoining || in.usbWifiBusy || in.updating;
  o.modemSleep = in.wifiUp && !radioOwned;
  // Full speed while the radio is owned (a join, the backup rotation, Improv, an update) and
  // while a finger is on the glass.
  o.slowCpu = !radioOwned && !in.touch;
  if (in.touch || in.usbWifiBusy || in.updating) {
    return o;
  }
  o.wait = POWER_WAIT_LOOP;
  // Light sleep stops every task that is not holding a lock: only with nothing in flight, on a
  // network that is up and not changing, and never in the way of an update's confirmation or
  // "Charge battery".
  if (!in.quietBoot && in.wifiUp && !in.wifiJoining && !in.consoleBusy && !in.hueBusy && !in.otaWaiting &&
      !in.battEmpty) {
    o.wait = POWER_WAIT_SLEEP;
  }
  return o;
}

// The loop's two locks for the pass's decision (power.h holds them until the next pass):
// - cpuMax (ESP_PM_CPU_FREQ_MAX): the loop needs full speed (screen lit, touch, USB, a join,
//   an update, Improv). Released: the CPU runs at kPowerPmMinMhz while awake.
// - awake (ESP_PM_NO_LIGHT_SLEEP): the loop forbids light sleep (anything but POWER_WAIT_SLEEP).
// - waitMs: how the loop task waits at the end of the pass. In POWER_WAIT_SLEEP it blocks up to
//   kPowerPmWaitMs (a touch wakes it at once), so the chip can sleep the whole time.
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

// The USB listen window over a plan that may sleep (p.awake false): inside the window the loop
// holds its no-sleep lock and polls every kPowerLoopWaitMs; outside it, the block ends at the next
// window. nowMs: millis(), which keeps time across light sleep (tickless idle). A plan that holds
// the awake lock already is returned as it is.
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

// Debug readout (SERIAL_DEBUG 1): % of the time on battery spent in light sleep. -1: not on
// battery yet.
inline int powerPmSleepPct(uint64_t sleptUs, uint64_t onBatteryUs) {
  if (onBatteryUs == 0) {
    return -1;
  }
  const uint64_t pct = sleptUs * 100ULL / onBatteryUs;
  return pct > 100 ? 100 : static_cast<int>(pct);
}

// Debug readout on Ready (SERIAL_DEBUG 1): Wi-Fi drops since boot (connected, then down; a roam,
// a driver restart or an access point reboot counts too) and the % of the time since the switch
// went on battery spent in light sleep. Written by the loop.
inline int gPowerDbgWifiDrops = 0;
inline int gPowerDbgSleepPct = 0;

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

// Debug readout: the draw estimated from the battery level's fall while on battery. capMah the
// cell. -1: not enough data yet (under 10 minutes, or the level did not move).
inline int powerEstMa(int startPct, int nowPct, uint32_t elapsedMs, int capMah) {
  if (elapsedMs < 10UL * 60UL * 1000UL || startPct < 0 || nowPct < 0 || nowPct > startPct) {
    return -1;
  }
  const uint64_t dropPctMs = static_cast<uint64_t>(startPct - nowPct) * 3600000ULL;
  // mA = (pct dropped / 100) * capMah / hours
  return static_cast<int>(dropPctMs * static_cast<uint64_t>(capMah) / (100ULL * elapsedMs));
}
