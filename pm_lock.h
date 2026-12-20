#pragma once

// Power management locks (0.14.0, TIN-1797). The core (`esp32:esp32 3.3.12-pm1`, sketch.yaml) is
// built with CONFIG_PM_ENABLE and CONFIG_FREERTOS_USE_TICKLESS_IDLE: after power.h calls
// esp_pm_configure(), the IDF light-sleeps by itself whenever every task is blocked and no lock
// is held. It runs a core at full speed while any task runs there (its own "rtos" lock) and lowers
// the CPU, and below 80 MHz the APB clock with it, to kPowerPmMinMhz while both cores idle and no
// lock asks for full speed. Work that must not sleep, or whose peripheral keeps working while its
// task waits (SPI DMA, the ADC), holds the locks.
//
// PM_HOLD() holds both work locks until the end of the enclosing scope: the Hue worker's pass,
// the console job (poll, register, update download), the battery reading. The loop has its own
// pair in power.h (screen, touch, USB, Improv, joins, updates: power_policy.h powerPmPlan).

#include <sdkconfig.h>
#include <esp_pm.h>

// The stock 3.3.12 core has neither option: the switch would build, never sleep and lose the
// battery in a day. Build with the sketch.yaml profile (README, "Core").
#if !defined(CONFIG_PM_ENABLE) || !defined(CONFIG_FREERTOS_USE_TICKLESS_IDLE)
#error "This firmware needs the esp32:esp32 3.3.12-pm1 core (CONFIG_PM_ENABLE, tickless idle): build with --profile xiao-s3"
#endif

// Shared by the worker tasks (Hue, console) and short loop sections (battery reading). Counted
// by the IDF, so several holders at once are fine.
inline esp_pm_lock_handle_t gPmWorkCpu = nullptr;    // ESP_PM_CPU_FREQ_MAX: full speed, APB at 80 MHz
inline esp_pm_lock_handle_t gPmWorkAwake = nullptr;  // ESP_PM_NO_LIGHT_SLEEP: no sleep mid-call

// Once, in setup, before the tasks start. Before this, PM_HOLD() holds nothing (and the IDF
// does not light-sleep yet: power.h configures it after).
// Returns false if a lock could not be made (power.h then leaves power management off).
inline bool pmLocksBegin() {
  if (!gPmWorkCpu && esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "work-cpu", &gPmWorkCpu) != ESP_OK) {
    gPmWorkCpu = nullptr;
  }
  if (!gPmWorkAwake && esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "work-awake", &gPmWorkAwake) != ESP_OK) {
    gPmWorkAwake = nullptr;
  }
  return gPmWorkCpu && gPmWorkAwake;
}

struct PmHold {
  esp_pm_lock_handle_t cpu;
  esp_pm_lock_handle_t awake;
  PmHold() : cpu(gPmWorkCpu), awake(gPmWorkAwake) {
    if (cpu) {
      esp_pm_lock_acquire(cpu);
    }
    if (awake) {
      esp_pm_lock_acquire(awake);
    }
  }
  ~PmHold() {
    if (awake) {
      esp_pm_lock_release(awake);
    }
    if (cpu) {
      esp_pm_lock_release(cpu);
    }
  }
  PmHold(const PmHold &) = delete;
  PmHold &operator=(const PmHold &) = delete;
};
#define PM_HOLD() PmHold pmHold_
