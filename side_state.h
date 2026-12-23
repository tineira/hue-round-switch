#pragma once

#include <stdint.h>
#include <string.h>

#include "two_lights.h"
#include "unconfirmed.h"

// What the switch knows of each light of a page with sides (console issue #120, TIN-1969): on/off,
// the last level, and whether the Bridge has confirmed it, for the left light and the right one on
// their own. Pure: no Arduino or hardware headers, so the host tests include it
// (tests/host/test_side_state.cpp).
//
// Everything here belongs to the loop (ui.h keeps gSide[2]). The hueJob task never sees it: a
// command goes out as a HueJob, and the answer comes back by value as one LightOut per light.
//
// The state changes only through sideSent... (a command was queued), sideAnswer (its answer),
// sideRead (a read) and sidesRecall (a page change). A drag that has not been let go changes nothing
// here. sideView is what the faces read.

enum SideConf : uint8_t {
  SIDE_CONFIRMED = 0,  // nothing to wait for
  SIDE_KEPT,           // a value to show, not confirmed: remembered, or the level before it was turned on
  SIDE_BLANK,          // no level to show: never read, a remembered off, a scene
};

struct SideLight {
  bool dims = false;  // the light is in the page's dimmer set (found by rid)
  bool gone = false;  // the Bridge answered 404
  bool known = false;
  bool on = false;
  bool levelKnown = false;
  int level = 0;  // 1-100: the level it has while on, and comes back at after an off
  SideConf conf = SIDE_BLANK;
  uint32_t confMs = 0;   // when it went from confirmed to not confirmed, or back
  uint32_t stateMs = 0;  // when on/off was last read or set; 0: too old for a toggle to decide from
  // Commands on their way. Both keep the last value the Bridge confirmed; confBack goes with them.
  CmdTrack<bool> onCmd;
  CmdTrack<int> levelCmd;
  SideConf confBack = SIDE_BLANK;
};

// One side, for the faces. level: 1-100 while on (100 for a light without a dimmer), 0 while off or
// when there is no level to show (blank). last: the level an off light comes back at.
struct SideView {
  bool on;
  int level;
  bool lastKnown;
  int last;
  bool confirmed;
  bool blank;  // not confirmed, and no level to show
  bool gone;
  uint32_t sinceMs;  // confirmed / not confirmed since
};

inline SideView sideView(const SideLight &s) {
  SideView v;
  v.on = s.known && s.on;
  v.lastKnown = s.levelKnown;
  v.last = s.levelKnown ? s.level : 0;
  v.confirmed = s.conf == SIDE_CONFIRMED;
  v.blank = s.conf == SIDE_BLANK;
  v.gone = s.gone;
  v.sinceMs = s.confMs;
  v.level = !v.on || v.blank ? 0 : (s.dims && s.levelKnown ? s.level : 100);
  return v;
}

inline bool sideBusy(const SideLight &s) { return s.onCmd.gen != 0 || s.levelCmd.gen != 0; }

inline void sideConfSet(SideLight *s, SideConf c, uint32_t now) {
  if ((s->conf == SIDE_CONFIRMED) != (c == SIDE_CONFIRMED)) {
    s->confMs = now;
  }
  s->conf = c;
}

// What a toggle may decide from: a command still on its way has its result on the face, else the
// last read must be recent.
inline LightNow sideNow(const SideLight &s, uint32_t now, uint32_t freshMs) {
  const bool fresh = s.onCmd.gen != 0 ? !s.onCmd.unsettled : (s.stateMs != 0 && now - s.stateMs < freshMs);
  return LightNow{s.known && fresh, s.known && s.on};
}

// The level this light already has, confirmed and recent: sending it again changes nothing.
inline bool sideLevelSame(const SideLight &s, int pct, uint32_t now, uint32_t freshMs) {
  return !sideBusy(s) && s.conf == SIDE_CONFIRMED && s.known && s.on && s.levelKnown && s.level == pct &&
         s.stateMs != 0 && now - s.stateMs < freshMs;
}

// This light is off, confirmed and recent: turning it off again changes nothing. A face that says off
// from memory, or from an old read, is no reason to skip an off.
inline bool sideOffSame(const SideLight &s, uint32_t now, uint32_t freshMs) {
  return !sideBusy(s) && s.conf == SIDE_CONFIRMED && s.known && !s.on && s.stateMs != 0 && now - s.stateMs < freshMs;
}

// ---------------------------------------------------------------- a command was queued

inline void sideSending(SideLight *s) {
  if (!sideBusy(*s)) {
    s->confBack = s->conf;
  }
}

// A light that was just turned on comes back at its last level, which only a read confirms.
inline SideConf sideConfTurnedOn(bool dims, bool levelKnown) {
  return !dims ? SIDE_CONFIRMED : (levelKnown ? SIDE_KEPT : SIDE_BLANK);
}

// On or off. haveOn false: the task reads first, and the face waits for the answer. The last level
// stays. A light that was on already is as confirmed as it was.
inline void sideSentOn(SideLight *s, uint32_t gen, bool haveOn, bool on, uint32_t now) {
  sideSending(s);
  const bool wasOn = s->known && s->on;
  s->onCmd.sent(gen, !haveOn, s->known, s->on);
  if (!haveOn) {
    return;
  }
  s->known = true;
  s->on = on;
  s->stateMs = now;
  if (!on) {
    sideConfSet(s, SIDE_CONFIRMED, now);
  } else if (!wasOn) {
    sideConfSet(s, sideConfTurnedOn(s->dims, s->levelKnown), now);
  }
}

inline void sidePaintLevel(SideLight *s, int pct, uint32_t now) {
  s->known = true;
  s->on = true;
  s->levelKnown = true;
  s->level = pct;
  sideConfSet(s, SIDE_CONFIRMED, now);  // the finger set it
}

// A level for this light alone: it is on at pct, whatever it was.
inline void sideSentLevel(SideLight *s, uint32_t gen, int pct, uint32_t now) {
  sideSending(s);
  s->onCmd.sent(gen, false, s->known, s->on);
  s->levelCmd.sent(gen, false, s->levelKnown, s->level);
  sidePaintLevel(s, pct, now);
  s->stateMs = now;
}

// The ring lights the lights of the dimmer set that are on, or all of them when none is.
inline bool sideRingTakes(const SideLight *s, uint8_t i) {
  const bool l = s[0].dims && s[0].known && s[0].on;
  const bool r = s[1].dims && s[1].known && s[1].on;
  return s[i].dims && (l || r ? (i ? r : l) : true);
}

// The ring's level for both lights. One that is off next to one that is on keeps its own level, as
// always. If a state is too old the task's read decides, so a toggle cannot count on the paint.
inline void sidesSentRing(SideLight *s, uint32_t gen, int pct, uint32_t now, uint32_t freshMs) {
  bool settled = true;
  bool takes[2];
  for (uint8_t i = 0; i < 2; i++) {
    settled = settled && (!s[i].dims || sideNow(s[i], now, freshMs).usable);
    takes[i] = sideRingTakes(s, i);
  }
  for (uint8_t i = 0; i < 2; i++) {
    if (!s[i].dims) {
      continue;
    }
    sideSending(&s[i]);
    s[i].onCmd.sent(gen, !settled, s[i].known, s[i].on);
    s[i].levelCmd.sent(gen, false, s[i].levelKnown, s[i].level);
    if (takes[i]) {
      sidePaintLevel(&s[i], pct, now);
    }
  }
}

// A scene: the light may be on or off at any level until it is read.
inline void sideSentScene(SideLight *s, uint32_t gen, uint32_t now) {
  sideSending(s);
  s->onCmd.sent(gen, true, s->known, s->on);
  s->levelCmd.sent(gen, true, s->levelKnown, s->level);
  s->known = true;
  s->on = true;
  s->levelKnown = false;
  s->stateMs = 0;
  sideConfSet(s, SIDE_BLANK, now);
}

// ---------------------------------------------------------------- its answer

enum SideCmd : uint8_t { SIDE_CMD_ONOFF = 0, SIDE_CMD_LEVEL, SIDE_CMD_SCENE };

struct SideAnswer {
  bool newest;   // no newer command for this light waits: the face shows the answer
  bool back;     // it did not take the command: the face went back to the last confirmed value
  bool changed;  // the command changed the light (its scene is over)
};

// Command gen answered: o is what this light did, ok the whole command (a scene has no LightOut).
// Only this light changes. A light that is gone has nothing left to confirm.
inline SideAnswer sideAnswer(SideLight *s, uint32_t gen, SideCmd cmd, bool ok, const LightOut &o, uint32_t now) {
  SideAnswer a = {false, false, false};
  if (!sideBusy(*s)) {
    return a;
  }
  const bool wasKnown = s->onCmd.gen != 0 ? s->onCmd.known : s->known;
  const bool wasOn = wasKnown && (s->onCmd.gen != 0 ? s->onCmd.val : s->on);
  bool newOn = false;
  bool newLevel = false;
  bool took = false;
  if (cmd == SIDE_CMD_SCENE) {
    took = ok;
    newOn = ok ? s->onCmd.took(gen, true) : s->onCmd.missed(gen, false);
    newLevel = s->levelCmd.missed(gen, ok);
    if (ok) {
      s->confBack = SIDE_BLANK;
    }
  } else {
    took = o.known;
    newOn = took ? s->onCmd.took(gen, o.on) : s->onCmd.missed(gen, o.gone);
    if (cmd == SIDE_CMD_LEVEL) {
      newLevel = o.haveLevel ? s->levelCmd.took(gen, o.level) : s->levelCmd.missed(gen, false);
    }
    const bool levelKnown = s->levelCmd.gen != 0 || newLevel ? s->levelCmd.known : s->levelKnown;
    if (o.gone || o.haveLevel || (took && !o.on)) {
      s->confBack = SIDE_CONFIRMED;
    } else if (took && !wasOn) {
      s->confBack = sideConfTurnedOn(s->dims, levelKnown);
    }
    a.changed = took && (o.haveLevel || !wasKnown || wasOn != o.on);
  }
  if (newOn) {
    s->known = s->onCmd.known;
    s->on = s->onCmd.known && s->onCmd.val;
    s->gone = o.gone;
    s->stateMs = took && cmd != SIDE_CMD_SCENE ? now : 0;  // 0: the next toggle reads first
  }
  if (newLevel) {
    s->levelKnown = s->levelCmd.known;
    s->level = s->levelCmd.val;
  }
  if (!sideBusy(*s)) {
    sideConfSet(s, s->confBack, now);
  } else if (newLevel && s->on && s->dims && !s->levelKnown) {
    sideConfSet(s, SIDE_BLANK, now);  // turned on since, at a level that turned out unknown
  }
  a.newest = newOn || newLevel;
  a.back = (newOn && !took) || (newLevel && cmd == SIDE_CMD_LEVEL && !o.haveLevel && took && o.on);
  return a;
}

// ---------------------------------------------------------------- a read

inline void sideForgetCmds(SideLight *s) {
  s->onCmd.reset();
  s->levelCmd.reset();
}

// What a read of the page says of this light. True: it answered. A light that did not answer stays as
// it was, and says nothing about the other one.
inline bool sideRead(SideLight *s, const LightOut &o, uint32_t now) {
  if (o.gone) {
    s->gone = true;
    s->known = false;
    s->on = false;
    s->levelKnown = false;
    s->stateMs = 0;
    sideConfSet(s, SIDE_CONFIRMED, now);
    return true;
  }
  if (!o.known) {
    return false;
  }
  s->gone = false;
  s->known = true;
  s->on = o.on;
  s->stateMs = now;
  if (o.haveLevel) {
    s->levelKnown = true;
    s->level = o.level;
  }
  sideConfSet(s, SIDE_CONFIRMED, now);
  return true;
}

// ---------------------------------------------------------------- the page memory

// Each light keeps what its own last read said; one that did not answer keeps what it had.
inline void sideRemember(LevelMem *m, uint8_t i, const SideLight &s) {
  (i ? m->dblKnown : m->tapKnown) = s.known;
  (i ? m->dblOn : m->tapOn) = s.known && s.on;
  m->sidePct[i] = static_cast<uint8_t>(s.levelKnown ? s.level : 0);
}

// A page change (m null: nothing remembered). Both lights come back as last read, each with its own
// level, and each waits for the read on its own. A page remembered with both lights off shows
// nothing instead (never a false "Off"), but keeps the levels. A light never read stays blank.
inline void sidesRecall(const LevelMem *m, SideLight *s, uint32_t now) {
  const bool lit = levelMemShowsLit(m);
  for (uint8_t i = 0; i < 2; i++) {
    SideLight n;
    n.dims = s[i].dims;
    n.confMs = now;
    if (m && m->sidePct[i] > 0) {
      n.levelKnown = true;
      n.level = m->sidePct[i];
    }
    if (lit && (i ? m->dblKnown : m->tapKnown)) {
      n.known = true;
      n.on = i ? m->dblOn : m->tapOn;
      n.conf = n.on && n.dims && !n.levelKnown ? SIDE_BLANK : SIDE_KEPT;
    }
    s[i] = n;
  }
}

// ---------------------------------------------------------------- the Classic ring

struct RingShow {
  bool known;
  int pct;
  SideConf conf;
};

// The ring has one level for two lights. When they differ it shows the left light's if that one is
// on, else the right one's if it is on; with both off, the level the left one comes back at, else the
// right one's. (The rule from before each light had its level.) Two corrections: a light the ring
// does not dim never gives the level (it showed 50% for a light without one), and neither does one
// whose level is not known while the other one's is. The ring is as confirmed as the light it shows.
inline RingShow sidesRing(const SideLight *s) {
  const SideLight *on = nullptr;
  const SideLight *off = nullptr;
  const SideLight *any = nullptr;
  const SideLight *onBlank = nullptr;
  bool waits = false;
  for (uint8_t i = 0; i < 2; i++) {
    const SideLight &l = s[i];
    if (!l.dims || l.gone) {
      continue;
    }
    waits = waits || l.conf != SIDE_CONFIRMED;
    const bool isOn = l.known && l.on;
    if (isOn && !l.levelKnown) {
      onBlank = onBlank ? onBlank : &l;
    } else if (isOn) {
      on = on ? on : &l;
    } else if (l.levelKnown && l.known) {
      off = off ? off : &l;
    } else if (l.levelKnown) {
      any = any ? any : &l;
    }
  }
  if (!on && onBlank) {
    return RingShow{false, 0, onBlank->conf};
  }
  const SideLight *src = on ? on : (off ? off : any);
  if (!src) {
    return RingShow{false, 0, waits ? SIDE_BLANK : SIDE_CONFIRMED};
  }
  return RingShow{true, src->level, src->conf};
}
