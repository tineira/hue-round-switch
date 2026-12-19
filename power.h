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
// POWER_PM 1 (spike, TIN-1793; needs the core rebuilt with CONFIG_PM_ENABLE and tickless idle,
// pm_lock.h refuses the stock core): the same policy carried out with esp_pm locks instead. The
// IDF light-sleeps by itself while the loop blocks and no task holds a lock (power_policy.h
// powerPmPlan); no manual slices, no setCpuFrequencyMhz().
//
// POWER_ON_USB 1 (a measuring build): power saving applies on USB too, so a debug build can log
// touch-to-Hue times with modem sleep and 80 MHz in effect. With POWER_PM (TIN-1798, a test bench
// on USB) it applies the dark-screen policy on USB exactly as on battery, with or without a cell:
// Wi-Fi power save (and its listen interval), the dark CPU maximum, the loop's wait and the
// readout. The IDF still holds its own NO_LIGHT_SLEEP lock while a USB host sends frames
// (CONFIG_USJ_NO_AUTO_LS_ON_CONNECTION), and the bench build also holds the APB at 80 MHz and
// forbids light sleep while a host is seen (powerPmUsbHold), so on USB s and k stay near 0, the
// CPU stays at the PM's maximum, and only the radio follows the policy. POWER_MODEM_ONLY 1 (a measuring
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
#include "wifi_listen.h"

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

#include "pm_lock.h"
#if POWER_PM
#include <esp_pm.h>
#include <hal/gpio_ll.h>
#if POWER_LIGHT_SLEEP || POWER_MODEM_ONLY
#error "POWER_PM replaces the manual light sleep and the modem-only build: build it alone"
#endif
#if DISPLAY_TIMING
// DISPLAY_TIMING is SERIAL_DEBUG by default (perf.h): a debug PM build passes DISPLAY_TIMING=0.
#error "POWER_PM uses the touch INT interrupt that the DISPLAY_TIMING hook also uses: add DISPLAY_TIMING=0"
#endif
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
  LOG("power: wifi power save %s%s\n", ps == WIFI_PS_NONE ? "off" : (ps == WIFI_PS_MAX_MODEM ? "max modem" : "min modem"),
      ok ? "" : " (FAILED)");
}

// Setup, Improv and the driver restart: full radio now; the loop lowers it when allowed.
inline void powerWifiPsNone() { powerWifiPsSet(WIFI_PS_NONE, true); }

#if POWER_PM
// PM core (TIN-1793): the loop's own locks. Held from setup until the policy first allows
// sleep; then taken and given back each pass as powerPmPlan() says.
inline esp_pm_lock_handle_t gPmLoopCpu = nullptr;    // ESP_PM_CPU_FREQ_MAX
inline esp_pm_lock_handle_t gPmLoopAwake = nullptr;  // ESP_PM_NO_LIGHT_SLEEP
inline bool gPmLoopCpuHeld = false;
inline bool gPmLoopAwakeHeld = false;
inline TaskHandle_t gPmLoopTask = nullptr;
inline bool gPmReady = false;  // esp_pm_configure() succeeded

// Debug readout: light sleep time and wakes, from the IDF's sleep callbacks (idle task, inside
// the PM's critical section: counters only). Read by the loop.
inline volatile uint64_t gPmSleptUs = 0;
inline volatile uint32_t gPmSleeps = 0;
inline volatile uint32_t gPmWakeTimer = 0;
inline volatile uint32_t gPmWakeGpio = 0;
inline volatile uint32_t gPmWakeWifi = 0;
inline volatile uint32_t gPmWakeOther = 0;
// TIN-1798: light sleeps by length, to see the radio's pace: under 50 ms (a timer or a frame),
// 50-199 ms (about one beacon, 102 ms at 100 TU) and 200 ms or more (several beacons skipped, as
// a listen interval should allow).
inline volatile uint32_t gPmSleepsShort = 0;
inline volatile uint32_t gPmSleepsBeacon = 0;
inline volatile uint32_t gPmSleepsLong = 0;
// TIN-1798: finer sleep lengths, to find the timer that cuts the sleeps short. Upper edges in ms;
// the last bin is anything longer.
static const uint16_t kPmBinEdgesMs[7] = {20, 60, 120, 200, 300, 600, 1100};
inline volatile uint32_t gPmBins[8] = {0, 0, 0, 0, 0, 0, 0, 0};

// Experiment (TIN-1798): POWER_PM_DARK_MAX_MHZ (80 or 160; 0 = off) lowers the PM's maximum
// CPU frequency while the policy allows a slow CPU (dark on battery, nothing that needs speed).
// The Wi-Fi driver takes ESP_PM_CPU_FREQ_MAX for each beacon wake and each frame (IDF
// low-power-mode-wifi.rst:148), so at 240 MHz every wake runs at 240. At 80 and 160 the APB clock
// stays 80 MHz (pm_impl.c:480), so the display SPI and the ADC keep their clock. powerCpuFull()
// puts 240 back before the panel wakes.
#ifndef POWER_PM_DARK_MAX_MHZ
#define POWER_PM_DARK_MAX_MHZ 0
#endif
#if POWER_PM_DARK_MAX_MHZ != 0 && POWER_PM_DARK_MAX_MHZ != 80 && POWER_PM_DARK_MAX_MHZ != 160
#error "POWER_PM_DARK_MAX_MHZ is 0 (off), 80 or 160"
#endif
inline uint32_t gPmMaxMhz = 0;  // the maximum esp_pm_configure() last accepted

inline void powerPmMax(uint32_t mhz) {
  if (!gPmReady || mhz == gPmMaxMhz) {
    return;
  }
  esp_pm_config_t cfg = {};
  cfg.max_freq_mhz = static_cast<int>(mhz);
  cfg.min_freq_mhz = static_cast<int>(kPowerPmMinMhz);
  cfg.light_sleep_enable = true;
  const esp_err_t err = esp_pm_configure(&cfg);
  if (err == ESP_OK) {
    gPmMaxMhz = mhz;
  }
  LOG("power: pm max %lu MHz%s\n", static_cast<unsigned long>(mhz), err == ESP_OK ? "" : " (FAILED)");
}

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

inline void powerCpuSet(uint32_t mhz) { powerPmCpu(mhz >= kPowerCpuFullMhz); }

// Before the panel wakes or anything draws: full speed and no sleep at once (display.h). The
// SPI clock of the display is set from the 80 MHz APB clock, which only a held CPU_FREQ_MAX
// lock guarantees.
inline void powerCpuFull() {
#if POWER_PM_DARK_MAX_MHZ
  powerPmMax(kPowerPmMaxMhz);
#endif
  powerPmCpu(true);
  powerPmAwake(true);
}
#else
inline void powerCpuSet(uint32_t mhz) {
  if (getCpuFrequencyMhz() != mhz) {
    setCpuFrequencyMhz(mhz);
  }
}

// Before the panel wakes or anything draws: full speed at once (display.h).
inline void powerCpuFull() { powerCpuSet(kPowerCpuFullMhz); }
#endif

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

#if POWER_PM
// The touch INT while the loop blocks in POWER_WAIT_SLEEP: low-level type (the GPIO wake source
// needs a level), so the handler masks the pin at once and wakes the loop; the loop restores the
// falling edge and keeps the pin masked until the next wait.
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

#if CONFIG_PM_LIGHT_SLEEP_CALLBACKS
static esp_err_t IRAM_ATTR powerPmSleepExit(int64_t sleptUs, void * /*arg*/) {
  if (sleptUs <= 0) {
    return ESP_OK;  // the IDF did not sleep this time (too short, or refused)
  }
  gPmSleptUs = gPmSleptUs + static_cast<uint64_t>(sleptUs);
  gPmSleeps = gPmSleeps + 1;
  if (sleptUs < 50000) {
    gPmSleepsShort = gPmSleepsShort + 1;
  } else if (sleptUs < 200000) {
    gPmSleepsBeacon = gPmSleepsBeacon + 1;
  } else {
    gPmSleepsLong = gPmSleepsLong + 1;
  }
  {
    const int64_t ms = sleptUs / 1000;
    int b = 0;
    while (b < 7 && ms >= kPmBinEdgesMs[b]) {
      b++;
    }
    gPmBins[b] = gPmBins[b] + 1;
  }
  switch (esp_sleep_get_wakeup_cause()) {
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
  return ESP_OK;
}
#endif

// Once, early in setup (loop task), before the Hue and console tasks start. The loop holds both
// of its locks until the policy first allows sleep, so nothing sleeps during the boot.
#if POWER_ON_USB
// USB test bench (TIN-1798): while a USB host is seen, the APB clock stays at 80 MHz and the chip
// never light-sleeps, whatever the policy says. A bench run on debug-pm-li10-usb (63feebe) lost
// its serial output for good the first time the loop let go of every lock on USB (CPU and APB
// down to 40 MHz, light sleep allowed): the USB Serial/JTAG link does not survive it. With this
// hold the APB_MAX mode runs the CPU at the PM's maximum (pm_impl.c:475-485: 240, or 80 with
// POWER_PM_DARK_MAX_MHZ=80), so on USB only the radio follows the policy.
inline esp_pm_lock_handle_t gPmUsbApb = nullptr;    // ESP_PM_APB_FREQ_MAX
inline esp_pm_lock_handle_t gPmUsbAwake = nullptr;  // ESP_PM_NO_LIGHT_SLEEP
inline bool gPmUsbHeld = false;

inline void powerPmUsbHold(bool want) {
  if (!gPmUsbApb || !gPmUsbAwake || want == gPmUsbHeld) {
    return;
  }
  if (want) {
    esp_pm_lock_acquire(gPmUsbApb);
    esp_pm_lock_acquire(gPmUsbAwake);
  } else {
    esp_pm_lock_release(gPmUsbAwake);
    esp_pm_lock_release(gPmUsbApb);
  }
  gPmUsbHeld = want;
  LOG("power: usb hold %s\n", want ? "on (APB 80 MHz, no light sleep)" : "off");
}
#endif

inline void powerPmBegin() {
  gPmLoopTask = xTaskGetCurrentTaskHandle();
  pmLocksBegin();
  esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "loop-cpu", &gPmLoopCpu);
  esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "loop-awake", &gPmLoopAwake);
#if POWER_ON_USB
  esp_pm_lock_create(ESP_PM_APB_FREQ_MAX, 0, "usb-apb", &gPmUsbApb);
  esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "usb-awake", &gPmUsbAwake);
  powerPmUsbHold(true);  // until the loop sees no host
#endif
  powerPmCpu(true);
  powerPmAwake(true);
  esp_pm_config_t cfg = {};
  cfg.max_freq_mhz = static_cast<int>(kPowerPmMaxMhz);
  cfg.min_freq_mhz = static_cast<int>(kPowerPmMinMhz);
  cfg.light_sleep_enable = true;
  const esp_err_t err = esp_pm_configure(&cfg);
  gPmReady = err == ESP_OK;
  gPmMaxMhz = gPmReady ? kPowerPmMaxMhz : 0;
  LOG("power: pm %d-%lu MHz, light sleep: %s\n", cfg.min_freq_mhz, static_cast<unsigned long>(cfg.max_freq_mhz),
      gPmReady ? "on" : esp_err_to_name(err));
#if CONFIG_PM_LIGHT_SLEEP_CALLBACKS
  esp_pm_sleep_cbs_register_config_t cbs = {};
  cbs.exit_cb = powerPmSleepExit;
  esp_pm_light_sleep_register_cbs(&cbs);
#endif
  // The touch INT: an interrupt that wakes the loop, masked until a wait arms it.
  attachInterrupt(digitalPinToInterrupt(kPinTouchInt), powerPmTouchIsr, FALLING);
  gpio_intr_disable(static_cast<gpio_num_t>(kPinTouchInt));
}

// The loop's wait while it may sleep: up to ms, or until the touch INT goes low. The IDF
// light-sleeps whenever every task is blocked (tickless idle); the touch INT is a GPIO wake
// source for that time only.
inline void powerPmWaitSleep(uint32_t ms) {
  const gpio_num_t pin = static_cast<gpio_num_t>(kPinTouchInt);
  ulTaskNotifyTake(pdTRUE, 0);  // drop a stale wake
  gpio_wakeup_enable(pin, GPIO_INTR_LOW_LEVEL);  // also sets the pin's interrupt to low level
  esp_sleep_enable_gpio_wakeup();
  gpio_intr_enable(pin);
  ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(ms));
  gpio_intr_disable(pin);
  gpio_wakeup_disable(pin);
  gpio_set_intr_type(pin, GPIO_INTR_NEGEDGE);
}
#endif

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
      o.onBattery ? "battery" : "usb", gPowerPs == WIFI_PS_NONE ? "off" : (gPowerPs == WIFI_PS_MAX_MODEM ? "max modem" : "min modem"),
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

#if POWER_PM
#if SERIAL_DEBUG
// Debug readout (PM core): s = % of the time on battery spent in light sleep since the switch
// went on battery; a serial line each minute with the sleeps and wake causes of that minute.
inline uint64_t gPmDbgBattStartUs = 0;
inline uint64_t gPmDbgBattSleptAtStart = 0;
inline uint32_t gPmDbgBattSleepsAtStart = 0;
inline uint64_t gPmDbgMinSleptAtStart = 0;
inline uint32_t gPmDbgMin[5] = {0, 0, 0, 0, 0};  // sleeps, timer, gpio, wifi, other at the minute's start

inline uint32_t gPmDbgPasses = 0;  // loop passes (powerTick calls) since boot
inline uint32_t gPmDbgBattWifiAtStart = 0;
inline uint32_t gPmDbgBattShortAtStart = 0;
inline uint32_t gPmDbgBattBeaconAtStart = 0;
inline uint32_t gPmDbgBattLongAtStart = 0;
// The battery run that ended last (a test bench plugged back in, TIN-1798), for the serial line.
inline bool gPmDbgLastRun = false;
inline unsigned long gPmDbgLastRunMin = 0;
inline int gPmDbgLastRunS = 0;
inline int gPmDbgLastRunK = -1;
inline int gPmDbgLastRunPctFrom = -1;
inline int gPmDbgLastRunPctTo = -1;
inline uint32_t gPmDbgLastRunSleeps[4] = {0, 0, 0, 0};  // wifi wakes, short, beacon, long

// TIN-1798: the run's sleep-length bins and each task's CPU time over the run (FreeRTOS run time
// stats, microseconds), to name what wakes the chip while it is dark.
inline uint32_t gPmDbgBinsAtStart[8] = {};
inline uint32_t gPmDbgLastRunBins[8] = {};
static const int kPmDbgTasks = 32;
struct PmDbgTaskTime {
  char name[16];
  uint32_t us;
};
inline PmDbgTaskTime gPmDbgTasksAtStart[kPmDbgTasks] = {};
inline int gPmDbgTasksAtStartN = 0;
inline PmDbgTaskTime gPmDbgLastRunTasks[8] = {};  // the run's busiest tasks, most first
inline int gPmDbgLastRunTasksN = 0;

inline int powerPmDbgTaskTimes(PmDbgTaskTime *out, int max) {
  static TaskStatus_t st[kPmDbgTasks];
  const UBaseType_t n = uxTaskGetSystemState(st, kPmDbgTasks, nullptr);
  int k = 0;
  for (UBaseType_t i = 0; i < n && k < max; i++, k++) {
    strncpy(out[k].name, st[i].pcTaskName, sizeof(out[k].name) - 1);
    out[k].name[sizeof(out[k].name) - 1] = 0;
    out[k].us = st[i].ulRunTimeCounter;
  }
  return k;
}

inline void powerPmDbgRunStart() {
  for (int b = 0; b < 8; b++) {
    gPmDbgBinsAtStart[b] = gPmBins[b];
  }
  gPmDbgTasksAtStartN = powerPmDbgTaskTimes(gPmDbgTasksAtStart, kPmDbgTasks);
}

inline void powerPmDbgRunEnd() {
  for (int b = 0; b < 8; b++) {
    gPmDbgLastRunBins[b] = gPmBins[b] - gPmDbgBinsAtStart[b];
  }
  static PmDbgTaskTime now[kPmDbgTasks];
  const int n = powerPmDbgTaskTimes(now, kPmDbgTasks);
  gPmDbgLastRunTasksN = 0;
  for (int i = 0; i < n; i++) {
    if (strncmp(now[i].name, "IDLE", 4) == 0) {
      continue;  // the idle tasks count the sleep too, and wrap
    }
    uint32_t d = now[i].us;
    for (int j = 0; j < gPmDbgTasksAtStartN; j++) {
      if (strcmp(now[i].name, gPmDbgTasksAtStart[j].name) == 0) {
        d = now[i].us - gPmDbgTasksAtStart[j].us;
        break;
      }
    }
    // Insert into the top 8, most CPU first.
    int pos = gPmDbgLastRunTasksN;
    while (pos > 0 && gPmDbgLastRunTasks[pos - 1].us < d) {
      pos--;
    }
    if (pos >= 8) {
      continue;
    }
    const int last = gPmDbgLastRunTasksN < 8 ? gPmDbgLastRunTasksN : 7;
    for (int m = last; m > pos; m--) {
      gPmDbgLastRunTasks[m] = gPmDbgLastRunTasks[m - 1];
    }
    gPmDbgLastRunTasks[pos] = now[i];
    gPmDbgLastRunTasks[pos].us = d;
    if (gPmDbgLastRunTasksN < 8) {
      gPmDbgLastRunTasksN++;
    }
  }
}

inline void powerPmDbgLogRunDetail(const uint32_t *bins, const PmDbgTaskTime *tasks, int nTasks, unsigned long min) {
  LOG("power: run sleep lengths: <20 %lu, 20-59 %lu, 60-119 %lu, 120-199 %lu, 200-299 %lu, 300-599 %lu, "
      "600-1099 %lu, 1100+ %lu\n",
      static_cast<unsigned long>(bins[0]), static_cast<unsigned long>(bins[1]), static_cast<unsigned long>(bins[2]),
      static_cast<unsigned long>(bins[3]), static_cast<unsigned long>(bins[4]), static_cast<unsigned long>(bins[5]),
      static_cast<unsigned long>(bins[6]), static_cast<unsigned long>(bins[7]));
  char line[200];
  int len = snprintf(line, sizeof(line), "power: run cpu ms/min:");
  for (int i = 0; i < nTasks && len > 0 && (size_t)len < sizeof(line); i++) {
    const unsigned long perMin = min ? tasks[i].us / 1000UL / min : tasks[i].us / 1000UL;
    len += snprintf(line + len, sizeof(line) - len, " %s %lu", tasks[i].name, perMin);
  }
  LOG("%s\n", line);
}

inline void powerPmDbgTick(unsigned long now, const PowerOut &o, const PowerIn &in, int battPct, int battMv) {
  const bool dark = in.screenDark;
  gPmDbgPasses++;
  const uint64_t nowUs = esp_timer_get_time();
  const uint64_t slept = gPmSleptUs;
  // A test bench (POWER_ON_USB) applies the policy on USB too, but the run counts only while no
  // USB host is seen: from the unplug, not from the boot (TIN-1798). Plugged back in, the run's
  // figures stay on the screen and in the serial line ("last battery run").
#if POWER_ON_USB
  const bool battRun = o.onBattery && !in.usbHost;
#else
  const bool battRun = o.onBattery && battPct >= 0;
#endif
  if (battRun) {
    if (!gPowerBattRun) {
      gPowerBattRun = true;
      gPowerBattMs = now;
      gPowerBattPct = battPct;
      gPowerBattMv = battMv;
      gPmDbgBattStartUs = nowUs;
      gPmDbgBattSleptAtStart = slept;
      gPmDbgBattSleepsAtStart = gPmSleeps;
      gPmDbgBattWifiAtStart = gPmWakeWifi;
      gPmDbgBattShortAtStart = gPmSleepsShort;
      gPmDbgBattBeaconAtStart = gPmSleepsBeacon;
      gPmDbgBattLongAtStart = gPmSleepsLong;
      powerPmDbgRunStart();
    }
    const uint64_t runUs = nowUs - gPmDbgBattStartUs;
    const uint32_t runSleeps = gPmSleeps - gPmDbgBattSleepsAtStart;
    const int pct = powerPmSleepPct(slept - gPmDbgBattSleptAtStart, runUs);
    gPowerDbgSleepPct = pct < 0 ? 0 : pct;
    gPowerDbgWakesPerMin = powerPmWakesPerMin(runSleeps, runUs);
    gPowerDbgAvgSleepMs =
        runSleeps ? static_cast<int>((slept - gPmDbgBattSleptAtStart) / 1000ULL / runSleeps) : -1;
  } else {
#if POWER_ON_USB
    if (gPowerBattRun) {
      gPmDbgLastRun = true;
      gPmDbgLastRunMin = (now - gPowerBattMs) / 60000UL;
      gPmDbgLastRunS = gPowerDbgSleepPct;
      gPmDbgLastRunK = gPowerDbgWakesPerMin;
      gPmDbgLastRunPctFrom = gPowerBattPct;
      gPmDbgLastRunPctTo = battPct;
      gPmDbgLastRunSleeps[0] = gPmWakeWifi - gPmDbgBattWifiAtStart;
      gPmDbgLastRunSleeps[1] = gPmSleepsShort - gPmDbgBattShortAtStart;
      gPmDbgLastRunSleeps[2] = gPmSleepsBeacon - gPmDbgBattBeaconAtStart;
      gPmDbgLastRunSleeps[3] = gPmSleepsLong - gPmDbgBattLongAtStart;
      powerPmDbgRunEnd();
    }
    gPowerBattRun = false;  // the screen keeps the run's s, k and a until the next unplug
#else
    gPowerBattRun = false;
    gPowerDbgWakesPerMin = -1;
    gPowerDbgAvgSleepMs = -1;
#endif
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
  const uint32_t cur[5] = {gPmSleeps, gPmWakeTimer, gPmWakeGpio, gPmWakeWifi, gPmWakeOther};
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
  LOG("power: %s, pm %s, wifi ps %s, cpu %lu MHz, asleep %d%% this minute (%lu sleeps, avg %lu ms; wakes: "
      "%lu timer, %lu touch, %lu wifi, %lu other), %d%% since on battery; wifi drops %d; on battery %lu min, "
      "%d -> %d mV, %d -> %d%%, est %d mA\n",
      o.onBattery ? "battery" : "usb", gPmReady ? "on" : "OFF", gPowerPs == WIFI_PS_NONE ? "off" : "min modem",
      static_cast<unsigned long>(getCpuFrequencyMhz()), minPct, static_cast<unsigned long>(d[0]),
      static_cast<unsigned long>(d[0] ? minSlept / 1000ULL / d[0] : 0), static_cast<unsigned long>(d[1]),
      static_cast<unsigned long>(d[2]), static_cast<unsigned long>(d[3]), static_cast<unsigned long>(d[4]),
      gPowerDbgSleepPct, gPowerDbgWifiDrops, onBattMin, gPowerBattMv, battMv, gPowerBattPct, battPct, estMa);
  gPowerWindowMs = now;
  // TIN-1798: while dark under the policy, the Ready line's fields and the last console poll, to
  // read from serial on a test bench. s and k count since the policy started applying.
  if (dark && o.onBattery) {
    const uint32_t pollEnd = gPowerDbgPollEndMs;
    const bool polled = pollEnd != 0;
    const long agoMs = static_cast<long>(now - pollEnd);  // the job may finish after this pass began
    LOG("power: dark s%d k%d w%d d%d b%d, wifi ps %s, pm max %lu MHz; last console poll %lds ago, rtt %lums, "
        "code %d; passes %lu, wifi %s, console %s, hue %s, log dropped %lu\n",
        gPowerDbgSleepPct, gPowerDbgWakesPerMin, gPowerDbgWifiDrops, gPowerDbgDtim, gPowerDbgBeaconTu,
        gPowerPs == WIFI_PS_NONE ? "off" : (gPowerPs == WIFI_PS_MAX_MODEM ? "max modem" : "min modem"),
        static_cast<unsigned long>(gPmMaxMhz), polled ? (agoMs < 0 ? 0L : agoMs / 1000L) : -1L,
        static_cast<unsigned long>(gPowerDbgPollRttMs), static_cast<int>(gPowerDbgPollCode),
        static_cast<unsigned long>(gPmDbgPasses), in.wifiUp ? "up" : "down", in.consoleBusy ? "busy" : "idle",
        in.hueBusy ? "busy" : "idle", static_cast<unsigned long>(gLogDropped));
    if (gPowerBattRun) {
      LOG("power: this battery run: avg sleep %d ms; sleeps: %lu wifi wakes, %lu under 50 ms, %lu 50-199 ms, "
          "%lu 200 ms or more; listen interval %d\n",
          gPowerDbgAvgSleepMs, static_cast<unsigned long>(gPmWakeWifi - gPmDbgBattWifiAtStart),
          static_cast<unsigned long>(gPmSleepsShort - gPmDbgBattShortAtStart),
          static_cast<unsigned long>(gPmSleepsBeacon - gPmDbgBattBeaconAtStart),
          static_cast<unsigned long>(gPmSleepsLong - gPmDbgBattLongAtStart), gWifiListenReadback);
    }
  }
  if (gPmDbgLastRun && !gPowerBattRun) {
    LOG("power: last battery run %lu min, s%d k%d a%d, %d -> %d%%; sleeps: %lu wifi wakes, %lu under 50 ms, "
        "%lu 50-199 ms, %lu 200 ms or more; listen interval %d\n",
        gPmDbgLastRunMin, gPmDbgLastRunS, gPmDbgLastRunK, gPowerDbgAvgSleepMs, gPmDbgLastRunPctFrom,
        gPmDbgLastRunPctTo, static_cast<unsigned long>(gPmDbgLastRunSleeps[0]),
        static_cast<unsigned long>(gPmDbgLastRunSleeps[1]), static_cast<unsigned long>(gPmDbgLastRunSleeps[2]),
        static_cast<unsigned long>(gPmDbgLastRunSleeps[3]), gWifiListenReadback);
    powerPmDbgLogRunDetail(gPmDbgLastRunBins, gPmDbgLastRunTasks, gPmDbgLastRunTasksN, gPmDbgLastRunMin);
  }
}
#endif

// End of each loop pass (PM core). The locks follow powerPmPlan(); the wait blocks the loop task
// so the IDF can light-sleep. Wi-Fi power save is #37's (modem sleep is what lets the IDF sleep
// between beacons while associated).
inline PowerOut powerTick(const PowerIn &in, unsigned long now, int battPct, int battMv) {
  const PowerOut o = powerDecide(in);
  if (o.onBattery != gPowerLast.onBattery) {
    LOG("power: %s\n", o.onBattery ? "on battery: power saving on" : "on USB or no battery: power saving off");
  }
  gPowerLast = o;
  powerWifiPsSet(o.modemSleep ? wifiDarkPs(in.consoleBusy || in.hueBusy) : WIFI_PS_NONE, false);
#if POWER_PM_DARK_MAX_MHZ
  powerPmMax(o.slowCpu ? POWER_PM_DARK_MAX_MHZ : kPowerPmMaxMhz);
#endif
  // A fresh time for the USB listen window (the pass may have run a battery reading since `now`).
  const PowerPmPlan p = powerPmUsbListen(powerPmPlan(o), static_cast<uint32_t>(millis()));
#if POWER_ON_USB
  powerPmUsbHold(in.usbHost);  // before the loop lets go of its own locks
#endif
  powerPmCpu(p.cpuMax);
  powerPmAwake(p.awake);
#if SERIAL_DEBUG
  powerPmDbgTick(now, o, in, battPct, battMv);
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
#else
// End of each loop pass. in: the firmware's state (the .ino fills it). Returns what applied.
inline PowerOut powerTick(const PowerIn &in, unsigned long now, int battPct, int battMv) {
  const PowerOut o = powerDecide(in);
  if (o.onBattery != gPowerLast.onBattery) {
    LOG("power: %s\n", o.onBattery ? "on battery: power saving on" : "on USB or no battery: power saving off");
  }
  gPowerLast = o;
  powerWifiPsSet(o.modemSleep ? wifiDarkPs(in.consoleBusy || in.hueBusy) : WIFI_PS_NONE, false);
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
#endif
