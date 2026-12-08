// Host tests for the Fill face dim mapping (fill_dim.h): where the finger is sets the level, and
// how fast the drawn fill travels to it. Plain C++ on a PC, no board: see run.sh.

#include "fill_dim.h"

#include <stdio.h>

static int gFailures = 0;
static int gChecks = 0;

#define CHECK(cond)                                                            \
  do {                                                                         \
    gChecks++;                                                                 \
    if (!(cond)) {                                                             \
      gFailures++;                                                             \
      fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
    }                                                                          \
  } while (0)

#define CHECK_EQ(got, want)                                                                         \
  do {                                                                                              \
    gChecks++;                                                                                      \
    const long g_ = (long)(got);                                                                    \
    const long w_ = (long)(want);                                                                   \
    if (g_ != w_) {                                                                                 \
      gFailures++;                                                                                  \
      fprintf(stderr, "%s:%d: %s\n  got:  %ld\n  want: %ld\n", __FILE__, __LINE__, #got, g_, w_); \
    }                                                                                               \
  } while (0)

static const int16_t kH = 240;  // the Round Display

static void testBands() {
  // 12% and 14% of 240 rows, rounded.
  CHECK_EQ(fillDimTopBandPx(kH), 29);
  CHECK_EQ(fillDimBottomBandPx(kH), 34);
}

static void testLinearRange() {
  // Top dead band: rows 0..28 are 100%.
  CHECK_EQ(fillDimLevelAt(0, kH), 100);
  CHECK_EQ(fillDimLevelAt(28, kH), 100);
  // The linear range starts at 100% on its first row and ends just above 1%.
  CHECK_EQ(fillDimLevelAt(29, kH), 100);
  CHECK_EQ(fillDimLevelAt(205, kH), 2);
  // ~0.56 levels per pixel: the middle of the range is the middle level.
  const int mid = (29 + 206) / 2;  // 117
  const int lv = fillDimLevelAt((int16_t)mid, kH);
  CHECK(lv >= 50 && lv <= 51);
  // Monotonic: a lower finger never gives a higher level.
  int prev = 101;
  for (int16_t y = 0; y < kH; y++) {
    const int l = fillDimLevelAt(y, kH);
    CHECK(l >= 1 && l <= 100);
    CHECK(l <= prev);
    prev = l;
  }
  // Every level from 1 to 100 is reachable (the range is wider than 99 px).
  bool seen[101] = {};
  for (int16_t y = 0; y < kH; y++) {
    seen[fillDimLevelAt(y, kH)] = true;
  }
  for (int l = 1; l <= 100; l++) {
    CHECK(seen[l]);
  }
}

static void testBottomBand() {
  // Bottom dead band: rows 206..239 are 1%.
  CHECK_EQ(fillDimLevelAt(206, kH), 1);
  CHECK_EQ(fillDimLevelAt(239, kH), 1);
  // Rows past the screen (a report at the edge) stay inside the range.
  CHECK_EQ(fillDimLevelAt(-5, kH), 100);
  CHECK_EQ(fillDimLevelAt(260, kH), 1);
}

static void testTravel() {
  // 1000 px/s on 240 rows: 24 ms is 24 px, which is 10 levels.
  const float step = fillDimTravelLevels(24000, kH);
  CHECK(step > 9.99f && step < 10.01f);
  CHECK(fillDimTravelLevels(0, kH) == 0.0f);

  // From 20% to 80%: 60 levels = 144 px = 144 ms at 1000 px/s, in fixed steps, no easing.
  float drawn = 20.0f;
  int frames = 0;
  bool arrived = false;
  while (!arrived && frames < 100) {
    const float before = drawn;
    arrived = fillDimTravel(&drawn, 80, fillDimTravelLevels(12000, kH));  // 12 ms frames
    frames++;
    if (!arrived) {
      CHECK(drawn - before > 4.99f && drawn - before < 5.01f);  // linear: the same step each frame
    }
  }
  CHECK(arrived);
  CHECK_EQ(frames, 12);  // 144 ms in 12 ms frames
  CHECK(drawn == 80.0f);  // exactly on the finger once it arrived

  // Downwards too, and a step longer than what is left lands exactly on the target.
  drawn = 50.0f;
  CHECK(!fillDimTravel(&drawn, 10, 15.0f));
  CHECK(drawn == 35.0f);
  CHECK(!fillDimTravel(&drawn, 10, 15.0f));
  CHECK(drawn == 20.0f);
  CHECK(fillDimTravel(&drawn, 10, 15.0f));
  CHECK(drawn == 10.0f);

  // Already there: arrives at once, even with no time passed.
  drawn = 42.0f;
  CHECK(fillDimTravel(&drawn, 42, 0.0f));

  // The finger moves during the travel: the fill chases the new position at the same speed.
  drawn = 20.0f;
  CHECK(!fillDimTravel(&drawn, 90, 10.0f));
  CHECK(drawn == 30.0f);
  CHECK(!fillDimTravel(&drawn, 5, 10.0f));  // the finger went below the fill: it turns round
  CHECK(drawn == 20.0f);
}

int main() {
  testBands();
  testLinearRange();
  testBottomBand();
  testTravel();
  if (gFailures) {
    fprintf(stderr, "test_fill_dim: %d of %d checks failed\n", gFailures, gChecks);
    return 1;
  }
  printf("test_fill_dim: %d checks ok\n", gChecks);
  return 0;
}
