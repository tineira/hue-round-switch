#pragma once

#include <Arduino.h>
#include "log.h"
#include "esp_heap_caps.h"

// Display timing for development (TIN-1494): how long each draw path holds the CPU, how
// long a touch takes to reach the panel, and how long the main loop stalls.
// On by default in debug builds (SERIAL_DEBUG 1), compiled out in product builds.
// Every line starts with "[disp]" or "[loop]" so the log can be filtered.
#ifndef DISPLAY_TIMING
#define DISPLAY_TIMING SERIAL_DEBUG
#endif

#if DISPLAY_TIMING

#include <HWCDC.h>
#include <stdarg.h>

// Timing lines never wait for the USB host: a line that does not fit in the free TX buffer is
// dropped and counted (reported in the [loop] line). With a host that stops reading, a blocking
// print waits up to 20 x the TX timeout per line and the loop crawls. Same gate as LOG (log.h).
inline uint32_t gPerfDropped = 0;

inline void perfPrintf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
inline void perfPrintf(const char *fmt, ...) {
  char buf[192];
  va_list ap;
  va_start(ap, fmt);
  const int n = vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  if (n <= 0) {
    return;
  }
  const size_t len = n < (int)sizeof(buf) ? (size_t)n : sizeof(buf) - 1;
  // No USB host seen: drop, as log.h does.
  const int room = HWCDC::isPlugged() ? Serial.availableForWrite() - kLogTxReserve : -1;
  if (room < 0 || (size_t)room < len) {
    gPerfDropped++;
    return;
  }
  Serial.write((const uint8_t *)buf, len);
}

inline uint8_t gPerfDepth = 0;
// The input the next outermost draw answers (touch down, lift, swipe, wake), and when it
// happened. Cleared by the first outermost draw that ends after it.
inline uint32_t gPerfInputUs = 0;
inline const char *gPerfInputWhat = nullptr;
// Falling edge of the touch INT pin: when the finger reached the glass, before the main
// loop noticed it. Armed again after each lift, so a held finger does not move it.
inline volatile uint32_t gPerfEdgeUs = 0;
inline volatile bool gPerfEdgeArmed = true;
// Every falling edge, armed or not: the press that led to the last tap, for "touch -> hue result"
// (TIN-1774: the latency to compare with and without power saving).
inline volatile uint32_t gPerfLastEdgeUs = 0;
// When the last tap or double tap was sent to the Hue job, to split network time from
// display time.
inline uint32_t gPerfFireUs = 0;
inline uint32_t gPerfFireEdgeUs = 0;  // gPerfLastEdgeUs when the tap fired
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
  gPerfLastEdgeUs = micros();
  if (gPerfEdgeArmed) {
    gPerfEdgeUs = micros();
    gPerfEdgeArmed = false;
  }
}

// Since 0.14.0 (TIN-1797) the touch INT's interrupt belongs to power.h (it wakes the loop from
// light sleep), so this hook is not attached: touch times count from when the loop sees the touch,
// and the "touch -> hue result" line is not printed (gPerfLastEdgeUs stays 0).
inline void perfBegin(int touchIntPin) {
  (void)touchIntPin;
  (void)perfTouchEdgeIsr;
  LOGLN("[disp] timing on (no touch INT edge: power.h owns the pin)");
}

inline void perfLogMs(const char *prefix, const char *name, uint32_t us) {
  perfPrintf("%s %*s%s %lu.%02lu ms\n", prefix, gPerfDepth * 2, "", name, (unsigned long)(us / 1000),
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
  gPerfFireEdgeUs = gPerfLastEdgeUs;
  perfPrintf("[disp] fire %s\n", event);
}

inline void perfHueResult(bool ok) {
  if (gPerfFireUs == 0) {
    return;
  }
  const uint32_t now = micros();
  perfLogMs("[disp]", ok ? "fire -> hue result (ok)" : "fire -> hue result (fail)", now - gPerfFireUs);
  if (gPerfFireEdgeUs != 0 && gPerfFireUs - gPerfFireEdgeUs < 5000000UL) {
    perfLogMs("[disp]", ok ? "touch -> hue result (ok)" : "touch -> hue result (fail)", now - gPerfFireEdgeUs);
  }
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
      gPerfDrawSumUs += end - t0;  // canvas time: nothing reaches the panel before the commit
    }
  }
};

// Touch reads in the 5 s window: total, short (< 5 bytes) and bad frames.
inline uint32_t gPerfTouchReads = 0;
inline uint32_t gPerfTouchShort = 0;
inline uint32_t gPerfTouchBad = 0;
inline uint64_t gPerfTouchUs = 0;
inline uint32_t gPerfTouchMaxUs = 0;

struct PerfTouchTimer {
  uint32_t t0;
  PerfTouchTimer() : t0(micros()) {}
  ~PerfTouchTimer() {
    const uint32_t us = micros() - t0;
    gPerfTouchUs += us;
    gPerfTouchMaxUs = us > gPerfTouchMaxUs ? us : gPerfTouchMaxUs;
  }
};
inline size_t gPerfHeapMinShown = 0;

// One commit: what was sent, and the input it answers (measured from the input mark to the end
// of the flush, the same marks as the baseline's "-> pixels sent").
inline void perfFlush(uint32_t px, uint32_t rects, uint32_t tiles, uint32_t us) {
  const uint32_t end = micros();
  gPerfDrawSumUs += us;
  if (px == 0) {
    perfPrintf("[disp] commit 0 px (%lu tiles unchanged)\n", (unsigned long)tiles);
  } else {
    char label[64];
    snprintf(label, sizeof(label), "flush %lu px %lu rects %lu tiles", (unsigned long)px, (unsigned long)rects,
             (unsigned long)tiles);
    perfLogMs("[disp]", label, us);
  }
  if (gPerfInputWhat && end - gPerfInputUs > 1000000) {
    gPerfInputWhat = nullptr;  // no commit answered it within a second
  }
  if (gPerfInputWhat) {
    char label[48];
    snprintf(label, sizeof(label), "%s -> pixels sent", gPerfInputWhat);
    perfLogMs("[disp]", label, end - gPerfInputUs);
    gPerfInputWhat = nullptr;
  }
}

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
    perfPrintf("[loop] %lus: %lu loops, avg %lu us, max %lu.%02lu ms, drawing %lu.%02lu ms, %lu lines dropped\n",
               (unsigned long)(kPerfLoopWindowMs / 1000), (unsigned long)gPerfLoopCount,
               (unsigned long)(gPerfLoopCount ? gPerfLoopSumUs / gPerfLoopCount : 0),
               (unsigned long)(gPerfLoopMaxUs / 1000), (unsigned long)((gPerfLoopMaxUs % 1000) / 10),
               (unsigned long)(gPerfDrawSumUs / 1000), (unsigned long)((gPerfDrawSumUs % 1000) / 10),
               (unsigned long)(gPerfDropped + gLogDropped));
    gLogDropped = 0;
    gPerfDropped = 0;
  }
  // Internal heap: the lowest point since boot, printed when it moved (same caps as ota.h).
  const size_t heapMin = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (heapMin != gPerfHeapMinShown) {
    gPerfHeapMinShown = heapMin;
    perfPrintf("[heap] internal free %u min %u largest %u psram free %u\n",
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT), (unsigned)heapMin,
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
  }
  // Touch reads are summed here, not logged one by one (one line per loop pass while a finger
  // is down flooded the USB log).
  if (gPerfTouchReads) {
    perfPrintf("[touch] %lu reads, avg %lu us, max %lu us, %lu short, %lu without a point\n",
               (unsigned long)gPerfTouchReads, (unsigned long)(gPerfTouchUs / gPerfTouchReads),
               (unsigned long)gPerfTouchMaxUs, (unsigned long)gPerfTouchShort, (unsigned long)gPerfTouchBad);
  }
  gPerfTouchReads = gPerfTouchShort = gPerfTouchBad = 0;
  gPerfTouchUs = 0;
  gPerfTouchMaxUs = 0;
  gPerfLoopWindowStartMs = nowMs;
  gPerfLoopMaxUs = 0;
  gPerfLoopCount = 0;
  gPerfLoopSumUs = 0;
  gPerfDrawSumUs = 0;
}

// Fill dim travel (TIN-1519): on arming, the drawn fill moves to the finger's level at a fixed
// speed. One line per frame that moved it (time since the last step, the step, where the fill
// and the finger are, in pixels of fill height), then the frame count and total time when it
// arrives, or when the lift cuts it short. The commit's flush line follows each step, so the
// board log gives the frame rate and the step per frame.
inline uint32_t gPerfTravelStartUs = 0;
inline uint16_t gPerfTravelFrames = 0;

inline void perfFillTravelBegin() {
  gPerfTravelStartUs = micros();
  gPerfTravelFrames = 0;
}

inline void perfFillTravel(uint32_t dtUs, int16_t fromPx, int16_t toPx, int16_t fingerPx, bool arrived) {
  gPerfTravelFrames++;
  perfPrintf("[disp] fill travel dt %lu.%02lu ms step %d px (%d -> %d, finger %d)\n", (unsigned long)(dtUs / 1000),
             (unsigned long)((dtUs % 1000) / 10), (int)(toPx - fromPx), (int)fromPx, (int)toPx, (int)fingerPx);
  if (arrived) {
    const uint32_t us = micros() - gPerfTravelStartUs;
    perfPrintf("[disp] fill travel arrived: %u frames in %lu.%02lu ms\n", (unsigned)gPerfTravelFrames,
               (unsigned long)(us / 1000), (unsigned long)((us % 1000) / 10));
  }
}

inline void perfFillTravelCut() {
  const uint32_t us = micros() - gPerfTravelStartUs;
  perfPrintf("[disp] fill travel cut by the lift: %u frames in %lu.%02lu ms\n", (unsigned)gPerfTravelFrames,
             (unsigned long)(us / 1000), (unsigned long)((us % 1000) / 10));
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
#define PERF_FLUSH(px, rects, tiles, us) perfFlush(px, rects, tiles, us)
#define PERF_TOUCH_TIMER() PerfTouchTimer perfTouchTimer_
#define PERF_FILL_TRAVEL_BEGIN() perfFillTravelBegin()
#define PERF_FILL_TRAVEL(dtUs, fromPx, toPx, fingerPx, arrived) perfFillTravel(dtUs, fromPx, toPx, fingerPx, arrived)
#define PERF_FILL_TRAVEL_CUT() perfFillTravelCut()
#define PERF_TOUCH_READ(n, ok) (gPerfTouchReads++, gPerfTouchShort += (n) < 5, gPerfTouchBad += (n) >= 5 && !(ok))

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
#define PERF_FLUSH(px, rects, tiles, us) ((void)0)
#define PERF_TOUCH_READ(n, ok) ((void)0)
#define PERF_FILL_TRAVEL_BEGIN() ((void)0)
#define PERF_FILL_TRAVEL(dtUs, fromPx, toPx, fingerPx, arrived) ((void)0)
#define PERF_FILL_TRAVEL_CUT() ((void)0)
#define PERF_TOUCH_TIMER() ((void)0)

#endif
