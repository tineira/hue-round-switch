#pragma once

// Battery life on the wall (TIN-1774 phase 1): carries out power_policy.h's choice each loop pass,
// and holds every Wi-Fi power-save call of the firmware (nothing else calls WiFi.setSleep).
//
// - On battery: a USB host has not been seen for kPowerUsbHoldMs and the battery pin reads a cell.
//   On USB (a computer) or without a battery: no power saving at all, as before 0.13.0.
// - Wi-Fi power save: NONE by default and while joining, scanning, Improv or an update; MIN_MODEM
//   on battery while the screen is dark and the network is up. The setup and driver restart paths
//   set NONE through powerWifiPsNone(); the loop moves to MIN_MODEM when the policy allows it.
// - CPU: 80 MHz while dark on battery; back to 240 MHz before the panel wakes (display.h calls
//   powerCpuFull()) and whenever the policy says so.
// - Light sleep (POWER_LIGHT_SLEEP 1 only): slices of up to kPowerSliceMs, woken by the touch INT
//   going low or the timer. The same helper serves "Charge battery" (battery.h).
//
// POWER_ON_USB 1 (a measuring build): power saving applies on USB too, so a debug build can log
// touch-to-Hue times with modem sleep and 80 MHz in effect. POWER_MODEM_ONLY 1 (a measuring
// build): Wi-Fi power saving alone, to measure each level's share. Never in a product build.

#include <Arduino.h>
#include <WiFi.h>
#include <HWCDC.h>
#include <driver/gpio.h>
#include <esp_sleep.h>
#include <esp_wifi.h>
#include "log.h"
#include "perf.h"
#include "power_policy.h"
#include "touch.h"

#ifndef POWER_LIGHT_SLEEP
#define POWER_LIGHT_SLEEP 0
#endif
#ifndef POWER_ON_USB
#define POWER_ON_USB 0
#endif
#ifndef POWER_MODEM_ONLY
#define POWER_MODEM_ONLY 0
#endif
#if POWER_ON_USB && POWER_LIGHT_SLEEP
#error "POWER_ON_USB with POWER_LIGHT_SLEEP would light-sleep with a computer attached: build one or the other"
#endif

// Light sleep (POWER_LIGHT_SLEEP builds): after each slice the chip stays awake at least this
// long, so beacons are heard, IDLE0 runs and a computer can see the port; longer after a wake
// that was not the timer (a touch or the Wi-Fi MAC), and every kPowerLongAwakeEvery slices.
static const unsigned long kPowerAwakeMs = 200;
static const unsigned long kPowerAwakeLongMs = 1500;  // battery.h's kBattHostWaitMs
static const uint8_t kPowerLongAwakeEvery = 10;
inline unsigned long gPowerAwakeUntilMs = 0;
inline uint8_t gPowerSlicesSinceLong = 0;

inline wifi_ps_type_t gPowerPs = WIFI_PS_NONE;  // what this firmware last asked the driver for
inline bool gPowerPsKnown = false;
inline PowerUsbSeen gPowerUsb = {false, 0};
inline PowerOut gPowerLast = {false, false, false, POWER_WAIT_NONE};

// Debug readout (SERIAL_DEBUG 1): time spent waiting and asleep, the draw from the level's fall.
inline uint64_t gPowerWaitUs = 0;
inline uint64_t gPowerSleepUs = 0;
inline uint32_t gPowerSleeps = 0;
inline uint32_t gPowerTouchWakes = 0;
inline unsigned long gPowerWindowMs = 0;
inline bool gPowerBattRun = false;  // on battery since gPowerBattMs at gPowerBattPct
inline unsigned long gPowerBattMs = 0;
inline int gPowerBattPct = -1;
inline int gPowerBattMv = -1;
static const unsigned long kPowerLogMs = 60000;
static const int kPowerDbgCapMah = 800;  // the test cell (802540)

// Every Wi-Fi power-save change goes through here. force: ask the driver even if it is the value
// last set (after WiFi.mode(), which applies the stored value at STA start).
inline void powerWifiPsSet(wifi_ps_type_t ps, bool force) {
  if (!force && gPowerPsKnown && ps == gPowerPs) {
    return;
  }
  // Before STA start this only stores the value; STA start applies it (core STA.cpp:122).
  const bool ok = WiFi.setSleep(ps);
  gPowerPs = ps;
  gPowerPsKnown = ok;
  LOG("power: wifi power save %s%s\n", ps == WIFI_PS_NONE ? "off" : "min modem", ok ? "" : " (FAILED)");
}

// Setup, Improv and the driver restart: full radio now; the loop lowers it when allowed.
inline void powerWifiPsNone() { powerWifiPsSet(WIFI_PS_NONE, true); }

inline void powerCpuSet(uint32_t mhz) {
  if (getCpuFrequencyMhz() != mhz) {
    setCpuFrequencyMhz(mhz);
  }
}

// Before the panel wakes or anything draws: full speed at once (display.h).
inline void powerCpuFull() { powerCpuSet(kPowerCpuFullMhz); }

// Light sleep for up to us microseconds. Wakes on the timer, and on the touch INT going low when
// touchWake (the caller checked that INT is high, or it would wake at once, again and again).
// wifiWake: also on the Wi-Fi MAC (esp_sleep.h esp_sleep_enable_wifi_wakeup; the S3 supports it,
// soc_caps.h SOC_PM_SUPPORT_WIFI_WAKEUP). *slept: esp_light_sleep_start() returned ESP_OK.
// The touch pin's edge interrupt (the timing hook in debug builds) is off during the sleep: a
// low-level wake type on a pin with its interrupt enabled would fire without end after the wake.
inline esp_sleep_wakeup_cause_t powerLightSleep(uint64_t us, bool touchWake, bool wifiWake = false,
                                                bool *slept = nullptr) {
  const gpio_num_t pin = static_cast<gpio_num_t>(kPinTouchInt);
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
  esp_sleep_enable_timer_wakeup(us);
  gpio_intr_disable(pin);
  if (touchWake) {
    gpio_wakeup_enable(pin, GPIO_INTR_LOW_LEVEL);
    esp_sleep_enable_gpio_wakeup();
  }
  if (wifiWake) {
    esp_sleep_enable_wifi_wakeup();
  }
  const esp_err_t err = esp_light_sleep_start();
  if (slept) {
    *slept = err == ESP_OK;
  }
  if (wifiWake) {
    esp_sleep_disable_wifi_wakeup();
  }
  const esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
  gpio_wakeup_disable(pin);
  gpio_set_intr_type(pin, GPIO_INTR_NEGEDGE);  // as attachInterrupt(FALLING) left it
#if DISPLAY_TIMING
  gpio_intr_enable(pin);
#endif
  return cause;
}

inline bool powerUsbHostNow(unsigned long now) {
  return powerUsbHost(&gPowerUsb, HWCDC::isPlugged(), static_cast<uint32_t>(now));
}

#if SERIAL_DEBUG
inline void powerDbgTick(unsigned long now, const PowerOut &o, int battPct, int battMv) {
  if (o.onBattery && battPct >= 0) {
    if (!gPowerBattRun) {
      gPowerBattRun = true;
      gPowerBattMs = now;
      gPowerBattPct = battPct;
      gPowerBattMv = battMv;
    }
  } else {
    gPowerBattRun = false;
  }
  if (gPowerWindowMs == 0) {
    gPowerWindowMs = now;
    return;
  }
  const unsigned long span = now - gPowerWindowMs;
  if (span < kPowerLogMs) {
    return;
  }
  const uint64_t spanUs = static_cast<uint64_t>(span) * 1000ULL;
  const int sleepPct = static_cast<int>(gPowerSleepUs * 100ULL / spanUs);
  const int waitPct = static_cast<int>(gPowerWaitUs * 100ULL / spanUs);
  gPowerDbgSleepPct = sleepPct;
  const unsigned long onBattMin = gPowerBattRun ? (now - gPowerBattMs) / 60000UL : 0;
  const int estMa = gPowerBattRun ? powerEstMa(gPowerBattPct, battPct, now - gPowerBattMs, kPowerDbgCapMah) : -1;
  LOG("power: %s, wifi ps %s, cpu %lu MHz, asleep %d%% (%lu sleeps, %lu touch wakes), loop waits %d%%, "
      "wifi drops %d; on battery %lu min, %d -> %d mV, %d -> %d%%, est %d mA\n",
      o.onBattery ? "battery" : "usb", gPowerPs == WIFI_PS_NONE ? "off" : "min modem",
      static_cast<unsigned long>(getCpuFrequencyMhz()), sleepPct, static_cast<unsigned long>(gPowerSleeps),
      static_cast<unsigned long>(gPowerTouchWakes), waitPct, gPowerDbgWifiDrops, onBattMin, gPowerBattMv, battMv,
      gPowerBattPct, battPct, estMa);
  gPowerWindowMs = now;
  gPowerSleepUs = 0;
  gPowerWaitUs = 0;
  gPowerSleeps = 0;
  gPowerTouchWakes = 0;
}
#endif

// End of each loop pass. in: the firmware's state (the .ino fills it). Returns what applied.
inline PowerOut powerTick(const PowerIn &in, unsigned long now, int battPct, int battMv) {
  const PowerOut o = powerDecide(in);
  if (o.onBattery != gPowerLast.onBattery) {
    LOG("power: %s\n", o.onBattery ? "on battery: power saving on" : "on USB or no battery: power saving off");
  }
  gPowerLast = o;
  powerWifiPsSet(o.modemSleep ? WIFI_PS_MIN_MODEM : WIFI_PS_NONE, false);
  powerCpuSet(o.slowCpu ? kPowerCpuSlowMhz : kPowerCpuFullMhz);
#if SERIAL_DEBUG
  powerDbgTick(now, o, battPct, battMv);
#else
  (void)battPct;
  (void)battMv;
#endif
  // Inside the awake window after a slice, light sleep waits like the loop does.
  const bool awakeWindow = static_cast<long>(gPowerAwakeUntilMs - now) > 0;
  if (o.wait == POWER_WAIT_LOOP || (o.wait == POWER_WAIT_SLEEP && awakeWindow)) {
    const uint64_t t0 = esp_timer_get_time();
    delay(kPowerLoopWaitMs);
    gPowerWaitUs += esp_timer_get_time() - t0;
  } else if (o.wait == POWER_WAIT_SLEEP) {
    const uint64_t t0 = esp_timer_get_time();
    bool slept = false;
    const esp_sleep_wakeup_cause_t cause =
        powerLightSleep(static_cast<uint64_t>(kPowerSliceMs) * 1000ULL, true, true, &slept);
    if (slept) {  // a refused sleep is not counted
      gPowerSleepUs += esp_timer_get_time() - t0;
      gPowerSleeps++;
    }
    if (cause == ESP_SLEEP_WAKEUP_GPIO) {
      gPowerTouchWakes++;
    }
    const bool timer = cause == ESP_SLEEP_WAKEUP_TIMER;
    const bool longWindow = !timer || ++gPowerSlicesSinceLong >= kPowerLongAwakeEvery;
    if (longWindow) {
      gPowerSlicesSinceLong = 0;
    }
    gPowerAwakeUntilMs = millis() + (longWindow ? kPowerAwakeLongMs : kPowerAwakeMs);
  }
  return o;
}
