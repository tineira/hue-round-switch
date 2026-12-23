#pragma once

#include <stdint.h>
#include <string.h>

// The user commands that wait for the hueJob task: which newer command replaces which waiting one
// (console issue #120, "No lost command"). Pure: no Arduino or hardware headers, so the host tests
// include it (tests/host/test_sides.cpp). hue_job.h keeps the jobs themselves, one per slot, and
// calls this under gHueJobMux: the loop puts, the hueJob task takes.
//
// Order is first in, first out. A new command goes last, and removes a waiting one only when
// nothing is lost by it:
// - the same kind of command (on/off, level, scene) for the same lights, or an on/off with a
//   known result for more lights that include them;
// - and, if a command for one of those lights waits between the two, neither it nor the new one
//   decides from a light's state on the Bridge.
// On a page with one target (CMD_PAGE, also the old two-light pair) the newest wins, whatever it is.
//
// Worst case: one entry per kind and set of lights. A page with sides has at most 5: left, right, the
// double tap, and a level for each side (Fill); on Classic the ring's level instead of those two. Commands of a page the person has
// left stay too, and taps and drags in turns on one light keep each other (the last rule), so the
// queue can fill up. Then the new command is refused: the caller says so with the red rim and
// paints nothing. A waiting command is never dropped for lack of room.

inline constexpr uint8_t kCmdLights = 2;

// A command that waited longer than this since its gesture is not run any more: a light must not
// change by surprise long after the tap. It fails like any other (hueRunUserJob).
inline constexpr uint32_t kCmdMaxAgeMs = 20000;

// millis() values; right across its wrap too.
inline constexpr bool cmdExpired(uint32_t now, uint32_t postedMs) {
  return static_cast<uint32_t>(now - postedMs) > kCmdMaxAgeMs;
}

enum CmdClass : uint8_t {
  CMD_PAGE = 0,  // a page with one target: any newer CMD_PAGE replaces it
  CMD_ONOFF,     // on, off or toggle of `n` lights
  CMD_LEVEL,     // a brightness for `n` lights
  CMD_SCENE,     // a scene; the lights are the page's two
};

struct CmdKey {
  CmdClass cls;
  bool relative;  // the task reads the lights first and decides from what it finds
  uint8_t n;
  char rid[kCmdLights][40];
};

inline CmdKey cmdKeyPage() {
  CmdKey k;
  memset(&k, 0, sizeof(k));
  return k;
}

inline CmdKey cmdKeyLights(CmdClass cls, bool relative) {
  CmdKey k = cmdKeyPage();
  k.cls = cls;
  k.relative = relative;
  return k;
}

inline void cmdKeyAdd(CmdKey *k, const char *rid) {
  if (!rid || !rid[0] || k->n >= kCmdLights) {
    return;
  }
  strncpy(k->rid[k->n], rid, sizeof(k->rid[0]) - 1);
  k->n++;
}

inline bool cmdHasLight(const CmdKey &k, const char *rid) {
  for (uint8_t i = 0; i < k.n; i++) {
    if (strcmp(k.rid[i], rid) == 0) {
      return true;
    }
  }
  return false;
}

inline bool cmdShareLight(const CmdKey &a, const CmdKey &b) {
  for (uint8_t i = 0; i < a.n; i++) {
    if (cmdHasLight(b, a.rid[i])) {
      return true;
    }
  }
  return false;
}

// `newer` makes `older` pointless, looking only at the two of them.
inline bool cmdReplaces(const CmdKey &newer, const CmdKey &older) {
  if (newer.cls != older.cls) {
    return false;
  }
  if (newer.cls == CMD_PAGE) {
    return true;
  }
  for (uint8_t i = 0; i < older.n; i++) {
    if (!cmdHasLight(newer, older.rid[i])) {
      return false;
    }
  }
  // A toggle that reads first must see what the waiting command did, unless it is the same one again.
  return newer.n == older.n || !newer.relative;
}

template <uint8_t N>
class CmdQueue {
 public:
  uint8_t count() const { return n_; }

  // The slot to keep the new job in, or -1: full, nothing changed.
  int put(const CmdKey &k) {
    bool gone[N] = {};
    uint8_t left = n_;
    for (int i = (int)n_ - 1; i >= 0; i--) {
      if (!cmdReplaces(k, q_[i].key)) {
        continue;
      }
      bool blocked = false;
      for (uint8_t j = (uint8_t)(i + 1); j < n_ && k.cls != CMD_PAGE; j++) {
        blocked = blocked || (!gone[j] && (k.relative || q_[j].key.relative) && cmdShareLight(q_[j].key, q_[i].key));
      }
      if (!blocked) {
        gone[i] = true;
        left--;
      }
    }
    if (left >= N) {
      return -1;
    }
    keepIf([&](uint8_t i) { return !gone[i]; });
    uint8_t slot = 0;
    while (slotUsed(slot)) {
      slot++;
    }
    q_[n_].slot = slot;
    q_[n_].key = k;
    n_++;
    return slot;
  }

  // The slot of the oldest command, or -1. The slot is free again: copy the job before the next put.
  int take() {
    if (n_ == 0) {
      return -1;
    }
    const int slot = q_[0].slot;
    keepIf([](uint8_t i) { return i != 0; });
    return slot;
  }

  // A page change: a one-target page's command goes, as always; commands for lights still run.
  void dropPage() {
    keepIf([this](uint8_t i) { return q_[i].key.cls != CMD_PAGE; });
  }

 private:
  struct Entry {
    uint8_t slot;
    CmdKey key;
  };
  Entry q_[N] = {};
  uint8_t n_ = 0;

  bool slotUsed(uint8_t s) const {
    for (uint8_t i = 0; i < n_; i++) {
      if (q_[i].slot == s) {
        return true;
      }
    }
    return false;
  }

  template <typename Keep>
  void keepIf(Keep keep) {
    uint8_t o = 0;
    for (uint8_t i = 0; i < n_; i++) {
      if (keep(i)) {
        if (o != i) {
          q_[o] = q_[i];
        }
        o++;
      }
    }
    n_ = o;
  }
};
