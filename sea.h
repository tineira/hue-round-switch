#pragma once

#include <initializer_list>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "fill_dim.h"
#include "font.h"
#include "json_util.h"
#include "pages.h"
#include "side_state.h"
#include "tap_sides.h"
#include "text_style.h"
#include "unconfirmed.h"

// The Fill face of a page with sides (console issue #120, TIN-1970): a rolling sea. Two waves, one per
// light. The left light's is high on the left and in front (fillOn), the right light's is high on
// the right and behind (bright); each shows its own light's level at its own side. An off light has
// no water, only a short line at its side, at the level it comes back at. Calm water is a confirmed
// level; only the wave of a light the Bridge has not confirmed moves (unconfirmed.h).
//
// The whole face is here, with no Arduino or hardware headers: ui.h draws it on the canvas and the
// host tests (tests/host/test_sea.cpp) on an array, with the same code. The formula is the one of
// the console's previews (lib/round-waves.ts).
//
// Cost: everything that depends only on the column is a table in flash, the column loop is integer
// (1/256 px), and a frame repaints only the pixels between a surface's old and new row, never whole
// rows. Text is blended again only over those pixels, which gives the same picture as a full paint.

inline constexpr int16_t kSeaPx = 240;  // the glass, w and h
enum : int8_t { kSeaNoDrag = -1 };
inline constexpr int kSeaNumNone = -1;
inline constexpr int kSeaNumOff = -2;  // "Off" instead of the level

// ---------------------------------------------------------------- the waves

inline constexpr int kSeaFlatPx = 50;     // each side is level up to here, then crosses over
inline constexpr int kSeaCrossPx = 140;
inline constexpr float kSeaFarK = 0.7f;   // the far side: this much of the lower level
inline constexpr double kSeaRipplePx = 6.0;
inline constexpr float kSeaShallowPct = 12.0f;  // below this level the ripple and the motion shrink
inline constexpr double kSeaPhase[2] = {0.6, 2.4};
inline constexpr double kSeaLenPx[2] = {kUnconfWaveLenPx, kUnconfBackLenPx};

inline constexpr double seaSinOf(double a) {
  const double pi = 3.14159265358979323846;
  while (a > pi) {
    a -= 2 * pi;
  }
  while (a < -pi) {
    a += 2 * pi;
  }
  double term = a, sum = a;
  for (int n = 1; n < 14; n++) {
    term *= -a * a / ((2 * n) * (2 * n + 1));
    sum += term;
  }
  return sum;
}
inline constexpr double seaAcross(int x) {
  const double u = x <= kSeaFlatPx ? 0.0 : (x >= kSeaFlatPx + kSeaCrossPx ? 1.0 : (double)(x - kSeaFlatPx) / kSeaCrossPx);
  return u * u * (3 - 2 * u);
}
inline constexpr int32_t seaRound(double v) { return (int32_t)(v < 0 ? v - 0.5 : v + 0.5); }

struct SeaTables {
  uint16_t across[kSeaPx] = {};     // 1/4096: 0 at the left, 1 at the right
  int16_t ripple[2][kSeaPx] = {};   // 1/256 px, positive is up: the calm shape of each wave
  int16_t sine[257] = {};           // 1/16384, one turn
};
inline constexpr SeaTables seaBuildTables() {
  SeaTables t;
  const double tau = 2 * 3.14159265358979323846;
  for (int x = 0; x < kSeaPx; x++) {
    const double u = seaAcross(x);
    t.across[x] = (uint16_t)seaRound(u * 4096);
    for (int s = 0; s < 2; s++) {
      t.ripple[s][x] =
          (int16_t)seaRound(256 * kSeaRipplePx * 4 * u * (1 - u) * seaSinOf(tau * x / kSeaLenPx[s] + kSeaPhase[s]));
    }
  }
  for (int i = 0; i <= 256; i++) {
    t.sine[i] = (int16_t)seaRound(16384 * seaSinOf(tau * i / 256));
  }
  return t;
}
static constexpr SeaTables kSeaTab = seaBuildTables();  // flash

// Sine of a phase in turns (2^32 = one turn), 1/16384.
inline int32_t seaSine(uint32_t ph) {
  const uint32_t i = ph >> 24;
  const int32_t a = kSeaTab.sine[i];
  return a + (((kSeaTab.sine[i + 1] - a) * (int32_t)((ph >> 16) & 0xFF)) >> 8);
}

// One wave, ready for the column loop: 1/256 px, rows down from the top.
struct SeaWave {
  int32_t far;   // its row at the other light's side
  int32_t rise;  // from there to its own side (negative: up)
  int32_t k;     // 1/256: how much of the ripple (shallow water has less)
  int32_t bob, amp;  // the motion, 0 at rest
  uint32_t ph, step;  // its phase at column 0 and per column, in turns
  bool operator==(const SeaWave &o) const {
    return far == o.far && rise == o.rise && k == o.k && bob == o.bob && amp == o.amp && ph == o.ph;
  }
};

inline float seaShallowK(float pct) { return pct >= kSeaShallowPct ? 1.0f : (pct <= 0 ? 0.0f : pct / kSeaShallowPct); }

inline uint32_t seaTurns(double t) { return (uint32_t)(int64_t)((t - floor(t)) * 4294967296.0); }

// Side s of the pair of drawn levels (0-100, 0 = off), moving by motion (0-1) at time now.
inline SeaWave seaWaveOf(uint8_t s, const float *pct, float motion, uint32_t now) {
  const float far = kSeaFarK * (pct[0] < pct[1] ? pct[0] : pct[1]);
  const float k = seaShallowK(pct[s]);
  SeaWave w;
  w.far = (int32_t)lroundf((float)kSeaPx * (1.0f - far / 100.0f) * 256.0f);
  w.rise = (int32_t)lroundf((float)kSeaPx * (far - pct[s]) / 100.0f * 256.0f);
  w.k = (int32_t)lroundf(k * 256.0f);
  w.bob = w.amp = 0;
  w.ph = w.step = 0;
  if (motion > 0.0f && k > 0.0f) {
    const UnconfWave u = unconfWaveAt(0.0f, motion * k, now);
    w.bob = (int32_t)lroundf(u.mean * 256.0f);
    w.amp = (int32_t)lroundf((s == 0 ? u.ampFront : u.ampBack) * 256.0f);
    // As unconfFrontRow / unconfBackRow: the front one moves left, the back one right.
    w.ph = s == 0 ? seaTurns(u.phFront / kUnconfWaveLenPx)
                  : seaTurns(1.3 / (2.0 * 3.14159265358979) - u.phBack / kUnconfBackLenPx);
    w.step = (uint32_t)(4294967296.0 / kSeaLenPx[s]);
  }
  return w;
}

// Its surface row in every column, 1/256 px, held to the screen.
inline void seaRows(uint8_t s, const SeaWave &w, uint16_t *out) {
  const int16_t *ripple = kSeaTab.ripple[s];
  uint32_t ph = w.ph;
  for (int x = 0; x < kSeaPx; x++) {
    const int32_t a = kSeaTab.across[x];
    int32_t y = w.far + ((w.rise * (s == 0 ? 4096 - a : a)) >> 12) - ((w.k * ripple[x]) >> 8);
    if (w.amp) {
      y += w.bob + ((w.amp * seaSine(ph)) >> 14);
      ph += w.step;
    }
    out[x] = (uint16_t)(y < 0 ? 0 : (y > kSeaPx * 256 ? kSeaPx * 256 : y));
  }
}

// ---------------------------------------------------------------- one light's motion

// The timeline of unconfirmed.h, one per light. seaSync follows what the switch knows of the light
// (sideView), before each frame: while it is not confirmed its water moves; once it is, the motion is damped
// and the level glides from where it was drawn. As a Fill page with one target does.
struct SeaMotion {
  bool waits = false;  // not confirmed
  bool blank = false;  // and no level to show: shallow muted water
  bool lit = false;
  bool settle = false;
  bool settleMuted = false;
  float to = 0;  // the level, 0 while off or blank
  float fromPct = 0;
  float fromMotion = 0;
  uint32_t sinceMs = 0;
  uint32_t settleMs = 0;
};

// How much of the shallow muted water shows: at once for a light that is on, else after the grace time.
inline float seaBlankK(const SeaMotion &m, uint32_t now) {
  if (!m.waits || !m.blank) {
    return 0.0f;
  }
  const uint32_t t = now - m.sinceMs;
  return m.lit ? 1.0f : (t < kUnconfGraceMs ? 0.0f : unconfProgress(kUnconfGraceMs, t, kUnconfRampMs));
}

inline float seaMotionK(const SeaMotion &m, uint32_t now) {
  if (m.waits) {
    return unconfMotion(0, (uint32_t)(now - m.sinceMs));
  }
  return m.settle ? m.fromMotion * unconfDamp((uint32_t)(now - m.settleMs)) : 0.0f;
}

// The level drawn now, 0-100.
inline float seaPct(const SeaMotion &m, uint32_t now) {
  const float k = seaBlankK(m, now);
  if (k > 0.0f) {
    return (float)kUnconfBlankPct * k;
  }
  if (!m.settle) {
    return m.to;
  }
  const float p = m.fromPct + (m.to - m.fromPct) * unconfEaseInOut(unconfProgress(0, (uint32_t)(now - m.settleMs), kUnconfGlideMs));
  return !m.lit && p <= 0.5f ? 0.0f : p;
}

inline bool seaMuted(const SeaMotion &m, uint32_t now) {
  return seaBlankK(m, now) > 0.0f || (m.settle && m.settleMuted && !m.lit);
}

// Its water still has to be redrawn.
inline bool seaMoving(const SeaMotion &m, uint32_t now) {
  return m.waits ? unconfMoving(0, (uint32_t)(now - m.sinceMs)) : m.settle;
}

// Forgets the motion: the next seaSync shows the light as it is (a page change, a drag, a failure).
inline void seaDrop(SeaMotion *m) { *m = SeaMotion(); }

inline void seaSync(SeaMotion *m, const SideView &v, uint32_t now) {
  const float to = (float)v.level;
  if (!v.confirmed) {
    m->waits = true;
    m->sinceMs = v.sinceMs;
    m->settle = false;
  } else if (m->waits ? (uint32_t)(now - m->sinceMs) >= kUnconfGraceMs
                      : m->settle && (v.on != m->lit || to != m->to)) {
    const float pct = seaPct(*m, now);
    const float motion = seaMotionK(*m, now);
    m->settleMuted = seaMuted(*m, now);
    m->fromPct = pct;
    m->fromMotion = motion;
    m->settle = true;
    m->settleMs = now;
    m->waits = false;
  } else {
    // A fast answer shows no animation. A settle ends when both the damping and the glide have.
    m->settle = m->settle && !m->waits &&
                (uint32_t)(now - m->settleMs) < (kUnconfSettleMs > kUnconfGlideMs ? kUnconfSettleMs : kUnconfGlideMs);
    m->waits = false;
  }
  m->blank = m->waits && v.blank;
  m->lit = v.on;
  m->to = to;
}

// When the loop draws a frame on its own: while a wave moves, at most every kUnconfFrameMs, and once
// more when the motion ends. Then nothing until the next event.
struct SeaClock {
  bool owed = false;
  uint32_t frameMs = 0;

  void drew(uint32_t now) { frameMs = now; }
  bool due(bool moving, uint32_t now) {
    if (!moving && !owed) {
      return false;
    }
    if (moving && (uint32_t)(now - frameMs) < kUnconfFrameMs) {
      return false;
    }
    owed = moving;
    return true;
  }
};

// ---------------------------------------------------------------- what a frame shows

enum SeaIcon : uint8_t { SEA_TOKEN = 0, SEA_BATT, SEA_DBG, SEA_ICONS };

struct SeaFrame {
  bool valid;
  const PageTheme *t;
  SeaWave w[2];
  uint16_t col[2];
  int16_t line[2];  // the off line's first row; -1: none
  int8_t drag;      // the side being dimmed, or kSeaNoDrag
  int16_t num;      // its level, kSeaNumOff or kSeaNumNone
  int icon[SEA_ICONS];  // what the caller draws on top, as a value to compare; -1: hidden
  char scene[49];
};

// The off line: 2 px high, up to 56 px long, 14 px in from the edge of the round glass in its row.
// Near the top and the bottom the glass is narrow: it moves in, and it stays in its half.
inline constexpr int16_t kSeaLineH = 2;
inline constexpr int16_t kSeaLineW = 56;
inline constexpr int16_t kSeaLineIn = 14;
inline constexpr int16_t kSeaLineMid = 4;     // free on each side of the middle
inline constexpr int16_t kSeaLineEdge = 8;    // rows kept free at the top and the bottom

inline int16_t seaLineRow(int pct) {
  const int16_t y = (int16_t)(kSeaPx - (pct * kSeaPx + 50) / 100);
  const int16_t last = kSeaPx - kSeaLineEdge - kSeaLineH;
  return y < kSeaLineEdge ? kSeaLineEdge : (y > last ? last : y);
}
inline void seaLineCols(uint8_t s, int16_t y, int16_t *x0, int16_t *x1) {
  const float dy = (float)y + 0.5f * (float)kSeaLineH - (float)(kSeaPx / 2);
  const float r = (float)(kSeaPx / 2);
  const int16_t edge = (int16_t)(kSeaPx / 2 - (int16_t)sqrtf(r * r - dy * dy));
  const int16_t a = (int16_t)(edge + kSeaLineIn);
  const int16_t end = (int16_t)(kSeaPx / 2 - kSeaLineMid - 1);
  const int16_t b = (int16_t)(a + kSeaLineW - 1) > end ? end : (int16_t)(a + kSeaLineW - 1);
  *x0 = s == 0 ? a : (int16_t)(kSeaPx - 1 - b);
  *x1 = s == 0 ? b : (int16_t)(kSeaPx - 1 - a);
}

// The waves, their colours, the lines and the number, from what is known of each light (v) and its
// motion (m, synced). drag: the side under the finger, whose water is at dragPct; dragOff: the finger
// is in the off zone. The caller adds the scene and the icons.
inline void seaFrameOf(SeaFrame *f, const PageTheme *t, const SideView *v, const SeaMotion *m, int8_t drag,
                       float dragPct, bool dragOff, uint32_t now) {
  memset(f, 0, sizeof(*f));
  f->valid = true;
  f->t = t;
  f->drag = drag;
  f->num = kSeaNumNone;
  float pct[2], motion[2];
  for (uint8_t s = 0; s < 2; s++) {
    bool off;  // it shows as off: the line instead of water
    bool muted = false;
    if (s == drag) {
      pct[s] = dragPct;
      motion[s] = 0.0f;
      off = dragOff && lroundf(dragPct * (float)kSeaPx / 100.0f) <= 0;
      const int n = (int)lroundf(dragPct);
      f->num = (int16_t)(off ? kSeaNumOff : (n < 1 ? 1 : (n > 100 ? 100 : n)));
    } else {
      pct[s] = seaPct(m[s], now);
      motion[s] = seaMotionK(m[s], now);
      muted = seaMuted(m[s], now);
      off = !m[s].lit && !m[s].blank && pct[s] <= 0.0f;
    }
    f->line[s] = off && v[s].lastKnown ? seaLineRow(v[s].last) : -1;
    f->col[s] = s == 0 ? t->fillOn : t->bright;
    if (muted) {
      const uint16_t shallow = colorMix565(t->mute, t->fillOff, 45);
      f->col[s] = s == 0 ? shallow : pageWaveBackCol(t, shallow);
    }
  }
  for (uint8_t s = 0; s < 2; s++) {
    f->w[s] = seaWaveOf(s, pct, motion[s], now);
  }
  for (uint8_t i = 0; i < SEA_ICONS; i++) {
    f->icon[i] = -1;
  }
}

// ---------------------------------------------------------------- pixels

// What the canvas shows, and per column the rows the frame being drawn repaints. ~2.6 KB: ui.h keeps
// it in PSRAM.
struct SeaCanvas {
  SeaFrame shown;
  uint16_t row[2][kSeaPx];  // each surface, as seaRows
  // Three spans of rows per column (lo > hi: none): the left surface, the right one, the rest.
  uint8_t lo[3][kSeaPx];
  uint8_t hi[3][kSeaPx];
};

struct SeaBox {
  int16_t x0, x1, y0, y1;
};

inline void seaMark(SeaCanvas *c, uint8_t i, int x, int a, int b) {
  a = a < 0 ? 0 : a;
  b = b >= kSeaPx ? kSeaPx - 1 : b;
  if (a > b) {
    return;
  }
  if (c->lo[i][x] > c->hi[i][x]) {
    c->lo[i][x] = (uint8_t)a;
    c->hi[i][x] = (uint8_t)b;
    return;
  }
  c->lo[i][x] = a < c->lo[i][x] ? (uint8_t)a : c->lo[i][x];
  c->hi[i][x] = b > c->hi[i][x] ? (uint8_t)b : c->hi[i][x];
}

inline void seaMarkBox(SeaCanvas *c, const SeaBox &b) {
  for (int x = b.x0 < 0 ? 0 : b.x0; x <= b.x1 && x < kSeaPx; x++) {
    seaMark(c, 2, x, b.y0, b.y1);
  }
}

// This frame repaints pixel (x, y).
inline bool seaHit(const SeaCanvas &c, int x, int y) {
  return (y >= c.lo[0][x] && y <= c.hi[0][x]) || (y >= c.lo[1][x] && y <= c.hi[1][x]) ||
         (y >= c.lo[2][x] && y <= c.hi[2][x]);
}

inline bool seaTouches(const SeaCanvas &c, const SeaBox &b) {
  for (int x = b.x0; x <= b.x1; x++) {
    for (int i = 0; i < 3; i++) {
      if (c.lo[i][x] <= c.hi[i][x] && c.lo[i][x] <= b.y1 && c.hi[i][x] >= b.y0) {
        return true;
      }
    }
  }
  return false;
}

inline uint16_t seaBlend(uint16_t fg, uint16_t bg, int cov256) { return fontBlend565(fg, bg, (uint32_t)(cov256 + 4) >> 3); }

// The sea in rows a..b of column x, top to bottom: put(y0, y1, colour). A surface at row y covers the
// pixel it crosses in part: that one is blended.
template <class Put>
inline void seaColumn(const SeaCanvas &c, const SeaFrame &f, int x, int a, int b, Put put) {
  const int front = c.row[0][x];
  const int back = c.row[1][x];
  const int fTop = (front + 255) >> 8;  // first row fully under it
  const int kTop = (back + 255) >> 8;
  const auto span = [&](int y0, int y1, uint16_t col) {
    y0 = y0 < a ? a : y0;
    y1 = y1 > b ? b : y1;
    if (y0 <= y1) {
      put(y0, y1, col);
    }
  };
  const uint16_t bg = f.t->bg;
  uint16_t under = bg;  // what is behind the front surface's own pixel
  span(a, (kTop < fTop ? kTop : fTop) - 2, bg);
  if (kTop <= fTop) {
    const uint16_t edge = seaBlend(f.col[1], bg, (kTop << 8) - back);
    under = kTop == fTop ? edge : f.col[1];
    if (kTop < fTop) {
      span(kTop - 1, kTop - 1, edge);
      span(kTop, fTop - 2, f.col[1]);
    }
  }
  span(fTop - 1, fTop - 1, seaBlend(f.col[0], under, (fTop << 8) - front));
  span(fTop, kSeaPx - 1, f.col[0]);
  for (uint8_t s = 0; s < 2; s++) {
    const int16_t y = f.line[s];
    if (y < 0 || y > b || y + kSeaLineH <= a) {
      continue;
    }
    int16_t x0, x1;
    seaLineCols(s, y, &x0, &x1);
    if (x >= x0 && x <= x1) {
      span(y, y + kSeaLineH - 1, f.t->mute);
    }
  }
}

// One pixel of the sea on the canvas (the rim feedback puts it back).
inline uint16_t seaColorAt(const SeaCanvas &c, int x, int y) {
  uint16_t out = 0;
  seaColumn(c, c.shown, x, y, y, [&](int, int, uint16_t col) { out = col; });
  return out;
}

// ---------------------------------------------------------------- the face

inline constexpr int16_t kSeaNumX[2] = {68, 172};
inline constexpr int16_t kSeaNumW = 112;    // the number's budget
inline constexpr int kSeaDimNamePct = 45;   // the name while a finger dims, as on Fill
inline constexpr int kSeaDotIdlePct = 42;

inline int16_t seaTextBudget(int16_t cy, int16_t r) {
  const int32_t dy = cy - kSeaPx / 2;
  return (int16_t)((int16_t)(2.0f * sqrtf((float)((int32_t)r * r - dy * dy))) - 24);
}

inline SeaBox seaTextBox(const DispFont &f, int16_t cx, int16_t cy, int16_t w) {
  return SeaBox{(int16_t)(cx - w / 2 - 1), (int16_t)(cx + w / 2 + 1), fontInkTop(f, cy), fontInkBottom(f, cy)};
}

// Text in ink over whatever is under it, on the pixels this frame repaints (blending twice would
// make it heavier). pct: how strong.
template <class Surf>
inline void seaText(Surf &s, const SeaCanvas &c, const char *text, int16_t cx, int16_t cy, const DispFont &f,
                    int16_t maxW, uint8_t minChars, uint16_t ink, int pct) {
  char buf[64];
  circleToCp437(buf, sizeof(buf), text);
  if (!buf[0] || !seaTouches(c, seaTextBox(f, cx, cy, maxW)) || !fontFitEllipsis(f, buf, maxW, minChars)) {
    return;
  }
  fontDraw(f, buf, fontCenterX(f, buf, cx), fontBaseline(f, cy), 0, kSeaPx - 1, 0, kSeaPx - 1,
           [&](int16_t x, int16_t y, uint8_t a) {
             if (seaHit(c, x, y)) {
               s.put(x, y, fontBlend565(ink, s.get(x, y), (uint32_t)(kFontAlpha32[a] * pct + 50) / 100));
             }
           });
}

// Where the page dots go (ui.h uiDotsPlace).
struct SeaDots {
  uint8_t n;  // 0: none
  uint8_t active;
  int16_t x0, y, step, r;
};

// Draws `want` over what the canvas shows. Surf: vspan(x, y0, y1, colour), get(x, y), put(x, y,
// colour), icon(i) (draws SeaIcon i on its box, icons[i]). False: nothing differed, nothing drawn.
template <class Surf>
inline bool seaDraw(Surf &surf, SeaCanvas *c, const SeaFrame &want, const char *name, const SeaDots &dots,
                    const SeaBox *icons) {
  const SeaFrame &o = c->shown;
  const bool full = !o.valid || o.t != want.t;
  memset(c->lo, 255, sizeof(c->lo));
  memset(c->hi, 0, sizeof(c->hi));
  bool any = full;
  for (uint8_t s = 0; s < 2; s++) {
    const bool recolor = full || o.col[s] != want.col[s];
    if (!recolor && o.w[s] == want.w[s]) {
      continue;
    }
    uint16_t row[kSeaPx];
    seaRows(s, want.w[s], row);
    for (int x = 0; x < kSeaPx && !full; x++) {
      const int a = c->row[s][x], b = row[x];
      if (a != b || recolor) {
        seaMark(c, s, x, (a < b ? a : b) >> 8, recolor ? kSeaPx - 1 : ((a > b ? a : b) + 255) / 256 - 1);
        any = true;
      }
    }
    memcpy(c->row[s], row, sizeof(row));
  }
  const int16_t nameW = seaTextBudget(kFillNameY, 116);
  const int16_t sceneW = seaTextBudget(kFillSceneY, 116);
  if (full) {
    memset(c->lo[0], 0, sizeof(c->lo[0]));
    memset(c->hi[0], kSeaPx - 1, sizeof(c->hi[0]));
  } else {
    const auto mark = [&](const SeaBox &b) {
      seaMarkBox(c, b);
      any = true;
    };
    for (uint8_t s = 0; s < 2; s++) {
      if (o.line[s] == want.line[s]) {
        continue;
      }
      for (const int16_t y : {o.line[s], want.line[s]}) {
        if (y >= 0) {
          SeaBox b = {0, 0, y, (int16_t)(y + kSeaLineH - 1)};
          seaLineCols(s, y, &b.x0, &b.x1);
          mark(b);
        }
      }
    }
    if ((o.drag < 0) != (want.drag < 0)) {
      mark(seaTextBox(kFontNameFill, kSeaPx / 2, kFillNameY, nameW));
    }
    if (strcmp(o.scene, want.scene) != 0) {
      mark(seaTextBox(kFontSceneFill, kSeaPx / 2, kFillSceneY, sceneW));
    }
    if (o.drag != want.drag || o.num != want.num) {
      for (const SeaFrame *f : {&o, &want}) {
        if (f->drag >= 0) {
          mark(seaTextBox(f->num == kSeaNumOff ? kFontOffFill : kFontLevelFill, kSeaNumX[f->drag], kFillNumY, kSeaNumW));
        }
      }
    }
    for (uint8_t i = 0; i < SEA_ICONS; i++) {
      if (o.icon[i] != want.icon[i]) {
        mark(icons[i]);
      }
    }
  }
  c->shown = want;
  if (!any) {
    return false;
  }
  // An icon is drawn whole, so what is under it is repainted whole.
  bool icon[SEA_ICONS] = {};
  for (bool grew = true; grew;) {
    grew = false;
    for (uint8_t i = 0; i < SEA_ICONS; i++) {
      if (!icon[i] && want.icon[i] >= 0 && seaTouches(*c, icons[i])) {
        seaMarkBox(c, icons[i]);
        icon[i] = grew = true;
      }
    }
  }
  for (int x = 0; x < kSeaPx; x++) {
    for (int i = 0; i < 3; i++) {
      if (c->lo[i][x] <= c->hi[i][x]) {
        seaColumn(*c, want, x, c->lo[i][x], c->hi[i][x], [&](int a, int b, uint16_t col) { surf.vspan(x, a, b, col); });
      }
    }
  }
  const uint16_t ink = want.t->ink;
  seaText(surf, *c, name, kSeaPx / 2, kFillNameY, kFontNameFill, nameW, 1, ink, want.drag >= 0 ? kSeaDimNamePct : 100);
  if (want.scene[0]) {
    seaText(surf, *c, want.scene, kSeaPx / 2, kFillSceneY, kFontSceneFill, sceneW, 3, ink, 100);
  }
  if (want.drag >= 0) {
    char buf[8] = "Off";
    if (want.num != kSeaNumOff) {
      snprintf(buf, sizeof(buf), "%d%%", want.num);
    }
    seaText(surf, *c, buf, kSeaNumX[want.drag], kFillNumY, want.num == kSeaNumOff ? kFontOffFill : kFontLevelFill,
            kSeaNumW, 1, ink, 100);
  }
  for (uint8_t i = 0; i < dots.n; i++) {
    const int16_t cx = (int16_t)(dots.x0 + i * dots.step);
    for (int16_t dy = (int16_t)-dots.r; dy <= dots.r; dy++) {
      for (int16_t dx = (int16_t)-dots.r; dx <= dots.r; dx++) {
        const int16_t x = (int16_t)(cx + dx), y = (int16_t)(dots.y + dy);
        if (dx * dx + dy * dy <= dots.r * dots.r + dots.r && seaHit(*c, x, y)) {
          surf.put(x, y, i == dots.active ? ink : colorMix565(ink, surf.get(x, y), kSeaDotIdlePct));
        }
      }
    }
  }
  for (uint8_t i = 0; i < SEA_ICONS; i++) {
    if (icon[i]) {
      surf.icon(i);
    }
  }
  return true;
}
