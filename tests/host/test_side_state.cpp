// Host tests for the state of each light on a page with sides (side_state.h, TIN-1969): commands and
// their answers, reads, the page memory, the ring's level. The loop, the queue (cmd_queue.h) and the
// Bridge side (two_lights.h) are put together as ui.h and hue_job.h do. No board: see run.sh.

#include <stdio.h>
#include <stdlib.h>
#include <string>

#include "cmd_queue.h"
#include "side_state.h"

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

static const uint32_t kFresh = 5000;

// A page with two lights and its Bridge. Commands wait in the real queue until work().
struct Rig {
  struct Lamp {
    bool on;
    int bri;
    LightIo get, put;
  };
  struct Job {
    uint32_t gen;
    SideCmd cmd;
    uint8_t n;
    uint8_t light[2];
    bool resolve, on, ok;
    int pct;
  };
  Lamp lamp[2] = {{true, 80, LIGHT_OK, LIGHT_OK}, {true, 30, LIGHT_OK, LIGHT_OK}};
  SideLight s[2];
  CmdQueue<6> q;
  Job jobs[6];
  uint32_t gen = 0;
  uint32_t now = 1000;
  std::string log;  // what the Bridge was asked: g0 = GET left, 1+ = right on, 040 = left to 40...
  SideAnswer ans[2];
  bool ok = false;
  bool sceneOk = true;
  int refused = 0;

  Rig() {
    s[0].dims = s[1].dims = true;
  }

  LightIo getLamp(uint8_t l, bool *on) {
    log += "g" + std::to_string(l) + " ";
    *on = lamp[l].on;
    return lamp[l].get;
  }

  void read() {
    now += 10;
    for (uint8_t i = 0; i < 2; i++) {
      sideForgetCmds(&s[i]);
      LightOut o = {};
      o.known = getLamp(i, &o.on) == LIGHT_OK;
      o.gone = lamp[i].get == LIGHT_GONE;
      o.haveLevel = o.known;
      o.level = lamp[i].bri;
      sideRead(&s[i], o, now);
    }
  }

  bool post(Job j) {
    CmdKey k = cmdKeyLights(j.cmd == SIDE_CMD_ONOFF ? CMD_ONOFF : (j.cmd == SIDE_CMD_LEVEL ? CMD_LEVEL : CMD_SCENE),
                            j.resolve || (j.cmd == SIDE_CMD_LEVEL && j.n > 1));
    for (uint8_t i = 0; i < j.n; i++) {
      cmdKeyAdd(&k, j.light[i] ? "b" : "a");
    }
    const int slot = q.put(k);
    if (slot < 0) {
      refused++;
      return false;
    }
    j.gen = ++gen;
    jobs[slot] = j;
    now += 10;
    return true;
  }

  // first / n: 0,1 left; 1,1 right; 0,2 both.
  void onoff(LightsAct act, uint8_t first, uint8_t n) {
    LightNow st[2] = {};
    Job j = {};
    j.n = n;
    for (uint8_t i = 0; i < n; i++) {
      j.light[i] = static_cast<uint8_t>(first + i);
      st[i] = sideNow(s[first + i], now, kFresh);
    }
    const LightsPlan p = lightsPlan(act, st, n);
    j.cmd = SIDE_CMD_ONOFF;
    j.resolve = p.resolve;
    j.on = p.on;
    if (post(j)) {
      for (uint8_t i = 0; i < n; i++) {
        sideSentOn(&s[first + i], gen, !p.resolve, p.on, now);
      }
    }
  }

  void level(uint8_t side, int pct) {
    Job j = {};
    j.cmd = SIDE_CMD_LEVEL;
    j.n = 1;
    j.light[0] = side;
    j.pct = pct;
    if (post(j)) {
      sideSentLevel(&s[side], gen, pct, now);
    }
  }

  void ring(int pct) {
    Job j = {};
    j.cmd = SIDE_CMD_LEVEL;
    j.pct = pct;
    for (uint8_t i = 0; i < 2; i++) {
      if (s[i].dims) {
        j.light[j.n++] = i;
      }
    }
    if (post(j)) {
      sidesSentRing(s, gen, pct, now, kFresh);
    }
  }

  void scene() {
    Job j = {};
    j.cmd = SIDE_CMD_SCENE;
    j.n = 2;
    j.light[1] = 1;
    if (post(j)) {
      sideSentScene(&s[0], gen, now);
      sideSentScene(&s[1], gen, now);
    }
  }

  bool work() {
    const int slot = q.take();
    if (slot < 0) {
      return false;
    }
    const Job j = jobs[slot];
    LightOut out[2] = {};
    const auto get = [&](uint8_t i, bool *on) { return getLamp(j.light[i], on); };
    if (j.cmd == SIDE_CMD_SCENE) {
      ok = sceneOk;
      if (ok) {
        lamp[0].on = true;
        lamp[0].bri = 11;
        lamp[1].on = false;
        lamp[1].bri = 22;
      }
    } else if (j.cmd == SIDE_CMD_LEVEL) {
      ok = lightsLevelRun(
          j.n, j.pct, get,
          [&](uint8_t i, bool turnOn) {
            Lamp &l = lamp[j.light[i]];
            log += std::to_string(j.light[i]) + (turnOn ? "+" : "=") + std::to_string(j.pct) + " ";
            if (l.put == LIGHT_OK) {
              l.bri = j.pct;
              l.on = l.on || turnOn;
            }
            return l.put;
          },
          out);
    } else {
      ok = lightsRun(
          j.n, j.resolve, j.on, get,
          [&](uint8_t i, bool on) {
            Lamp &l = lamp[j.light[i]];
            log += std::to_string(j.light[i]) + (on ? "on " : "off ");
            if (l.put == LIGHT_OK) {
              l.on = on;
            }
            return l.put;
          },
          out);
    }
    now += 10;
    ans[0] = ans[1] = SideAnswer{false, false, false};
    for (uint8_t i = 0; i < j.n; i++) {
      ans[j.light[i]] = sideAnswer(&s[j.light[i]], j.gen, j.cmd, ok, out[i], now);
    }
    return true;
  }

  SideView v(uint8_t i) const { return sideView(s[i]); }
  bool shows(uint8_t i, bool on, int level, int last, bool confirmed) const {
    const SideView x = v(i);
    return x.on == on && x.level == level && x.last == last && x.confirmed == confirmed;
  }
};

static void testStart() {
  Rig r;
  CHECK(!r.v(0).confirmed && r.v(0).blank && !r.v(0).on && !r.v(0).lastKnown);
  r.read();
  CHECK(r.log == "g0 g1 ");  // one read per light, as before
  CHECK(r.shows(0, true, 80, 80, true));
  CHECK(r.shows(1, true, 30, 30, true));
  // An off light has no level, but keeps the one it comes back at.
  r.lamp[1].on = false;
  r.read();
  CHECK(r.shows(1, false, 0, 30, true));
}

static void testOneAnswers() {
  Rig r;
  r.lamp[0].get = LIGHT_FAIL;
  r.read();
  CHECK(!r.v(0).confirmed);
  CHECK(r.shows(1, true, 30, 30, true));
  // Later it is the other way round: the one that stops answering keeps what it had.
  r.lamp[0].get = LIGHT_OK;
  r.lamp[1].get = LIGHT_FAIL;
  r.lamp[1].bri = 99;
  r.read();
  CHECK(r.shows(0, true, 80, 80, true));
  CHECK(r.shows(1, true, 30, 30, true));
}

static void testGone() {
  Rig r;
  r.lamp[0].get = r.lamp[0].put = LIGHT_GONE;
  r.read();
  CHECK(r.v(0).gone && !r.v(0).on && r.v(0).confirmed);  // nothing to wait for
  CHECK(r.shows(1, true, 30, 30, true));
  r.onoff(LIGHTS_OFF, 0, 2);
  r.work();
  CHECK(r.ok);  // skipped, no red rim
  CHECK(r.shows(1, false, 0, 30, true));
  CHECK(r.v(0).gone && !r.v(0).on);
  r.log.clear();
  r.ring(50);
  r.work();
  CHECK(r.ok && r.shows(1, true, 50, 50, true) && !r.v(0).on);
  CHECK(r.log == "g0 g1 1+50 ");  // nothing is sent to the light that is gone
  // A level for a light that is gone: nothing took it.
  r.level(0, 40);
  r.work();
  CHECK(!r.ok && r.ans[0].back && r.v(0).gone && !r.v(0).on);
  CHECK(r.shows(1, true, 50, 50, true));
  // It comes back.
  r.lamp[0].get = LIGHT_OK;
  r.read();
  CHECK(!r.v(0).gone && r.shows(0, true, 80, 80, true));
}

static void testOneFails() {
  Rig r;
  r.read();
  r.lamp[0].put = LIGHT_FAIL;
  r.onoff(LIGHTS_OFF, 0, 2);
  CHECK(!r.v(0).on && !r.v(1).on);  // painted at the gesture
  r.work();
  CHECK(!r.ok && r.ans[0].back && !r.ans[1].back);
  CHECK(r.shows(0, true, 80, 80, true));  // only this one goes back, level included
  CHECK(r.shows(1, false, 0, 30, true));
  // The ring, with one light failing.
  r.lamp[0].put = LIGHT_OK;
  r.lamp[1].put = LIGHT_FAIL;
  r.lamp[1].on = true;
  r.read();
  r.ring(60);
  CHECK(r.shows(0, true, 60, 60, true) && r.shows(1, true, 60, 60, true));
  r.work();
  CHECK(!r.ok && !r.ans[0].back && r.ans[1].back);
  CHECK(r.shows(0, true, 60, 60, true));
  CHECK(r.shows(1, true, 30, 30, true));
  // One light's level, from off: back to off, and to its own last level.
  r.lamp[1].on = false;
  r.read();
  r.level(1, 90);
  CHECK(r.shows(1, true, 90, 90, true));
  r.work();
  CHECK(!r.ok && r.shows(1, false, 0, 30, true));
  CHECK(r.shows(0, true, 60, 60, true));
}

static void testLevelOneLight() {
  Rig r;
  r.read();
  r.log.clear();
  r.level(1, 55);
  CHECK(r.shows(0, true, 80, 80, true));
  r.work();
  CHECK(r.log == "1+55 ");  // one command, for this light, and no read
  CHECK(r.ok && r.ans[1].changed);
  CHECK(r.shows(1, true, 55, 55, true) && r.shows(0, true, 80, 80, true));
  // The same level again, just now: not sent. Older, or after an off: sent.
  CHECK(sideLevelSame(r.s[1], 55, r.now, kFresh));
  CHECK(!sideLevelSame(r.s[1], 56, r.now, kFresh));
  CHECK(!sideLevelSame(r.s[1], 55, r.now + kFresh, kFresh));
  r.onoff(LIGHTS_OFF, 1, 1);  // the off zone
  CHECK(!sideLevelSame(r.s[1], 55, r.now, kFresh));
  r.work();
  CHECK(r.shows(1, false, 0, 55, true));
  r.level(1, 20);  // from off: turns it on
  r.work();
  CHECK(r.lamp[1].on && r.lamp[1].bri == 20 && r.shows(1, true, 20, 20, true));
  CHECK(r.lamp[0].on && r.lamp[0].bri == 80);
}

// Both sides, and two levels for one: each light keeps its newest.
static void testLevelsQueued() {
  Rig r;
  r.read();
  r.log.clear();
  r.level(0, 10);
  r.level(1, 70);
  r.level(0, 25);
  while (r.work()) {
  }
  CHECK(r.log == "1+70 0+25 ");
  CHECK(r.shows(0, true, 25, 25, true) && r.shows(1, true, 70, 70, true));
  // A level that fails behind an off that worked: off, at the level from before.
  r.onoff(LIGHTS_OFF, 0, 1);
  r.level(0, 90);
  r.work();
  CHECK(r.shows(0, true, 90, 90, true));  // the newer one is still on its way
  r.lamp[0].put = LIGHT_FAIL;
  r.work();
  CHECK(r.shows(0, false, 0, 25, true));
}

// A drag to the off zone (ui.h uiSideLevelPut) is only skipped for a light known to be off now.
static void testOffSame() {
  levelMemClear();
  Rig r;
  r.lamp[0].on = false;
  r.read();
  CHECK(sideOffSame(r.s[0], r.now, kFresh) && !sideOffSame(r.s[1], r.now, kFresh));
  CHECK(!sideOffSame(r.s[0], r.now + kFresh, kFresh));  // an old read: someone may have turned it on
  // An off from memory, or one still on its way: the face shows off, and it is sent.
  LevelMem *m = levelMemSlot("p1");
  sideRemember(m, 0, r.s[0]);
  sideRemember(m, 1, r.s[1]);
  Rig k;
  sidesRecall(levelMemFind("p1"), k.s, k.now);
  CHECK(!k.v(0).on && !k.v(0).confirmed && !sideOffSame(k.s[0], k.now, kFresh));
  r.onoff(LIGHTS_OFF, 1, 1);
  CHECK(!r.v(1).on && !sideOffSame(r.s[1], r.now, kFresh));
  r.work();
  CHECK(sideOffSame(r.s[1], r.now, kFresh));
}

static void testMemory() {
  levelMemClear();
  Rig r;
  r.read();
  LevelMem *m = levelMemSlot("p1");
  sideRemember(m, 0, r.s[0]);
  sideRemember(m, 1, r.s[1]);
  // Another page of the same switch, and back.
  sidesRecall(levelMemFind("p2"), r.s, r.now);
  CHECK(r.v(0).blank && r.v(1).blank && !r.v(0).lastKnown && !r.v(1).lastKnown);
  sidesRecall(levelMemFind("p1"), r.s, r.now);
  CHECK(r.s[0].dims && r.s[1].dims);
  // Both as last read; each waits for its own read, like every page after a swipe (TIN-1874).
  CHECK(r.shows(0, true, 80, 80, false) && !r.v(0).blank);
  CHECK(r.shows(1, true, 30, 30, false) && !r.v(1).blank);
  CHECK(!sideNow(r.s[0], r.now, kFresh).usable);  // a toggle reads first
  r.lamp[1].get = LIGHT_FAIL;
  r.read();
  CHECK(r.v(0).confirmed && !r.v(1).confirmed);
  CHECK(r.shows(1, true, 30, 30, false));

  // A light never read stays blank next to one that was.
  levelMemClear();
  Rig h;
  h.lamp[0].get = LIGHT_FAIL;
  h.read();
  sideRemember(levelMemSlot("p1"), 1, h.s[1]);
  sidesRecall(levelMemFind("p1"), h.s, h.now);
  CHECK(h.v(0).blank && !h.v(0).lastKnown);
  CHECK(h.shows(1, true, 30, 30, false) && !h.v(1).blank);

  // One on, one off: both levels. Both off: never a false "Off", the levels stay.
  levelMemClear();
  Rig o;
  o.lamp[0].on = false;
  o.read();
  m = levelMemSlot("p1");
  sideRemember(m, 0, o.s[0]);
  sideRemember(m, 1, o.s[1]);
  sidesRecall(m, o.s, o.now);
  CHECK(o.shows(0, false, 0, 80, false) && o.s[0].known);
  CHECK(o.shows(1, true, 30, 30, false));
  o.lamp[1].on = false;
  o.read();
  sideRemember(m, 0, o.s[0]);
  sideRemember(m, 1, o.s[1]);
  sidesRecall(m, o.s, o.now);
  CHECK(!o.s[0].known && !o.s[1].known && o.v(0).blank && o.v(1).blank);
  CHECK(o.v(0).last == 80 && o.v(1).last == 30);
}

static void testRing() {
  Rig r;
  RingShow g = sidesRing(r.s);
  CHECK(!g.known && g.conf == SIDE_BLANK);
  r.read();
  // They differ: the left one's while it is on, else the right one's; both off: the left one's.
  g = sidesRing(r.s);
  CHECK(g.known && g.pct == 80 && g.conf == SIDE_CONFIRMED);
  r.onoff(LIGHTS_OFF, 0, 1);
  CHECK(sidesRing(r.s).pct == 30);
  r.onoff(LIGHTS_OFF, 1, 1);
  CHECK(sidesRing(r.s).pct == 80);
  while (r.work()) {
  }
  r.onoff(LIGHTS_ON, 0, 2);
  while (r.work()) {
  }
  r.read();
  // A drag: both lights at its level.
  r.log.clear();
  r.ring(45);
  r.work();
  CHECK(r.log == "g0 g1 0=45 1=45 ");
  CHECK(r.shows(0, true, 45, 45, true) && r.shows(1, true, 45, 45, true));
  // Only one on: the other one stays off, at its own level.
  r.lamp[0].on = false;
  r.lamp[0].bri = 80;
  r.read();
  r.log.clear();
  r.ring(15);
  CHECK(r.shows(0, false, 0, 80, true) && r.shows(1, true, 15, 15, true));
  r.work();
  CHECK(r.ok && !r.ans[0].back);
  CHECK(r.log == "g0 g1 1=15 ");
  CHECK(r.shows(0, false, 0, 80, true) && r.shows(1, true, 15, 15, true));
  // None on: both turn on at it.
  r.lamp[1].on = false;
  r.read();
  r.ring(66);
  CHECK(r.v(0).level == 66 && r.v(1).level == 66);
  r.work();
  CHECK(r.lamp[0].on && r.lamp[1].on && r.shows(0, true, 66, 66, true) && r.shows(1, true, 66, 66, true));
  // The face thought both were on, the Bridge knows better: that light goes back to its own level.
  r.lamp[0].bri = 80;
  r.read();
  r.lamp[0].on = false;
  r.ring(20);
  r.work();
  CHECK(r.ok && r.shows(0, false, 0, 80, true) && r.shows(1, true, 20, 20, true));
  // One light does not answer: the ring shows the other one, confirmed.
  Rig h;
  h.lamp[0].get = LIGHT_FAIL;
  h.read();
  g = sidesRing(h.s);
  CHECK(g.known && g.pct == 30 && g.conf == SIDE_CONFIRMED);
  // Nor does the ring show, or dim, a light that is not in the dimmer set.
  Rig n;
  n.s[0].dims = false;
  n.read();
  CHECK(sidesRing(n.s).pct == 30);
  CHECK(n.v(0).level == 100);
  n.log.clear();
  n.ring(50);
  n.work();
  CHECK(n.log == "1+50 " && n.lamp[0].bri == 80);
}

static void testRingReadFails() {
  Rig r;
  r.read();
  r.lamp[0].get = LIGHT_FAIL;
  r.ring(40);
  r.work();
  CHECK(!r.ok && r.ans[0].back);  // red, and the right one keeps its new level
  CHECK(r.shows(0, true, 80, 80, true) && r.shows(1, true, 40, 40, true));
}

static void testScene() {
  Rig r;
  r.read();
  r.scene();
  CHECK(!r.v(0).confirmed && !r.v(1).confirmed && r.v(0).blank && r.v(1).blank);
  r.work();
  CHECK(!r.v(0).confirmed && !r.v(1).confirmed);  // the answer says nothing of the levels
  CHECK(!sideNow(r.s[0], r.now, kFresh).usable);
  r.read();
  CHECK(r.shows(0, true, 11, 11, true) && r.shows(1, false, 0, 22, true));
  // It fails: both as before.
  r.sceneOk = false;
  r.scene();
  r.work();
  CHECK(r.ans[0].back && r.ans[1].back);
  CHECK(r.shows(0, true, 11, 11, true) && r.shows(1, false, 0, 22, true));
  // One light dimmed while the scene is on its way: only the other one still waits.
  r.sceneOk = true;
  r.scene();
  r.level(0, 77);
  CHECK(r.v(0).confirmed && !r.v(1).confirmed);
  r.work();
  CHECK(r.shows(0, true, 77, 77, true) && r.v(1).blank);
  r.work();
  CHECK(r.ans[0].changed && !r.ans[1].newest);  // the scene name goes
  CHECK(r.shows(0, true, 77, 77, true) && r.v(1).blank);
}

static void testTurnOnOwnLevel() {
  Rig r;
  r.read();
  r.log.clear();
  r.onoff(LIGHTS_TOGGLE, 0, 2);  // both on: both off
  r.work();
  CHECK(r.shows(0, false, 0, 80, true) && r.shows(1, false, 0, 30, true));
  r.onoff(LIGHTS_TOGGLE, 0, 2);
  // Each at its own level, not confirmed until the read.
  CHECK(r.shows(0, true, 80, 80, false) && r.shows(1, true, 30, 30, false));
  r.work();
  CHECK(r.log == "0off 1off 0on 1on ");  // no level is sent
  CHECK(r.shows(0, true, 80, 80, false) && r.shows(1, true, 30, 30, false));
  r.read();
  CHECK(r.v(0).confirmed && r.v(1).confirmed);
  // Turn on with one already on: that one has nothing to wait for, and did not change.
  r.lamp[1].on = false;
  r.read();
  r.onoff(LIGHTS_ON, 0, 2);
  CHECK(r.shows(0, true, 80, 80, true) && r.shows(1, true, 30, 30, false));
  r.work();
  CHECK(r.shows(0, true, 80, 80, true) && r.shows(1, true, 30, 30, false));
  CHECK(!r.ans[0].changed && r.ans[1].changed);
  // An old state: the task reads first, and nothing is painted.
  r.read();
  r.now += kFresh;
  r.lamp[0].on = false;
  r.onoff(LIGHTS_TOGGLE, 0, 1);
  CHECK(r.v(0).on);
  r.work();
  CHECK(r.shows(0, true, 80, 80, true));
  // One light has no dimmer: on or off is all there is to confirm.
  r.s[1].dims = false;
  r.onoff(LIGHTS_OFF, 1, 1);
  r.onoff(LIGHTS_ON, 1, 1);
  CHECK(r.v(1).confirmed && r.v(1).level == 100);
}

static void testSince() {
  Rig r;
  r.read();
  const uint32_t t = r.v(0).sinceMs;
  r.read();
  CHECK(r.v(0).sinceMs == t);  // still confirmed: the motion clock does not restart
  r.scene();
  const uint32_t u = r.v(1).sinceMs;
  CHECK(u == r.now);
  r.work();
  r.scene();
  CHECK(r.v(1).sinceMs == u);
}

// Random commands, answers and failures. At the end each light shows what the Bridge has, or says it
// is not confirmed; the read then confirms both.
static void testRandom() {
  srand(1969);
  int unconfirmed = 0;
  int refused = 0;
  for (int round = 0; round < 4000; round++) {
    Rig r;
    r.lamp[0].on = rand() % 2 != 0;
    r.lamp[1].on = rand() % 2 != 0;
    r.read();
    for (int step = 0; step < 25; step++) {
      for (uint8_t i = 0; i < 2; i++) {
        r.lamp[i].get = rand() % 8 == 0 ? LIGHT_FAIL : LIGHT_OK;
        r.lamp[i].put = rand() % 6 == 0 ? LIGHT_FAIL : LIGHT_OK;
      }
      r.sceneOk = rand() % 4 != 0;
      r.now += rand() % 5 == 0 ? kFresh : 0;
      const uint8_t side = static_cast<uint8_t>(rand() % 2);
      switch (rand() % 8) {
        case 0:
        case 1:
          r.onoff(LIGHTS_TOGGLE, side, 1);
          break;
        case 2:
          r.onoff(static_cast<LightsAct>(rand() % 3), 0, 2);
          break;
        case 3:
          r.level(side, 1 + rand() % 100);
          break;
        case 4:
          r.ring(1 + rand() % 100);
          break;
        case 5:
          r.scene();
          break;
        default:
          r.work();
      }
    }
    while (r.work()) {
    }
    refused += r.refused;
    for (uint8_t i = 0; i < 2; i++) {
      CHECK(!sideBusy(r.s[i]));
      const SideView v = r.v(i);
      if (v.confirmed) {
        CHECK(v.on == r.lamp[i].on);
        CHECK(!v.on || v.level == r.lamp[i].bri);
      } else {
        unconfirmed++;
      }
      r.lamp[i].get = LIGHT_OK;
    }
    r.read();
    for (uint8_t i = 0; i < 2; i++) {
      CHECK(r.v(i).confirmed && r.v(i).on == r.lamp[i].on && r.v(i).last == r.lamp[i].bri);
    }
  }
  CHECK(unconfirmed > 0 && refused > 0);
}

int main() {
  testStart();
  testOneAnswers();
  testGone();
  testOneFails();
  testLevelOneLight();
  testLevelsQueued();
  testOffSame();
  testMemory();
  testRing();
  testRingReadFails();
  testScene();
  testTurnOnOwnLevel();
  testSince();
  testRandom();
  if (gFailures) {
    fprintf(stderr, "test_side_state: %d of %d checks failed\n", gFailures, gChecks);
    return 1;
  }
  printf("side state tests: %d checks passed\n", gChecks);
  return 0;
}
