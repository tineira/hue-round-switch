#pragma once

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <atomic>

// Battery level (TIN-1771): the LiPo on the Round Display's JST connector, read on D0 through the
// Round's divider. Pure: no Arduino or hardware headers, so the host tests include it
// (tests/host/test_battery.cpp). The reading itself is battery.h.

// Calibration. The Round's divider is 470K + 470K (Seeed's schematic, R28/R29), so the pin
// reads half the cell; the ADC reads a little low on top of that. Measured on Tomas's board:
// 1995 mV at the pin with 4.02 V at the cell. To recalibrate: read the pin mV (the debug
// readout on Ready or the serial log), measure the cell with a multimeter at once, and set
// this to pin mV / cell mV.
inline constexpr float kBattPinPerCell = 0.4963f;
// Cell mV (as read under load) to percent, highest first; linear between points. Measured on
// Tomas's board in a full discharge on battery at the light-sleep draw (2026-12-24 to 12-30,
// TIN-2090): 132.7 h from a full charge to "Charge battery" (3.55 V), in normal use. The percent is
// the share of that time left, from 100 at the unplug to about 2.5 at the stop. The voltages are
// estimates: the levels the console kept (one each half hour, 2-point steps) put back through the
// curve before this one. The draw was not constant either, so expect a few points of error. The
// points under 3.6 V set where the switch stops: the same voltage as before, within a few mV. At or
// above the first point is 100%. The history in the console from before 0.21.1 is in the old
// percent. Measure it again when the draw changes.
struct BattCurvePt {
  int cellMv;
  int pct;
};
inline constexpr BattCurvePt kBattCurve[] = {
    {4120, 100}, {4015, 98}, {3950, 68}, {3820, 48}, {3780, 31}, {3750, 22},
    {3690, 15},  {3650, 9},  {3570, 5},  {3540, 2},  {3470, 0}};
inline constexpr int kBattCurvePts = sizeof(kBattCurve) / sizeof(kBattCurve[0]);
// Below this the pin is not connected to a battery (the Round's switch OFF, or a floating pad):
// no level is known, so nothing is shown and the switch never stops for an empty battery.
inline constexpr int kBattNoneMv = 1000;

inline constexpr int kBattHystPct = 2;    // the shown level moves only by this much or more
inline constexpr int kBattSignPct = 20;   // the sign shows at this level and below
inline constexpr int kBattWarnPct = 10;   // the sign turns the theme's error colour here and below
inline constexpr int kBattEmptyPct = 3;   // "Charge battery", then sleep
inline constexpr int kBattBackPct = 8;    // asleep: start again only at this level or above
// Each new sample moves the smoothed voltage this far toward it (the voltage sags under Wi-Fi).
inline constexpr float kBattSmooth = 0.25f;

inline float battCellMv(float pinMv) { return pinMv / kBattPinPerCell; }

// 0..100 from cell mV on kBattCurve, clamped.
inline int battPctFromCellMv(float cell) {
  if (cell >= (float)kBattCurve[0].cellMv) {
    return 100;
  }
  for (int i = 1; i < kBattCurvePts; i++) {
    const BattCurvePt &hi = kBattCurve[i - 1];
    const BattCurvePt &lo = kBattCurve[i];
    if (cell >= (float)lo.cellMv) {
      const float p = (float)lo.pct + (cell - (float)lo.cellMv) * (float)(hi.pct - lo.pct) /
                                          (float)(hi.cellMv - lo.cellMv);
      return (int)(p + 0.5f);
    }
  }
  return 0;
}

// 0..100 from pin mV; -1 when no battery is connected (below kBattNoneMv).
inline int battPctFromMv(float mv) {
  if (mv < (float)kBattNoneMv) {
    return -1;
  }
  return battPctFromCellMv(battCellMv(mv));
}

inline float battSmoothMv(float smooth, int mv, bool first) {
  return first ? (float)mv : smooth + ((float)mv - smooth) * kBattSmooth;
}

// The level to show: it follows pct only when pct is kBattHystPct or more away, so a reading
// that wobbles by one point at a threshold does not flicker the sign. Unknown (-1) on either
// side is taken at once, and so is 100: from 99 it could never get there.
inline int battHyst(int shown, int pct) {
  if (shown < 0 || pct < 0 || pct == 100) {
    return pct;
  }
  const int d = pct > shown ? pct - shown : shown - pct;
  return d >= kBattHystPct ? pct : shown;
}

// Before the empty-battery sleep: get the touch INT high, so a touch can wake the switch. While
// INT is low, read (and drop) a report: the controller may hold INT low until one is read, as
// after power-on when nothing has read it yet. A finger on the glass also holds it low. True once
// INT has been high for liftMs in a row; false if that never happens within maxMs (then the
// sleep wakes on the timer only). The callables keep it testable on the host: intLow() reads
// INT, readReport() reads one report, waitMs(ms) waits, nowMs() is the clock.
template <class IntLow, class ReadReport, class WaitMs, class NowMs>
inline bool battTouchRelease(IntLow intLow, ReadReport readReport, WaitMs waitMs, NowMs nowMs,
                             uint32_t maxMs, uint32_t liftMs, int *reads) {
  // uint32_t: millis() is 32-bit on the board; the host tests run where unsigned long is 64-bit.
  const uint32_t t0 = (uint32_t)nowMs();
  bool high = false;
  uint32_t highSince = 0;
  for (;;) {
    const uint32_t now = (uint32_t)nowMs();
    if (!intLow()) {
      if (!high) {
        high = true;
        highSince = now;
      }
      if (now - highSince >= liftMs) {
        return true;
      }
    } else {
      high = false;
      readReport();
      if (reads) {
        (*reads)++;
      }
    }
    if (now - t0 >= maxMs) {
      return false;
    }
    waitMs(5);
  }
}

// Running with the level at kBattEmptyPct or below: halt ("Charge battery") only when no USB host
// (a computer) has been seen for goneMs. hostSeen: a host was seen at lastHostMs.
// uint32_t, as millis() is on the board, so the difference wraps there and in the host tests alike.
inline bool battRunHalt(bool empty, bool hostSeen, uint32_t now, uint32_t lastHostMs, uint32_t goneMs) {
  if (!empty) {
    return false;
  }
  return !hostSeen || now - lastHostMs >= goneMs;
}

// In the halt, a wake reading that ends it: the battery is back (kBattBackPct or more), or no
// battery is read at all (pct -1: the power switch OFF on USB, say), so the switch restarts.
inline bool battWakeBack(int pct) { return pct < 0 || pct >= kBattBackPct; }

inline bool battPctEmpty(int shown) { return shown >= 0 && shown <= kBattEmptyPct; }

// What the Ready sign draws, as one value to compare frames by: -1 = hidden, else the fill width
// in px (1..innerPx) plus 0x100 when it is in the error colour.
inline int battSignKey(int shown, int innerPx) {
  if (shown < 0 || shown > kBattSignPct) {
    return -1;
  }
  int px = (shown * innerPx + 50) / 100;
  if (px < 1) {
    px = 1;
  }
  return px | (shown <= kBattWarnPct ? 0x100 : 0);
}
inline int battSignFillPx(int key) { return key & 0xFF; }
inline bool battSignWarn(int key) { return (key & 0x100) != 0; }

// Contrast of the sign against what is behind it (Tomas, 2026-12-17). WCAG 2 contrast ratio of the
// icon colour (ink, or the theme's error colour at kBattWarnPct and below) against the real
// background behind it. At kBattMinContrast or more the icon is drawn as is; below, it sits on a
// black or white chip (whichever contrasts more with the background). On the chip the error icon
// stays the error colour; the ink icon takes the colour opposite the chip.
inline constexpr float kBattMinContrast = 3.0f;
inline constexpr uint16_t kBattChipBlack = 0x0000;
inline constexpr uint16_t kBattChipWhite = 0xFFFF;

// WCAG relative luminance of an RGB565 colour (channels widened to 8 bits, sRGB linearized).
inline float battLum565(uint16_t c) {
  const int r5 = (c >> 11) & 0x1F, g6 = (c >> 5) & 0x3F, b5 = c & 0x1F;
  const float ch[3] = {(float)((r5 << 3) | (r5 >> 2)) / 255.0f, (float)((g6 << 2) | (g6 >> 4)) / 255.0f,
                       (float)((b5 << 3) | (b5 >> 2)) / 255.0f};
  float lin[3];
  for (int i = 0; i < 3; i++) {
    lin[i] = ch[i] <= 0.04045f ? ch[i] / 12.92f : powf((ch[i] + 0.055f) / 1.055f, 2.4f);
  }
  return 0.2126f * lin[0] + 0.7152f * lin[1] + 0.0722f * lin[2];
}

// (L1 + 0.05) / (L2 + 0.05), lighter over darker: 1 to 21.
inline float battContrast(uint16_t a, uint16_t b) {
  const float la = battLum565(a), lb = battLum565(b);
  return la > lb ? (la + 0.05f) / (lb + 0.05f) : (lb + 0.05f) / (la + 0.05f);
}

struct BattSignLook {
  bool chip;
  uint16_t chipCol;  // when chip
  uint16_t iconCol;
};

// What to draw for the sign over a background. bgA and bgB are the colours behind it (the same
// colour twice when uniform; the two halves on the split face, or above and below the fill edge):
// the worse of the two decides.
inline BattSignLook battSignLook(bool warn, uint16_t ink, uint16_t error, uint16_t bgA, uint16_t bgB) {
  const uint16_t icon = warn ? error : ink;
  const float ca = battContrast(icon, bgA), cb = battContrast(icon, bgB);
  if ((ca < cb ? ca : cb) >= kBattMinContrast) {
    return {false, 0, icon};
  }
  const float bA = battContrast(kBattChipBlack, bgA), bB = battContrast(kBattChipBlack, bgB);
  const float wA = battContrast(kBattChipWhite, bgA), wB = battContrast(kBattChipWhite, bgB);
  const bool black = (bA < bB ? bA : bB) >= (wA < wB ? wA : wB);
  const uint16_t chip = black ? kBattChipBlack : kBattChipWhite;
  return {true, chip, warn ? error : (black ? kBattChipWhite : kBattChipBlack)};
}
// On a Fill page: from the page's fill colour only (what covers the icon at full level), never
// from where the dim edge is, so the chip does not change while dimming (Tomas, 2026-12-17). Over
// the unfilled area a dark chip blends in.
inline BattSignLook battFillSignLook(bool warn, uint16_t ink, uint16_t error, uint16_t fill) {
  return battSignLook(warn, ink, error, fill, fill);
}
// Folded into the sign key so a frame compare sees a look change.
inline int battSignKeyLook(int key, const BattSignLook &l) {
  if (key < 0 || !l.chip) {
    return key;
  }
  return key | 0x200 | (l.chipCol == kBattChipWhite ? 0x400 : 0);
}

// The level the Ready sign and the empty check use (shown, with hysteresis); -1 = unknown.
inline int gBattShownPct = -1;
// The last reading for the debug readout on Ready (SERIAL_DEBUG 1 only): smoothed pin mV and the
// level before hysteresis (-1 = no battery). -1 mV = no reading yet.
inline int gBattDbgMv = -1;
inline int gBattDbgPct = -1;
// The halt's wake readings, for the log and the debug lines under "Charge battery": the first
// read right after the wake, the settled average the decision uses, its level, and how many
// timer and touch wakes there were since the halt began.
inline int gBattWakeFirstMv = -1;
inline int gBattWakeMv = -1;
inline int gBattWakePct = -1;
inline int gBattTimerWakes = 0;
inline int gBattTouchWakes = 0;

// --- Report (contract tineira/hue-switch-console#126) ---

// The level for the poll's `battery`, -1 to leave it out: no battery read, or a computer on USB (the
// reading is too high while it charges). A charger cannot be told from the battery. The loop writes
// it, the console task reads it.
inline std::atomic<int8_t> gBattReportPct{-1};

inline int8_t battReportPct(int shown, bool onBattery) {
  return onBattery && shown >= 0 && shown <= 100 ? static_cast<int8_t>(shown) : -1;
}

// `&battery=…` into `out`, or "" without a level. false: `out` is too small, with `out` empty.
inline bool battQuery(char *out, size_t size, int pct) {
  if (!out || size == 0) {
    return false;
  }
  out[0] = '\0';
  if (pct < 0 || pct > 100) {
    return true;
  }
  const int n = snprintf(out, size, "&battery=%d", pct);
  if (n < 0 || static_cast<size_t>(n) >= size) {
    out[0] = '\0';
    return false;
  }
  return true;
}
