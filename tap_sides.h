#pragma once

#include <stdint.h>

// Taps on a page with two lights (console issue #120): which side a tap is on, and when a first tap
// waits for a second one. Pure: no Arduino or hardware headers, so the host tests include it
// (tests/host/test_sides.cpp). ui.h feeds it touches; everything here is the loop's.

enum TapSide : uint8_t { TAP_LEFT = 0, TAP_RIGHT = 1 };

// Where the finger goes down picks the side, for the whole gesture: x < 120 is left. On Classic
// that splits the inner disc in halves, on Fill the glass.
inline constexpr int16_t kTapSplitX = 120;
inline constexpr TapSide tapSideAt(int16_t x) { return x < kTapSplitX ? TAP_LEFT : TAP_RIGHT; }

// Counted from the detected lift. The lift is now seen ~30 ms after the finger leaves
// (was 80-400 ms), so the window grew to keep slow double taps reaching it.
inline constexpr unsigned long kDoubleTapMs = 400;

// A double tap near the middle can have one touch on each side. Two touches this close, from where one
// finger goes down to where the next one does, are one double tap on either side (about 8 mm).
inline constexpr int16_t kDoubleTapNearPx = 60;
inline constexpr bool tapNear(int16_t ax, int16_t ay, int16_t bx, int16_t by) {
  return (int32_t)(ax - bx) * (ax - bx) + (int32_t)(ay - by) * (ay - by) <= (int32_t)kDoubleTapNearPx * kDoubleTapNearPx;
}

enum TapLift : uint8_t {
  TAP_LIFT_FIRE = 0,  // no double-tap recipe: the tap runs now
  TAP_LIFT_WAIT,      // the first tap waits kDoubleTapMs for a second one
  TAP_LIFT_DOUBLE,    // the second tap: the double tap runs
};

struct TapSeq {
  bool wait = false;    // a first tap is waiting
  bool second = false;  // the touch now down is the second tap
  bool crossed = false;  // ... and it is on the other side than the first one
  TapSide side = TAP_LEFT;  // the side of the waiting tap
  int16_t waitX = 0, waitY = 0;  // where the waiting tap went down
  int16_t downX = 0, downY = 0;  // where the last touch on the button did
  unsigned long waitMs = 0;

  void drop() {
    wait = false;
    second = false;
    crossed = false;
  }

  // A touch landed on the button at (x, y). On a page with sides it is the second tap on the same side
  // at any distance, and on the other side only near the first one (tapNear); else it ends the
  // wait. True: the caller runs the waiting tap (`side`) now.
  bool down(bool sided, int16_t x, int16_t y) {
    downX = x;
    downY = y;
    second = false;
    crossed = false;
    if (!wait) {
      return false;
    }
    const bool other = sided && tapSideAt(x) != side;
    if (other && !tapNear(waitX, waitY, x, y)) {
      wait = false;
      return true;
    }
    second = true;
    crossed = other;
    return false;
  }

  // The touch now down became a drag or a swipe, so it is no tap and there is no double tap. A waiting
  // tap on the same side is dropped: the person wanted the drag. True, once, if it was on the other
  // side: that tap was for the other light, and the caller runs it (`side`) before the drag or swipe.
  bool moved() {
    const bool run = second && crossed;
    drop();
    return run;
  }

  // A touch that stayed a tap was lifted.
  TapLift lift(bool hasDouble, unsigned long now) {
    if (second) {
      drop();
      return TAP_LIFT_DOUBLE;
    }
    if (hasDouble) {
      wait = true;
      side = tapSideAt(downX);
      waitX = downX;
      waitY = downY;
      waitMs = now;
      return TAP_LIFT_WAIT;
    }
    return TAP_LIFT_FIRE;
  }

  // No second tap came in time. True once: the caller runs the waiting tap (`side`).
  bool due(bool touching, unsigned long now) {
    if (!wait || touching || second || now - waitMs < kDoubleTapMs) {
      return false;
    }
    wait = false;
    return true;
  }
};
