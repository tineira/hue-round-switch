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
// - Light sleep (POWER_LIGHT_SLEEP 1 only): slices of up to kPowerSliceMs (shorter to the Hue
//   link's next probe), woken by the touch INT going low, the Wi-Fi MAC or the timer, with an awake
//   window after each (powerAwakeAfter). The same helper serves "Charge battery" (battery.h).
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

// Light sleep (POWER_LIGHT_SLEEP builds): after each slice the chip stays awake a while
// (power_policy.h powerAwakeAfter: how long depends on what woke it).
inline unsigned long gPowerAwakeUntilMs = 0;
inline uint32_t gPowerLastLongMs = 0;
inline PowerWin gPowerAwakeWin = POWER_WIN_NONE;  // which window gPowerAwakeUntilMs belongs to

inline wifi_ps_type_t gPowerPs = WIFI_PS_NONE;  // what this firmware last asked the driver for
inline bool gPowerPsKnown = false;
inline PowerUsbSeen gPowerUsb = {false, 0};
inline PowerOut gPowerLast = {false, false, false, POWER_WAIT_NONE, 0};

// Debug readout (SERIAL_DEBUG 1): time spent waiting and asleep, the draw from the level's fall.
inline uint64_t gPowerWaitUs = 0;
inline uint64_t gPowerSleepUs = 0;
inline uint32_t gPowerSleeps = 0;
inline uint32_t gPowerTouchWakes = 0;
// TIN-1792: wakes by cause this minute, refused sleeps, and the dark time per reason (this minute
// for the log; since the switch went on battery for Ready).
inline uint32_t gPowerWifiWakes = 0;
inline uint32_t gPowerTimerWakes = 0;
inline uint32_t gPowerOtherWakes = 0;
inline uint32_t gPowerRefused = 0;
inline PowerWhyTimes gPowerWhyMin = {};
inline PowerWhyTimes gPowerWhyRun = {};
inline uint64_t gPowerPassEndUs = 0;  // end of the last powerTick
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
  const unsigned long onBattMin = gPowerBattRun ? (now - gPowerBattMs) / 60000UL : 0;
  const int estMa = gPowerBattRun ? powerEstMa(gPowerBattPct, battPct, now - gPowerBattMs, kPowerDbgCapMah) : -1;
  const unsigned long avgSleepMs =
      gPowerSleeps ? static_cast<unsigned long>(gPowerSleepUs / 1000ULL / gPowerSleeps) : 0;
  LOG("power: %s, wifi ps %s, cpu %lu MHz, asleep %d%% (%lu sleeps, avg %lu ms; wakes: %lu timer, %lu touch, "
      "%lu wifi, %lu other; %lu refused), loop waits %d%%, wifi drops %d; on battery %lu min, %d -> %d mV, "
      "%d -> %d%%, est %d mA\n",
      o.onBattery ? "battery" : "usb", gPowerPs == WIFI_PS_NONE ? "off" : "min modem",
      static_cast<unsigned long>(getCpuFrequencyMhz()), sleepPct, static_cast<unsigned long>(gPowerSleeps),
      avgSleepMs, static_cast<unsigned long>(gPowerTimerWakes), static_cast<unsigned long>(gPowerTouchWakes),
      static_cast<unsigned long>(gPowerWifiWakes), static_cast<unsigned long>(gPowerOtherWakes),
      static_cast<unsigned long>(gPowerRefused), waitPct, gPowerDbgWifiDrops, onBattMin, gPowerBattMv, battMv,
      gPowerBattPct, battPct, estMa);
  // Where the dark time on battery went this minute, largest first (TIN-1792).
  const uint64_t darkUs = powerWhyTotal(gPowerWhyMin);
  if (darkUs > 0) {
    char line[200];
    int len = snprintf(line, sizeof(line), "power: dark %lu s: sl %d%%",
                       static_cast<unsigned long>(darkUs / 1000000ULL), powerWhyPct(gPowerWhyMin, POWER_WHY_SLEPT));
    PowerWhy top[POWER_WHY_COUNT];
    const int n = powerWhyTop(gPowerWhyMin, top, POWER_WHY_COUNT);
    for (int i = 0; i < n && len > 0 && len < static_cast<int>(sizeof(line)); i++) {
      len += snprintf(line + len, sizeof(line) - len, ", %s %d%%", kPowerWhyCode[top[i]],
                      powerWhyPct(gPowerWhyMin, top[i]));
    }
    LOG("%s\n", line);
  }
  // Ready: the run since the switch went on battery.
  gPowerDbgSleepPct = powerWhyPct(gPowerWhyRun, POWER_WHY_SLEPT);
  PowerWhy top2[2];
  const int n2 = powerWhyTop(gPowerWhyRun, top2, 2);
  for (int i = 0; i < 2; i++) {
    gPowerDbgTopWhy[i] = i < n2 ? static_cast<uint8_t>(top2[i]) : static_cast<uint8_t>(POWER_WHY_COUNT);
    gPowerDbgTopPct[i] = i < n2 ? powerWhyPct(gPowerWhyRun, top2[i]) : 0;
  }
  gPowerWindowMs = now;
  gPowerSleepUs = 0;
  gPowerWaitUs = 0;
  gPowerSleeps = 0;
  gPowerTouchWakes = 0;
  gPowerWifiWakes = 0;
  gPowerTimerWakes = 0;
  gPowerOtherWakes = 0;
  gPowerRefused = 0;
  gPowerWhyMin = PowerWhyTimes{};
}

// One pass's time (from the end of the last powerTick to the end of this one) to its reason,
// when the pass was dark on battery.
inline void powerDbgPass(const PowerIn &in, const PowerOut &o, PowerWhy why, uint64_t sleptUs) {
  const uint64_t nowUs = esp_timer_get_time();
  const uint64_t passUs = gPowerPassEndUs ? nowUs - gPowerPassEndUs : 0;
  gPowerPassEndUs = nowUs;
  if (!o.onBattery) {
    gPowerWhyRun = PowerWhyTimes{};  // a new run starts at the next unplug
    return;
  }
  if (!in.screenDark) {
    return;
  }
  powerWhyAdd(&gPowerWhyMin, why, passUs, sleptUs);
  powerWhyAdd(&gPowerWhyRun, why, passUs, sleptUs);
}
#endif

// End of each loop pass. in: the firmware's state (the .ino fills it). Returns what applied;
// *slept: a light sleep slice ran in this pass.
inline PowerOut powerTick(const PowerIn &in, unsigned long now, int battPct, int battMv, bool *sleptOut = nullptr) {
  if (sleptOut) {
    *sleptOut = false;
  }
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
  const PowerWin win = awakeWindow ? gPowerAwakeWin : POWER_WIN_NONE;
  PowerWhy why = powerWhy(in, win);
  uint64_t sleptUs = 0;
  if (o.wait == POWER_WAIT_LOOP || (o.wait == POWER_WAIT_SLEEP && awakeWindow)) {
    const uint64_t t0 = esp_timer_get_time();
    delay(kPowerLoopWaitMs);
    gPowerWaitUs += esp_timer_get_time() - t0;
  } else if (o.wait == POWER_WAIT_SLEEP) {
    const uint64_t t0 = esp_timer_get_time();
    bool slept = false;
    const esp_sleep_wakeup_cause_t cause =
        powerLightSleep(static_cast<uint64_t>(o.sliceMs) * 1000ULL, true, true, &slept);
    if (sleptOut) {
      *sleptOut = slept;
    }
    if (slept) {  // a refused sleep is not counted
      sleptUs = esp_timer_get_time() - t0;
      gPowerSleepUs += sleptUs;
      gPowerSleeps++;
    } else {
      gPowerRefused++;
      why = POWER_WHY_REFUSED;
    }
    if (!slept) {
      // the cause is an old one: not counted
    } else if (cause == ESP_SLEEP_WAKEUP_GPIO) {
      gPowerTouchWakes++;
    } else if (cause == ESP_SLEEP_WAKEUP_WIFI) {
      gPowerWifiWakes++;
    } else if (cause == ESP_SLEEP_WAKEUP_TIMER) {
      gPowerTimerWakes++;
    } else {
      gPowerOtherWakes++;
    }
    const PowerWake wake = !slept                              ? POWER_WAKE_REFUSED
                           : cause == ESP_SLEEP_WAKEUP_TIMER ? POWER_WAKE_TIMER
                           : cause == ESP_SLEEP_WAKEUP_GPIO  ? POWER_WAKE_TOUCH
                           : cause == ESP_SLEEP_WAKEUP_WIFI  ? POWER_WAKE_WIFI
                                                             : POWER_WAKE_OTHER;
    const unsigned long woke = millis();
    const PowerAwake aw = powerAwakeAfter(wake, static_cast<uint32_t>(woke), &gPowerLastLongMs);
    gPowerAwakeUntilMs = woke + aw.ms;
    gPowerAwakeWin = static_cast<PowerWin>(aw.win);
  }
#if SERIAL_DEBUG
  powerDbgPass(in, o, why, sleptUs);
#else
  (void)why;
  (void)sleptUs;
#endif
  return o;
}
