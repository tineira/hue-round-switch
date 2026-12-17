// Host tests for the power policy (power_policy.h, TIN-1774 phase 1): when Wi-Fi modem sleep, the
// slow CPU, the loop wait and light sleep apply, the USB host debounce, and the draw estimate.
// Plain C++, see run.sh.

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
static PowerIn idleOnBattery(bool lightSleep) {
  PowerIn in;
  memset(&in, 0, sizeof(in));
  in.battery = true;
  in.screenDark = true;
  in.wifiUp = true;
  in.lightSleepBuilt = lightSleep;
  return in;
}

static void testIdle() {
  PowerOut o = powerDecide(idleOnBattery(false));
  CHECK(o.onBattery);
  CHECK(o.modemSleep);
  CHECK(o.slowCpu);
  CHECK_EQ(o.wait, POWER_WAIT_LOOP);
  o = powerDecide(idleOnBattery(true));
  CHECK_EQ(o.wait, POWER_WAIT_SLEEP);
  CHECK_EQ(o.sliceMs, kPowerSliceMs);
}

static void testUsbAndNoBattery() {
  PowerIn in = idleOnBattery(true);
  in.usbHost = true;
  PowerOut o = powerDecide(in);
  CHECK(!o.onBattery);
  CHECK(!o.modemSleep);
  CHECK(!o.slowCpu);
  CHECK_EQ(o.wait, POWER_WAIT_NONE);
  in.forceBattery = true;  // POWER_ON_USB build
  o = powerDecide(in);
  CHECK(o.onBattery);
  CHECK(o.modemSleep);
  in = idleOnBattery(true);
  in.battery = false;  // slide switch off: USB power only
  o = powerDecide(in);
  CHECK(!o.onBattery);
  CHECK(!o.modemSleep);
  CHECK_EQ(o.wait, POWER_WAIT_NONE);
}

static void testScreenAwake() {
  PowerIn in = idleOnBattery(true);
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
    PowerIn in = idleOnBattery(true);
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
  // Joining alone still lets the loop wait and the CPU slow down (the join runs in the driver).
  PowerIn in = idleOnBattery(true);
  in.wifiJoining = true;
  PowerOut o = powerDecide(in);
  CHECK_EQ(o.wait, POWER_WAIT_LOOP);
  CHECK(o.slowCpu);
  // Improv and an update keep full speed and no wait.
  in = idleOnBattery(true);
  in.updating = true;
  o = powerDecide(in);
  CHECK(!o.slowCpu);
  CHECK_EQ(o.wait, POWER_WAIT_NONE);
  in = idleOnBattery(true);
  in.usbWifiBusy = true;
  o = powerDecide(in);
  CHECK(!o.slowCpu);
  CHECK_EQ(o.wait, POWER_WAIT_NONE);
}

static void testNoNetwork() {
  PowerIn in = idleOnBattery(true);
  in.wifiUp = false;
  const PowerOut o = powerDecide(in);
  CHECK(!o.modemSleep);
  CHECK_EQ(o.wait, POWER_WAIT_LOOP);  // never light sleep without a network
}

static void testTouch() {
  PowerIn in = idleOnBattery(true);
  in.touch = true;
  const PowerOut o = powerDecide(in);
  CHECK(!o.slowCpu);
  CHECK_EQ(o.wait, POWER_WAIT_NONE);
}

static void testLightSleepGates() {
  for (int k = 0; k < 5; k++) {
    PowerIn in = idleOnBattery(true);
    if (k == 0) in.consoleBusy = true;
    if (k == 1) in.hueBits = POWER_HUE_PASS;
    if (k == 2) in.otaWaiting = true;
    if (k == 3) in.battEmpty = true;
    if (k == 4) in.quietBoot = true;
    const PowerOut o = powerDecide(in);
    CHECK_EQ(o.wait, POWER_WAIT_LOOP);
  }
  // A console call in flight keeps modem sleep (outgoing traffic is not delayed by it).
  PowerIn in = idleOnBattery(true);
  in.consoleBusy = true;
  CHECK(powerDecide(in).modemSleep);
}

// The measuring build with Wi-Fi power saving alone.
static void testModemOnly() {
  PowerIn in = idleOnBattery(true);
  in.modemOnly = true;
  const PowerOut o = powerDecide(in);
  CHECK(o.modemSleep);
  CHECK(!o.slowCpu);
  CHECK_EQ(o.wait, POWER_WAIT_NONE);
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

// Every Hue worker part closes light sleep on its own.
static void testHueBits() {
  const uint8_t bits[] = {POWER_HUE_PASS, POWER_HUE_QUEUED, POWER_HUE_SNAP, POWER_HUE_LINK};
  const PowerWhy whys[] = {POWER_WHY_HUE_PASS, POWER_WHY_HUE_QUEUED, POWER_WHY_HUE_SNAP, POWER_WHY_HUE_LINK};
  for (int k = 0; k < 4; k++) {
    PowerIn in = idleOnBattery(true);
    in.hueBits = bits[k];
    CHECK_EQ(powerDecide(in).wait, POWER_WAIT_LOOP);
    CHECK_EQ(powerWhy(in, POWER_WIN_NONE), whys[k]);
  }
  // Several at once: the readout names the first in the gate order.
  PowerIn in = idleOnBattery(true);
  in.hueBits = POWER_HUE_SNAP | POWER_HUE_QUEUED;
  CHECK_EQ(powerWhy(in, POWER_WIN_NONE), POWER_WHY_HUE_QUEUED);
}

// The readout's reason agrees with the policy: POWER_WHY_SLEPT exactly when powerDecide chose
// light sleep and no awake window holds, for every combination of the gates (dark, on battery).
static void testWhyMatchesDecide() {
  const int kBits = 14;
  int mismatches = 0;
  for (uint32_t m = 0; m < (1u << kBits); m++) {
    PowerIn in = idleOnBattery(false);
    in.touch = m & 1;
    in.usbWifiBusy = m & 2;
    in.updating = m & 4;
    in.lightSleepBuilt = m & 8;
    in.quietBoot = m & 16;
    in.wifiUp = m & 32;
    in.wifiJoining = m & 64;
    in.consoleBusy = m & 128;
    in.hueBits = (m & 256) ? POWER_HUE_PASS : 0;
    in.otaWaiting = m & 512;
    in.battEmpty = m & 1024;
    in.modemOnly = m & 2048;
    in.hueBits |= (m & 4096) ? POWER_HUE_LINK : 0;
    in.hueDueInMs = (m & 8192) ? 1 : 0;
    const PowerOut o = powerDecide(in);
    const bool sleeps = o.wait == POWER_WAIT_SLEEP;
    const PowerWhy why = powerWhy(in, POWER_WIN_NONE);
    if (sleeps != (why == POWER_WHY_SLEPT)) {
      mismatches++;
    }
    // An awake window never reads as asleep, and never hides a gate that holds.
    const PowerWhy inWin = powerWhy(in, POWER_WIN_SLICE);
    if (inWin == POWER_WHY_SLEPT || (!sleeps && inWin != why)) {
      mismatches++;
    }
  }
  CHECK_EQ(mismatches, 0);
}

static void testWhyWindows() {
  const PowerIn in = idleOnBattery(true);
  CHECK_EQ(powerWhy(in, POWER_WIN_SLICE), POWER_WHY_WIN_SLICE);
  CHECK_EQ(powerWhy(in, POWER_WIN_EVERY), POWER_WHY_WIN_EVERY);
  CHECK_EQ(powerWhy(in, POWER_WIN_WIFI), POWER_WHY_WIN_WIFI);
  CHECK_EQ(powerWhy(in, POWER_WIN_TOUCH), POWER_WHY_WIN_TOUCH);
  CHECK_EQ(powerWhy(in, POWER_WIN_OTHER), POWER_WHY_WIN_OTHER);
}

static void testWhyTimes() {
  PowerWhyTimes t = {};
  powerWhyAdd(&t, POWER_WHY_SLEPT, 1000000, 950000);  // a slice: 950 ms asleep, the pass 50 ms
  powerWhyAdd(&t, POWER_WHY_WIN_SLICE, 200000, 0);
  powerWhyAdd(&t, POWER_WHY_CONSOLE, 2000000, 0);
  powerWhyAdd(&t, POWER_WHY_SLEPT, 1000, 5000);  // slept longer than the pass: capped
  CHECK_EQ(t.us[POWER_WHY_SLEPT], 951000);
  CHECK_EQ(t.us[POWER_WHY_LOOP], 50000);
  CHECK_EQ(powerWhyTotal(t), 3201000);
  CHECK_EQ(powerWhyPct(t, POWER_WHY_CONSOLE), 62);
  CHECK_EQ(powerWhyPct(t, POWER_WHY_SLEPT), 29);
  PowerWhy top[3];
  CHECK_EQ(powerWhyTop(t, top, 3), 3);
  CHECK_EQ(top[0], POWER_WHY_CONSOLE);
  CHECK_EQ(top[1], POWER_WHY_WIN_SLICE);
  CHECK_EQ(top[2], POWER_WHY_LOOP);
  const PowerWhyTimes empty = {};
  CHECK_EQ(powerWhyTop(empty, top, 2), 0);
  CHECK_EQ(powerWhyPct(empty, POWER_WHY_SLEPT), 0);
  // Every reason has a two-letter code.
  for (int i = 0; i < POWER_WHY_COUNT; i++) {
    CHECK_EQ(strlen(kPowerWhyCode[i]), 2);
  }
}

// An unreachable Bridge's next probe (TIN-1792): far off, it only shortens the slice; due within
// the minimum slice, it holds light sleep (the worker is about to run a TLS probe).
static void testHueDeadline() {
  PowerIn in = idleOnBattery(true);
  in.hueDueInMs = 30000;  // probe backoff
  PowerOut o = powerDecide(in);
  CHECK_EQ(o.wait, POWER_WAIT_SLEEP);
  CHECK_EQ(o.sliceMs, kPowerSliceMs);
  in.hueDueInMs = 400;
  o = powerDecide(in);
  CHECK_EQ(o.wait, POWER_WAIT_SLEEP);
  CHECK_EQ(o.sliceMs, 400);
  in.hueDueInMs = kPowerMinSliceMs;
  CHECK_EQ(powerDecide(in).wait, POWER_WAIT_SLEEP);
  CHECK_EQ(powerDecide(in).sliceMs, kPowerMinSliceMs);
  in.hueDueInMs = kPowerMinSliceMs - 1;
  o = powerDecide(in);
  CHECK_EQ(o.wait, POWER_WAIT_LOOP);
  CHECK(o.modemSleep);
  CHECK(o.slowCpu);
  CHECK_EQ(powerWhy(in, POWER_WIN_NONE), POWER_WHY_HUE_DUE);
  in.hueDueInMs = 1;  // due now
  CHECK_EQ(powerDecide(in).wait, POWER_WAIT_LOOP);
  // No deadline at all (READY): a full slice.
  in.hueDueInMs = 0;
  CHECK_EQ(powerDecide(in).sliceMs, kPowerSliceMs);
  // The slice never passes the beacon-safe maximum, whatever the deadline.
  in.hueDueInMs = 0xFFFFFFFFu;
  CHECK_EQ(powerDecide(in).sliceMs, kPowerSliceMs);
}

// Awake windows after a slice (TIN-1792): short after the timer and the Wi-Fi MAC, long after a
// touch and once every kPowerLongEveryMs.
static void testAwakeWindows() {
  uint32_t last = 0;
  // The first slice after boot: the long window (nothing long yet).
  PowerAwake a = powerAwakeAfter(POWER_WAKE_TIMER, 5000, &last);
  CHECK_EQ(a.ms, kPowerAwakeLongMs);
  CHECK_EQ(a.win, POWER_WIN_EVERY);
  CHECK_EQ(last, 5000);
  a = powerAwakeAfter(POWER_WAKE_TIMER, 6200, &last);
  CHECK_EQ(a.ms, kPowerAwakeMs);
  CHECK_EQ(a.win, POWER_WIN_SLICE);
  a = powerAwakeAfter(POWER_WAKE_WIFI, 6400, &last);
  CHECK_EQ(a.ms, kPowerAwakeWifiMs);
  CHECK_EQ(a.win, POWER_WIN_WIFI);
  a = powerAwakeAfter(POWER_WAKE_REFUSED, 6500, &last);
  CHECK_EQ(a.ms, kPowerAwakeWifiMs);
  CHECK_EQ(a.win, POWER_WIN_OTHER);
  a = powerAwakeAfter(POWER_WAKE_OTHER, 6600, &last);
  CHECK_EQ(a.win, POWER_WIN_OTHER);
  CHECK_EQ(last, 5000);
  // Many Wi-Fi wakes in a row stay short until the long window comes round (it was every 10th
  // wake of any kind but the timer: a long window after each Wi-Fi wake).
  int longs = 0;
  for (uint32_t t = 6700; t < 5000 + kPowerLongEveryMs; t += 100) {
    longs += powerAwakeAfter(POWER_WAKE_WIFI, t, &last).ms == kPowerAwakeLongMs;
  }
  CHECK_EQ(longs, 0);
  a = powerAwakeAfter(POWER_WAKE_WIFI, 5000 + kPowerLongEveryMs, &last);
  CHECK_EQ(a.ms, kPowerAwakeLongMs);
  CHECK_EQ(a.win, POWER_WIN_EVERY);
  CHECK_EQ(last, 5000 + kPowerLongEveryMs);
  // A touch: long at once, and it restarts the count.
  a = powerAwakeAfter(POWER_WAKE_TOUCH, 40000, &last);
  CHECK_EQ(a.ms, kPowerAwakeLongMs);
  CHECK_EQ(a.win, POWER_WIN_TOUCH);
  CHECK_EQ(last, 40000);
  CHECK_EQ(powerAwakeAfter(POWER_WAKE_TIMER, 40000 + kPowerLongEveryMs - 1, &last).ms, kPowerAwakeMs);
  // millis() wrap
  last = 0xFFFFFF00u;
  CHECK_EQ(powerAwakeAfter(POWER_WAKE_TIMER, 0x00000100u, &last).ms, kPowerAwakeMs);
  // A long window at millis() 0 is still remembered.
  last = 0;
  powerAwakeAfter(POWER_WAKE_TOUCH, 0, &last);
  CHECK(last != 0);
  // Best case for the sleep share with the Wi-Fi MAC waking the chip at each 102.4 ms beacon:
  // above half the time asleep, before the loop pass itself (it was about 6 % with 1.5 s windows).
  const uint32_t sleepMs = 100;
  const uint32_t share = sleepMs * 100 / (sleepMs + kPowerAwakeWifiMs + kPowerLoopWaitMs);
  CHECK(share >= 55);
  // Wi-Fi survival: the longest gap without an awake window stays far under the 6 s beacon
  // timeout, and the window after a timer slice spans a beacon interval.
  CHECK(kPowerSliceMs * 3 <= 6000);
  CHECK(kPowerAwakeMs > 103);
}

int main() {
  testIdle();
  testUsbAndNoBattery();
  testScreenAwake();
  testRadioOwned();
  testNoNetwork();
  testTouch();
  testLightSleepGates();
  testModemOnly();
  testUsbDebounce();
  testEstimate();
  testHueBits();
  testWhyMatchesDecide();
  testWhyWindows();
  testWhyTimes();
  testHueDeadline();
  testAwakeWindows();
  if (gFailures) {
    fprintf(stderr, "test_power: %d of %d checks failed\n", gFailures, gChecks);
    return 1;
  }
  printf("test_power: %d checks passed\n", gChecks);
  return 0;
}
