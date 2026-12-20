// Host tests for the unconfirmed level (unconfirmed.h, TIN-1874): the motion timeline, the wave
// band, the Classic breathing and the per-page memory. Plain C++ on a PC, no board: see run.sh.

#include "unconfirmed.h"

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

static bool near(float a, float b, float eps = 0.001f) { return fabsf(a - b) <= eps; }

static void testTimeline() {
  const unsigned long s = 1000;
  // Grace: nothing moves, so a fast answer shows no animation.
  CHECK(near(unconfMotion(s, s), 0.0f));
  CHECK(near(unconfMotion(s, s + kUnconfGraceMs - 1), 0.0f));
  CHECK(!unconfMoving(s, s + kUnconfGraceMs - 1));
  // Ramp in, then full motion.
  CHECK(unconfMoving(s, s + kUnconfGraceMs));
  CHECK(near(unconfMotion(s, s + kUnconfGraceMs + kUnconfRampMs / 2), 0.5f, 0.01f));
  CHECK(near(unconfMotion(s, s + kUnconfGraceMs + kUnconfRampMs), 1.0f));
  CHECK(near(unconfMotion(s, s + 3000), 1.0f));
  // No answer after kUnconfMaxMs: the water settles (damped), then still for good.
  CHECK(near(unconfMotion(s, s + kUnconfMaxMs), 1.0f));
  float prev = 1.0f;
  for (unsigned long t = 0; t < kUnconfSettleMs; t += 50) {
    const float m = unconfMotion(s, s + kUnconfMaxMs + t);
    CHECK(m <= prev);  // never grows back
    prev = m;
  }
  // Half way it is still visibly moving; at the end the waves are under half a pixel, so the step
  // to the flat surface cannot be seen.
  CHECK(unconfMotion(s, s + kUnconfMaxMs + kUnconfSettleMs / 2) * kUnconfWaveAmpPx > 1.5f);
  CHECK(unconfMotion(s, s + kUnconfMaxMs + kUnconfSettleMs - 1) * kUnconfWaveAmpPx <= 0.51f);
  CHECK(unconfMotion(s, s + kUnconfMaxMs + kUnconfSettleMs - 1) * kUnconfBobPx <= 0.51f);
  CHECK(near(unconfMotion(s, s + kUnconfMaxMs + kUnconfSettleMs), 0.0f));
  CHECK(!unconfMoving(s, s + kUnconfMaxMs + kUnconfSettleMs));
  CHECK(near(unconfMotion(s, s + 60000), 0.0f));
  // The same damping after an answer.
  CHECK(near(unconfDamp(0), 1.0f));
  CHECK(near(unconfDamp(kUnconfSettleMs), 0.0f));
  // millis() wraps: the timeline is measured as now - since. (unsigned long)-200 wraps on a 32-bit
  // board and on a 64-bit host alike.
  const unsigned long w = (unsigned long)-200;
  CHECK(w + 3000 < w);  // the sum really wrapped
  CHECK(near(unconfMotion(w, w + 3000), 1.0f));
  CHECK(near(unconfMotion(w, w + 100), 0.0f));  // still in the grace time across the wrap
}

static void testEase() {
  CHECK(near(unconfEaseInOut(0.0f), 0.0f));
  CHECK(near(unconfEaseInOut(1.0f), 1.0f));
  CHECK(near(unconfEaseInOut(-1.0f), 0.0f));
  CHECK(near(unconfEaseInOut(2.0f), 1.0f));
  CHECK(near(unconfEaseInOut(0.5f), 0.5f));
  CHECK(unconfEaseInOut(0.1f) < 0.1f);  // soft start
  CHECK(unconfEaseInOut(0.9f) > 0.9f);  // soft landing
  CHECK(near(unconfProgress(100, 100 + kUnconfGlideMs / 2, kUnconfGlideMs), 0.5f, 0.01f));
  CHECK(near(unconfProgress(100, 100 + kUnconfGlideMs * 3, kUnconfGlideMs), 1.0f));
}

static void testWave() {
  // No motion: a flat surface on the mean row, a band of the mean row plus the edge margin.
  UnconfWave flat = unconfWaveAt(120.0f, 0.0f, 1234);
  CHECK(near(flat.mean, 120.0f));
  for (int x = 0; x < 240; x += 17) {
    CHECK(near(unconfFrontRow(flat, x), 120.0f));
    CHECK(near(unconfBackRow(flat, x), 120.0f));
  }
  int16_t top = 0, bottom = 0;
  unconfWaveRows(flat, &top, &bottom);
  CHECK_EQ(top, 119);
  CHECK_EQ(bottom, 121);
  // Full motion: every column's surfaces stay inside the band, and the band holds the bob.
  for (unsigned long t = 0; t < 6000; t += 97) {
    UnconfWave w = unconfWaveAt(150.0f, 1.0f, t);
    CHECK(fabsf(w.mean - 150.0f) <= kUnconfBobPx + 0.001f);
    unconfWaveRows(w, &top, &bottom);
    CHECK(bottom - top <= (int)(2 * kUnconfWaveAmpPx) + 4);
    for (int x = 0; x < 240; x++) {
      const float f = unconfFrontRow(w, x);
      const float b = unconfBackRow(w, x);
      CHECK(f >= top + 1 && f <= bottom - 1);
      CHECK(b >= top + 1 && b <= bottom - 1);
    }
  }
  // Both surfaces really move between frames, and the back wave is not flat.
  const UnconfWave a = unconfWaveAt(150.0f, 1.0f, 1000);
  const UnconfWave b = unconfWaveAt(150.0f, 1.0f, 1033);
  CHECK(!near(unconfFrontRow(a, 60), unconfFrontRow(b, 60), 0.01f));
  CHECK(!near(unconfBackRow(a, 60), unconfBackRow(b, 60), 0.01f));
  float lo = 1e9f, hi = -1e9f;
  for (int x = 0; x < 240; x++) {
    const float k = unconfBackRow(a, x);
    lo = k < lo ? k : lo;
    hi = k > hi ? k : hi;
  }
  CHECK(hi - lo > kUnconfWaveAmpPx * kUnconfBackAmpK);  // close to its full height over 240 px
}

static void testBreath() {
  // Still: the full colour. Moving: between kUnconfBreathMinPct and 100, in 5% steps.
  CHECK_EQ(unconfBreathPct(0.0f, 0), 100);
  CHECK_EQ(unconfBreathPct(0.0f, 700), 100);
  CHECK_EQ(unconfBreathPct(1.0f, 0), 100);
  CHECK_EQ(unconfBreathPct(1.0f, kUnconfBreathPeriodMs / 2), kUnconfBreathMinPct);
  for (unsigned long t = 0; t < 4000; t += 37) {
    const int p = unconfBreathPct(1.0f, t);
    CHECK(p >= kUnconfBreathMinPct && p <= 100);
    CHECK_EQ(p % 5, 0);
  }
  // Half motion: half the swing.
  CHECK_EQ(unconfBreathPct(0.5f, kUnconfBreathPeriodMs / 2), 70);
}

static void testMemory() {
  levelMemClear();
  CHECK(levelMemFind("p1") == nullptr);
  CHECK(levelMemSlot("") == nullptr);
  CHECK(levelMemSlot(nullptr) == nullptr);
  CHECK(!levelMemShowsLit(nullptr));

  LevelMem *m = levelMemSlot("p1");
  CHECK(m != nullptr);
  m->onKnown = true;
  m->on = true;
  m->briKnown = true;
  m->bri = 62;
  const LevelMem *f = levelMemFind("p1");
  CHECK(f == m);
  CHECK(levelMemShowsLit(f));
  CHECK_EQ(f->bri, 62);

  // A remembered off shows nothing (never a false "Off").
  m->on = false;
  CHECK(!levelMemShowsLit(m));
  // Split page: either light on counts.
  m->onKnown = false;
  m->dblKnown = true;
  m->dblOn = true;
  CHECK(levelMemShowsLit(m));

  // Full: the oldest entry goes; a written entry is the newest.
  levelMemClear();
  char id[8];
  for (int i = 0; i < kLevelMemSlots; i++) {
    snprintf(id, sizeof(id), "p%d", i);
    LevelMem *e = levelMemSlot(id);
    e->bri = i + 10;
    e->onKnown = true;
    e->on = true;
    e->briKnown = true;
  }
  levelMemSlot("p0");  // touched: no longer the oldest
  levelMemSlot("new");
  CHECK(levelMemFind("p0") != nullptr);
  CHECK(levelMemFind("p1") == nullptr);
  CHECK(levelMemFind("new") != nullptr);
  // A reused slot starts empty: nothing of the evicted page's state survives.
  CHECK(!levelMemFind("new")->onKnown);
  CHECK(!levelMemFind("new")->on);
  CHECK(!levelMemFind("new")->briKnown);
  CHECK_EQ(levelMemFind("new")->bri, 0);
  CHECK(!levelMemShowsLit(levelMemFind("new")));
  // Ids are compared within the stored length (16 bytes, as Page::id).
  levelMemClear();
  LevelMem *l = levelMemSlot("0123456789abcdef-long");
  CHECK(l != nullptr);
  CHECK(levelMemFind("0123456789abcde") == l);
}

int main() {
  testTimeline();
  testEase();
  testWave();
  testBreath();
  testMemory();
  if (gFailures) {
    fprintf(stderr, "test_unconfirmed: %d of %d checks failed\n", gFailures, gChecks);
    return 1;
  }
  printf("test_unconfirmed: %d checks passed\n", gChecks);
  return 0;
}
