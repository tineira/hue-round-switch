// Host tests for a page with two lights (console issue #120): the side of a tap, the double tap,
// which waiting command a newer one replaces, one command per light, and what the face goes back to.
// Plain C++ on a PC, no board: see run.sh.

#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>

#include "cmd_queue.h"
#include "tap_sides.h"
#include "two_lights.h"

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

// ---------------------------------------------------------------- tap_sides.h

static void testSideAt() {
  CHECK(tapSideAt(0) == TAP_LEFT);
  CHECK(tapSideAt(119) == TAP_LEFT);
  CHECK(tapSideAt(120) == TAP_RIGHT);
  CHECK(tapSideAt(239) == TAP_RIGHT);
}

static void testDoubleSameSide() {
  TapSeq t;
  CHECK(!t.down(true, 40, 120));
  CHECK(t.lift(true, 1000) == TAP_LIFT_WAIT);
  CHECK(!t.due(false, 1000 + kDoubleTapMs - 1));  // the last ms a second touch can land
  CHECK(!t.down(true, 40, 120));
  CHECK(!t.due(true, 1000 + kDoubleTapMs + 500));  // held long: still the second tap
  CHECK(t.lift(true, 2000) == TAP_LIFT_DOUBLE);
  CHECK(!t.wait && !t.second);
  CHECK(!t.due(false, 9000));  // the double tap used both taps
  // At any distance: the top and the bottom of one side.
  for (int16_t x : {0, 119, 120, 239}) {
    TapSeq f;
    f.down(true, x, 10);
    f.lift(true, 1000);
    CHECK(!f.down(true, x, 230) && !f.crossed);
    CHECK(f.lift(true, 1100) == TAP_LIFT_DOUBLE);
  }
}

static void testSingleAfterWindow() {
  TapSeq t;
  t.down(true, 200, 120);
  CHECK(t.lift(true, 1000) == TAP_LIFT_WAIT);
  CHECK(!t.due(false, 1000 + kDoubleTapMs - 1));
  CHECK(!t.due(true, 1000 + kDoubleTapMs));  // a touch that just landed decides first
  CHECK(t.due(false, 1000 + kDoubleTapMs));
  CHECK(t.side == TAP_RIGHT);
  CHECK(!t.due(false, 1000 + kDoubleTapMs + 1));  // once
  // The next touch is a new first tap, near and across the middle too.
  CHECK(!t.down(true, 200, 120));
  CHECK(t.lift(true, 3000) == TAP_LIFT_WAIT);
  CHECK(t.due(false, 3000 + kDoubleTapMs));
  t.down(true, 119, 120);
  t.lift(true, 5000);
  CHECK(t.due(false, 5000 + kDoubleTapMs) && t.side == TAP_LEFT);
  CHECK(!t.down(true, 121, 120) && !t.second && !t.crossed);
  CHECK(t.lift(true, 5000 + kDoubleTapMs + 90) == TAP_LIFT_WAIT && t.side == TAP_RIGHT);
}

// Quick taps far apart on the two sides: two single taps.
static void testCrossFar() {
  TapSeq t;
  t.down(true, 40, 120);
  t.lift(true, 1000);
  CHECK(t.down(true, 200, 120));  // the left tap runs now, not after the wait
  CHECK(t.side == TAP_LEFT);
  CHECK(!t.wait && !t.second);
  CHECK(!t.moved());  // it ran already: a drag now does not run it again
  CHECK(t.lift(true, 1100) == TAP_LIFT_WAIT);  // the right tap waits on its own
  CHECK(!t.down(true, 200, 120));
  CHECK(t.lift(true, 1200) == TAP_LIFT_DOUBLE);  // left, right, right: single, then double
}

// Near each other on the two sides: one double tap, measured from touch-down to touch-down.
static void testCrossNear() {
  struct Case {
    int16_t ax, ay, bx, by;
    bool near;
  };
  static const Case kCases[] = {
      {119, 120, 120, 120, true},  {90, 120, 149, 120, true},   // 1, 59
      {90, 120, 150, 120, true},   {90, 120, 151, 120, false},  // 60, 61
      {100, 80, 136, 128, true},   {100, 80, 136, 129, false},  // 36 and 48: 60; 36 and 49: over
      {100, 80, 137, 128, false},  {102, 60, 144, 102, true},   // 42 and 42: 59.4
      {101, 60, 144, 103, false},                               // 43 and 43: 60.8, though each is under 60
      {119, 60, 120, 119, true},   {119, 60, 120, 120, false},  // nearly vertical
      {0, 0, 239, 239, false},
  };
  for (const Case &c : kCases) {
    for (int flip = 0; flip < 2; flip++) {
      const int16_t ax = flip ? c.bx : c.ax, ay = flip ? c.by : c.ay;
      const int16_t bx = flip ? c.ax : c.bx, by = flip ? c.ay : c.by;
      TapSeq t;
      t.down(true, ax, ay);
      t.lift(true, 1000);
      const bool runs = t.down(true, bx, by);
      CHECK(runs == !c.near && t.second == c.near && t.crossed == c.near);
      CHECK(t.side == tapSideAt(ax));
      CHECK(!t.due(true, 1000 + kDoubleTapMs + 500));
      CHECK(t.lift(true, 1100) == (c.near ? TAP_LIFT_DOUBLE : TAP_LIFT_WAIT));
      CHECK(t.wait == !c.near && !t.second && !t.crossed);
      CHECK(t.due(false, 9000) == !c.near);  // the double tap used both taps
    }
  }
}

// The second touch turns into a drag or a swipe: no double tap.
static void testSecondMoves() {
  // Across the middle, the first tap was for the other light: it runs, once.
  TapSeq t;
  t.down(true, 110, 120);
  t.lift(true, 1000);
  CHECK(!t.down(true, 130, 120) && t.second && t.crossed);
  CHECK(t.moved() && t.side == TAP_LEFT);
  CHECK(!t.moved() && !t.wait && !t.second && !t.crossed && !t.due(false, 9000));
  // A drag taken back as a tap (ui.h) is a first tap of its own side.
  CHECK(t.lift(true, 1200) == TAP_LIFT_WAIT && t.side == TAP_RIGHT);
  CHECK(!t.down(true, 200, 200) && t.lift(true, 1300) == TAP_LIFT_DOUBLE);
  // On the same side it is dropped, and a first touch has nothing to run.
  t.down(true, 40, 120);
  CHECK(!t.moved());
  t.lift(true, 2000);
  CHECK(!t.down(true, 50, 120) && t.second && !t.crossed);
  CHECK(!t.moved() && !t.wait && !t.second && !t.due(false, 9000));
  // The next double tap does not remember the crossing.
  t.down(true, 110, 120);
  t.lift(true, 3000);
  t.down(true, 130, 120);
  t.drop();
  CHECK(!t.crossed && !t.moved());
  // A page without sides: always dropped.
  t.down(false, 110, 120);
  t.lift(true, 4000);
  CHECK(!t.down(false, 130, 120) && t.second && !t.crossed && !t.moved());
}

static void testNoDoubleRecipe() {
  TapSeq t;
  CHECK(!t.down(true, 40, 120));
  CHECK(t.lift(false, 1000) == TAP_LIFT_FIRE);
  CHECK(!t.wait);
  CHECK(!t.down(true, 40, 120));
  CHECK(t.lift(false, 1050) == TAP_LIFT_FIRE);  // two quick taps: two singles
  CHECK(!t.down(true, 119, 120) && t.lift(false, 1100) == TAP_LIFT_FIRE);
  CHECK(!t.down(true, 120, 120) && !t.second && t.lift(false, 1150) == TAP_LIFT_FIRE);  // across the middle too
}

// A page without sides (the old pair, a whole-screen page): anywhere on the glass, as always.
static void testOldPageAnywhere() {
  TapSeq t;
  t.down(false, 5, 120);
  t.lift(true, 1000);
  CHECK(!t.down(false, 235, 120));
  CHECK(t.lift(true, 1100) == TAP_LIFT_DOUBLE);
}

// ---------------------------------------------------------------- cmd_queue.h

static CmdKey key(CmdClass c, bool relative, const char *a, const char *b = nullptr) {
  CmdKey k = cmdKeyLights(c, relative);
  cmdKeyAdd(&k, a);
  cmdKeyAdd(&k, b);
  return k;
}

// A queue whose jobs are names, kept outside it by slot as hue_job.h does.
template <uint8_t N>
struct Named {
  CmdQueue<N> q;
  std::string jobs[N];
  bool put(const CmdKey &k, const char *name) {
    const int s = q.put(k);
    if (s >= 0) {
      jobs[s] = name;
    }
    return s >= 0;
  }
  std::string take() {
    const int s = q.take();
    return s < 0 ? "-" : jobs[s];
  }
  std::string all() {
    std::string out;
    for (std::string s = take(); s != "-"; s = take()) {
      out += s + " ";
    }
    return out;
  }
};

static void testQueueBothSides() {
  Named<6> n;
  CHECK(n.put(key(CMD_ONOFF, false, "a"), "left"));
  CHECK(n.put(key(CMD_ONOFF, false, "b"), "right"));
  CHECK(n.q.count() == 2);
  CHECK(n.all() == "left right ");
}

static void testQueueSameLight() {
  Named<6> n;
  n.put(key(CMD_ONOFF, false, "a"), "on");
  n.put(key(CMD_ONOFF, false, "b"), "b");
  n.put(key(CMD_ONOFF, false, "a"), "off");
  CHECK(n.all() == "b off ");
}

// One runs (taken), two wait, and more arrive.
static void testQueueWhileOneRuns() {
  Named<6> n;
  n.put(key(CMD_ONOFF, false, "a"), "a1");
  CHECK(n.take() == "a1");
  n.put(key(CMD_ONOFF, false, "b"), "b1");
  n.put(key(CMD_ONOFF, false, "a"), "a2");
  n.put(key(CMD_ONOFF, false, "b"), "b2");
  CHECK(n.all() == "a2 b2 ");
}

static void testQueueDoubleTap() {
  Named<6> n;
  // Both off covers a waiting tap on either light.
  n.put(key(CMD_ONOFF, false, "a"), "a");
  n.put(key(CMD_ONOFF, true, "b"), "b?");
  n.put(key(CMD_ONOFF, false, "b", "a"), "both off");
  CHECK(n.all() == "both off ");
  // A toggle that reads first must find what the waiting tap did.
  n.put(key(CMD_ONOFF, false, "a"), "a");
  n.put(key(CMD_ONOFF, true, "a", "b"), "both?");
  CHECK(n.all() == "a both? ");
  // A side tap does not cover the double tap's other light.
  n.put(key(CMD_ONOFF, false, "a", "b"), "both on");
  n.put(key(CMD_ONOFF, false, "a"), "a off");
  CHECK(n.all() == "both on a off ");
}

static void testQueueKinds() {
  Named<6> n;
  // A level does not replace an on/off, nor a scene a tap.
  n.put(key(CMD_ONOFF, false, "a"), "a");
  n.put(key(CMD_LEVEL, true, "a", "b"), "dim 40");
  n.put(key(CMD_SCENE, false, "a", "b"), "scene 1");
  n.put(key(CMD_SCENE, false, "a", "b"), "scene 2");
  CHECK(n.all() == "a dim 40 scene 2 ");
  // Two levels in a row: the last one. The same lights in another order are the same lights.
  n.put(key(CMD_LEVEL, true, "a", "b"), "dim 40");
  n.put(key(CMD_LEVEL, true, "b", "a"), "dim 70");
  CHECK(n.all() == "dim 70 ");
}

// A dim turns both lights on when both are off, so it decides from what is before it: with a tap in
// between, neither is dropped.
static void testQueueKeepsAcrossRelative() {
  Named<6> n;
  n.put(key(CMD_LEVEL, true, "a", "b"), "dim 40");
  n.put(key(CMD_ONOFF, false, "a"), "a off");
  n.put(key(CMD_LEVEL, true, "a", "b"), "dim 70");
  CHECK(n.all() == "dim 40 a off dim 70 ");
  n.put(key(CMD_ONOFF, false, "a"), "a on");
  n.put(key(CMD_LEVEL, true, "a", "b"), "dim 40");
  n.put(key(CMD_ONOFF, false, "a"), "a off");
  CHECK(n.all() == "a on dim 40 a off ");
  // The one in between is about another light: no reason to keep the older one.
  n.put(key(CMD_ONOFF, true, "a"), "a?");
  n.put(key(CMD_ONOFF, true, "b"), "b?");
  n.put(key(CMD_ONOFF, true, "a"), "a??");
  CHECK(n.all() == "b? a?? ");
}

// Pages with one target and the old pair: one waiting command, the newest, whatever it is.
static void testQueueOldPages() {
  Named<6> n;
  n.put(cmdKeyPage(), "tap");
  n.put(cmdKeyPage(), "dim");
  CHECK(n.q.count() == 1);
  CHECK(n.all() == "dim ");
  // A page change drops it, and keeps commands for lights.
  n.put(key(CMD_ONOFF, false, "a"), "a");
  n.put(cmdKeyPage(), "tap");
  n.q.dropPage();
  CHECK(n.all() == "a ");
}

static void testQueueFull() {
  Named<3> n;
  CHECK(n.put(key(CMD_ONOFF, false, "a"), "a"));
  CHECK(n.put(key(CMD_ONOFF, false, "b"), "b"));
  CHECK(n.put(key(CMD_ONOFF, false, "c"), "c"));
  CHECK(!n.put(key(CMD_ONOFF, false, "d"), "d"));  // refused, and nothing else is lost
  CHECK(n.q.count() == 3);
  CHECK(n.put(key(CMD_ONOFF, false, "b"), "b2"));  // a replacement always fits
  CHECK(n.take() == "a");
  CHECK(n.put(key(CMD_ONOFF, false, "d"), "d"));  // the free slot is used again
  CHECK(n.all() == "c b2 d ");
}

static void testExpired() {
  CHECK(!cmdExpired(5000, 5000));
  CHECK(!cmdExpired(5000 + kCmdMaxAgeMs, 5000));
  CHECK(cmdExpired(5000 + kCmdMaxAgeMs + 1, 5000));
  // Posted just before millis() wraps.
  const uint32_t posted = 0xFFFFFF00u;
  CHECK(!cmdExpired(0x10, posted));
  CHECK(!cmdExpired(static_cast<uint32_t>(posted + kCmdMaxAgeMs), posted));
  CHECK(cmdExpired(static_cast<uint32_t>(posted + kCmdMaxAgeMs + 1), posted));
}

// ---------------------------------------------------------------- two_lights.h

static void testPlan() {
  for (int a = 0; a < 2; a++) {
    for (int b = 0; b < 2; b++) {
      const LightNow now[2] = {{true, a != 0}, {true, b != 0}};
      const LightsPlan p = lightsPlan(LIGHTS_TOGGLE, now, 2);
      CHECK(!p.resolve);
      CHECK(p.on == (!a && !b));
      CHECK(lightsPlan(LIGHTS_ON, now, 2).on && !lightsPlan(LIGHTS_ON, now, 2).resolve);
      CHECK(!lightsPlan(LIGHTS_OFF, now, 2).on && !lightsPlan(LIGHTS_OFF, now, 2).resolve);
    }
  }
  const LightNow half[2] = {{true, true}, {false, false}};
  CHECK(lightsPlan(LIGHTS_TOGGLE, half, 2).resolve);
  CHECK(!lightsPlan(LIGHTS_TOGGLE, half, 1).resolve);  // the known one alone
  CHECK(!lightsPlan(LIGHTS_OFF, half, 2).resolve);     // off needs no state
}

struct FakeBridge {
  LightIo get[2] = {LIGHT_OK, LIGHT_OK};
  LightIo put[2] = {LIGHT_OK, LIGHT_OK};
  bool on[2] = {false, false};
  std::string log;
  LightOut out[2];
  bool run(uint8_t n, bool resolve, bool target) {
    log.clear();
    return lightsRun(
        n, resolve, target,
        [this](uint8_t i, bool *v) {
          log += "g" + std::to_string(i);
          *v = on[i];
          return get[i];
        },
        [this](uint8_t i, bool v) {
          log += (v ? "+" : "-") + std::to_string(i);
          if (put[i] == LIGHT_OK) {
            on[i] = v;
          }
          return put[i];
        },
        out);
  }
};

static void testRunToggle() {
  for (int a = 0; a < 2; a++) {
    for (int b = 0; b < 2; b++) {
      FakeBridge f;
      f.on[0] = a != 0;
      f.on[1] = b != 0;
      CHECK(f.run(2, true, false));
      const bool want = !a && !b;
      CHECK(f.log == (want ? "g0g1+0+1" : "g0g1-0-1"));  // both read before the first command
      CHECK(f.out[0].known && f.out[0].on == want);
      CHECK(f.out[1].known && f.out[1].on == want);
    }
  }
  FakeBridge f;
  CHECK(f.run(2, false, true));
  CHECK(f.log == "+0+1");  // both states were known: no read
}

static void testRunGone() {
  FakeBridge f;
  f.get[0] = LIGHT_GONE;
  f.on[0] = true;  // whatever a light that is gone was, it does not count
  CHECK(f.run(2, true, false));
  CHECK(f.log == "g0g1+1");
  CHECK(f.out[0].gone && !f.out[0].known && f.out[1].known && f.out[1].on);
  // Gone only at the command.
  FakeBridge p;
  p.put[1] = LIGHT_GONE;
  CHECK(p.run(2, false, true));
  CHECK(p.out[0].known && !p.out[1].known && p.out[1].gone);
  // Both gone: nothing is sent, the gesture fails.
  FakeBridge g;
  g.get[0] = g.get[1] = LIGHT_GONE;
  CHECK(!g.run(2, true, false));
  CHECK(g.log == "g0g1");
}

static void testRunFail() {
  FakeBridge f;
  f.get[1] = LIGHT_FAIL;
  CHECK(!f.run(2, true, false));
  CHECK(f.log == "g0g1");  // no command: half a toggle would be a guess
  CHECK(!f.out[0].known && !f.out[1].known);
  FakeBridge p;
  p.put[0] = LIGHT_FAIL;
  p.on[0] = p.on[1] = true;
  CHECK(!p.run(2, false, false));  // the gesture fails (red rim)...
  CHECK(p.log == "-0-1");          // ...the other light still gets its command...
  CHECK(!p.out[0].known && !p.out[0].gone);
  CHECK(p.out[1].known && !p.out[1].on);  // ...and keeps its new state
  // The face: only the light that failed goes back.
  CmdTrack<bool> c[2];
  for (uint8_t i = 0; i < 2; i++) {
    c[i].sent(1, false, true, true);
    CHECK(p.out[i].known ? c[i].took(1, p.out[i].on) : c[i].missed(1, p.out[i].gone));
  }
  CHECK(c[0].known && c[0].val);
  CHECK(c[1].known && !c[1].val);
  p.put[1] = LIGHT_FAIL;
  CHECK(!p.run(2, false, false));
}

static void testTrack() {
  CmdTrack<bool> t;
  // off -> on (1) -> off (2): 1 answers first, then 2 fails. The light is on, not "off" from
  // before nor what 2 painted.
  t.sent(1, false, true, false);
  t.sent(2, false, true, true);
  CHECK(!t.took(1, true));
  CHECK(t.missed(2, false));
  CHECK(t.known && t.val);
  // Both fail: back to off.
  t.reset();
  t.sent(1, false, true, false);
  t.sent(2, false, true, true);
  CHECK(!t.missed(1, false));
  CHECK(t.missed(2, false));
  CHECK(t.known && !t.val);
  // The answer of a command from before a reset (a page change) says nothing.
  t.sent(5, true, false, false);
  CHECK(t.unsettled);
  t.reset();
  CHECK(!t.took(5, true));
  // Gone: nothing is known any more.
  t.sent(6, false, true, true);
  CHECK(t.missed(6, true) && !t.known);
}

// The loop, the queue and the hueJob task together, in random order with random failures: what the
// face shows at the end is what the Bridge has, and a refused command paints nothing.
static void testFaceMatchesBridge() {
  struct Job {
    uint32_t gen;
    uint8_t n;
    uint8_t light[2];
    bool resolve, on;
  };
  static const char *kRid[2] = {"a", "b"};
  srand(120);
  int refused = 0;
  for (int round = 0; round < 3000; round++) {
    bool bridge[2] = {rand() % 2 != 0, rand() % 2 != 0};
    bool face[2] = {bridge[0], bridge[1]};
    CmdTrack<bool> cmd[2];
    CmdQueue<3> q;
    Job jobs[3];
    uint32_t gen = 0;
    const auto work = [&]() {
      const int s = q.take();
      if (s < 0) {
        return false;
      }
      const Job j = jobs[s];
      LightOut out[2];
      lightsRun(
          j.n, j.resolve, j.on,
          [&](uint8_t i, bool *v) {
            *v = bridge[j.light[i]];
            return rand() % 8 == 0 ? LIGHT_FAIL : LIGHT_OK;
          },
          [&](uint8_t i, bool v) {
            if (rand() % 6 == 0) {
              return LIGHT_FAIL;
            }
            bridge[j.light[i]] = v;
            return LIGHT_OK;
          },
          out);
      for (uint8_t i = 0; i < j.n; i++) {
        CmdTrack<bool> &c = cmd[j.light[i]];
        if (out[i].known ? c.took(j.gen, out[i].on) : c.missed(j.gen, false)) {
          face[j.light[i]] = c.val;
        }
      }
      return true;
    };
    for (int step = 0; step < 25; step++) {
      if (rand() % 3 == 0) {
        work();
        continue;
      }
      Job j = {};
      j.n = rand() % 3 == 0 ? 2 : 1;
      j.light[0] = j.n == 2 ? 0 : static_cast<uint8_t>(rand() % 2);
      j.light[1] = 1;
      LightNow now[2] = {};
      for (uint8_t i = 0; i < j.n; i++) {
        // Sometimes the state is too old to decide from.
        now[i] = LightNow{!cmd[j.light[i]].unsettled && rand() % 4 != 0, face[j.light[i]]};
      }
      const LightsPlan p = lightsPlan(static_cast<LightsAct>(rand() % 3), now, j.n);
      j.resolve = p.resolve;
      j.on = p.on;
      CmdKey k = cmdKeyLights(CMD_ONOFF, p.resolve);
      for (uint8_t i = 0; i < j.n; i++) {
        cmdKeyAdd(&k, kRid[j.light[i]]);
      }
      const int s = q.put(k);
      if (s < 0) {
        refused++;
        continue;
      }
      j.gen = ++gen;
      jobs[s] = j;
      for (uint8_t i = 0; i < j.n; i++) {
        cmd[j.light[i]].sent(j.gen, p.resolve, true, face[j.light[i]]);
        if (!p.resolve) {
          face[j.light[i]] = p.on;
        }
      }
    }
    while (work()) {
    }
    CHECK(cmd[0].gen == 0 && cmd[1].gen == 0);  // every light got its answer
    CHECK(face[0] == bridge[0] && face[1] == bridge[1]);
  }
  CHECK(refused > 0);  // the small queue did fill up
}

// The Classic ring, two lights: what a light that could not be read means for the level.
static std::string ringPuts(LightIo io0, bool on0, LightIo io1, bool on1, uint8_t n, bool *ok) {
  std::string log;
  LightOut out[2] = {};
  *ok = lightsLevelRun(
      n, 40,
      [&](uint8_t i, bool *on) {
        *on = i ? on1 : on0;
        return i ? io1 : io0;
      },
      [&](uint8_t i, bool turnOn) {
        log += std::to_string(i) + (turnOn ? "+" : "=");
        return LIGHT_OK;
      },
      out);
  return log;
}

static void testRunLevelUnread() {
  bool ok = true;
  // One off, the other one unread: it may be on. Nothing is sent, and the gesture failed.
  CHECK(ringPuts(LIGHT_FAIL, false, LIGHT_OK, false, 2, &ok) == "" && !ok);
  CHECK(ringPuts(LIGHT_OK, false, LIGHT_FAIL, true, 2, &ok) == "" && !ok);
  // One on: it takes the level, and the gesture still failed.
  CHECK(ringPuts(LIGHT_FAIL, false, LIGHT_OK, true, 2, &ok) == "1=" && !ok);
  CHECK(ringPuts(LIGHT_FAIL, false, LIGHT_FAIL, false, 2, &ok) == "" && !ok);
  // Both read, or one gone: as before.
  CHECK(ringPuts(LIGHT_OK, false, LIGHT_OK, false, 2, &ok) == "0+1+" && ok);
  CHECK(ringPuts(LIGHT_OK, true, LIGHT_OK, false, 2, &ok) == "0=" && ok);
  CHECK(ringPuts(LIGHT_GONE, false, LIGHT_OK, false, 2, &ok) == "1+" && ok);
  // One light is not read at all.
  CHECK(ringPuts(LIGHT_FAIL, false, LIGHT_OK, false, 1, &ok) == "0+" && ok);
}

static void testReadRules() {
  int v = -1;
  CHECK(!lightLevelRead(false, 0, &v) && v == -1);  // off and 0: no level to come back at
  CHECK(lightLevelRead(false, 35, &v) && v == 35);
  CHECK(lightLevelRead(true, 0, &v) && v == 1);
  CHECK(lightLevelRead(true, 100, &v) && v == 100);
  // An outage: neither light answered. A 404 is an answer.
  LightOut o[2] = {};
  CHECK(lightsNoneAnswered(o, 2) && lightsNoneAnswered(o, 1));
  o[1].gone = true;
  CHECK(!lightsNoneAnswered(o, 2) && lightsNoneAnswered(o, 1));
  o[1] = LightOut{};
  o[0].known = true;
  CHECK(!lightsNoneAnswered(o, 2));
}

int main() {
  testSideAt();
  testDoubleSameSide();
  testSingleAfterWindow();
  testCrossFar();
  testCrossNear();
  testSecondMoves();
  testNoDoubleRecipe();
  testOldPageAnywhere();
  testQueueBothSides();
  testQueueSameLight();
  testQueueWhileOneRuns();
  testQueueDoubleTap();
  testQueueKinds();
  testQueueKeepsAcrossRelative();
  testQueueOldPages();
  testQueueFull();
  testExpired();
  testPlan();
  testRunToggle();
  testRunGone();
  testRunFail();
  testRunLevelUnread();
  testReadRules();
  testTrack();
  testFaceMatchesBridge();
  if (gFailures) {
    fprintf(stderr, "%d of %d checks failed\n", gFailures, gChecks);
    return 1;
  }
  printf("two-light tests: %d checks passed\n", gChecks);
  return 0;
}
