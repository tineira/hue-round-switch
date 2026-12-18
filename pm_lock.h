#pragma once

// Spike (TIN-1793): power management locks for a core rebuilt with CONFIG_PM_ENABLE and
// CONFIG_FREERTOS_USE_TICKLESS_IDLE. With POWER_PM 1 the IDF light-sleeps by itself whenever
// every task is blocked and no lock below is held; the work that must not sleep, or must run at
// full speed, holds them.
//
// POWER_PM 0 (every build with the stock 3.3.12 core, CI included): PM_HOLD() is nothing.

#ifndef POWER_PM
#define POWER_PM 0
#endif

#if POWER_PM
#include <sdkconfig.h>
#include <esp_pm.h>

#if !defined(CONFIG_PM_ENABLE) || !defined(CONFIG_FREERTOS_USE_TICKLESS_IDLE)
#error "POWER_PM 1 needs the PM core (CONFIG_PM_ENABLE and CONFIG_FREERTOS_USE_TICKLESS_IDLE); see TIN-1793"
#endif

// Shared by the worker tasks (Hue, console) and short loop sections (battery reading). Counted
// by the IDF, so several holders at once are fine.
inline esp_pm_lock_handle_t gPmWorkCpu = nullptr;    // ESP_PM_CPU_FREQ_MAX: TLS at full speed
inline esp_pm_lock_handle_t gPmWorkAwake = nullptr;  // ESP_PM_NO_LIGHT_SLEEP: no sleep mid-call

// Once, in setup, before the tasks start. Before this, PM_HOLD() holds nothing (and the IDF
// does not light-sleep yet: power.h configures it after).
inline void pmLocksBegin() {
  if (!gPmWorkCpu) {
    esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "work-cpu", &gPmWorkCpu);
  }
  if (!gPmWorkAwake) {
    esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "work-awake", &gPmWorkAwake);
  }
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

#else
#define PM_HOLD() ((void)0)
#endif
