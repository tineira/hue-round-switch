// Host tests for the power policy (power_policy.h, TIN-1774; 0.14.0 TIN-1797): when Wi-Fi modem
// sleep, the slow CPU, the loop wait and light sleep apply, the power management locks that carry
// them out, the USB host debounce, the sleep share and the draw estimate. Plain C++, see run.sh.

#include <stdio.h>
#include <string.h>

#include "power_policy.h"

static int gFailures = 0;
static int gChecks = 0;

#define CHECK(cond)                                                            \
  do {                                                                         \
    gChecks++;                                                                 \
    if (!(cond)) {                                                             \
      gFailures++;                                                             \
      fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
    }                                                                          \
  } while (0)

#define CHECK_EQ(got, want)                                                                         \
  do {                                                                                              \
    gChecks++;                                                                                      \
    const long g_ = (long)(got);                                                                    \
    const long w_ = (long)(want);                                                                   \
    if (g_ != w_) {                                                                                 \
      gFailures++;                                                                                  \
      fprintf(stderr, "%s:%d: %s\n  got:  %ld\n  want: %ld\n", __FILE__, __LINE__, #got, g_, w_); \
    }                                                                                               \
  } while (0)

// On battery, screen dark, on a network, nothing in flight: everything applies.
static PowerIn idleOnBattery() {
  PowerIn in;
  memset(&in, 0, sizeof(in));
  in.battery = true;
  in.screenDark = true;
  in.wifiUp = true;
  return in;
}

static void testIdle() {
  const PowerOut o = powerDecide(idleOnBattery());
  CHECK(o.onBattery);
  CHECK(o.modemSleep);
  CHECK(o.slowCpu);
  CHECK_EQ(o.wait, POWER_WAIT_SLEEP);
}

static void testUsbAndNoBattery() {
  PowerIn in = idleOnBattery();
  in.usbHost = true;
  PowerOut o = powerDecide(in);
  CHECK(!o.onBattery);
  CHECK(!o.modemSleep);
  CHECK(!o.slowCpu);
  CHECK_EQ(o.wait, POWER_WAIT_NONE);
  in = idleOnBattery();
  in.battery = false;  // slide switch off: USB power only
  o = powerDecide(in);
  CHECK(!o.onBattery);
  CHECK(!o.modemSleep);
  CHECK_EQ(o.wait, POWER_WAIT_NONE);
}

static void testScreenAwake() {
  PowerIn in = idleOnBattery();
  in.screenDark = false;
  const PowerOut o = powerDecide(in);
  CHECK(o.onBattery);
  CHECK(!o.modemSleep);  // a person at the switch never waits for a beacon
  CHECK(!o.slowCpu);
  CHECK_EQ(o.wait, POWER_WAIT_NONE);
}

static void testRadioOwned() {
  const char *names[] = {"joining", "usb", "updating"};
  for (int k = 0; k < 3; k++) {
    PowerIn in = idleOnBattery();
    if (k == 0) in.wifiJoining = true;
    if (k == 1) in.usbWifiBusy = true;
    if (k == 2) in.updating = true;
    const PowerOut o = powerDecide(in);
    if (o.modemSleep || o.wait == POWER_WAIT_SLEEP) {
      fprintf(stderr, "radio owned by %s: no power save expected\n", names[k]);
    }
    CHECK(!o.modemSleep);
    CHECK(o.wait != POWER_WAIT_SLEEP);
  }
  // A join (or the backup rotation) lets the loop wait, at full speed (TIN-1797).
  PowerIn in = idleOnBattery();
  in.wifiJoining = true;
  PowerOut o = powerDecide(in);
  CHECK_EQ(o.wait, POWER_WAIT_LOOP);
  CHECK(!o.slowCpu);
  // Improv and an update keep full speed and no wait.
  in = idleOnBattery();
  in.updating = true;
  o = powerDecide(in);
  CHECK(!o.slowCpu);
  CHECK_EQ(o.wait, POWER_WAIT_NONE);
  in = idleOnBattery();
  in.usbWifiBusy = true;
  o = powerDecide(in);
  CHECK(!o.slowCpu);
  CHECK_EQ(o.wait, POWER_WAIT_NONE);
}

static void testNoNetwork() {
  PowerIn in = idleOnBattery();
  in.wifiUp = false;
  const PowerOut o = powerDecide(in);
  CHECK(!o.modemSleep);
  CHECK_EQ(o.wait, POWER_WAIT_LOOP);  // never light sleep without a network
}

static void testTouch() {
  PowerIn in = idleOnBattery();
  in.touch = true;
  const PowerOut o = powerDecide(in);
  CHECK(!o.slowCpu);
  CHECK_EQ(o.wait, POWER_WAIT_NONE);
}

static void testLightSleepGates() {
  for (int k = 0; k < 5; k++) {
    PowerIn in = idleOnBattery();
    if (k == 0) in.consoleBusy = true;
    if (k == 1) in.hueBusy = true;
    if (k == 2) in.otaWaiting = true;
    if (k == 3) in.battEmpty = true;
    if (k == 4) in.quietBoot = true;
    const PowerOut o = powerDecide(in);
    CHECK_EQ(o.wait, POWER_WAIT_LOOP);
  }
  // A console call in flight keeps modem sleep (outgoing traffic is not delayed by it).
  PowerIn in = idleOnBattery();
  in.consoleBusy = true;
  CHECK(powerDecide(in).modemSleep);
}

static void testUsbDebounce() {
  PowerUsbSeen s = {false, 0};
  CHECK(!powerUsbHost(&s, false, 100));
  CHECK(powerUsbHost(&s, true, 1000));
  CHECK(powerUsbHost(&s, false, 1000 + kPowerUsbHoldMs - 1));  // one missed reading
  CHECK(!powerUsbHost(&s, false, 1000 + kPowerUsbHoldMs));
  // millis() wrap
  s = {false, 0};
  CHECK(powerUsbHost(&s, true, 0xFFFFFF00u));
  CHECK(powerUsbHost(&s, false, 0x00000010u));
}

static void testEstimate() {
  const uint32_t h = 3600000UL;
  CHECK_EQ(powerEstMa(100, 90, 5 * 60 * 1000UL, 800), -1);  // under 10 minutes
  CHECK_EQ(powerEstMa(100, 100, h, 800), 0);
  CHECK_EQ(powerEstMa(100, 83, h, 800), 136);   // 17 %/h on 800 mAh (the 0.12.0 baseline)
  CHECK_EQ(powerEstMa(80, 79, 24 * h, 800), 0);  // 1 % a day: under 1 mA
  CHECK_EQ(powerEstMa(80, 70, 24 * h, 800), 3);
  CHECK_EQ(powerEstMa(50, 60, h, 800), -1);  // charging
  CHECK_EQ(powerEstMa(-1, 60, h, 800), -1);
}

// The power management locks (TIN-1793, TIN-1797) follow powerDecide's answer. Over every
// combination of the inputs: the loop gives up both locks only when the policy allows light
// sleep, never forbids sleep without holding the awake lock, and full speed is held whenever
// the policy wants the CPU fast.
static void testPmPlan() {
  const int kInputs = 13;
  for (uint32_t bits = 0; bits < (1u << kInputs); bits++) {
    PowerIn in;
    memset(&in, 0, sizeof(in));
    bool *f[] = {&in.usbHost,     &in.battery,  &in.screenDark,  &in.quietBoot,   &in.wifiUp,
                 &in.wifiJoining, &in.usbWifiBusy, &in.updating, &in.otaWaiting,  &in.touch,
                 &in.consoleBusy, &in.hueBusy,  &in.battEmpty};
    static_assert(sizeof(f) / sizeof(f[0]) == kInputs, "every PowerIn field");
    static_assert(sizeof(PowerIn) == kInputs * sizeof(bool), "a new PowerIn field joins the list above");
    for (int i = 0; i < kInputs; i++) {
      *f[i] = (bits >> i) & 1u;
    }
    const PowerOut o = powerDecide(in);
    const PowerPmPlan p = powerPmPlan(o);
    const bool sleep = o.wait == POWER_WAIT_SLEEP;
    CHECK_EQ(p.awake, !sleep);
    CHECK_EQ(p.touchWake, sleep);
    if (sleep) {
      CHECK(!p.cpuMax);
      CHECK_EQ(p.waitMs, kPowerPmWaitMs);
    } else {
      CHECK_EQ(p.cpuMax, !o.slowCpu);
      CHECK_EQ(p.waitMs, o.wait == POWER_WAIT_LOOP ? kPowerLoopWaitMs : 0);
    }
    // Light sleep only on battery, dark, on a network, with nothing in flight.
    if (sleep) {
      CHECK(o.onBattery && in.screenDark && in.wifiUp && !in.touch && !in.consoleBusy && !in.hueBusy &&
            !in.updating && !in.usbWifiBusy && !in.wifiJoining && !in.otaWaiting && !in.battEmpty &&
            !in.quietBoot);
    }
    // The guards 0.13.0 has, as locks (the PR's guard table). Each one holds the awake lock.
    if (in.usbHost || !in.battery || !in.screenDark || in.touch || in.usbWifiBusy || in.updating ||
        in.wifiJoining || in.otaWaiting || in.battEmpty || in.quietBoot || in.consoleBusy || in.hueBusy ||
        !in.wifiUp) {
      CHECK(p.awake);
    }
    // Full speed: a computer on USB, no battery, the screen lit, a finger on the glass, Improv,
    // an update, a join or the backup rotation.
    if (in.usbHost || !in.battery || !in.screenDark || in.touch || in.usbWifiBusy || in.updating ||
        in.wifiJoining) {
      CHECK(p.cpuMax);
    }
    // Modem sleep never while the radio is owned or the screen is lit.
    if (in.wifiJoining || in.usbWifiBusy || in.updating || !in.screenDark || in.usbHost) {
      CHECK(!o.modemSleep);
    }
  }
  // The idle switch on the wall: no lock, the loop blocks a second at a time.
  const PowerPmPlan p = powerPmPlan(powerDecide(idleOnBattery()));
  CHECK(!p.cpuMax);
  CHECK(!p.awake);
  CHECK_EQ(p.waitMs, 1000);
  // Lit, or on USB: both locks, no wait (as #37 at 240 MHz).
  PowerIn lit = idleOnBattery();
  lit.screenDark = false;
  const PowerPmPlan q = powerPmPlan(powerDecide(lit));
  CHECK(q.cpuMax);
  CHECK(q.awake);
  CHECK_EQ(q.waitMs, 0);
  // The PM frequencies: the minimum is the undivided XTAL, the maximum what the lit screen runs at today.
  CHECK_EQ(kPowerPmMinMhz, 40);
  CHECK_EQ(kPowerPmMaxMhz, kPowerCpuFullMhz);
  // The loop's block stays well inside the 5 s task watchdog.
  CHECK(kPowerPmWaitMs * 4 <= 5000);
}

// The USB listen window (TIN-1797 review): a sleeping plan stays awake 500 ms every 20 s, and its
// block never runs past the next window, so a window is never skipped.
static void testUsbListen() {
  const PowerPmPlan sleep = powerPmPlan(powerDecide(idleOnBattery()));
  CHECK(!sleep.awake);
  int awakeMs = 0;
  for (uint32_t t = 0; t < 2 * kPowerUsbListenEveryMs; t++) {
    const PowerPmPlan p = powerPmUsbListen(sleep, t);
    const bool in = (t % kPowerUsbListenEveryMs) < kPowerUsbListenMs;
    CHECK_EQ(p.awake, in);
    CHECK(!p.cpuMax);
    if (in) {
      awakeMs++;
      CHECK_EQ(p.waitMs, kPowerLoopWaitMs);
      CHECK(!p.touchWake);
    } else {
      CHECK(p.touchWake);
      CHECK(p.waitMs >= 1 && p.waitMs <= kPowerPmWaitMs);
      // The block ends at or before the next window starts.
      CHECK((t % kPowerUsbListenEveryMs) + p.waitMs <= kPowerUsbListenEveryMs);
    }
  }
  CHECK_EQ(awakeMs, 2 * (int)kPowerUsbListenMs);
  // At least 100 ms attach debounce plus the reset; the share awake stays small.
  CHECK(kPowerUsbListenMs >= 300);
  CHECK(kPowerUsbListenMs * 100 / kPowerUsbListenEveryMs <= 3);
  // A plan that holds the awake lock already is not changed.
  PowerIn lit = idleOnBattery();
  lit.screenDark = false;
  const PowerPmPlan q = powerPmPlan(powerDecide(lit));
  const PowerPmPlan r = powerPmUsbListen(q, 100);
  CHECK(r.awake && r.cpuMax && r.waitMs == q.waitMs && !r.touchWake);
  // The time is read right before the block (power.h): after a 55 ms battery reading late in a
  // period, the block still ends at the window, and the window keeps its full length.
  const uint32_t late = kPowerUsbListenEveryMs - 100 + 55;
  CHECK_EQ(powerPmUsbListen(sleep, late).waitMs, 45);
  CHECK_EQ(late + powerPmUsbListen(sleep, late).waitMs, kPowerUsbListenEveryMs);
  // With the time from before the reading, the block would end 55 ms into the window.
  const uint32_t stale = kPowerUsbListenEveryMs - 100;
  CHECK(late + powerPmUsbListen(sleep, stale).waitMs - kPowerUsbListenEveryMs == 55);
  // millis() wrap: the window math stays in range.
  const PowerPmPlan w = powerPmUsbListen(sleep, 0xFFFFFFFFu);
  CHECK(w.waitMs >= 1 && w.waitMs <= kPowerPmWaitMs);
}

static void testPmSleepPct() {
  CHECK_EQ(powerPmSleepPct(0, 0), -1);
  CHECK_EQ(powerPmSleepPct(0, 1000), 0);
  CHECK_EQ(powerPmSleepPct(930, 1000), 93);
  CHECK_EQ(powerPmSleepPct(2000, 1000), 100);  // clamped (callback and loop clocks differ a little)
  // A week on battery in microseconds does not overflow.
  const uint64_t week = 7ULL * 24ULL * 3600ULL * 1000000ULL;
  CHECK_EQ(powerPmSleepPct(week / 2, week), 50);
}

int main() {
  testPmPlan();
  testPmSleepPct();
  testUsbListen();
  testIdle();
  testUsbAndNoBattery();
  testScreenAwake();
  testRadioOwned();
  testNoNetwork();
  testTouch();
  testLightSleepGates();
  testUsbDebounce();
  testEstimate();
  if (gFailures) {
    fprintf(stderr, "test_power: %d of %d checks failed\n", gFailures, gChecks);
    return 1;
  }
  printf("test_power: %d checks passed\n", gChecks);
  return 0;
}
