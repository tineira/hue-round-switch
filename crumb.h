#pragma once

#include <Arduino.h>
#include "esp_attr.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "log.h"

// Loop watchdog and post-mortem breadcrumbs (debug and product builds).
//
// The Arduino loop task is watched by the task watchdog: a loop pass that does not end within
// kLoopWdtMs resets the switch. Long work never runs in the loop (Hue and console requests and
// the Wi-Fi update run in their own tasks; the loop's longest legitimate blocks are a few NVS
// writes and the 120 ms panel sleep). Setup runs before the loop is watched.
//
// Breadcrumbs live in RTC memory that a reset does not clear: the loop stage and the step
// inside the drawing code that ran last, and a pass counter. After a watchdog reset the next
// boot logs where the loop stopped. The console contract has no field for it, so it is only
// logged.

static const uint32_t kLoopWdtMs = 8000;
static const uint32_t kCrumbMagic = 0x43524D42;  // "CRMB"

enum CrumbStage : uint8_t {
  CRUMB_NONE = 0,
  CRUMB_LOOP_START,
  CRUMB_USB,
  CRUMB_BOOT_BUTTON,
  CRUMB_WIFI,
  CRUMB_HUE_BIND,
  CRUMB_CONSOLE,
  CRUMB_PAGES_FLUSH,
  CRUMB_OTA,
  CRUMB_SCREEN,
  CRUMB_TOKEN,
  CRUMB_TOUCH,
  CRUMB_TICK,
  CRUMB_COMMIT,
  CRUMB_LOOP_END,
  CRUMB_POWER,
  CRUMB_STAGE_COUNT
};

enum CrumbStep : uint8_t {
  STEP_NONE = 0,
  STEP_TOUCH_READ,
  STEP_FILL_MOVE,
  STEP_FILL_DRAW,
  STEP_FILL_ROWS,
  STEP_FILL_TEXT,
  STEP_FILL_DOTS,
  STEP_HUE_RESULTS,
  STEP_RIM_TICK,
  STEP_RIM_RESTORE,
  STEP_FILL_RIM_RESTORE,
  STEP_COMET_DRAW,
  STEP_PAINT,
  STEP_FACE,
  STEP_LEVEL,
  STEP_COMMIT_HASH,
  STEP_COMMIT_SEND,
  STEP_COUNT
};

struct CrumbState {
  uint32_t magic;
  uint32_t pass;
  uint8_t stage;
  uint8_t step;
};

RTC_NOINIT_ATTR inline CrumbState gCrumb;

#define CRUMB(s) (gCrumb.stage = (uint8_t)(s), gCrumb.step = STEP_NONE)
#define CRUMB_STEP(s) (gCrumb.step = (uint8_t)(s))

inline const char *crumbStageName(uint8_t s) {
  static const char *const k[] = {"none",          "loop start", "usb",    "boot button", "wifi",
                                  "hue bind",      "console",    "pages flush", "ota", "screen",
                                  "token",         "touch",      "ui tick", "commit", "loop end", "power"};
  return s < CRUMB_STAGE_COUNT ? k[s] : "?";
}

inline const char *crumbStepName(uint8_t s) {
  static const char *const k[] = {"-",          "touch read",       "fill move",  "fill draw",
                                  "fill rows",  "fill text",        "fill dots",  "hue results",
                                  "rim tick",   "rim restore",      "fill rim restore",
                                  "comet draw", "paint",            "face",       "level",
                                  "commit hash", "commit send"};
  return s < STEP_COUNT ? k[s] : "?";
}

// What the last run left, kept for the log: the USB host usually reconnects well after the
// first boot lines, so the report is repeated for the first minute (crumbReportTick).
inline bool gCrumbHaveReport = false;
inline uint8_t gCrumbLastReason = 0;  // 1 task watchdog, 2 other watchdog, 3 panic
inline uint8_t gCrumbLastStage = 0;
inline uint8_t gCrumbLastStep = 0;
inline uint32_t gCrumbLastPass = 0;
inline bool gCrumbLastValid = false;
inline unsigned long gCrumbReportMs = 0;

inline void crumbReport() {
#if SERIAL_DEBUG
  static const char *const kWhy[] = {"?", "task watchdog", "watchdog", "panic"};
  if (gCrumbLastValid) {
    LOG("last reset: %s in loop stage \"%s\", step \"%s\", pass %lu\n", kWhy[gCrumbLastReason & 3],
        crumbStageName(gCrumbLastStage), crumbStepName(gCrumbLastStep), (unsigned long)gCrumbLastPass);
  } else {
    LOG("last reset: %s (no breadcrumb)\n", kWhy[gCrumbLastReason & 3]);
  }
#endif
}

// Setup: note where the last run stopped if a watchdog or a panic reset it, then start clean.
// The task watchdog resets through a panic, but IDF records ESP_RST_TASK_WDT as the reason, so
// the two stay apart.
inline void crumbBoot() {
  const esp_reset_reason_t why = esp_reset_reason();
  uint8_t reason = 0;
  if (why == ESP_RST_TASK_WDT) {
    reason = 1;
  } else if (why == ESP_RST_INT_WDT || why == ESP_RST_WDT) {
    reason = 2;
  } else if (why == ESP_RST_PANIC) {
    reason = 3;
  }
  if (reason) {
    gCrumbHaveReport = true;
    gCrumbLastReason = reason;
    gCrumbLastValid = gCrumb.magic == kCrumbMagic;
    gCrumbLastStage = gCrumb.stage;
    gCrumbLastStep = gCrumb.step;
    gCrumbLastPass = gCrumb.pass;
    crumbReport();
  }
  gCrumb.magic = kCrumbMagic;
  gCrumb.pass = 0;
  gCrumb.stage = CRUMB_NONE;
  gCrumb.step = STEP_NONE;
}

// Loop: repeat the report every 5 s for the first minute, for a monitor that attached late.
inline void crumbReportTick(unsigned long now) {
  if (!gCrumbHaveReport) {
    return;
  }
  if (now > 60000UL) {
    gCrumbHaveReport = false;
    return;
  }
  if (now - gCrumbReportMs >= 5000UL) {
    gCrumbReportMs = now;
    crumbReport();
  }
}

// End of setup: watch the loop task from now on. The core feeds it after every loop() pass
// (enableLoopWDT); the timeout is raised from the core's 5 s, keeping its idle-task check and
// its reset on trigger.
inline void loopWdtBegin() {
  esp_task_wdt_config_t cfg = {};
  cfg.timeout_ms = kLoopWdtMs;
  cfg.idle_core_mask = 0;
#if CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU0
  cfg.idle_core_mask |= 1u << 0;
#endif
#if CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU1
  cfg.idle_core_mask |= 1u << 1;
#endif
  cfg.trigger_panic = true;
  if (esp_task_wdt_reconfigure(&cfg) != ESP_OK) {
    LOGLN("loop watchdog: reconfigure failed, core default");
  }
  enableLoopWDT();
  LOG("loop watchdog %lu ms\n", (unsigned long)kLoopWdtMs);
}
