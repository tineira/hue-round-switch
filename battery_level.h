#pragma once

#include <stdint.h>

// Battery level (TIN-1771): the LiPo on the Round Display's JST connector, read on D0 through the
// Round's divider. Pure: no Arduino or hardware headers, so the host tests include it
// (tests/host/test_battery.cpp). The reading itself is battery.h.

// Calibration, in mV at the pin (after the divider). Seeed's example values; calibrate on the
// real cell with a multimeter: the serial log prints the averaged pin mV once a minute.
inline constexpr int kBattEmptyMv = 1850;  // 0%
inline constexpr int kBattFullMv = 2450;   // 100%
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

// 0..100 from pin mV; -1 when no battery is connected (below kBattNoneMv).
inline int battPctFromMv(float mv) {
  if (mv < (float)kBattNoneMv) {
    return -1;
  }
  const float p = (mv - (float)kBattEmptyMv) * 100.0f / (float)(kBattFullMv - kBattEmptyMv);
  if (p <= 0.0f) {
    return 0;
  }
  if (p >= 100.0f) {
    return 100;
  }
  return (int)(p + 0.5f);
}

inline float battSmoothMv(float smooth, int mv, bool first) {
  return first ? (float)mv : smooth + ((float)mv - smooth) * kBattSmooth;
}

// The level to show: it follows pct only when pct is kBattHystPct or more away, so a reading
// that wobbles by one point at a threshold does not flicker the sign. Unknown (-1) on either
// side is taken at once.
inline int battHyst(int shown, int pct) {
  if (shown < 0 || pct < 0) {
    return pct;
  }
  const int d = pct > shown ? pct - shown : shown - pct;
  return d >= kBattHystPct ? pct : shown;
}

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

// The level the Ready sign and the empty check use (shown, with hysteresis); -1 = unknown.
inline int gBattShownPct = -1;
// The last reading for the debug readout on Ready (SERIAL_DEBUG 1 only): smoothed pin mV and the
// level before hysteresis (-1 = no battery). -1 mV = no reading yet.
inline int gBattDbgMv = -1;
inline int gBattDbgPct = -1;
