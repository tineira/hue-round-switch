#pragma once

#include <math.h>
#include <stdint.h>
#include <string.h>

// A level the Bridge has not confirmed yet (TIN-1874). Pure: no Arduino or hardware headers, so
// the host tests include it (tests/host/test_unconfirmed.cpp); ui.h draws it.
//
// After a swipe the page shows the on/off and level it had when the switch last saw it (kept per
// page in RAM, levelMem* below), and after a tap that turns a dimmable light on, or a scene, the
// level is not known until the readback. While that is so, the face says it: on Fill the water
// is unsettled (two waves and a slow bob), on Classic the level arc breathes. With nothing
// remembered (first visit since boot, a remembered off, a scene) Fill shows shallow muted water
// and Classic the whole track breathing in the muted colour, never "Off" and never a level.
//
// Timeline from the moment the face starts showing an unconfirmed value:
//   0 .. grace           nothing moves: a fast answer shows no animation at all
//   grace .. +ramp       the motion fades in
//   .. maxMs             full motion
//   maxMs .. +settle     no answer: the water settles, the face goes still (and stays
//                        unconfirmed until a read lands)
// When the Bridge answers, the water settles the same way and the level glides to the real one
// over kUnconfGlideMs. Settling is damping, as real water does: the waves keep moving while their
// height shrinks by the same factor every frame, until it is under half a pixel; then the flat
// surface is drawn, and the step to it cannot be seen.

inline constexpr unsigned long kUnconfGraceMs = 300;
inline constexpr unsigned long kUnconfRampMs = 250;
inline constexpr unsigned long kUnconfMaxMs = 5000;
// Damping time constant: the motion is exp(-t / tau) of what it was when settling began.
inline constexpr float kUnconfDampTauMs = 520.0f;
// Settling ends when the waves are under half a pixel: tau * ln(9 px / 0.5 px), about 1.5 s.
inline constexpr unsigned long kUnconfSettleMs = 1500;
inline constexpr unsigned long kUnconfGlideMs = 1200;
inline constexpr unsigned long kUnconfFrameMs = 33;  // at most ~30 frames a second

// Fill waves (240 px glass; the prototype's option C).
inline constexpr float kUnconfWaveAmpPx = 9.0f;
inline constexpr float kUnconfWaveLenPx = 140.0f;       // front wave
inline constexpr float kUnconfBackLenPx = 189.0f;       // back wave, 1.35x longer
inline constexpr float kUnconfBackAmpK = 0.8f;          // back wave height, relative
inline constexpr unsigned long kUnconfWavePeriodMs = 3000;  // one wavelength per 3 s
inline constexpr unsigned long kUnconfBackPeriodMs = 4500;  // the back wave, the other way
inline constexpr float kUnconfBobPx = 5.0f;
inline constexpr unsigned long kUnconfBobPeriodMs = 2600;
inline constexpr int kUnconfBlankPct = 9;                // shallow water with nothing remembered
// Classic: the arc's brightness swings between 100% and this % of the way to the track colour.
inline constexpr int kUnconfBreathMinPct = 40;
inline constexpr unsigned long kUnconfBreathPeriodMs = 2000;  // 1 s each way

inline constexpr float kUnconfPi = 3.14159265f;

// What is left of the motion `t` ms after settling began, 0..1: exponential damping, then 0 once
// the waves would be under half a pixel.
inline float unconfDamp(unsigned long t) {
  if (t >= kUnconfSettleMs) {
    return 0.0f;
  }
  return expf(-(float)t / kUnconfDampTauMs);
}

// How much motion to show now, 0..1, for a value unconfirmed since `sinceMs`.
inline float unconfMotion(unsigned long sinceMs, unsigned long now) {
  const unsigned long t = now - sinceMs;
  if (t < kUnconfGraceMs) {
    return 0.0f;
  }
  if (t < kUnconfGraceMs + kUnconfRampMs) {
    return (float)(t - kUnconfGraceMs) / (float)kUnconfRampMs;
  }
  if (t < kUnconfMaxMs) {
    return 1.0f;
  }
  return unconfDamp(t - kUnconfMaxMs);
}

// True while the face still has to redraw for motion (ramping, moving or fading out).
inline bool unconfMoving(unsigned long sinceMs, unsigned long now) {
  const unsigned long t = now - sinceMs;
  return t >= kUnconfGraceMs && t < kUnconfMaxMs + kUnconfSettleMs;
}

// Ease-in-out (smoothstep) for the settle glide: a soft start and a soft landing.
inline float unconfEaseInOut(float p) {
  if (p <= 0.0f) {
    return 0.0f;
  }
  if (p >= 1.0f) {
    return 1.0f;
  }
  return p * p * (3.0f - 2.0f * p);
}

// Settle progress 0..1 over `spanMs` since `startMs`.
inline float unconfProgress(unsigned long startMs, unsigned long now, unsigned long spanMs) {
  const unsigned long t = now - startMs;
  return t >= spanMs ? 1.0f : (float)t / (float)spanMs;
}

// The water surface at column x: rows below the mean line are positive. `amp` is the motion
// (0..1) times the wave height. Phases come from the time, so every frame moves.
struct UnconfWave {
  float mean;      // mean surface row, the bob included
  float ampFront;  // px
  float ampBack;   // px
  float phFront;   // px, 0..kUnconfWaveLenPx
  float phBack;    // px, 0..kUnconfBackLenPx
};

inline UnconfWave unconfWaveAt(float meanRow, float motion, unsigned long t) {
  UnconfWave w;
  const float bob = kUnconfBobPx * motion * sinf(2.0f * kUnconfPi * (float)(t % kUnconfBobPeriodMs) / (float)kUnconfBobPeriodMs);
  w.mean = meanRow + bob;
  w.ampFront = kUnconfWaveAmpPx * motion;
  w.ampBack = kUnconfWaveAmpPx * kUnconfBackAmpK * motion;
  w.phFront = kUnconfWaveLenPx * (float)(t % kUnconfWavePeriodMs) / (float)kUnconfWavePeriodMs;
  w.phBack = kUnconfBackLenPx * (float)(t % kUnconfBackPeriodMs) / (float)kUnconfBackPeriodMs;
  return w;
}

// Front surface row at column x (moves left), and the back one (moves right).
inline float unconfFrontRow(const UnconfWave &w, int x) {
  return w.mean + w.ampFront * sinf(2.0f * kUnconfPi * ((float)x + w.phFront) / kUnconfWaveLenPx);
}
inline float unconfBackRow(const UnconfWave &w, int x) {
  return w.mean + w.ampBack * sinf(2.0f * kUnconfPi * ((float)x - w.phBack) / kUnconfBackLenPx + 1.3f);
}

// Rows the surface can touch: [top, bottom], one row of margin for the antialiased edge.
inline void unconfWaveRows(const UnconfWave &w, int16_t *top, int16_t *bottom) {
  const float a = w.ampFront > w.ampBack ? w.ampFront : w.ampBack;
  *top = (int16_t)floorf(w.mean - a) - 1;
  *bottom = (int16_t)ceilf(w.mean + a) + 1;
}

// Classic: the arc's colour weight 0..100 (100 = the full level colour) for this moment.
inline int unconfBreathPct(float motion, unsigned long t) {
  const float c = 0.5f + 0.5f * cosf(2.0f * kUnconfPi * (float)(t % kUnconfBreathPeriodMs) / (float)kUnconfBreathPeriodMs);
  const float low = (float)kUnconfBreathMinPct;
  const float pct = low + (100.0f - low) * c;  // 100 .. low .. 100
  const float out = 100.0f - (100.0f - pct) * motion;
  return (int)lroundf(out / 5.0f) * 5;  // 5% steps: a redraw only when the colour really moves
}

// ---------------------------------------------------------------- per-page memory (RAM)

// The last confirmed state of each page, so a swipe can show it at once. Kept until restart
// (RAM survives screen sleep and light sleep). Keyed by page id; the oldest entry goes first. A page
// with sides keeps tap / dbl as its left / right light, and a level for each (side_state.h).
inline constexpr int kLevelMemSlots = 8;

struct LevelMem {
  bool used;
  char id[16];
  bool onKnown, on;
  bool tapKnown, tapOn;
  bool dblKnown, dblOn;
  bool briKnown;
  int bri;
  uint8_t sidePct[2];  // a page with sides: each light's last level, 0 = none (side_state.h)
  uint32_t seq;  // last write, for replacing the oldest
};

inline LevelMem gLevelMem[kLevelMemSlots];
inline uint32_t gLevelMemSeq = 0;

inline void levelMemClear() {
  memset(gLevelMem, 0, sizeof(gLevelMem));
  gLevelMemSeq = 0;
}

inline LevelMem *levelMemFind(const char *id) {
  if (!id || !id[0]) {
    return nullptr;
  }
  for (int i = 0; i < kLevelMemSlots; i++) {
    if (gLevelMem[i].used && strncmp(gLevelMem[i].id, id, sizeof(gLevelMem[i].id)) == 0) {
      return &gLevelMem[i];
    }
  }
  return nullptr;
}

// The entry for `id`, created (over the oldest when full) if missing. Null for an empty id.
inline LevelMem *levelMemSlot(const char *id) {
  if (!id || !id[0]) {
    return nullptr;
  }
  LevelMem *m = levelMemFind(id);
  if (!m) {
    m = &gLevelMem[0];
    for (int i = 0; i < kLevelMemSlots; i++) {
      if (!gLevelMem[i].used) {
        m = &gLevelMem[i];
        break;
      }
      if (gLevelMem[i].seq < m->seq) {
        m = &gLevelMem[i];
      }
    }
    memset(m, 0, sizeof(*m));
    m->used = true;
    strncpy(m->id, id, sizeof(m->id) - 1);
  }
  m->seq = ++gLevelMemSeq;
  return m;
}

// What a swipe to that page shows: a remembered lit state (any light on, the level if known), or
// nothing (no entry, or the page was off: a remembered off is not shown as "Off").
inline bool levelMemShowsLit(const LevelMem *m) {
  if (!m) {
    return false;
  }
  return (m->onKnown && m->on) || (m->tapKnown && m->tapOn) || (m->dblKnown && m->dblOn);
}
