#pragma once

#include <Arduino.h>
#include <WiFi.h>
#include <driver/gpio.h>
#include <esp_sleep.h>
#include <HWCDC.h>
#include "battery_level.h"
#include "display.h"
#include "log.h"
#include "touch.h"
#include "ui.h"
#include "usb_setup.h"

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
// With a USB host connected (a computer; a charger sends no USB frames and does not count) it does
// not sleep: it answers Setup, uploads reach it, a touch shows the screen again, the battery is
// read every kBattPeriodMs, and settings written over USB restart it (battStayOnHost).

static const int kPinBatt = D0;
static const int kBattSamples = 20;                    // averaged per reading (Seeed's example)
static const unsigned long kBattPeriodMs = 30000;      // one reading every 30 s
static const unsigned long kBattQuietWaitMs = 30000;   // radio busy: wait up to this long more
static const unsigned long kBattLogMs = 60000;
static const unsigned long kBattScreenMs = 5000;
static const unsigned long kBattLiftWaitMs = 2000;     // before sleep, for the finger to leave
static const unsigned long kBattIntHighMs = 30;        // INT high this long: released (kTouchLiftMs)
// A USB host (a computer, not a charger: it sends USB frames) keeps the halt awake.
static const unsigned long kBattHostWaitMs = 1500;     // after a wake, for the host to see the port
static const unsigned long kBattHostGoneMs = 2000;     // no host this long: sleep
static const unsigned long kBattHostQuietMs = 5000;    // settings written, then this quiet: restart
static const uint64_t kBattWakeUs = 5ULL * 60ULL * 1000000ULL;

inline bool gBattHave = false;
inline float gBattSmoothMv = 0.0f;
inline int gBattRawMv = 0;
inline int gBattPct = -1;  // from the smoothed voltage, before hysteresis
inline unsigned long gBattLastMs = 0;
inline unsigned long gBattLogMs = 0;

inline int battReadMv() {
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

// A reading for the wake check: averaged, not smoothed (the radio is off).
inline bool battBackUp() {
  delay(20);
  const int mv = battReadMv();
  const int pct = battPctFromMv((float)mv);
  LOG("battery: wake reading pin %d mV = %d%%\n", mv, pct);
  return pct < 0 || pct >= kBattBackPct;
}

// Shows "Charge battery" for kBattScreenMs, answering USB meanwhile.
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
    usbPoll();
    delay(20);
  }
}

// A USB host within waitMs (it may take a moment to see the port after a wake).
inline bool battHostWait(unsigned long waitMs) {
  const unsigned long t0 = millis();
  for (;;) {
    if (HWCDC::isPlugged()) {
      return true;
    }
    if (millis() - t0 >= waitMs) {
      return false;
    }
    usbPoll();
    delay(20);
  }
}

// Awake while a USB host is connected; returns when it has gone (then the caller sleeps). Never
// returns if the battery comes back or settings were written: it restarts.
inline void battStayOnHost() {
  LOGLN("battery: USB host: stay awake");
  const uint32_t writes0 = gUsbWrites;
  unsigned long lastSeen = millis();
  unsigned long lastRead = lastSeen;
  // battShowEmpty has just shown the screen its 5 s (or it is dark): dark from here, until a touch.
  unsigned long screenOn = lastSeen - kBattScreenMs;
  for (;;) {
    const unsigned long now = millis();
    usbPoll();
    if (HWCDC::isPlugged()) {
      lastSeen = now;
    }
    if (gDisplayOk) {
      if (gScreenIdle && touchIrqPressed()) {
        LOGLN("battery: touch while on USB: Charge battery");
        displayWakePanel();
        gScreenIdle = false;
        uiPaintBatteryEmpty();
        screenOn = now;
      }
      if (!gScreenIdle) {
        if (now - screenOn >= kBattScreenMs) {
          displayIdlePanel();
          gScreenIdle = true;
        } else {
          dispCommit();
        }
      }
    }
    if (touchIrqPressed()) {
      touchDiscardReport();  // keep INT free for the next touch, and for the touch wake later
    }
    if (now - lastRead >= kBattPeriodMs) {
      lastRead = now;
      if (battBackUp()) {
        LOGLN("battery: back up on USB, restart");
        delay(50);
        esp_restart();
      }
    }
    const BattHostStep step =
        battHostStep(now, lastSeen, kBattHostGoneMs, gUsbWrites != writes0, usbWifiBusy(), gUsbRxMs, kBattHostQuietMs);
    if (step == BATT_HOST_RESTART) {
      LOGLN("battery: settings written over USB, restart");
      delay(100);  // let the last reply leave
      esp_restart();
    }
    if (step == BATT_HOST_SLEEP) {
      LOGLN("battery: USB host gone: sleep");
      WiFi.mode(WIFI_OFF);  // an Improv scan or join may have started it
      return;
    }
    delay(10);
  }
}

// Never returns: sleeps until the battery is back, then restarts. show = paint "Charge battery"
// first (false: the screen was dark, it stays dark until a touch).
inline void battEmptyHalt(bool show) {
  LOG("battery empty (%d%%): Charge battery, then sleep\n", gBattShownPct);
  disableLoopWDT();  // the loop task stays in here; light sleep pauses for minutes
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  for (;;) {
    if (show) {
      battShowEmpty();
    }
    // A computer on USB: stay awake for it (Setup, uploads) until it goes away.
    if (battHostWait(kBattHostWaitMs)) {
      battStayOnHost();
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
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    esp_sleep_enable_timer_wakeup(kBattWakeUs);
    // INT still low (a stuck report): timer only, or the touch would wake it at once, again and
    // again. The next pass, after the timer wake, tries again.
    if (released) {
      gpio_wakeup_enable(static_cast<gpio_num_t>(kPinTouchInt), GPIO_INTR_LOW_LEVEL);
      esp_sleep_enable_gpio_wakeup();
    }
    LOG("battery: sleep, touch wake %s (INT %s before, %d report reads); timer wake in %d min\n",
        released ? "armed" : "NOT armed", intLowBefore ? "low" : "high", reads,
        (int)(kBattWakeUs / 60000000ULL));
    delay(20);  // let the log line leave
    esp_light_sleep_start();
    const esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
    gpio_wakeup_disable(static_cast<gpio_num_t>(kPinTouchInt));
    LOG("battery: wake (%s), INT %s\n", cause == ESP_SLEEP_WAKEUP_GPIO ? "touch" : "timer",
        touchIrqPressed() ? "low" : "high");
    if (battBackUp()) {
      LOGLN("battery: back up, restart");
      delay(20);
      esp_restart();
    }
    show = cause == ESP_SLEEP_WAKEUP_GPIO;
  }
}
