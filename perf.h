#pragma once

#include <Arduino.h>
#include "log.h"

// Display timing for development (TIN-1494): how long each draw path holds the CPU, how
// long a touch takes to reach the panel, and how long the main loop stalls.
// On by default in debug builds (SERIAL_DEBUG 1), compiled out in product builds.
// Every line starts with "[disp]" or "[loop]" so the log can be filtered.
#ifndef DISPLAY_TIMING
#define DISPLAY_TIMING SERIAL_DEBUG
#endif

#if DISPLAY_TIMING

inline uint8_t gPerfDepth = 0;
// The input the next outermost draw answers (touch down, lift, swipe, wake), and when it
// happened. Cleared by the first outermost draw that ends after it.
inline uint32_t gPerfInputUs = 0;
inline const char *gPerfInputWhat = nullptr;
// Falling edge of the touch INT pin: when the finger reached the glass, before the main
// loop noticed it. Armed again after each lift, so a held finger does not move it.
inline volatile uint32_t gPerfEdgeUs = 0;
inline volatile bool gPerfEdgeArmed = true;
// When the last tap or double tap was sent to the Hue job, to split network time from
// display time.
inline uint32_t gPerfFireUs = 0;
// Main loop stalls, reported every kPerfLoopWindowMs.
static const uint32_t kPerfLoopWindowMs = 5000;
inline uint32_t gPerfLoopWindowStartMs = 0;
inline uint32_t gPerfLoopMaxUs = 0;
inline uint32_t gPerfLoopCount = 0;
inline uint64_t gPerfLoopSumUs = 0;
inline uint64_t gPerfDrawSumUs = 0;

// static, not inline: an inline IRAM function puts its literals in flash after the code
// ("dangerous relocation: l32r") and the link fails. One translation unit includes this.
static void IRAM_ATTR perfTouchEdgeIsr() {
  if (gPerfEdgeArmed) {
    gPerfEdgeUs = micros();
    gPerfEdgeArmed = false;
  }
}

inline void perfBegin(int touchIntPin) {
  attachInterrupt(digitalPinToInterrupt(touchIntPin), perfTouchEdgeIsr, FALLING);
  LOGLN("[disp] timing on");
}

inline void perfLogMs(const char *prefix, const char *name, uint32_t us) {
  Serial.printf("%s %*s%s %lu.%02lu ms\n", prefix, gPerfDepth * 2, "", name, (unsigned long)(us / 1000),
                (unsigned long)((us % 1000) / 10));
}

// A touch input that the next draw answers. Touch down uses the INT edge when there is one.
inline void perfMarkInput(const char *what, bool fromEdge) {
  uint32_t t = micros();
  if (fromEdge && !gPerfEdgeArmed && gPerfEdgeUs != 0) {
    t = gPerfEdgeUs;
  }
  gPerfInputUs = t;
  gPerfInputWhat = what;
}

inline void perfRearmEdge() {
  gPerfEdgeUs = 0;
  gPerfEdgeArmed = true;
}

inline void perfMarkFire(const char *event) {
  gPerfFireUs = micros();
  Serial.printf("[disp] fire %s\n", event);
}

inline void perfHueResult(bool ok) {
  if (gPerfFireUs == 0) {
    return;
  }
  perfLogMs("[disp]", ok ? "fire -> hue result (ok)" : "fire -> hue result (fail)", micros() - gPerfFireUs);
  gPerfFireUs = 0;
}

struct PerfScope {
  const char *name;
  uint32_t t0;
  explicit PerfScope(const char *n) : name(n), t0(micros()) { gPerfDepth++; }
  ~PerfScope() {
    const uint32_t end = micros();
    gPerfDepth--;
    perfLogMs("[disp]", name, end - t0);
    if (gPerfDepth == 0) {
      gPerfDrawSumUs += end - t0;
      // An input no draw answered within a second (a still finger on the ring, a lift that
      // only fired a tap) is dropped rather than credited to an unrelated draw.
      if (gPerfInputWhat && end - gPerfInputUs > 1000000) {
        gPerfInputWhat = nullptr;
      }
      if (gPerfInputWhat) {
        char label[48];
        snprintf(label, sizeof(label), "%s -> pixels sent", gPerfInputWhat);
        perfLogMs("[disp]", label, end - gPerfInputUs);
        gPerfInputWhat = nullptr;
      }
    }
  }
};

inline void perfLoopEnd(uint32_t startUs) {
  const uint32_t us = micros() - startUs;
  if (us > gPerfLoopMaxUs) {
    gPerfLoopMaxUs = us;
  }
  gPerfLoopCount++;
  gPerfLoopSumUs += us;
  const uint32_t nowMs = millis();
  if (gPerfLoopWindowStartMs == 0) {
    gPerfLoopWindowStartMs = nowMs;
    return;
  }
  if (nowMs - gPerfLoopWindowStartMs < kPerfLoopWindowMs) {
    return;
  }
  // Only windows with something drawn or a stall: an idle switch stays quiet.
  if (gPerfDrawSumUs > 0 || gPerfLoopMaxUs >= 20000) {
    Serial.printf("[loop] %lus: %lu loops, avg %lu us, max %lu.%02lu ms, drawing %lu.%02lu ms\n",
                  (unsigned long)(kPerfLoopWindowMs / 1000), (unsigned long)gPerfLoopCount,
                  (unsigned long)(gPerfLoopCount ? gPerfLoopSumUs / gPerfLoopCount : 0),
                  (unsigned long)(gPerfLoopMaxUs / 1000), (unsigned long)((gPerfLoopMaxUs % 1000) / 10),
                  (unsigned long)(gPerfDrawSumUs / 1000), (unsigned long)((gPerfDrawSumUs % 1000) / 10));
  }
  gPerfLoopWindowStartMs = nowMs;
  gPerfLoopMaxUs = 0;
  gPerfLoopCount = 0;
  gPerfLoopSumUs = 0;
  gPerfDrawSumUs = 0;
}

#define PERF_CAT2(a, b) a##b
#define PERF_CAT(a, b) PERF_CAT2(a, b)
#define PERF_SCOPE(name) PerfScope PERF_CAT(perfScope_, __LINE__)(name)
#define PERF_BEGIN(pin) perfBegin(pin)
#define PERF_INPUT(what) perfMarkInput(what, false)
#define PERF_INPUT_EDGE(what) perfMarkInput(what, true)
#define PERF_REARM_EDGE() perfRearmEdge()
#define PERF_FIRE(event) perfMarkFire(event)
#define PERF_HUE_RESULT(ok) perfHueResult(ok)
#define PERF_LOOP_START() const uint32_t perfLoopStartUs_ = micros()
#define PERF_LOOP_END() perfLoopEnd(perfLoopStartUs_)

#else

#define PERF_SCOPE(name) ((void)0)
#define PERF_BEGIN(pin) ((void)0)
#define PERF_INPUT(what) ((void)0)
#define PERF_INPUT_EDGE(what) ((void)0)
#define PERF_REARM_EDGE() ((void)0)
#define PERF_FIRE(event) ((void)0)
#define PERF_HUE_RESULT(ok) ((void)0)
#define PERF_LOOP_START() ((void)0)
#define PERF_LOOP_END() ((void)0)

#endif
