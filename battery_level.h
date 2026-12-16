#pragma once

#include <stdint.h>

// Battery level (TIN-1771): the LiPo on the Round Display's JST connector, read on D0 through the
// Round's divider. Pure: no Arduino or hardware headers, so the host tests include it
// (tests/host/test_battery.cpp). The reading itself is battery.h.

// Calibration. The Round's divider is 470K + 470K (Seeed's schematic, R28/R29), so the pin
// reads half the cell; the ADC reads a little low on top of that. Measured on Tomas's board:
// 1995 mV at the pin with 4.02 V at the cell. To recalibrate: read the pin mV (the debug
// readout on Ready or the serial log), measure the cell with a multimeter at once, and set
// this to pin mV / cell mV.
inline constexpr float kBattPinPerCell = 0.4963f;
// A standard LiPo resting curve, cell mV to percent, highest first; linear between points.
struct BattCurvePt {
  int cellMv;
  int pct;
};
inline constexpr BattCurvePt kBattCurve[] = {
    {4200, 100}, {4150, 95}, {4110, 90}, {4080, 85}, {4020, 80}, {3980, 75}, {3950, 70},
    {3910, 65},  {3870, 60}, {3850, 55}, {3840, 50}, {3820, 45}, {3800, 40}, {3790, 35},
    {3770, 30},  {3750, 25}, {3730, 20}, {3710, 15}, {3690, 10}, {3610, 5},  {3270, 0}};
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
