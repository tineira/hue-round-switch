#pragma once

#include <math.h>
#include <stdint.h>

// Fill face dim (TIN-1519, TIN-1518): where the finger is on the glass sets the level (or off),
// and how fast the drawn fill travels to it. Pure: no Arduino or hardware headers, so the host
// tests include it (tests/host/test_fill_dim.cpp).
//
// Once a drag is armed, the height of the finger is the level: the top band is 100%, linear
// below it down to the bottom band. The bottom band is split (TIN-1518): its top strip is 1%, so
// the finger can rest at the minimum, and everything below is off. Position alone decides, and
// only where the finger is at the lift counts. On arming, the drawn fill travels from the
// current level to the finger's at a fixed speed (linear, no easing; a long jump takes longer),
// chasing the finger if it moves; once it reaches the finger it follows it with no lag for the
// rest of the drag.

// Tunables for the board test, all in one place.
inline constexpr int kFillDimTopBandPct = 12;     // top 12% of the height: 100% (~29 px of 240)
inline constexpr int kFillDimBottomBandPct = 14;  // bottom 14% of the height (~34 px of 240),
inline constexpr int16_t kFillDimOneStripPx = 10;  // of which the top 10 px are 1%, the rest off
inline constexpr int kFillDimTravelPxPerS = 1000;  // drawn fill speed until it reaches the finger
// Vertical travel before a Fill touch becomes a dim drag. The CHSC6X steps ~1.9 px, so a still
// finger jitters several pixels: below this a touch stays a tap. The second touch of a double
// tap needs much more, so a double tap is never read as a drag.
inline constexpr int16_t kFillDimStartPx = 18;
inline constexpr int16_t kFillDimStartSecondPx = 40;

// fillDimLevelAt's answer for the off zone.
inline constexpr int kFillDimOff = 0;
// The screen is round: the bottom band is measured up from the edge of the glass in the finger's
// column, so the off zone keeps its height away from the vertical axis. Columns farther than
// this from the axis use the edge at this distance (a vertical drag there is rare, and the band
// must not climb toward the middle of the screen).
inline constexpr int16_t kFillDimEdgeMaxDx = 90;

// Band heights in pixels for a screen h pixels tall (rounded).
inline constexpr int16_t fillDimTopBandPx(int16_t h) { return (int16_t)((h * kFillDimTopBandPct + 50) / 100); }
inline constexpr int16_t fillDimBottomBandPx(int16_t h) {
  return (int16_t)((h * kFillDimBottomBandPct + 50) / 100);
}

// Last row + 1 of the round glass (diameter h, centred on a w x h screen) in column x, held to
// the screen. Directly below the centre it is h.
inline int16_t fillDimGlassBottom(int16_t x, int16_t w, int16_t h) {
  int dx = x - w / 2;
  dx = dx < 0 ? -dx : dx;
  dx = dx > kFillDimEdgeMaxDx ? kFillDimEdgeMaxDx : dx;
  const int r = h / 2;
  const int b = h / 2 + (int)floorf(sqrtf((float)(r * r - dx * dx)) + 0.5f);
  return (int16_t)(b > h ? h : b);
}

// The level for a finger at (x, y) on a round screen w x h: 1-100, or kFillDimOff.
inline int fillDimLevelAt(int16_t x, int16_t y, int16_t w, int16_t h) {
  const int top = fillDimTopBandPx(h);  // rows [0, top) are 100%
  const int edge = fillDimGlassBottom(x, w, h);
  const int bottom = edge - fillDimBottomBandPx(h);  // rows [bottom, off) are 1%
  const int off = bottom + kFillDimOneStripPx;       // rows [off, ...) are off
  if (y >= off) {
    return kFillDimOff;
  }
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
