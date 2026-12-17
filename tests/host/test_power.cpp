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
    if (k == 1) in.hueBusy = true;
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
  if (gFailures) {
    fprintf(stderr, "test_power: %d of %d checks failed\n", gFailures, gChecks);
    return 1;
  }
  printf("test_power: %d checks passed\n", gChecks);
  return 0;
}
