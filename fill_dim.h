#pragma once

#include <math.h>
#include <stdint.h>

// Fill face dim (TIN-1519): where the finger is on the glass sets the level, and how fast the
// drawn fill travels to it. Pure: no Arduino or hardware headers, so the host tests include it
// (tests/host/test_fill_dim.cpp).
//
// Once a drag is armed, the height of the finger is the level: the top band is 100%, the bottom
// band 1%, linear in between. On arming, the drawn fill travels from the current level to the
// finger's at a fixed speed (linear, no easing; a long jump takes longer), chasing the finger if
// it moves; once it reaches the finger it follows it with no lag for the rest of the drag.

// Tunables for the board test, all in one place.
inline constexpr int kFillDimTopBandPct = 12;     // top 12% of the height: 100% (~29 px of 240)
inline constexpr int kFillDimBottomBandPct = 14;  // bottom 14% of the height: 1% (~34 px of 240)
inline constexpr int kFillDimTravelPxPerS = 1000;  // drawn fill speed until it reaches the finger
// Vertical travel before a Fill touch becomes a dim drag. The CHSC6X steps ~1.9 px, so a still
// finger jitters several pixels: below this a touch stays a tap. The second touch of a double
// tap needs much more, so a double tap is never read as a drag.
inline constexpr int16_t kFillDimStartPx = 18;
inline constexpr int16_t kFillDimStartSecondPx = 40;

// Band heights in pixels for a screen h pixels tall (rounded).
inline constexpr int16_t fillDimTopBandPx(int16_t h) { return (int16_t)((h * kFillDimTopBandPct + 50) / 100); }
inline constexpr int16_t fillDimBottomBandPx(int16_t h) {
  return (int16_t)((h * kFillDimBottomBandPct + 50) / 100);
}

// The level (1-100) for a finger at row y on a screen h pixels tall.
inline int fillDimLevelAt(int16_t y, int16_t h) {
  const int top = fillDimTopBandPx(h);         // rows [0, top) are 100%
  const int bottom = h - fillDimBottomBandPx(h);  // rows [bottom, h) are 1%
  if (y < top) {
    return 100;
  }
  if (y >= bottom || bottom <= top) {
    return 1;
  }
  // Linear: row top is 100, row bottom is 1 (rounded to the nearest level).
  const int span = bottom - top;
  return 1 + ((bottom - y) * 99 * 2 + span) / (2 * span);
}

// Levels the drawn fill may move in dtUs at kFillDimTravelPxPerS, on a screen h pixels tall
// (100 levels fill h pixels).
inline float fillDimTravelLevels(uint32_t dtUs, int16_t h) {
  if (h <= 0) {
    return 100.0f;
  }
  return (float)kFillDimTravelPxPerS * ((float)dtUs / 1000000.0f) * 100.0f / (float)h;
}

// Moves *drawn toward target by at most maxStep levels. True when it got there (*drawn is then
// exactly target): from then on the fill follows the finger with no lag.
inline bool fillDimTravel(float *drawn, int target, float maxStep) {
  const float d = (float)target - *drawn;
  if (fabsf(d) <= maxStep) {
    *drawn = (float)target;
    return true;
  }
  *drawn += d > 0 ? maxStep : -maxStep;
  return false;
}
