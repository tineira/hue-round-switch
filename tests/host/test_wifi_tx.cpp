// Host tests for the Wi-Fi report (wifi_report.h; console docs/device-api.md, "Wi-Fi report") and
// the transmit power that follows the signal and the battery's ceiling (wifi_tx.h, TIN-1972). No
// board: see run.sh.

#include <stdio.h>
#include <string.h>

#include <initializer_list>

#include "poll_retry.h"
#include "wifi_report.h"
#include "wifi_tx.h"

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

#define CHECK_STR(got, want)                                                                      \
  do {                                                                                            \
    gChecks++;                                                                                    \
    if (strcmp((got), (want)) != 0) {                                                             \
      gFailures++;                                                                                \
      fprintf(stderr, "%s:%d: got \"%s\", want \"%s\"\n", __FILE__, __LINE__, (got), (want));     \
    }                                                                                             \
  } while (0)

// --- Wi-Fi report ---

static void wifiReportReset() {
  gWifiReportLinked = false;
  gWifiReportDrops = 0;
  gWifiReportReason = -1;
  gWifiReportLeaves = 0;
  gWifiReportLastReason = -1;
}

static void testReportDrops() {
  wifiReportReset();
  // Failed join attempts before the first IP are not drops.
  CHECK(!wifiReportOnDisconnected(201));
  CHECK(!wifiReportOnDisconnected(15));
  CHECK(gWifiReportDrops == 0);
  CHECK(gWifiReportReason == -1);
  // A working link that ends is one drop, with its reason; the retries after it are not.
  wifiReportOnGotIp();
  CHECK(wifiReportOnDisconnected(200));
  CHECK(!wifiReportOnDisconnected(201));
  CHECK(gWifiReportDrops == 1);
  CHECK(gWifiReportReason == 200);
  // Leaving on purpose (reason 8) ends the link without a drop.
  wifiReportOnGotIp();
  CHECK(!wifiReportOnDisconnected(kWifiReasonAssocLeave));
  CHECK(gWifiReportDrops == 1);
  CHECK(gWifiReportReason == 200);
  wifiReportOnGotIp();
  CHECK(wifiReportOnDisconnected(6));
  CHECK(gWifiReportDrops == 2);
  CHECK(gWifiReportReason == 6);
  // The count stops at the console's limit.
  gWifiReportDrops = kWifiReportMax;
  wifiReportOnGotIp();
  wifiReportOnDisconnected(200);
  CHECK(gWifiReportDrops == kWifiReportMax);
}

static void testReportQuery() {
  char q[96];
  CHECK(wifiReportQuery(q, sizeof(q), true, -58, 2, 200, 4321));
  CHECK_STR(q, "&rssi=-58&wifi_drops=2&wifi_reason=200&uptime=4321");
  // No drop yet: no reason. Off a link: no signal.
  CHECK(wifiReportQuery(q, sizeof(q), false, -58, 0, -1, 0));
  CHECK_STR(q, "&wifi_drops=0&uptime=0");
  // The driver reads 0 or out-of-range values off a link: no signal.
  CHECK(wifiReportQuery(q, sizeof(q), true, 0, 0, -1, 1));
  CHECK_STR(q, "&wifi_drops=0&uptime=1");
  CHECK(wifiReportQuery(q, sizeof(q), true, -128, 0, -1, 1));
  CHECK_STR(q, "&wifi_drops=0&uptime=1");
  CHECK(wifiReportQuery(q, sizeof(q), true, -127, 0, 300, 1));
  CHECK_STR(q, "&rssi=-127&wifi_drops=0&uptime=1");
  // Up time and counts are capped at the console's limit.
  CHECK(wifiReportQuery(q, sizeof(q), true, -60, 0xFFFFFFFFu, 8, 0xFFFFFFFFFFULL));
  CHECK_STR(q, "&rssi=-60&wifi_drops=2000000000&wifi_reason=8&uptime=2000000000");
  // Too small a buffer: false and empty, never a cut parameter.
  char tiny[12];
  CHECK(!wifiReportQuery(tiny, sizeof(tiny), true, -58, 2, 200, 4321));
  CHECK_STR(tiny, "");
}

// --- Transmit power ---

static void testSignalLevel() {
  // From full: the boundaries are -60 and -70, but stepping down needs 3 dB more.
  CHECK(wifiTxSignalLevel(-40, 2) == 0);
  CHECK(wifiTxSignalLevel(-57, 2) == 0);
  CHECK(wifiTxSignalLevel(-58, 2) == 1);
  CHECK(wifiTxSignalLevel(-67, 2) == 1);
  CHECK(wifiTxSignalLevel(-68, 2) == 2);
  CHECK(wifiTxSignalLevel(-80, 2) == 2);
  // Weaker raises at once, at the plain boundary.
  CHECK(wifiTxSignalLevel(-60, 0) == 0);
  CHECK(wifiTxSignalLevel(-61, 0) == 1);
  CHECK(wifiTxSignalLevel(-70, 1) == 1);
  CHECK(wifiTxSignalLevel(-71, 1) == 2);
  CHECK(wifiTxSignalLevel(-75, 0) == 2);
  // In the margin it holds: no flapping around a boundary.
  CHECK(wifiTxSignalLevel(-59, 1) == 1);
  CHECK(wifiTxSignalLevel(-58, 1) == 1);
  CHECK(wifiTxSignalLevel(-57, 1) == 0);
  CHECK(wifiTxSignalLevel(-69, 2) == 2);
  CHECK(wifiTxSignalLevel(-67, 2) == 1);
}

static void testStepAndFloor() {
  WifiTx t;
  uint32_t now = 1000;
  // A first step on a strong network leaves full power for the lowest cap.
  CHECK(wifiTxStep(t, now, -45, false) == 0);
  CHECK(kWifiTxQdbm[t.level] == 34);
  // A failure: one level up for kWifiTxQuietMs, whatever the signal says.
  wifiTxOnFailure(t, now, false);
  CHECK(t.floor == 1);
  CHECK(wifiTxStep(t, now + 1000, -45, false) == 1);
  CHECK(wifiTxStep(t, now + kWifiTxQuietMs - 1, -45, false) == 1);
  // A second failure on level 1 goes to full and restarts the quiet time.
  now += 60000;
  wifiTxOnFailure(t, now, false);
  CHECK(t.floor == 2);
  CHECK(wifiTxStep(t, now, -45, false) == 2);
  CHECK(kWifiTxQdbm[t.level] == 80);
  // Quiet: one level down per quiet period, then back to what the signal asks for.
  CHECK(wifiTxStep(t, now + kWifiTxQuietMs, -45, false) == 1);
  CHECK(wifiTxStep(t, now + kWifiTxQuietMs + 1000, -45, false) == 1);
  CHECK(wifiTxStep(t, now + 2 * kWifiTxQuietMs, -45, false) == 0);
  CHECK(t.floor == 0);
  // Failures at full stay at full.
  WifiTx w;
  CHECK(wifiTxStep(w, 0, -80, false) == 2);
  wifiTxOnFailure(w, 0, false);
  wifiTxOnFailure(w, 0, false);
  CHECK(w.floor == 2);
  // The signal above the floor wins.
  WifiTx s;
  CHECK(wifiTxStep(s, 0, -45, false) == 0);
  wifiTxOnFailure(s, 0, false);
  CHECK(wifiTxStep(s, 1000, -80, false) == 2);
  // No reading (0 off a link): the signal level is kept.
  CHECK(wifiTxStep(s, 2000, 0, false) == 2);
  // The clock wraps (millis after 49 days): the quiet time still counts.
  WifiTx r;
  wifiTxStep(r, 0xFFFFFF00u, -45, false);
  wifiTxOnFailure(r, 0xFFFFFF00u, false);
  CHECK(wifiTxStep(r, 0xFFFFFF00u + kWifiTxQuietMs, -45, false) == 0);
}

// Round 1 on battery with a strong signal: raised to 14 dBm by a failure, then drops there with
// reason 6 twice within an hour.
static WifiTx learnedCeiling0(uint32_t now) {
  WifiTx t;
  wifiTxStep(t, now, -42, true);
  wifiTxOnFailure(t, now, true);
  wifiTxStep(t, now + 1000, -42, true);
  CHECK(t.level == 1);
  CHECK(!wifiTxOnDrop(t, now + 2000, true, 6));  // one: not yet, and no more power
  CHECK(t.floor == 1);
  CHECK(t.ceiling == kWifiTxFull);
  wifiTxStep(t, now + 3000, -42, true);
  CHECK(wifiTxOnDrop(t, now + 4000, true, 6));  // two within the hour: the battery's ceiling
  CHECK(t.ceiling == 0);
  CHECK(t.floor == 0);
  return t;
}

static void testBatteryCeiling() {
  uint32_t now = 1000;
  WifiTx t = learnedCeiling0(now);
  CHECK(wifiTxStep(t, now + 5000, -42, true) == 0);
  // On USB the ceiling does not apply.
  wifiTxOnFailure(t, now + 6000, false);
  CHECK(wifiTxStep(t, now + 7000, -42, false) == 1);
  CHECK(wifiTxStep(t, now + 8000, -42, true) == 0);
  // 24 h without such drops: one level back, then the next.
  CHECK(t.ceiling == 0);
  wifiTxStep(t, now + 4000 + kWifiTxCeilingRetryMs, -42, true);
  CHECK(t.ceiling == 1);
  wifiTxStep(t, now + 4000 + 2 * kWifiTxCeilingRetryMs, -42, true);
  CHECK(t.ceiling == kWifiTxFull);

  // Drops far apart (more than the window) never teach a ceiling.
  WifiTx a;
  wifiTxStep(a, 0, -42, true);
  wifiTxOnFailure(a, 0, true);
  wifiTxStep(a, 1000, -42, true);
  CHECK(!wifiTxOnDrop(a, 2000, true, 6));
  wifiTxOnFailure(a, 2000 + kWifiTxPowerDropWindowMs, true);
  wifiTxStep(a, 2000 + kWifiTxPowerDropWindowMs + 1000, -42, true);
  CHECK(a.level >= 1);
  CHECK(!wifiTxOnDrop(a, 2000 + kWifiTxPowerDropWindowMs + 2000, true, 6));
  CHECK(a.ceiling == kWifiTxFull);

  // Ordinary drops (lost beacon, idle kick, router restart) never teach a ceiling: they raise power.
  for (uint8_t reason : {(uint8_t)200, (uint8_t)201, (uint8_t)4, (uint8_t)3, (uint8_t)206}) {
    WifiTx o;
    wifiTxStep(o, 0, -50, true);
    CHECK(!wifiTxOnDrop(o, 1000, true, reason));
    wifiTxStep(o, 2000, -50, true);
    CHECK(o.level == 1);
    CHECK(!wifiTxOnDrop(o, 3000, true, reason));
    CHECK(o.ceiling == kWifiTxFull);
    CHECK(wifiTxStep(o, 4000, -50, true) == 2);
  }

  // A drop at the level the signal asks for is the signal: more power, no ceiling.
  WifiTx w;
  CHECK(wifiTxStep(w, 0, -65, true) == 1);
  CHECK(!wifiTxOnDrop(w, 1000, true, 6));
  CHECK(w.ceiling == kWifiTxFull);
  CHECK(w.floor == 2);
  CHECK(wifiTxStep(w, 2000, -65, true) == 2);

  // On USB a drop above the signal's level is a failure, never a ceiling.
  WifiTx u;
  CHECK(wifiTxStep(u, 0, -45, false) == 0);
  wifiTxOnFailure(u, 0, false);
  CHECK(wifiTxStep(u, 1000, -45, false) == 1);
  CHECK(!wifiTxOnDrop(u, 2000, false, 6));
  CHECK(!wifiTxOnDrop(u, 3000, false, 6));
  CHECK(u.ceiling == kWifiTxFull);
  CHECK(u.floor == 2);
}

static void testCeilingGivesWay() {
  uint32_t now = 1000;
  // The signal turns weak (another access point, a closed door) under a ceiling of 8.5 dBm: the
  // first failure lifts it a level, the next to full.
  WifiTx t = learnedCeiling0(now);
  CHECK(wifiTxStep(t, now + 10000, -80, true) == 0);
  wifiTxOnFailure(t, now + 11000, true);
  CHECK(t.ceiling == 1);
  CHECK(wifiTxStep(t, now + 12000, -80, true) == 1);
  wifiTxOnFailure(t, now + 13000, true);
  CHECK(t.ceiling == 2);
  CHECK(wifiTxStep(t, now + 14000, -80, true) == 2);
  // A plain drop there (a lost beacon) counts the same way.
  WifiTx d = learnedCeiling0(now);
  wifiTxStep(d, now + 10000, -80, true);
  CHECK(!wifiTxOnDrop(d, now + 11000, true, 200));
  CHECK(d.ceiling == 1);

  // A strong signal but failures held at the ceiling (a poor uplink): kWifiTxStrikes within the
  // quiet time lift it one level.
  WifiTx s = learnedCeiling0(now);
  for (uint8_t i = 1; i < kWifiTxStrikes; i++) {
    wifiTxStep(s, now + 70000 * i, -42, true);
    wifiTxOnFailure(s, now + 70000 * i + 1, true);
    CHECK(s.ceiling == 0);
  }
  // The same event seen twice within a minute is one strike.
  wifiTxOnFailure(s, now + 70000 * (kWifiTxStrikes - 1) + 30000, true);
  CHECK(s.ceiling == 0);
  wifiTxStep(s, now + 70000 * kWifiTxStrikes, -42, true);
  wifiTxOnFailure(s, now + 70000 * kWifiTxStrikes + 1, true);
  CHECK(s.ceiling == 1);
  CHECK(!s.learnPaused);
  CHECK(wifiTxStep(s, now + 70000 * kWifiTxStrikes + 1000, -42, true) == 1);
  // The window counts from the first strike: 0, 20 and 40 min are not three within 30 min.
  WifiTx g = learnedCeiling0(now);
  for (uint32_t m : {10u, 30u, 50u}) {
    wifiTxStep(g, now + m * 60000u, -42, true);
    wifiTxOnFailure(g, now + m * 60000u + 1, true);
  }
  CHECK(g.ceiling == 0);
  // Strikes further apart than the quiet time do not add up.
  WifiTx f = learnedCeiling0(now);
  for (uint32_t i = 1; i <= 5; i++) {
    const uint32_t at = now + i * (kWifiTxQuietMs + 1000);
    wifiTxStep(f, at, -42, true);
    wifiTxOnFailure(f, at + 1, true);
  }
  CHECK(f.ceiling == 0);
  // On USB nothing gives way (the ceiling does not apply there).
  WifiTx u = learnedCeiling0(now);
  wifiTxStep(u, now + 10000, -80, false);
  wifiTxOnFailure(u, now + 11000, false);
  CHECK(u.ceiling == 0);
}

// An access point that needs full power to hear the switch, with a strong received signal: drops at
// every lower level. The ceiling must not loop below full.
static void testNoisyAccessPoint() {
  WifiTx t;
  uint32_t now = 1000;
  auto drop = [&](uint8_t reason) {
    wifiTxStep(t, now, -45, true);
    wifiTxOnDrop(t, now + 1, true, reason);
    now += 5UL * 60UL * 1000UL;
  };
  for (int i = 0; i < 3; i++) {
    drop(6);
  }
  CHECK(t.ceiling == 0);  // learned (wrongly) after the supply drops
  for (int i = 0; i < kWifiTxStrikes; i++) {
    drop(6);  // at the ceiling, as much as the signal asks: strikes that are drops
  }
  CHECK(t.ceiling == kWifiTxFull);
  CHECK(t.learnPaused);
  // Drops above the signal's level no longer teach a ceiling: they raise the power to full.
  for (int i = 0; i < 4; i++) {
    drop(6);
  }
  CHECK(t.ceiling == kWifiTxFull);
  CHECK(wifiTxStep(t, now, -45, true) == kWifiTxFull);
  // 24 h later it learns again.
  now += kWifiTxCeilingRetryMs;
  wifiTxStep(t, now, -45, true);
  wifiTxOnDrop(t, now + 1, true, 6);
  CHECK(!t.learnPaused);
}

// The same access point, but each event is a failed tap and then, 20 s later, the drop.
static void testNoisyAccessPointRequestFirst() {
  WifiTx t = learnedCeiling0(1000);
  uint32_t now = 10UL * 60UL * 1000UL;
  for (int i = 0; i < kWifiTxStrikes; i++) {
    wifiTxStep(t, now, -45, true);
    wifiTxOnFailure(t, now, true);
    wifiTxStep(t, now + 10000, -45, true);
    wifiTxOnDrop(t, now + 20000, true, 6);
    now += 5UL * 60UL * 1000UL;
  }
  CHECK(t.ceiling == kWifiTxFull);
  CHECK(t.learnPaused);
  CHECK(wifiTxStep(t, now, -45, true) == kWifiTxFull);
  // The drop handled 70 s after the request (a slow rejoin) still marks it.
  WifiTx late = learnedCeiling0(1000);
  now = 10UL * 60UL * 1000UL;
  for (int i = 0; i < kWifiTxStrikes; i++) {
    wifiTxStep(late, now, -45, true);
    wifiTxOnFailure(late, now, true);
    wifiTxOnDrop(late, now + 70000, true, 6);
    now += 5UL * 60UL * 1000UL;
  }
  CHECK(late.ceiling == kWifiTxFull);
  CHECK(late.learnPaused);
  // One drop among three strikes is not enough: one level only, still learning.
  WifiTx m = learnedCeiling0(1000);
  now = 10UL * 60UL * 1000UL;
  for (int i = 0; i < kWifiTxStrikes; i++) {
    wifiTxStep(m, now, -45, true);
    if (i == 0) {
      wifiTxOnDrop(m, now, true, 200);
    } else {
      wifiTxOnFailure(m, now, true);
    }
    now += 5UL * 60UL * 1000UL;
  }
  CHECK(m.ceiling == 1);
  CHECK(!m.learnPaused);
  // Drop counts from before a learned ceiling do not carry over.
  WifiTx c;
  wifiTxStep(c, 0, -45, true);
  wifiTxOnFailure(c, 0, true);
  wifiTxStep(c, 1000, -45, true);
  CHECK(!wifiTxOnDrop(c, 2000, true, 6));
  wifiTxStep(c, 3000, -45, true);
  CHECK(wifiTxOnDrop(c, 4000, true, 6));  // ceiling 0
  wifiTxStep(c, 5000, -45, true);
  wifiTxOnFailure(c, 5000, true);         // strike 1 at ceiling 0
  wifiTxStep(c, 245000, -45, true);
  CHECK(!wifiTxOnDrop(c, 245000, true, 200));  // strike 2, a drop (4 min later: its own event)
  wifiTxStep(c, 485000, -45, true);
  wifiTxOnFailure(c, 485000, true);       // strike 3: one drop only
  CHECK(c.ceiling == 1);
  CHECK(!c.learnPaused);
  // The pause ends after 24 h even with no drop.
  wifiTxStep(t, now + kWifiTxCeilingRetryMs, -45, true);
  CHECK(!t.learnPaused);
}

static void testHoldWhileBothFail() {
  WifiTx t;
  wifiTxStep(t, 0, -45, true);
  wifiTxOnFailure(t, 0, true);
  CHECK(wifiTxStep(t, kWifiTxQuietMs + 1000, -45, true, true) == 1);  // held
  CHECK(wifiTxStep(t, kWifiTxQuietMs + 2000, -45, true) == 1);        // an answer: the quiet time starts
  CHECK(wifiTxStep(t, 2 * kWifiTxQuietMs + 2000, -45, true) == 0);
}

static void testJoinLevel() {
  // Round 1: refused at full power by a -47 dBm access point, joined at 8.5 dBm.
  CHECK(wifiTxJoinLevel(-47, 0) == 0);
  CHECK(wifiTxJoinLevel(-57, 0) == 0);
  CHECK(wifiTxJoinLevel(-58, 0) == 1);  // the hysteresis from full: 3 dB margin
  CHECK(wifiTxJoinLevel(-67, 0) == 1);
  CHECK(wifiTxJoinLevel(-76, 0) == 2);
  // One level more per failed join to that access point, then round again from the base.
  CHECK(wifiTxJoinLevel(-47, 1) == 1);
  CHECK(wifiTxJoinLevel(-47, 2) == 2);
  CHECK(wifiTxJoinLevel(-47, 3) == 0);
  CHECK(wifiTxJoinLevel(-65, 1) == 2);
  CHECK(wifiTxJoinLevel(-65, 2) == 1);
  CHECK(wifiTxJoinLevel(-80, 5) == 2);
  for (int n = 0; n <= 255; n++) {
    CHECK(wifiTxJoinLevel(-47, static_cast<uint8_t>(n)) <= kWifiTxFull);
  }
  // Unknown signal (hidden network, Improv): full.
  CHECK(wifiTxJoinLevel(0, 0) == 2);
}

// 0.18.1: a new access point starts from scratch; the same one keeps its floor.
static void testFreshStart() {
  const uint8_t a[6] = {1, 2, 3, 4, 5, 6};
  const uint8_t b[6] = {1, 2, 3, 4, 5, 7};
  WifiTx t;
  CHECK(wifiTxOnAssociated(t, 0, -45, a));  // the first association
  CHECK(wifiTxStep(t, 1000, -45, true) == 0);
  // Two failures: p20.
  wifiTxOnFailure(t, 2000, true);
  wifiTxStep(t, 3000, -45, true);
  wifiTxOnFailure(t, 4000, true);
  CHECK(wifiTxStep(t, 5000, -45, true) == 2);
  // A rejoin of the same access point keeps the floor.
  CHECK(!wifiTxOnAssociated(t, 6000, -45, a));
  CHECK(wifiTxStep(t, 7000, -45, true) == 2);
  // A move to another one starts from its signal at once, no hysteresis, floor 0.
  CHECK(wifiTxOnAssociated(t, 8000, -45, b));
  CHECK(t.floor == 0);
  CHECK(wifiTxStep(t, 9000, -45, true) == 0);
  // From a weak one to a -58 dBm one: level 0 at once (the hysteresis would have said 1).
  WifiTx w;
  wifiTxOnAssociated(w, 0, -80, a);
  CHECK(wifiTxStep(w, 1000, -80, true) == 2);
  wifiTxOnAssociated(w, 2000, -58, b);
  CHECK(wifiTxStep(w, 3000, -58, true) == 0);
  // The battery ceiling stays: it belongs to the battery.
  WifiTx c;
  wifiTxOnAssociated(c, 0, -45, a);
  c.ceiling = 0;
  wifiTxOnAssociated(c, 1000, -80, b);
  CHECK(c.ceiling == 0);
  CHECK(wifiTxStep(c, 2000, -80, true) == 0);
  // No reading: the signal level is kept, the floor still resets.
  WifiTx n;
  wifiTxOnAssociated(n, 0, -80, a);
  wifiTxStep(n, 1000, -80, true);
  n.floor = 2;
  wifiTxOnAssociated(n, 2000, 0, b);
  CHECK(n.floor == 0);
  CHECK(n.sig == 2);
}

// 0.18.1: each access point keeps its floor. Two nodes that both need more than their signal says:
// the lesson of each drop is not lost when the rejoin alternates.
static void testFloorPerAp() {
  const uint8_t a[6] = {1, 2, 3, 4, 5, 6};
  const uint8_t b[6] = {1, 2, 3, 4, 5, 7};
  WifiTx t;
  wifiTxOnAssociated(t, 0, -50, a);
  CHECK(wifiTxStep(t, 1000, -50, true) == 0);
  CHECK(!wifiTxOnDrop(t, 2000, true, 34));  // at the signal's level: the signal, floor 1
  CHECK(t.floor == 1);
  CHECK(wifiTxOnAssociated(t, 3000, -52, b));  // the rejoin lands on B: B is new
  CHECK(t.floor == 0);
  CHECK(wifiTxStep(t, 4000, -52, true) == 0);
  CHECK(!wifiTxOnDrop(t, 5000, true, 34));
  CHECK(wifiTxOnAssociated(t, 6000, -50, a));  // back to A: its floor of 1
  CHECK(t.floor == 1);
  CHECK(wifiTxStep(t, 7000, -50, true) == 1);
  CHECK(wifiTxOnAssociated(t, 8000, -52, b));  // and B remembers its own
  CHECK(t.floor == 1);
  // A remembered floor comes down one level per quiet period since it was learned.
  CHECK(wifiTxOnAssociated(t, 6000 + kWifiTxQuietMs + 1000, -50, a));
  CHECK(t.floor == 0);
  // A join that only got through at 14 dBm starts there, on a new access point or the same one.
  WifiTx j;
  CHECK(wifiTxOnAssociated(j, 0, -47, a, 1));
  CHECK(wifiTxStep(j, 1000, -47, true) == 1);
  CHECK(!wifiTxOnAssociated(j, 2000, -47, a, 2));
  CHECK(j.floor == 2);
  // Five access points: the least used one is forgotten, the others kept.
  WifiTx m;
  uint8_t ids[5][6];
  for (int i = 0; i < 5; i++) {
    for (int k = 0; k < 6; k++) {
      ids[i][k] = static_cast<uint8_t>(10 * i + k);
    }
  }
  for (int i = 0; i < 5; i++) {
    wifiTxOnAssociated(m, 1000 * (i + 1), -50, ids[i]);
    m.floor = 2;
    m.floorAt = 1000 * (i + 1);
  }
  wifiTxOnAssociated(m, 6000, -50, ids[1]);
  CHECK(m.floor == 2);
  wifiTxOnAssociated(m, 7000, -50, ids[0]);  // forgotten (least used): starts at 0
  CHECK(m.floor == 0);
  // A, B, C, D, E, then A: saving E must not evict the A being joined.
  WifiTx e;
  for (int i = 0; i < 5; i++) {
    wifiTxOnAssociated(e, 1000 * (i + 1), -50, ids[i]);
    e.floor = 2;
    e.floorAt = 1000 * (i + 1);
  }
  wifiTxOnAssociated(e, 6000, -50, ids[1]);  // B, then back to E's neighbours below
  wifiTxOnAssociated(e, 7000, -50, ids[2]);
  CHECK(e.floor == 2);
  wifiTxOnAssociated(e, 8000, -50, ids[3]);
  CHECK(e.floor == 2);
  wifiTxOnAssociated(e, 9000, -50, ids[4]);
  CHECK(e.floor == 2);
  wifiTxOnAssociated(e, 10000, -50, ids[1]);
  CHECK(e.floor == 2);
  // The exact case: A..E with the table full of A..D, then A, the least used one.
  WifiTx f;
  for (int i = 0; i < 5; i++) {
    wifiTxOnAssociated(f, 1000 * (i + 1), -50, ids[i]);
    f.floor = 2;
    f.floorAt = 1000 * (i + 1);
  }
  wifiTxOnAssociated(f, 6000, -50, ids[0]);
  CHECK(f.floor == 2);
}

// 0.18.1: a request that fails within kWifiTxSettleMs of joining started on the old connection.
static void testSettleGuard() {
  std::atomic<bool> failing{false};
  std::atomic<bool> other{false};
  gWifiTxFailNoted.store(false);
  gWifiTxUpAtMs.store(100000);
  gWifiTxUpSet.store(true);
  wifiTxNoteRequest(failing, other, -11, true, 100000 + kWifiTxSettleMs - 1);
  CHECK(!gWifiTxFailNoted.load());
  CHECK(!failing.load());
  wifiTxNoteRequest(failing, other, -11, true, 100000 + kWifiTxSettleMs);
  CHECK(gWifiTxFailNoted.exchange(false));
  gWifiTxUpSet.store(false);
}

static void testLeaves() {
  wifiReportReset();
  wifiReportOnGotIp();
  CHECK(!wifiReportOnDisconnected(kWifiReasonAssocLeave));  // a move
  CHECK(gWifiReportLeaves == 1);
  CHECK(gWifiReportLastReason == 8);
  CHECK(!wifiReportOnDisconnected(201));  // a failed join: no leave, no drop
  CHECK(gWifiReportLeaves == 1);
  CHECK(gWifiReportLastReason == 201);
  wifiReportOnGotIp();
  CHECK(wifiReportOnDisconnected(6));
  CHECK(gWifiReportLeaves == 1);
  CHECK(gWifiReportDrops == 1);
}

static void testReasons() {
  CHECK(wifiTxUplinkReason(6));
  CHECK(wifiTxUplinkReason(7));
  CHECK(wifiTxUplinkReason(2));
  CHECK(wifiTxUplinkReason(34));
  CHECK(!wifiTxUplinkReason(200));
  CHECK(!wifiTxUplinkReason(4));
  CHECK(!wifiTxUplinkReason(8));
}

static void testTxQuery() {
  char q[64];
  CHECK(wifiTxQuery(q, sizeof(q), true, 34, -1));
  CHECK_STR(q, "&tx_power=8.5");
  CHECK(wifiTxQuery(q, sizeof(q), true, 56, 34));
  CHECK_STR(q, "&tx_power=14&tx_limit=8.5");
  CHECK(wifiTxQuery(q, sizeof(q), true, 80, -1));
  CHECK_STR(q, "&tx_power=20");
  CHECK(wifiTxQuery(q, sizeof(q), true, 83, 81));
  CHECK_STR(q, "&tx_power=20.75&tx_limit=20.25");
  // Off a network: only the limit. Out of the driver's range: left out.
  CHECK(wifiTxQuery(q, sizeof(q), false, 34, 56));
  CHECK_STR(q, "&tx_limit=14");
  CHECK(wifiTxQuery(q, sizeof(q), true, 7, 85));
  CHECK_STR(q, "");
  // Too small: false and empty, never a cut parameter.
  char tiny[16];
  CHECK(!wifiTxQuery(tiny, sizeof(tiny), true, 56, 34));
  CHECK_STR(tiny, "");
}

static void testNotes() {
  gWifiTxFailNoted.store(false);
  wifiTxNoteFailure();
  CHECK(gWifiTxFailNoted.exchange(false));
  // One note per outage of a host, and none off a network.
  std::atomic<bool> failing{false};
  std::atomic<bool> other{false};
  wifiTxNoteRequest(failing, other, -1, false, 0);
  CHECK(!gWifiTxFailNoted.load());
  wifiTxNoteRequest(failing, other, -1, true, 1000);
  CHECK(gWifiTxFailNoted.exchange(false));
  wifiTxNoteRequest(failing, other, -11, true, 100000);
  CHECK(!gWifiTxFailNoted.load());
  wifiTxNoteRequest(failing, other, 503, true, 101000);  // an answer, even an error: the radio works
  wifiTxNoteRequest(failing, other, -1, true, 102000);
  CHECK(gWifiTxFailNoted.exchange(false));
  // Both hosts failing: again at most once a minute.
  other.store(true);
  wifiTxNoteRequest(failing, other, -1, true, 120000);
  CHECK(!gWifiTxFailNoted.load());
  wifiTxNoteRequest(failing, other, -1, true, 162000);
  CHECK(gWifiTxFailNoted.exchange(false));
  wifiTxNoteRequest(failing, other, -1, true, 170000);
  CHECK(!gWifiTxFailNoted.load());
  // A drop carries its reason and the battery state at the time.
  gWifiTxOnBattery.store(true);
  wifiTxNoteDrop(6);
  gWifiTxOnBattery.store(false);
  CHECK(gWifiTxDropNoted.exchange(false));
  CHECK(gWifiTxDropReason.load() == 6);
  CHECK(gWifiTxDropOnBattery.load());
}

// A failed config poll is tried again soon (poll_retry.h).
static void testPollRetry() {
  // No answer, 5xx, 408, 429: 60 s, doubling, capped.
  CHECK(pollRetryAfter(-1, 0, 3600) == 60);
  CHECK(pollRetryAfter(503, 60, 3600) == 120);
  CHECK(pollRetryAfter(429, 0, 3600) == 60);
  CHECK(pollRetryAfter(408, 120, 3600) == 240);
  CHECK(pollRetryAfter(-11, 1920, 3600) == 3600);
  CHECK(pollRetryAfter(-1, 3600, 3600) == 3600);
  // Any other answer ends it: 200, 204, 401, and other 4xx (a 503 then a 403 is not stuck at 60 s).
  CHECK(pollRetryAfter(200, 240, 3600) == 0);
  CHECK(pollRetryAfter(204, 240, 3600) == 0);
  CHECK(pollRetryAfter(401, 240, 3600) == 0);
  CHECK(pollRetryAfter(403, 60, 3600) == 0);
  CHECK(pollRetryAfter(404, 60, 3600) == 0);
  // A failed first poll after a restart: due 60 s after it ended, not the hour.
  CHECK(!pollDue(30000, 0, 3600000, 60, 15000));
  CHECK(pollDue(75000, 0, 3600000, 60, 15000));
  // A poll that took long: the retry counts from its end.
  CHECK(!pollDue(100000, 0, 3600000, 60, 50000));
  CHECK(pollDue(110000, 0, 3600000, 60, 50000));
  // No retry: the normal interval.
  CHECK(!pollDue(100000, 0, 3600000, 0, 0));
  CHECK(pollDue(3600000, 0, 3600000, 0, 0));
  // The failed poll ended after this pass read the clock: not due at once.
  CHECK(!pollDue(1000, 0, 3600000, 60, 1001));
  // The console's own shorter interval still comes first.
  CHECK(pollDue(30000, 0, 30000, 60, 0));
}

// TIN-2003: a ceiling of `ceiling` learned at battery level `pct`, signal -42 dBm.
static WifiTx learnedAt(uint32_t now, int pct, uint8_t ceiling) {
  WifiTx t;
  t.floor = ceiling + 1;
  t.floorAt = now;
  wifiTxStep(t, now, -42, true);
  CHECK(!wifiTxOnDrop(t, now, true, 6, pct));
  CHECK(wifiTxOnDrop(t, now + 1000, true, 6, pct));
  CHECK(t.ceiling == ceiling);
  CHECK(t.ceilingPct == pct);
  return t;
}

// Reads `pct` every 10 s for `ms`. Returns whether the ceiling was cleared.
static bool readFor(WifiTx &t, uint32_t &now, int pct, uint32_t ms) {
  bool cleared = false;
  for (uint32_t at = 0; at <= ms; at += 10000) {
    cleared = wifiTxChargeStep(t, now, pct) || cleared;
    now += 10000;
  }
  return cleared;
}

static void testChargeClears() {
  const uint32_t kMin = 60000;
  struct Case {
    int learned, reads;
    bool clears;
  };
  for (const Case &c : {Case{25, 35, true}, Case{25, 34, false}, Case{25, 30, false}, Case{84, 94, true},
                        Case{84, 93, false}, Case{90, 100, true}, Case{95, 99, false}, Case{95, 100, true},
                        Case{0, 10, true}}) {
    uint32_t now = 5000;
    WifiTx t = learnedAt(now, c.learned, 1);
    CHECK(!readFor(t, now, c.learned, 5 * kMin));
    CHECK(readFor(t, now, c.reads, 31 * kMin) == c.clears);
    CHECK((t.ceiling == kWifiTxFull) == c.clears);
  }
  // A short plug-in: 29 minutes at the mark, then back below. Again later: the time starts over.
  uint32_t now = 5000;
  WifiTx s = learnedAt(now, 50, 1);
  CHECK(!readFor(s, now, 50, kMin));
  CHECK(!readFor(s, now, 100, 29 * kMin));
  CHECK(!readFor(s, now, 52, kMin));
  CHECK(!readFor(s, now, 100, 29 * kMin));
  CHECK(s.ceiling == 1);
  CHECK(readFor(s, now, 100, 2 * kMin));
  // Learned on a full battery: 100 that never went below is not a charge.
  now = 5000;
  WifiTx f = learnedAt(now, 100, 1);
  CHECK(!readFor(f, now, 100, 120 * kMin));
  CHECK(!readFor(f, now, 98, kMin));
  CHECK(readFor(f, now, 100, 31 * kMin));
  // No battery level when it was learned, or none now: never by a charge.
  now = 5000;
  WifiTx u = learnedAt(now, -1, 1);
  CHECK(!readFor(u, now, 100, 60 * kMin));
  WifiTx g = learnedAt(now, 30, 1);
  CHECK(!readFor(g, now, 30, kMin));
  CHECK(!readFor(g, now, 60, 20 * kMin));
  CHECK(!readFor(g, now, -1, kMin));
  CHECK(!readFor(g, now, 60, 20 * kMin));
  // Lowered again at another level: that level counts, and the charge starts over.
  now = 5000;
  WifiTx l = learnedAt(now, 60, 1);
  CHECK(!readFor(l, now, 60, kMin));
  l.level = 1;
  l.sig = 0;
  wifiTxOnDrop(l, now, true, 6, 40);
  l.level = 1;
  CHECK(wifiTxOnDrop(l, now + 1000, true, 6, 40));
  CHECK(l.ceiling == 0);
  CHECK(l.ceilingPct == 40);
  CHECK(!readFor(l, now, 40, kMin));
  CHECK(readFor(l, now, 50, 31 * kMin));
  // No ceiling: nothing to clear, whatever the battery does.
  WifiTx n;
  CHECK(!readFor(n, now, 10, kMin));
  CHECK(!readFor(n, now, 100, 60 * kMin));
  // Half an hour without a reading (no network) is not half an hour at the mark.
  now = 5000;
  WifiTx p = learnedAt(now, 30, 1);
  CHECK(!readFor(p, now, 30, kMin));
  CHECK(!readFor(p, now, 60, kMin));
  now += 40 * kMin;
  CHECK(!readFor(p, now, 60, 20 * kMin));
  CHECK(readFor(p, now, 60, 11 * kMin));
  // Across the millis() wrap.
  now = 0xFFFFFFFFu - 10 * kMin;
  WifiTx w = learnedAt(now, 20, 1);
  CHECK(!readFor(w, now, 20, kMin));
  CHECK(readFor(w, now, 80, 31 * kMin));
}

static void testKeepLowWithCeiling() {
  // Round 1: a limit of 14 dBm and a strong signal. Two failures stay at 8.5 dBm; a third within the
  // quiet time says the access point does not hear it.
  uint32_t now = 1000;
  WifiTx t = learnedAt(now, 80, 1);
  CHECK(wifiTxStep(t, now + 2000, -42, true) == 0);
  wifiTxOnFailure(t, now + 100000, true);
  CHECK(wifiTxStep(t, now + 101000, -42, true) == 0);
  wifiTxOnFailure(t, now + 130000, true);  // within a minute: the same one
  wifiTxOnFailure(t, now + 200000, true);
  CHECK(wifiTxStep(t, now + 201000, -42, true) == 0);
  wifiTxOnFailure(t, now + 300000, true);
  CHECK(wifiTxStep(t, now + 301000, -42, true) == 1);
  // Back to the lowest after the quiet time. This access point is known now: one failure raises.
  CHECK(wifiTxStep(t, now + 300000 + kWifiTxQuietMs, -42, true) == 0);
  wifiTxOnFailure(t, now + 400000 + kWifiTxQuietMs, true);
  CHECK(wifiTxStep(t, now + 401000 + kWifiTxQuietMs, -42, true) == 1);
  // Another access point starts with its own count; the first one is remembered.
  const uint8_t a[6] = {1, 0, 0, 0, 0, 1};
  const uint8_t b[6] = {1, 0, 0, 0, 0, 2};
  WifiTx r = learnedAt(now, 80, 1);
  wifiTxOnAssociated(r, now + 2000, -42, a);
  for (uint32_t i = 1; i <= 3; i++) {
    wifiTxStep(r, now + i * 100000, -42, true);
    wifiTxOnFailure(r, now + i * 100000 + 1, true);
  }
  CHECK(r.lowNotHeard);
  wifiTxOnAssociated(r, now + 400000, -42, b);
  CHECK(!r.lowNotHeard);
  wifiTxOnFailure(r, now + 500000, true);
  CHECK(wifiTxStep(r, now + 501000, -42, true) == 0);
  wifiTxOnAssociated(r, now + 600000, -42, a);
  CHECK(r.lowNotHeard);
  // Forgotten after a day.
  wifiTxStep(r, now + 300001 + kWifiTxCeilingRetryMs, -42, true);
  CHECK(!r.lowNotHeard);
  // Drops count the same way.
  WifiTx d = learnedAt(now, 80, 1);
  for (uint32_t i = 1; i <= 3; i++) {
    CHECK(wifiTxStep(d, now + i * 200000, -42, true) == 0);
    CHECK(!wifiTxOnDrop(d, now + i * 200000 + 1, true, 6, 80));
  }
  CHECK(wifiTxStep(d, now + 700000, -42, true) == 1);
  CHECK(d.ceiling == 1);
  // Drops 100 s apart: three are enough.
  WifiTx c = learnedAt(now, 80, 1);
  for (uint32_t i = 1; i <= 3; i++) {
    wifiTxStep(c, now + i * 100000, -42, true);
    wifiTxOnDrop(c, now + i * 100000 + 1, true, 200, 80);
  }
  CHECK(c.lowNotHeard);
  // A join that only got through at 14 dBm stays there, on a known and on a new access point.
  WifiTx j = learnedAt(now, 80, 1);
  const uint8_t home[6] = {1, 0, 0, 0, 0, 9};
  wifiTxOnAssociated(j, now + 2000, -50, home, 1);
  CHECK(wifiTxStep(j, now + 3000, -50, true) == 1);
  WifiTx k = learnedAt(now, 80, 1);
  wifiTxOnAssociated(k, now + 2000, -50, home);
  CHECK(wifiTxStep(k, now + 3000, -50, true) == 0);
  wifiTxOnAssociated(k, now + 60000, -50, home, 1);
  CHECK(wifiTxStep(k, now + 61000, -50, true) == 1);
  // The same access point with a stronger signal than before the join: judged by the signal now.
  WifiTx e = learnedAt(now, 80, 1);
  wifiTxOnAssociated(e, now + 2000, -65, home);
  wifiTxStep(e, now + 3000, -65, true);
  wifiTxOnAssociated(e, now + 60000, -50, home, 1);
  CHECK(wifiTxStep(e, now + 61000, -50, true) == 1);
  // And weaker than before: its own level, no mark.
  WifiTx w = learnedAt(now, 80, 1);
  wifiTxOnAssociated(w, now + 2000, -50, home);
  wifiTxStep(w, now + 3000, -50, true);
  wifiTxOnAssociated(w, now + 60000, -65, home, 1);
  CHECK(!w.lowNotHeard);
  // The Bridge alone keeps failing while the lowest level is kept: noted once a minute, and the
  // third note, two minutes after the first, raises the power.
  WifiTx h = learnedAt(now, 80, 1);
  std::atomic<bool> hue{false};
  std::atomic<bool> console{false};
  gWifiTxFailNoted.store(false);
  uint32_t raisedAt = 0;
  for (uint32_t at = 100000; at <= 400000 && !raisedAt; at += 5000) {
    wifiTxNoteRequest(hue, console, -1, true, at);
    if (gWifiTxFailNoted.exchange(false)) {
      wifiTxOnFailure(h, at, true);
    }
    const uint8_t level = wifiTxStep(h, at, -42, true);
    gWifiTxLowHeld.store(wifiTxLowHeld(h, true));
    raisedAt = level > 0 ? at : 0;
  }
  CHECK(raisedAt >= 220000 && raisedAt <= 230000);
  CHECK(!gWifiTxLowHeld.load());
  // A limit of 8.5 dBm: nothing more to give, so no extra notes.
  WifiTx z = learnedAt(now, 80, 0);
  wifiTxStep(z, now + 2000, -42, true);
  CHECK(!wifiTxLowHeld(z, true));
  // A weaker signal: a failure still raises, up to the limit.
  WifiTx m = learnedAt(now, 80, 1);
  wifiTxOnFailure(m, now + 100000, true);
  CHECK(wifiTxStep(m, now + 101000, -65, true) == 1);
  // On USB from a computer: as without a limit.
  WifiTx u = learnedAt(now, 80, 1);
  wifiTxOnFailure(u, now + 100000, false);
  CHECK(wifiTxStep(u, now + 101000, -42, false) >= 1);
  // No limit: the first failure raises, as before.
  WifiTx n;
  wifiTxStep(n, now, -42, true);
  wifiTxOnFailure(n, now + 1000, true);
  CHECK(wifiTxStep(n, now + 2000, -42, true) == 1);
}

int main() {
  testChargeClears();
  testKeepLowWithCeiling();
  testReportDrops();
  testReportQuery();
  testSignalLevel();
  testStepAndFloor();
  testBatteryCeiling();
  testCeilingGivesWay();
  testNoisyAccessPoint();
  testNoisyAccessPointRequestFirst();
  testHoldWhileBothFail();
  testReasons();
  testFreshStart();
  testFloorPerAp();
  testSettleGuard();
  testLeaves();
  testJoinLevel();
  testTxQuery();
  testNotes();
  testPollRetry();
  printf("test_wifi_tx: %d checks, %d failures\n", gChecks, gFailures);
  return gFailures ? 1 : 0;
}
