#pragma once

#include <stdint.h>

// Commands for the lights of a page with two lights (console issue #120): what a gesture asks for,
// how the hueJob task carries it out light by light, and what the face goes back to when a light
// did not take it. Pure: no Arduino or hardware headers, so the host tests include it
// (tests/host/test_sides.cpp).

// ---------------------------------------------------------------- at the gesture (loop)

enum LightsAct : uint8_t { LIGHTS_ON = 0, LIGHTS_OFF, LIGHTS_TOGGLE };

// What the loop knows of one light: usable = known, and recent enough to decide from.
struct LightNow {
  bool usable;
  bool on;
};

struct LightsPlan {
  bool resolve;  // the task reads the lights first
  bool on;       // else: what every light is set to
};

// Toggle: any light on -> all off; all off -> all on. One state missing: read them all first.
inline LightsPlan lightsPlan(LightsAct act, const LightNow *now, uint8_t n) {
  LightsPlan p = {false, act == LIGHTS_ON};
  if (act != LIGHTS_TOGGLE) {
    return p;
  }
  bool anyOn = false;
  for (uint8_t i = 0; i < n; i++) {
    if (!now[i].usable) {
      p.resolve = true;
    }
    anyOn = anyOn || now[i].on;
  }
  p.on = !p.resolve && !anyOn;
  return p;
}

// ---------------------------------------------------------------- on the Bridge (hueJob task)

enum LightIo : uint8_t {
  LIGHT_OK = 0,
  LIGHT_GONE,  // 404: the light is not on the Bridge any more
  LIGHT_FAIL,  // no answer, or any other error
};

struct LightOut {
  bool known;  // the light's state after the command (or the read) is known: `on`
  bool on;
  bool gone;
  bool haveLevel;  // level: what the command set it to, or the read found (1-100)
  int level;
};

// One command per light. get(i, &on) and put(i, on) return LightIo. A light that is gone is skipped,
// for the read and for the command. False (the gesture failed): no light took the command, one did
// not for another reason than 404 (out tells which: the other one keeps its new state), or a toggle
// could not read a light for another reason (then nothing is sent).
template <typename Get, typename Put>
inline bool lightsRun(uint8_t n, bool resolve, bool on, Get get, Put put, LightOut *out) {
  for (uint8_t i = 0; i < n; i++) {
    out[i] = LightOut{};
  }
  if (resolve) {
    bool anyOn = false;
    for (uint8_t i = 0; i < n; i++) {
      bool cur = false;
      const LightIo io = get(i, &cur);
      if (io == LIGHT_FAIL) {
        return false;
      }
      out[i].gone = io == LIGHT_GONE;
      anyOn = anyOn || (io == LIGHT_OK && cur);
    }
    on = !anyOn;
  }
  bool any = false;
  bool failed = false;
  for (uint8_t i = 0; i < n; i++) {
    if (out[i].gone) {
      continue;
    }
    const LightIo io = put(i, on);
    out[i].gone = io == LIGHT_GONE;
    out[i].known = io == LIGHT_OK;
    out[i].on = on;
    any = any || out[i].known;
    failed = failed || io == LIGHT_FAIL;
  }
  return any && !failed;
}

// One level for the lights: put(i, turnOn) sends it, with on: true if turnOn. For one light nothing is
// read: it is on at that level afterwards, whatever it was. For two (the Classic ring) only the ones
// that are on take it, and the others keep theirs; when none is on, all turn on at it. If one could not
// be read, nobody knows that none is on: only a light that was read as on takes the level. A light that
// is gone is skipped. False: no light took it, or one failed for another reason than 404 (the other
// one keeps its new level).
template <typename Get, typename Put>
inline bool lightsLevelRun(uint8_t n, int pct, Get get, Put put, LightOut *out) {
  bool unread[2] = {};
  bool anyUnread = false;
  bool anyOn = false;
  for (uint8_t i = 0; i < n; i++) {
    out[i] = LightOut{};
    if (n < 2) {
      continue;
    }
    bool cur = false;
    const LightIo io = get(i, &cur);
    out[i].gone = io == LIGHT_GONE;
    out[i].known = io == LIGHT_OK;
    out[i].on = io == LIGHT_OK && cur;
    unread[i] = io == LIGHT_FAIL;
    anyUnread = anyUnread || unread[i];
    anyOn = anyOn || out[i].on;
  }
  bool any = false;
  bool failed = false;
  for (uint8_t i = 0; i < n; i++) {
    if (out[i].gone || ((anyOn || anyUnread) && out[i].known && !out[i].on)) {
      continue;
    }
    if (unread[i]) {
      failed = true;  // on or off: nobody knows, so it is left alone
      continue;
    }
    const LightIo io = put(i, !anyOn);
    if (io == LIGHT_OK) {
      out[i].known = true;
      out[i].on = true;
      out[i].haveLevel = true;
      out[i].level = pct;
      any = true;
    } else if (io == LIGHT_GONE) {
      out[i] = LightOut{};
      out[i].gone = true;
    } else {
      failed = true;
    }
  }
  return any && !failed;
}

// What a read's brightness says of a light's level (1-100). False: nothing. A light that is on is at 1 at
// least; an off one that reports 0 has no level to come back at.
inline bool lightLevelRead(bool on, int brightness, int *level) {
  if (!on && brightness <= 0) {
    return false;
  }
  *level = brightness < 1 ? 1 : brightness;
  return true;
}

// A read of n lights got nothing from the Bridge, not even a 404.
inline bool lightsNoneAnswered(const LightOut *o, uint8_t n) {
  for (uint8_t i = 0; i < n; i++) {
    if (o[i].known || o[i].gone) {
      return false;
    }
  }
  return true;
}

// ---------------------------------------------------------------- while it waits (loop)

// One value of one light on the face (on/off, or its level: side_state.h) while commands for it wait for the
// Bridge. The face shows the newest command at once; this keeps the last value the Bridge
// confirmed, so a command that fails puts back the truth, not an older command's guess.
template <typename T>
struct CmdTrack {
  uint32_t gen = 0;        // the newest command not answered yet; 0: none
  bool unsettled = false;  // its result is not known (a toggle that reads first, a scene)
  bool known = false;      // the last confirmed value
  T val = T();

  void reset() { *this = CmdTrack(); }

  // A command was queued. shownKnown / shown: the face before it was painted.
  void sent(uint32_t g, bool unresolved, bool shownKnown, T shown) {
    if (gen == 0) {
      known = shownKnown;
      val = shown;
    }
    gen = g;
    unsettled = unresolved;
  }

  // Command g set the light to v. True: nothing newer waits, show known / val.
  bool took(uint32_t g, T v) {
    if (gen == 0) {
      return false;
    }
    known = true;
    val = v;
    return settle(g);
  }

  // Command g did not reach the light, or left it in a state nobody knows (forget: it is gone, or
  // a scene set it). True as above.
  bool missed(uint32_t g, bool forget) {
    if (gen == 0) {
      return false;
    }
    if (forget) {
      known = false;
    }
    return settle(g);
  }

 private:
  bool settle(uint32_t g) {
    if (g != gen) {
      return false;
    }
    gen = 0;
    unsettled = false;
    return true;
  }
};
