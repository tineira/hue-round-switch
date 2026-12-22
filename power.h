#pragma once

// Battery life on the wall (TIN-1774; 0.14.0, TIN-1797): carries out power_policy.h's choice each
// loop pass with power management locks, and holds every Wi-Fi power-save call of the firmware
// (nothing else calls WiFi.setSleep).
//
// - On battery: a USB host has not been seen for kPowerUsbHoldMs and the battery pin reads a cell.
//   On USB (a computer) or without a battery: the loop holds both of its locks, as full speed and
//   no sleep as before 0.13.0.
// - Power management (the 3.3.12-pm1 core, pm_lock.h): esp_pm_configure() once in setup, max
//   kPowerPmMaxMhz, min kPowerPmMinMhz, light sleep on. The IDF light-sleeps by itself whenever
//   every task is blocked and no lock is held. The loop's locks follow powerPmPlan(); the Hue
//   worker, the console job and the battery reading hold their own (PM_HOLD()).
// - Wi-Fi power save: NONE by default and while joining, scanning, Improv or an update; on battery
//   while the screen is dark and the network is up, MAX_MODEM with the listen interval, or
//   MIN_MODEM while a console call or Hue work is in flight (wifi_listen.h, TIN-1798). The setup
//   and driver restart paths set NONE through powerWifiPsNone(); the loop lowers it when the
//   policy allows it.
// - Clocks: the IDF holds full speed on a core while any task runs there (its own "rtos" lock,
//   pm_impl.c); the CPU drops to kPowerPmMinMhz only while both cores idle, and below 80 MHz the
//   APB clock drops with it. So a peripheral that keeps working while its task waits needs a lock:
//   the display SPI (a frame waits on DMA) takes full speed through powerCpuFull() (display.h),
//   the ADC reads under PM_HOLD() (battery.h). The backlight LEDC and the touch I2C run from the
//   XTAL in this core and do not depend on the APB.
// - USB: light sleep turns the USB Serial/JTAG pad off (ESP-IDF sleep_modes.c, sleep_console.c; the
//   S3 has no USB wake), so a computer plugged into a sleeping switch may not see it until a touch
//   wakes it; once the computer sends frames, the core's USB monitor and the USB host rule keep the
//   switch awake.
// - "Charge battery" (battery.h) sleeps by hand with powerLightSleep(): minutes at a time with the
//   radio off, timer and touch wakes.

#include <Arduino.h>
#include <WiFi.h>
#include <HWCDC.h>
#include <driver/gpio.h>
#include <esp_pm.h>
#include <esp_sleep.h>
#include <esp_wifi.h>
#include <hal/gpio_ll.h>
#include "log.h"
#include "pm_lock.h"
#include "power_policy.h"
#include "touch.h"
#include "wifi_listen.h"

// The touch INT's interrupt is this file's (powerPmBegin). perf.h's edge hook (perfBegin(), from
// touchBegin()) no longer attaches one.

inline wifi_ps_type_t gPowerPs = WIFI_PS_NONE;  // what this firmware last asked the driver for
inline bool gPowerPsKnown = false;
inline PowerUsbSeen gPowerUsb = {false, 0};
inline PowerOut gPowerLast = {false, false, false, POWER_WAIT_NONE};

inline const char *powerPsName(wifi_ps_type_t ps) {
  return ps == WIFI_PS_NONE ? "off" : (ps == WIFI_PS_MAX_MODEM ? "max modem" : "min modem");
}

// Every Wi-Fi power-save change goes through here. force: ask the driver even if it is the value
// last set (after WiFi.mode(), which applies the stored value at STA start).
inline void powerWifiPsSet(wifi_ps_type_t ps, bool force) {
  bool ok;
  {
    std::lock_guard<std::mutex> lock(gWifiPsMux);  // ordered with the requests (wifi_listen.h)
    // A request lifted MAX_MODEM since the last pass: set the choice again.
    if (gWifiPsLifted) {
      gWifiPsLifted = false;
      force = true;
    }
    ps = wifiPsAfterIo(ps, millis());
    if (!force && gPowerPsKnown && ps == gPowerPs) {
      return;
    }
    // Before STA start this only stores the value; STA start applies it (core STA.cpp:122).
    ok = WiFi.setSleep(ps);
    gPowerPs = ps;
    gPowerPsKnown = ok;
    gWifiPsMax = ok && ps == WIFI_PS_MAX_MODEM;
  }
  LOG("power: wifi power save %s%s\n", powerPsName(ps), ok ? "" : " (FAILED)");  // after the lock
}

// Setup, Improv and the driver restart: full radio now; the loop lowers it when allowed.
inline void powerWifiPsNone() { powerWifiPsSet(WIFI_PS_NONE, true); }

// The loop's own locks. Held from setup until the policy first allows otherwise; then taken and
// given back each pass as powerPmPlan() says. Loop task only (setup included).
inline esp_pm_lock_handle_t gPmLoopCpu = nullptr;    // ESP_PM_CPU_FREQ_MAX
inline esp_pm_lock_handle_t gPmLoopAwake = nullptr;  // ESP_PM_NO_LIGHT_SLEEP
inline bool gPmLoopCpuHeld = false;
inline bool gPmLoopAwakeHeld = false;
inline TaskHandle_t gPmLoopTask = nullptr;
inline bool gPmReady = false;  // esp_pm_configure() succeeded

#if SERIAL_DEBUG && CONFIG_PM_LIGHT_SLEEP_CALLBACKS
#define POWER_PM_SLEEP_STATS 1
#else
#define POWER_PM_SLEEP_STATS 0
#endif
// Debug readout (debug builds only): light sleep time and wakes, from the IDF's sleep exit
// callback (idle task, inside the PM's critical section: counters only). The loop reads them
// under gPmStatsMux, so the 64-bit time is never read half written.
inline portMUX_TYPE gPmStatsMux = portMUX_INITIALIZER_UNLOCKED;
inline volatile uint64_t gPmSleptUs = 0;
inline volatile uint32_t gPmSleeps = 0;
inline volatile uint32_t gPmWakeTimer = 0;
inline volatile uint32_t gPmWakeGpio = 0;
inline volatile uint32_t gPmWakeWifi = 0;
inline volatile uint32_t gPmWakeOther = 0;

inline void powerPmCpu(bool want) {
  if (!gPmLoopCpu || want == gPmLoopCpuHeld) {
    return;
  }
  if (want) {
    esp_pm_lock_acquire(gPmLoopCpu);
  } else {
    esp_pm_lock_release(gPmLoopCpu);
  }
  gPmLoopCpuHeld = want;
}

inline void powerPmAwake(bool want) {
  if (!gPmLoopAwake || want == gPmLoopAwakeHeld) {
    return;
  }
  if (want) {
    esp_pm_lock_acquire(gPmLoopAwake);
  } else {
    esp_pm_lock_release(gPmLoopAwake);
  }
  gPmLoopAwakeHeld = want;
}

// Before the panel wakes or anything is sent to it: full speed and no sleep at once (display.h),
// until the next pass's plan. The SPI clock of the display is set from the 80 MHz APB clock,
// which only a held CPU_FREQ_MAX lock guarantees. Loop task only.
inline void powerCpuFull() {
  powerPmCpu(true);
  powerPmAwake(true);
}

// Light sleep for up to us microseconds, by hand ("Charge battery", battery.h: the radio is off and
// the loop holds its locks, so the IDF does not sleep on its own there). Wakes on the timer, and on
// the touch INT going low when touchWake (the caller checked that INT is high, or it would wake at
// once, again and again). The touch pin's interrupt is off during the sleep: a low-level wake type
// on a pin with its interrupt enabled would fire without end after the wake. After the wake it is
// left masked, with its falling edge type back (powerPmWaitSleep arms it).
inline esp_sleep_wakeup_cause_t powerLightSleep(uint64_t us, bool touchWake) {
  const gpio_num_t pin = static_cast<gpio_num_t>(kPinTouchInt);
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
  esp_sleep_enable_timer_wakeup(us);
  gpio_intr_disable(pin);
  if (touchWake) {
    gpio_wakeup_enable(pin, GPIO_INTR_LOW_LEVEL);
    esp_sleep_enable_gpio_wakeup();
  }
  (void)esp_light_sleep_start();
  const esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
  gpio_wakeup_disable(pin);
  gpio_set_intr_type(pin, GPIO_INTR_NEGEDGE);  // as attachInterrupt(FALLING) left it
  return cause;
}

// The touch INT while the loop blocks in POWER_WAIT_SLEEP: low-level type (the GPIO wake source
// needs a level), so the handler masks the pin at once and wakes the loop; the loop restores the
// falling edge and keeps the pin masked until the next wait.
// static, not inline: an inline IRAM function in a header does not link ("l32r: literal placed
// after use").
static void IRAM_ATTR powerPmTouchIsr() {
  gpio_ll_intr_disable(&GPIO, static_cast<uint32_t>(kPinTouchInt));
  BaseType_t woken = pdFALSE;
  if (gPmLoopTask) {
    vTaskNotifyGiveFromISR(gPmLoopTask, &woken);
  }
  if (woken) {
    portYIELD_FROM_ISR();
  }
}

#if POWER_PM_SLEEP_STATS
// Runs after the flash cache is back (esp_pm_execute_exit_sleep_callbacks), so the call to
// esp_sleep_get_wakeup_cause() in flash is safe; IRAM keeps the counter part short.
static esp_err_t IRAM_ATTR powerPmSleepExit(int64_t sleptUs, void * /*arg*/) {
  if (sleptUs <= 0) {
    return ESP_OK;  // the IDF did not sleep this time (too short, or refused)
  }
  const esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
  portENTER_CRITICAL_ISR(&gPmStatsMux);
  gPmSleptUs = gPmSleptUs + static_cast<uint64_t>(sleptUs);
  gPmSleeps = gPmSleeps + 1;
  switch (cause) {
    case ESP_SLEEP_WAKEUP_TIMER:
      gPmWakeTimer = gPmWakeTimer + 1;
      break;
    case ESP_SLEEP_WAKEUP_GPIO:
      gPmWakeGpio = gPmWakeGpio + 1;
      break;
    case ESP_SLEEP_WAKEUP_WIFI:
      gPmWakeWifi = gPmWakeWifi + 1;
      break;
    default:
      gPmWakeOther = gPmWakeOther + 1;
      break;
  }
  portEXIT_CRITICAL_ISR(&gPmStatsMux);
  return ESP_OK;
}
#endif

// Once, early in setup (loop task), before "Charge battery" and before the Hue and console tasks
// start. The loop holds both of its locks until the policy first allows otherwise, so nothing
// sleeps or slows down during the boot.
inline void powerPmBegin() {
  gPmLoopTask = xTaskGetCurrentTaskHandle();
  const bool workLocks = pmLocksBegin();
  const bool loopLocks =
      esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "loop-cpu", &gPmLoopCpu) == ESP_OK &&
      esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "loop-awake", &gPmLoopAwake) == ESP_OK;
  powerCpuFull();
  // The touch INT: an interrupt that wakes the loop, masked until a wait arms it.
  attachInterrupt(digitalPinToInterrupt(kPinTouchInt), powerPmTouchIsr, FALLING);
  gpio_intr_disable(static_cast<gpio_num_t>(kPinTouchInt));
  if (!workLocks || !loopLocks) {
    // Without every lock, something that must stay awake could not: no power management at all
    // (the switch runs at full speed and never sleeps, as before 0.13.0).
    LOGLN("power: pm lock create FAILED: power management off");
    return;
  }
  esp_pm_config_t cfg = {};
  cfg.max_freq_mhz = static_cast<int>(kPowerPmMaxMhz);
  cfg.min_freq_mhz = static_cast<int>(kPowerPmMinMhz);
  cfg.light_sleep_enable = true;
  const esp_err_t err = esp_pm_configure(&cfg);
  gPmReady = err == ESP_OK;
  LOG("power: pm %d-%d MHz, light sleep: %s\n", cfg.min_freq_mhz, cfg.max_freq_mhz,
      gPmReady ? "on" : esp_err_to_name(err));
#if POWER_PM_SLEEP_STATS
  esp_pm_sleep_cbs_register_config_t cbs = {};
  cbs.exit_cb = powerPmSleepExit;
  esp_pm_light_sleep_register_cbs(&cbs);
#endif
}

// The loop's wait while it may sleep: up to ms, or until the touch INT goes low. The IDF
// light-sleeps whenever every task is blocked (tickless idle); the touch INT is a GPIO wake
// source for that time only. A touch takes full speed at once, so the touch read and the screen
// wake that follow run at full speed.
inline void powerPmWaitSleep(uint32_t ms) {
  const gpio_num_t pin = static_cast<gpio_num_t>(kPinTouchInt);
  ulTaskNotifyTake(pdTRUE, 0);  // drop a stale wake
  gpio_wakeup_enable(pin, GPIO_INTR_LOW_LEVEL);  // also sets the pin's interrupt to low level
  esp_sleep_enable_gpio_wakeup();
  gpio_intr_enable(pin);
  uint32_t touched = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(ms));
  gpio_intr_disable(pin);
  // A touch between the timeout and the line above notified the loop after the take: take it now,
  // so no notification stays pending across the pass.
  touched += ulTaskNotifyTake(pdTRUE, 0);
  gpio_wakeup_disable(pin);
  gpio_set_intr_type(pin, GPIO_INTR_NEGEDGE);
  if (touched) {
    powerCpuFull();
  }
}

inline bool powerUsbHostNow(unsigned long now) {
  return powerUsbHost(&gPowerUsb, HWCDC::isPlugged(), static_cast<uint32_t>(now));
}

#if SERIAL_DEBUG
// Debug readout: s = % of the time on battery spent in light sleep since the switch went on
// battery; a serial line each minute (seen on USB only, where the switch does not sleep) with
// the sleeps and wake causes of that minute and the draw estimated from the level's fall.
inline unsigned long gPowerWindowMs = 0;
inline bool gPowerBattRun = false;  // on battery since gPowerBattMs at gPowerBattPct
inline unsigned long gPowerBattMs = 0;
inline int gPowerBattPct = -1;
inline int gPowerBattMv = -1;
static const unsigned long kPowerLogMs = 60000;
static const int kPowerDbgCapMah = 800;  // the test cell (802540)
inline uint64_t gPmDbgBattStartUs = 0;
inline uint64_t gPmDbgBattSleptAtStart = 0;
inline uint64_t gPmDbgMinSleptAtStart = 0;
inline uint32_t gPmDbgMin[5] = {0, 0, 0, 0, 0};  // sleeps, timer, gpio, wifi, other at the minute's start
inline uint32_t gPmDbgBattWifiAtStart = 0;  // Wi-Fi and timer wakes when the battery run started
inline uint32_t gPmDbgBattTimerAtStart = 0;

inline void powerPmDbgTick(unsigned long now, const PowerOut &o, int battPct, int battMv) {
  const uint64_t nowUs = esp_timer_get_time();
  portENTER_CRITICAL(&gPmStatsMux);
  const uint64_t slept = gPmSleptUs;
  const uint32_t cur[5] = {gPmSleeps, gPmWakeTimer, gPmWakeGpio, gPmWakeWifi, gPmWakeOther};
  portEXIT_CRITICAL(&gPmStatsMux);
  if (o.onBattery && battPct >= 0) {
    if (!gPowerBattRun) {
      gPowerBattRun = true;
      gPowerBattMs = now;
      gPowerBattPct = battPct;
      gPowerBattMv = battMv;
      gPmDbgBattStartUs = nowUs;
      gPmDbgBattSleptAtStart = slept;
      gPmDbgBattWifiAtStart = cur[3];
      gPmDbgBattTimerAtStart = cur[1];
    }
    const int pct = powerPmSleepPct(slept - gPmDbgBattSleptAtStart, nowUs - gPmDbgBattStartUs);
    gPowerDbgSleepPct = pct < 0 ? 0 : pct;
    // TIN-1798: the run's length and its Wi-Fi and timer wakes per minute. They stay as they are
    // once the switch is back on USB, until the next run starts.
    const unsigned long runMs = now - gPowerBattMs;
    gPowerDbgRunMin = static_cast<int>(runMs / 60000UL);
    gPowerDbgWifiPerMin = powerPerMin(cur[3] - gPmDbgBattWifiAtStart, runMs);
    gPowerDbgTimerPerMin = powerPerMin(cur[1] - gPmDbgBattTimerAtStart, runMs);
  } else {
    gPowerBattRun = false;
  }
  if (gPowerWindowMs == 0) {
    gPowerWindowMs = now;
    gPmDbgMinSleptAtStart = slept;
    return;
  }
  const unsigned long span = now - gPowerWindowMs;
  if (span < kPowerLogMs) {
    return;
  }
  uint32_t d[5];
  for (int i = 0; i < 5; i++) {
    d[i] = cur[i] - gPmDbgMin[i];
    gPmDbgMin[i] = cur[i];
  }
  const uint64_t minSlept = slept - gPmDbgMinSleptAtStart;
  gPmDbgMinSleptAtStart = slept;
  const int minPct = powerPmSleepPct(minSlept, static_cast<uint64_t>(span) * 1000ULL);  // span > 0 here
  const unsigned long onBattMin = gPowerBattRun ? (now - gPowerBattMs) / 60000UL : 0;
  const int estMa = gPowerBattRun ? powerEstMa(gPowerBattPct, battPct, now - gPowerBattMs, kPowerDbgCapMah) : -1;
  LOG("power: %s, pm %s, wifi ps %s, loop cpu lock %s, asleep %d%% this minute (%lu sleeps, avg %lu ms; wakes: "
      "%lu timer, %lu touch, %lu wifi, %lu other), %d%% since on battery; wifi drops %d; on battery %lu min, "
      "%d -> %d mV, %d -> %d%%, est %d mA\n",
      o.onBattery ? "battery" : "usb", gPmReady ? "on" : "OFF", powerPsName(gPowerPs),
      gPmLoopCpuHeld ? "held" : "free", minPct, static_cast<unsigned long>(d[0]),
      static_cast<unsigned long>(d[0] ? minSlept / 1000ULL / d[0] : 0), static_cast<unsigned long>(d[1]),
      static_cast<unsigned long>(d[2]), static_cast<unsigned long>(d[3]), static_cast<unsigned long>(d[4]),
      gPowerDbgSleepPct, gPowerDbgWifiDrops, onBattMin, gPowerBattMv, battMv, gPowerBattPct, battPct, estMa);
  // Its own line: the one above is close to logPrintf's 256 bytes (TIN-1798).
  LOG("power: battery run %d min, %d wifi and %d timer wakes/min; listen interval %d\n", gPowerDbgRunMin,
      gPowerDbgWifiPerMin, gPowerDbgTimerPerMin, gWifiListenUp);
  gPowerWindowMs = now;
}
#endif

// End of each loop pass. in: the firmware's state (the .ino fills it). The locks follow
// powerPmPlan(); the wait blocks the loop task so the IDF can light-sleep. Returns what applied.
inline PowerOut powerTick(const PowerIn &in, unsigned long now, int battPct, int battMv) {
  const PowerOut o = powerDecide(in);
  if (o.onBattery != gPowerLast.onBattery) {
    LOG("power: %s\n", o.onBattery ? "on battery: power saving on" : "on USB or no battery: power saving off");
  }
  gPowerLast = o;
  powerWifiPsSet(o.modemSleep ? wifiDarkPs(in.consoleBusy || in.hueBusy) : WIFI_PS_NONE, false);
  const PowerPmPlan p = powerPmPlan(o);
  powerPmCpu(p.cpuMax);
  powerPmAwake(p.awake);
#if SERIAL_DEBUG
  powerPmDbgTick(now, o, battPct, battMv);
#else
  (void)now;
  (void)battPct;
  (void)battMv;
#endif
  if (p.waitMs == 0) {
    return o;
  }
  if (p.touchWake) {
    powerPmWaitSleep(p.waitMs);
  } else {
    delay(p.waitMs);
  }
  return o;
}
