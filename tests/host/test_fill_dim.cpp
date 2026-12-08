// Host tests for the Fill face dim mapping (fill_dim.h): where the finger is sets the level or
// off, and how fast the drawn fill travels to it. Plain C++ on a PC, no board: see run.sh.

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

static const int16_t kW = 240;  // the Round Display
static const int16_t kH = 240;
static const int16_t kAxis = 120;  // the vertical axis, where the glass reaches the bottom row

// The level on the vertical axis.
static int levelAt(int16_t y) { return fillDimLevelAt(kAxis, y, kW, kH); }

static void testBands() {
  // 12% and 14% of 240 rows, rounded.
  CHECK_EQ(fillDimTopBandPx(kH), 29);
  CHECK_EQ(fillDimBottomBandPx(kH), 34);
}

static void testLinearRange() {
  // Top dead band: rows 0..28 are 100%.
  CHECK_EQ(levelAt(0), 100);
  CHECK_EQ(levelAt(28), 100);
  // The linear range starts at 100% on its first row and ends just above 1%.
  CHECK_EQ(levelAt(29), 100);
  CHECK_EQ(levelAt(205), 2);
  // ~0.56 levels per pixel: the middle of the range is the middle level.
  const int mid = (29 + 206) / 2;  // 117
  const int lv = levelAt((int16_t)mid);
  CHECK(lv >= 50 && lv <= 51);
  // Monotonic: a lower finger never gives a higher level.
  int prev = 101;
  for (int16_t y = 0; y < kH; y++) {
    const int l = levelAt(y);
    CHECK(l >= 0 && l <= 100);
    CHECK(l <= prev);
    prev = l;
  }
  // Every level from 1 to 100 is reachable (the range is wider than 99 px).
  bool seen[101] = {};
  for (int16_t y = 0; y < kH; y++) {
    seen[levelAt(y)] = true;
  }
  for (int l = 1; l <= 100; l++) {
    CHECK(seen[l]);
  }
}

static void testBottomBand() {
  // The bottom band (rows 206..239 on the axis) is split: the top 10 px are 1%, the rest off.
  CHECK_EQ(kFillDimOff, 0);
  CHECK_EQ(levelAt(205), 2);
  CHECK_EQ(levelAt(206), 1);
  CHECK_EQ(levelAt(215), 1);
  CHECK_EQ(levelAt(216), kFillDimOff);
  CHECK_EQ(levelAt(239), kFillDimOff);
  // The off zone is 24 px on the axis.
  int off = 0;
  for (int16_t y = 0; y < kH; y++) {
    off += levelAt(y) == kFillDimOff;
  }
  CHECK_EQ(off, 24);
  // Rows past the screen (a report at the edge) stay inside the range.
  CHECK_EQ(levelAt(-5), 100);
  CHECK_EQ(levelAt(260), kFillDimOff);
  // Position alone decides: back up out of the off zone is 1%, then the level rises again.
  CHECK_EQ(levelAt(230), kFillDimOff);
  CHECK_EQ(levelAt(210), 1);
  CHECK(levelAt(150) > 1);
}

static void testRoundGlass() {
  // The glass reaches the bottom row on the axis only; the bottom band is measured from the
  // glass edge in the finger's column, so the off zone stays 24 px tall away from the axis.
  CHECK_EQ(fillDimGlassBottom(kAxis, kW, kH), 240);
  CHECK_EQ(fillDimGlassBottom(kAxis + 60, kW, kH), 224);  // 120 + sqrt(120^2 - 60^2) = 223.9
  CHECK_EQ(fillDimGlassBottom(kAxis - 60, kW, kH), 224);  // symmetric
  // Far columns use the edge at kFillDimEdgeMaxDx.
  CHECK_EQ(fillDimGlassBottom(0, kW, kH), fillDimGlassBottom((int16_t)(kAxis - kFillDimEdgeMaxDx), kW, kH));
  CHECK_EQ(fillDimGlassBottom(kAxis + kFillDimEdgeMaxDx, kW, kH), 199);
  for (int16_t x = 0; x < kW; x += 10) {
    const int16_t edge = fillDimGlassBottom(x, kW, kH);
    int off = 0, one = 0;
    for (int16_t y = 0; y < edge; y++) {  // rows on the glass in this column
      const int l = fillDimLevelAt(x, y, kW, kH);
      off += l == kFillDimOff;
      one += l == 1;
    }
    CHECK_EQ(off, 24);
    CHECK_EQ(one, kFillDimOneStripPx);
    // Right above the band the level is just over 1%, and the top band is still 100%.
    CHECK_EQ(fillDimLevelAt(x, (int16_t)(edge - 35), kW, kH), 2);
    CHECK_EQ(fillDimLevelAt(x, 10, kW, kH), 100);
  }
  // 60 px from the axis: 1% at rows 190..199, off from row 200 down to the glass edge.
  CHECK_EQ(fillDimLevelAt(kAxis + 60, 189, kW, kH), 2);
  CHECK_EQ(fillDimLevelAt(kAxis + 60, 190, kW, kH), 1);
  CHECK_EQ(fillDimLevelAt(kAxis + 60, 199, kW, kH), 1);
  CHECK_EQ(fillDimLevelAt(kAxis + 60, 200, kW, kH), kFillDimOff);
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

  // To off: the fill empties (level 0) at the same speed.
  drawn = 3.0f;
  CHECK(!fillDimTravel(&drawn, kFillDimOff, 2.0f));
  CHECK(drawn == 1.0f);
  CHECK(fillDimTravel(&drawn, kFillDimOff, 2.0f));
  CHECK(drawn == 0.0f);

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
  testRoundGlass();
  testTravel();
  if (gFailures) {
    fprintf(stderr, "test_fill_dim: %d of %d checks failed\n", gFailures, gChecks);
    return 1;
  }
  printf("test_fill_dim: %d checks ok\n", gChecks);
  return 0;
}
