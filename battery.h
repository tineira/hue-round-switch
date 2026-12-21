#pragma once

#include <Arduino.h>
#include <WiFi.h>
#include <driver/gpio.h>
#include <esp_sleep.h>
#include <HWCDC.h>
#include "battery_level.h"
#include "pm_lock.h"
#include "display.h"
#include "log.h"
#include "power.h"
#include "touch.h"
#include "ui.h"

// Battery (TIN-1771): the level on D0, the Ready sign (drawn by ui.h from gBattShownPct) and the
// "Charge battery" stop.
//
// Charging is the Round Display's own chip; the firmware cannot see or change it. On USB the
// battery reads full. D0 is connected only while the Round's v1.1 slide switch (the backlight
// switch) is ON.
//
// Empty: "Charge battery" for kBattScreenMs, then sleep with the screen dark. Wake on a touch
// (D7) or every kBattWakeUs. The touch INT is GPIO44, which is not an RTC pin, so deep sleep
// cannot wake on it: this is light sleep with Wi-Fi stopped and the panel in sleep mode. A
// wake with the battery back at kBattBackPct or more restarts the switch; a touch otherwise
// shows the screen again, a timer wake goes straight back to sleep.
//
// A USB host (a computer; a charger or power bank sends no USB frames and does not count) powers
// the board and charges the cell, so with one connected the switch runs normally at any level
// (Tomas, 2026-12-17): the boot does not stop, the running switch does not stop, and the halt
// restarts into normal mode when it sees one after a wake.

static const int kPinBatt = D0;
static const int kBattSamples = 20;                    // averaged per reading (Seeed's example)
static const unsigned long kBattPeriodMs = 30000;      // one reading every 30 s
static const unsigned long kBattQuietWaitMs = 30000;   // radio busy: wait up to this long more
static const unsigned long kBattLogMs = 60000;
static const unsigned long kBattScreenMs = 5000;
static const unsigned long kBattLiftWaitMs = 2000;     // before sleep, for the finger to leave
static const unsigned long kBattIntHighMs = 30;        // INT high this long: released (kTouchLiftMs)
// A USB host (a computer, not a charger: it sends USB frames) means normal running.
static const unsigned long kBattHostWaitMs = 1500;     // at boot and after a wake, for the host to see the port
static const unsigned long kBattHostGoneMs = 2000;     // running empty: no host this long, then halt
// One minute: on a charger the switch comes back about a minute after the cell reads kBattBackPct
// (was 5 min; a wake is ~0.1 s awake, small next to the sleep current).
static const uint64_t kBattWakeUs = 60ULL * 1000000ULL;

inline bool gBattHave = false;
inline float gBattSmoothMv = 0.0f;
inline int gBattRawMv = 0;
inline int gBattPct = -1;  // from the smoothed voltage, before hysteresis
inline unsigned long gBattLastMs = 0;
inline unsigned long gBattLogMs = 0;

// After light sleep the ADC may not read right at once (TIN-1771: a halt on a charger never
// restarted, while the boot reading was well above kBattBackPct). Since 0.14.0 the switch
// light-sleeps between any two readings, so every reading does what the wake check did: the pin's
// ADC channel set up again, a settle time, a few reads dropped, then the average. Awake and at
// full speed for all of it (PM_HOLD, pm_lock.h): about 55 ms every kBattPeriodMs.
static const unsigned long kBattWakeSettleMs = 50;
static const int kBattWakeDrop = 4;

inline int battReadMv() {
  PM_HOLD();
  // A read first: the first one at boot sets the pin up as an ADC channel, which the
  // attenuation call below needs (else the core logs "Pin is not configured as analog channel").
  (void)analogReadMilliVolts(kPinBatt);
  analogSetPinAttenuation(kPinBatt, ADC_11db);
  delay(kBattWakeSettleMs);
  for (int i = 0; i < kBattWakeDrop; i++) {
    (void)analogReadMilliVolts(kPinBatt);
  }
  int32_t sum = 0;
  for (int i = 0; i < kBattSamples; i++) {
    sum += (int32_t)analogReadMilliVolts(kPinBatt);
  }
  return (int)(sum / kBattSamples);
}

inline void battLog() {
  LOG("battery: pin %d mV (smoothed %d mV) = %d%%, shown %d%%\n", gBattRawMv, (int)(gBattSmoothMv + 0.5f),
      gBattPct, gBattShownPct);
}

inline void battSample(unsigned long now) {
  gBattRawMv = battReadMv();
  gBattSmoothMv = battSmoothMv(gBattSmoothMv, gBattRawMv, !gBattHave);
  gBattHave = true;
  gBattPct = battPctFromMv(gBattSmoothMv);
  gBattShownPct = battHyst(gBattShownPct, gBattPct);
  gBattDbgMv = (int)(gBattSmoothMv + 0.5f);
  gBattDbgPct = gBattPct;
  gBattLastMs = now;
}

// Once at boot, before Wi-Fi starts.
inline void battBegin() {
  const unsigned long now = millis();
  battSample(now);
  gBattLogMs = now;
  battLog();
}

// From the loop. Not while a finger is on the glass; while the radio is busy (a console or Hue
// call), wait for it to finish, but at most kBattQuietWaitMs past the period.
inline void battTick(unsigned long now, bool touching, bool radioBusy) {
  if (touching || now - gBattLastMs < kBattPeriodMs) {
    return;
  }
  if (radioBusy && now - gBattLastMs < kBattPeriodMs + kBattQuietWaitMs) {
    return;
  }
  battSample(now);
  if (now - gBattLogMs >= kBattLogMs) {
    gBattLogMs = now;
    battLog();
  }
}

inline bool battEmpty() { return battPctEmpty(gBattShownPct); }

// A reading for the wake check: averaged, not smoothed (the radio is off). One read as it comes
// first (kept for the log and the debug lines), then the settled reading (battReadMv).
inline bool battBackUp() {
  const int first = (int)analogReadMilliVolts(kPinBatt);
  const int mv = battReadMv();
  const int pct = battPctFromMv((float)mv);
  gBattWakeFirstMv = first;
  gBattWakeMv = mv;
  gBattWakePct = pct;
  LOG("battery: wake reading pin %d mV (first %d mV) = cell %d mV = %d%%; %d timer, %d touch wakes\n", mv, first,
      (int)battCellMv((float)mv), pct, gBattTimerWakes, gBattTouchWakes);
  return battWakeBack(pct);
}

// Shows "Charge battery" for kBattScreenMs.
inline void battShowEmpty() {
  if (!gDisplayOk) {
    return;
  }
  if (gScreenIdle) {
    displayWakePanel();
  }
  gScreenIdle = false;
  gScreenQuiet = false;
  uiPaintBatteryEmpty();
  const unsigned long t0 = millis();
  while (millis() - t0 < kBattScreenMs) {
    dispCommit();  // also switches the backlight on once the frame is out
    delay(20);
  }
}

inline bool battHostPresent() { return HWCDC::isPlugged(); }

// A USB host within waitMs (after power-on or a wake the host takes a moment to see the port).
inline bool battHostWait(unsigned long waitMs) {
  const unsigned long t0 = millis();
  for (;;) {
    if (battHostPresent()) {
      return true;
    }
    if (millis() - t0 >= waitMs) {
      return false;
    }
    delay(20);
  }
}

// Never returns: sleeps until the battery is back, then restarts. show = paint "Charge battery"
// first (false: the screen was dark, it stays dark until a touch).
inline void battEmptyHalt(bool show) {
  LOG("battery empty (%d%%): Charge battery, then sleep\n", gBattShownPct);
  disableLoopWDT();  // the loop task stays in here; light sleep pauses for minutes
  // The loop's locks (power.h): full speed for the screen and the ADC, and no automatic light
  // sleep; this loop sleeps by hand below. Held until the restart.
  powerCpuFull();
  powerWifiPsNone();  // no MAX_MODEM left for a request to lift (wifi_listen.h)
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  gBattTimerWakes = 0;
  gBattTouchWakes = 0;
  for (;;) {
    if (show) {
      battShowEmpty();
    }
    // A computer on USB: it powers the board and charges the cell, so start normally.
    if (battHostWait(kBattHostWaitMs)) {
      LOGLN("battery: USB host: restart into normal mode");
      delay(50);
      esp_restart();
    }
    displayIdlePanel();
    gScreenIdle = true;
    // INT high before sleep: wait for the finger to lift, reading reports so a controller that
    // holds INT low until read (after power-on, when the boot goes straight here) lets it go.
    const bool intLowBefore = touchIrqPressed();
    int reads = 0;
    const bool released = battTouchRelease([] { return touchIrqPressed(); }, [] { touchDiscardReport(); },
                                           [](unsigned long ms) { delay(ms); }, [] { return millis(); },
                                           kBattLiftWaitMs, kBattIntHighMs, &reads);
    // INT still low (a stuck report): timer only, or the touch would wake it at once, again and
    // again. The next pass, after the timer wake, tries again.
    LOG("battery: sleep, touch wake %s (INT %s before, %d report reads); timer wake in %d min\n",
        released ? "armed" : "NOT armed", intLowBefore ? "low" : "high", reads,
        (int)(kBattWakeUs / 60000000ULL));
    delay(20);  // let the log line leave
    // The wake setup the loop's light sleep shares (power.h, TIN-1774).
    const esp_sleep_wakeup_cause_t cause = powerLightSleep(kBattWakeUs, released);
    if (cause == ESP_SLEEP_WAKEUP_GPIO) {
      gBattTouchWakes++;
    } else {
      gBattTimerWakes++;
    }
    LOG("battery: wake (%s, cause %d), INT %s\n", cause == ESP_SLEEP_WAKEUP_GPIO ? "touch" : "timer", (int)cause,
        touchIrqPressed() ? "low" : "high");
    if (battBackUp()) {
      LOGLN("battery: back up, restart");
      delay(20);
      esp_restart();
    }
    show = cause == ESP_SLEEP_WAKEUP_GPIO;
  }
}
