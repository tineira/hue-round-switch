// Host tests for the battery level (battery_level.h): pin mV to cell mV to percent (LiPo curve), smoothing, the hysteresis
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

// Pin mV for a cell voltage, through the calibrated divider.
static float pinFor(float cellMv) { return cellMv * kBattPinPerCell; }

static void testPct() {
  // The curve measured on Tomas's board: its points read as their percent.
  for (int i = 0; i < kBattCurvePts; i++) {
    CHECK_EQ(battPctFromCellMv((float)kBattCurve[i].cellMv), kBattCurve[i].pct);
  }
  CHECK_EQ(battPctFromCellMv(3900.0f), 57);
  CHECK_EQ(battPctFromCellMv(3750.0f), 19);
  CHECK_EQ(battPctFromCellMv(3660.0f), 9);
  // Between points: linear (3.99 V = 83, 4.12 V = 100: 4.02 V is about 87).
  CHECK_EQ(battPctFromCellMv(4020.0f), 87);
  CHECK_EQ(battPctFromMv(1995), 87);  // 1995 mV at the pin is 4.02 V at the cell
  // Clamped at both ends; full on USB reads 100.
  CHECK_EQ(battPctFromCellMv(4120.0f), 100);
  CHECK_EQ(battPctFromCellMv(4350.0f), 100);
  CHECK_EQ(battPctFromCellMv(3470.0f), 0);
  CHECK_EQ(battPctFromCellMv(3000.0f), 0);
  CHECK_EQ(battPctFromMv(pinFor(4250.0f)), 100);
  CHECK_EQ(battPctFromMv(pinFor(3200.0f)), 0);
  // The thresholds on this curve: the sign at about 3.75 V, red at about 3.67 V, "Charge
  // battery" at about 3.55 V.
  CHECK_EQ(battPctFromCellMv(3753.0f), kBattSignPct);
  CHECK(battPctFromCellMv(3740.0f) < kBattSignPct);
  CHECK_EQ(battPctFromCellMv(3670.0f), kBattWarnPct);
  CHECK(battPctFromCellMv(3680.0f) > kBattWarnPct);
  CHECK_EQ(battPctFromCellMv(3548.0f), kBattEmptyPct);
  CHECK(battPctFromCellMv(3560.0f) > kBattEmptyPct);
  // Monotonic from empty to full.
  int last = 0;
  for (int mv = 3200; mv <= 4250; mv += 5) {
    const int p = battPctFromCellMv((float)mv);
    CHECK(p >= last);
    last = p;
  }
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

// 24-bit hex to RGB565, as pages.h hx() does for the themes.
static uint16_t rgb(uint32_t h) {
  return (uint16_t)((((h >> 16) & 0xF8u) << 8) | (((h >> 8) & 0xFCu) << 3) | ((h & 0xFFu) >> 3));
}

static void testContrast() {
  // The ratio: black on white is 21, a colour on itself is 1, and it is symmetric.
  CHECK(battContrast(0x0000, 0xFFFF) > 20.9f && battContrast(0x0000, 0xFFFF) < 21.1f);
  CHECK(battContrast(rgb(0xF2B21B), rgb(0xF2B21B)) == 1.0f);
  CHECK(battContrast(rgb(0xE5302A), rgb(0x141414)) == battContrast(rgb(0x141414), rgb(0xE5302A)));
  // Known values (WCAG): red E5302A on 141414 about 4.2; white on F2B21B about 1.9.
  CHECK(battContrast(rgb(0xE5302A), rgb(0x141414)) > 3.9f);
  CHECK(battContrast(rgb(0xE5302A), rgb(0x141414)) < 4.5f);
  CHECK(battContrast(0xFFFF, rgb(0xF2B21B)) < 2.1f);
}

static void testLook() {
  const uint16_t white = 0xFFFF, red = rgb(0xE5302A);
  // White ink (20%) on yellow F2B21B: too faint, so a black chip with a white icon.
  BattSignLook l = battSignLook(false, white, red, rgb(0xF2B21B), rgb(0xF2B21B));
  CHECK(l.chip);
  CHECK_EQ(l.chipCol, kBattChipBlack);
  CHECK_EQ(l.iconCol, white);
  // Red (10%) on a dark theme background: plain red, no chip.
  l = battSignLook(true, white, red, rgb(0x141414), rgb(0x141414));
  CHECK(!l.chip);
  CHECK_EQ(l.iconCol, red);
  // Red on a red scene D8432F: a chip, and the icon stays red.
  l = battSignLook(true, white, red, rgb(0xD8432F), rgb(0xD8432F));
  CHECK(l.chip);
  CHECK_EQ(l.iconCol, red);
  // Dark ink on a dark background: a white chip, the icon black.
  l = battSignLook(false, rgb(0x202020), red, rgb(0x101010), rgb(0x101010));
  CHECK(l.chip);
  CHECK_EQ(l.chipCol, kBattChipWhite);
  CHECK_EQ(l.iconCol, kBattChipBlack);
  // Two backgrounds (split face, fill edge): the worse one decides.
  CHECK(battSignLook(false, white, red, rgb(0x141414), rgb(0xF2B21B)).chip);
  CHECK(!battSignLook(false, white, red, rgb(0x141414), rgb(0x202020)).chip);
  // The key changes with the look, and keeps the fill width and the warn bit.
  const int k = battSignKey(10, kInner);
  const int kc = battSignKeyLook(k, battSignLook(true, white, red, rgb(0xD8432F), rgb(0xD8432F)));
  CHECK(kc != k);
  CHECK_EQ(battSignFillPx(kc), battSignFillPx(k));
  CHECK(battSignWarn(kc));
  CHECK_EQ(battSignKeyLook(-1, l), -1);
  CHECK_EQ(battSignKeyLook(k, battSignLook(true, white, red, rgb(0x141414), rgb(0x141414))), k);
}

// battTouchRelease against a fake controller and clock.
struct FakeTouch {
  unsigned long now = 0;
  int lowUntilReads = 0;          // INT low until this many reports are read
  unsigned long fingerUntil = 0;  // INT low until this time (a finger on the glass)
  bool stuck = false;             // INT low forever
  int reads = 0;
  bool intLow() const { return stuck || reads < lowUntilReads || now < fingerUntil; }
};

static bool release(FakeTouch &f, int *reads) {
  return battTouchRelease([&] { return f.intLow(); }, [&] { f.reads++; },
                          [&](unsigned long ms) { f.now += ms; }, [&] { return f.now; }, 2000, 30, reads);
}

static void testTouchRelease() {
  // INT already high: armed after 30 ms, no reads.
  FakeTouch a;
  int reads = 0;
  CHECK(release(a, &reads));
  CHECK_EQ(reads, 0);
  CHECK(a.now < 100);
  // After power-on the controller holds INT low until one report is read (the boot-time bug):
  // one read releases it, and the wake is armed.
  FakeTouch b;
  b.lowUntilReads = 1;
  reads = 0;
  CHECK(release(b, &reads));
  CHECK_EQ(reads, 1);
  // A finger that lifts after 500 ms: armed once it is up.
  FakeTouch c;
  c.fingerUntil = 500;
  CHECK(release(c, nullptr));
  CHECK(c.now >= 530);
  // INT low whatever is read: gives up at 2 s, timer wake only.
  FakeTouch d;
  d.stuck = true;
  reads = 0;
  CHECK(!release(d, &reads));
  CHECK(d.now >= 2000 && d.now < 2100);
  CHECK(reads > 0);
}

static void testHostStep() {
  const unsigned long gone = 2000, quiet = 5000;
  // Host seen just now: stay.
  CHECK_EQ(battHostStep(10000, 10000, gone, false, false, 0, quiet), BATT_HOST_STAY);
  // A short gap (a glitch) under 2 s: still stay.
  CHECK_EQ(battHostStep(11999, 10000, gone, false, false, 0, quiet), BATT_HOST_STAY);
  // No host for 2 s: sleep. A charger never counts as a host, so it always ends here.
  CHECK_EQ(battHostStep(12000, 10000, gone, false, false, 0, quiet), BATT_HOST_SLEEP);
  // Settings written, Setup still talking (a byte 1 s ago): stay.
  CHECK_EQ(battHostStep(20000, 20000, gone, true, false, 19000, quiet), BATT_HOST_STAY);
  // Settings written, then 5 s quiet: restart.
  CHECK_EQ(battHostStep(24000, 24000, gone, true, false, 19000, quiet), BATT_HOST_RESTART);
  // Settings written, a Wi-Fi join or scan still running: wait, even when quiet.
  CHECK_EQ(battHostStep(30000, 30000, gone, true, true, 19000, quiet), BATT_HOST_STAY);
  // Settings written and the host gone: restart, not sleep.
  CHECK_EQ(battHostStep(30000, 20000, gone, true, false, 29900, quiet), BATT_HOST_RESTART);
  // Gone while a join runs: sleep (the halt turns Wi-Fi off first).
  CHECK_EQ(battHostStep(30000, 20000, gone, true, true, 29900, quiet), BATT_HOST_SLEEP);
  // millis() wrap: unsigned differences still work.
  CHECK_EQ(battHostStep(100, 0xFFFFFF00UL, gone, false, false, 0, quiet), BATT_HOST_STAY);
}

int main() {
  testPct();
  testSmooth();
  testHyst();
  testSign();
  testEmpty();
  testContrast();
  testLook();
  testTouchRelease();
  testHostStep();
  if (gFailures) {
    fprintf(stderr, "test_battery: %d of %d checks failed\n", gFailures, gChecks);
    return 1;
  }
  printf("test_battery: %d checks passed\n", gChecks);
  return 0;
}
