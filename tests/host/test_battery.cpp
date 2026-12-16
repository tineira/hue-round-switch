// Host tests for the battery level (battery_level.h): pin mV to percent, smoothing, the hysteresis
// and what the Ready sign shows. Plain C++ on a PC, no board: see run.sh.

#include "battery_level.h"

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

static const int kInner = 13;  // the Ready sign's fill width at 100% (ui.h kBattSignInner)

static void testPct() {
  CHECK_EQ(battPctFromMv(kBattEmptyMv), 0);
  CHECK_EQ(battPctFromMv(kBattFullMv), 100);
  CHECK_EQ(battPctFromMv(kBattEmptyMv - 100), 0);
  CHECK_EQ(battPctFromMv(kBattFullMv + 300), 100);  // on USB: full
  CHECK_EQ(battPctFromMv((kBattEmptyMv + kBattFullMv) / 2.0f), 50);
  CHECK_EQ(battPctFromMv(kBattEmptyMv + 0.2f * (kBattFullMv - kBattEmptyMv)), 20);
  // No battery on the pin (switch OFF, floating): unknown, never empty.
  CHECK_EQ(battPctFromMv(0), -1);
  CHECK_EQ(battPctFromMv(kBattNoneMv - 1), -1);
  CHECK(!battPctEmpty(-1));
}

static void testSmooth() {
  CHECK(battSmoothMv(0.0f, 2000, true) == 2000.0f);
  // A one-off sag moves the smoothed voltage only a quarter of the way.
  CHECK(battSmoothMv(2000.0f, 1900, false) == 1975.0f);
}

static void testHyst() {
  CHECK_EQ(battHyst(-1, 50), 50);  // the first reading is taken as is
  CHECK_EQ(battHyst(20, 21), 20);  // one point: no change
  CHECK_EQ(battHyst(21, 20), 21);
  CHECK_EQ(battHyst(21, 19), 19);  // two points: follows
  CHECK_EQ(battHyst(19, 21), 21);
  CHECK_EQ(battHyst(40, -1), -1);  // the battery went away: unknown at once
  // A reading that wobbles 20/21/20/21 from 21 never shows the sign.
  int shown = 21;
  for (int i = 0; i < 10; i++) {
    shown = battHyst(shown, (i & 1) ? 21 : 20);
    CHECK_EQ(battSignKey(shown, kInner), -1);
  }
}

static void testSign() {
  CHECK_EQ(battSignKey(-1, kInner), -1);
  CHECK_EQ(battSignKey(100, kInner), -1);
  CHECK_EQ(battSignKey(21, kInner), -1);
  // 20% and below: ink, filled in proportion (20% of 13 px, rounded).
  const int k20 = battSignKey(20, kInner);
  CHECK(k20 >= 0);
  CHECK(!battSignWarn(k20));
  CHECK_EQ(battSignFillPx(k20), 3);
  CHECK(!battSignWarn(battSignKey(11, kInner)));
  // 10% and below: the error colour.
  CHECK(battSignWarn(battSignKey(10, kInner)));
  CHECK_EQ(battSignFillPx(battSignKey(10, kInner)), 1);
  // Never an empty-looking outline while the sign shows.
  CHECK_EQ(battSignFillPx(battSignKey(0, kInner)), 1);
}

static void testEmpty() {
  CHECK(battPctEmpty(3));
  CHECK(battPctEmpty(0));
  CHECK(!battPctEmpty(4));
  CHECK(kBattBackPct > kBattEmptyPct + kBattHystPct);
}

int main() {
  testPct();
  testSmooth();
  testHyst();
  testSign();
  testEmpty();
  if (gFailures) {
    fprintf(stderr, "test_battery: %d of %d checks failed\n", gFailures, gChecks);
    return 1;
  }
  printf("test_battery: %d checks passed\n", gChecks);
  return 0;
}
