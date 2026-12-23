// Host tests for the Fill face of a page with sides (sea.h, TIN-1970): the shape of the two waves, the
// off lines, each light's own motion, a drag on one side, the colours, and that a frame repaints only
// what changed and leaves the same picture as a full paint. No board: see run.sh.

#include <Arduino.h>

#include "log.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <vector>

#include "sea.h"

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

// ---------------------------------------------------------------- a face on an array

struct Glass {
  std::vector<uint16_t> px = std::vector<uint16_t>(kSeaPx * kSeaPx, 0xF81F);
  std::vector<uint8_t> hit = std::vector<uint8_t>(kSeaPx * kSeaPx, 0);
  const SeaFrame *f = nullptr;
  int icons = 0;

  void at(int x, int y) {
    if (x < 0 || y < 0 || x >= kSeaPx || y >= kSeaPx) {
      fprintf(stderr, "outside the canvas: %d %d\n", x, y);
      abort();
    }
  }
  void vspan(int x, int y0, int y1, uint16_t c) {
    at(x, y0);
    at(x, y1);
    for (int y = y0; y <= y1; y++) {
      px[y * kSeaPx + x] = c;
      hit[y * kSeaPx + x] = 1;
    }
  }
  uint16_t get(int x, int y) {
    at(x, y);
    return px[y * kSeaPx + x];
  }
  void put(int x, int y, uint16_t c) {
    at(x, y);
    px[y * kSeaPx + x] = c;
    hit[y * kSeaPx + x] = 1;
  }
  void icon(uint8_t i);
  int written() {
    int n = 0;
    for (uint8_t &h : hit) {
      n += h;
      h = 0;
    }
    return n;
  }
};

// As ui.h: the token dot, and the battery sign's place.
static const SeaBox kIcons[SEA_ICONS] = {{115, 125, 224, 234}, {100, 140, 60, 80}, {20, 219, 205, 222}};
static const SeaDots kDots = {3, 1, 104, 197, 16, 3};

void Glass::icon(uint8_t i) {
  icons++;
  for (int y = kIcons[i].y0 + 1; y < kIcons[i].y1; y++) {
    for (int x = kIcons[i].x0 + 1; x < kIcons[i].x1; x++) {
      put(x, y, (uint16_t)(f->icon[i] * 31 + i));
    }
  }
}

struct Face {
  Glass g;
  SeaCanvas *c = (SeaCanvas *)calloc(1, sizeof(SeaCanvas));
  const PageTheme *t = themeFind("ember");
  SideView v[2] = {on(38), on(54)};
  SeaMotion m[2];
  int8_t drag = kSeaNoDrag;
  float dragPct = 0;
  bool dragOff = false;
  const char *scene = "";
  int icon[SEA_ICONS] = {-1, -1, -1};
  SeaFrame f;

  ~Face() { free(c); }
  static SideView on(int level) { return SideView{true, level, true, level, true, false, false, 0}; }
  static SideView off(int last) { return SideView{false, 0, last > 0, last, true, false, false, 0}; }

  bool draw(uint32_t now) {
    for (uint8_t s = 0; s < 2; s++) {
      if (s != drag) {
        seaSync(&m[s], v[s], now);
      }
    }
    seaFrameOf(&f, t, v, m, drag, dragPct, dragOff, now);
    pageCopyField(f.scene, sizeof(f.scene), scene);
    memcpy(f.icon, icon, sizeof(icon));
    g.f = &f;
    return seaDraw(g, c, f, "Living room", kDots, kIcons);
  }
  // The same frame, painted whole on another canvas.
  bool asFull() {
    Glass o;
    SeaCanvas *k = (SeaCanvas *)calloc(1, sizeof(SeaCanvas));
    o.f = &f;
    seaDraw(o, k, f, "Living room", kDots, kIcons);
    free(k);
    for (int i = 0; i < kSeaPx * kSeaPx; i++) {
      if (o.px[i] != g.px[i]) {
        fprintf(stderr, "differs from a full paint at %d,%d: %04x, full %04x\n", i % kSeaPx, i / kSeaPx, g.px[i], o.px[i]);
        return false;
      }
    }
    return true;
  }
  double row(uint8_t s, int x) const { return c->row[s][x] / 256.0; }
};

// ---------------------------------------------------------------- the shape

static double held(double y) { return y < 0 ? 0 : (y > kSeaPx ? kSeaPx : y); }

// The issue's formula, written out again in doubles.
static double seaRef(int s, int x, double l, double r) {
  const double pi = 3.14159265358979323846;
  double u = (x - 50) / 140.0;
  u = u < 0 ? 0 : (u > 1 ? 1 : u);
  u = u * u * (3 - 2 * u);
  const double own = s ? r : l, far = 0.7 * (l < r ? l : r);
  const double level = far + (own - far) * (s ? u : 1 - u);
  const double k = own < 12 ? own / 12 : 1;
  return kSeaPx - 2.4 * level - 6 * k * 4 * u * (1 - u) * sin(2 * pi * x / (s ? 189 : 140) + (s ? 2.4 : 0.6));
}

struct RefRow {
  int l, r, x;
  double left, right;
};
// waveY() of the console's lib/round-waves.ts, printed by it.
static const RefRow kRef[] = {
    {100, 100, 0, 0.000, 72.000},
    {100, 100, 50, 0.000, 72.000},
    {100, 100, 75, 7.428, 67.754},
    {100, 100, 100, 25.603, 53.637},
    {100, 100, 120, 37.759, 35.364},
    {100, 100, 140, 48.210, 17.537},
    {100, 100, 165, 64.101, 4.217},
    {100, 100, 190, 72.000, 0.000},
    {100, 100, 239, 72.000, 0.000},
    {38, 54, 0, 148.800, 176.160},
    {38, 54, 50, 148.800, 176.160},
    {38, 54, 75, 152.465, 172.440},
    {38, 54, 100, 161.388, 159.616},
    {38, 54, 120, 164.239, 142.644},
    {38, 54, 140, 165.384, 126.118},
    {38, 54, 165, 172.023, 114.091},
    {38, 54, 190, 176.160, 110.400},
    {38, 54, 239, 176.160, 110.400},
    {100, 50, 0, 0.000, 156.000},
    {100, 50, 50, 0.000, 156.000},
    {100, 50, 75, 14.507, 154.788},
    {100, 50, 100, 50.093, 148.132},
    {100, 50, 120, 79.759, 137.364},
    {100, 50, 140, 107.720, 127.041},
    {100, 50, 165, 141.022, 121.183},
    {100, 50, 190, 156.000, 120.000},
    {100, 50, 239, 156.000, 120.000},
    {50, 100, 0, 120.000, 156.000},
    {50, 100, 50, 120.000, 156.000},
    {50, 100, 75, 124.394, 144.675},
    {50, 100, 100, 135.107, 113.147},
    {50, 100, 120, 139.759, 77.364},
    {50, 100, 140, 142.705, 42.027},
    {50, 100, 165, 151.135, 11.296},
    {50, 100, 190, 156.000, 0.000},
    {50, 100, 239, 156.000, 0.000},
    {1, 100, 0, 237.600, 238.320},
    {1, 100, 50, 237.600, 238.320},
    {1, 100, 75, 237.774, 220.058},
    {1, 100, 100, 238.194, 171.467},
    {1, 100, 120, 238.107, 118.524},
    {1, 100, 140, 237.877, 66.027},
    {1, 100, 165, 238.107, 18.233},
    {1, 100, 190, 238.320, 0.000},
    {1, 100, 239, 238.320, 0.000},
    {100, 1, 0, 0.000, 238.320},
    {100, 1, 50, 0.000, 238.320},
    {100, 1, 75, 21.444, 238.411},
    {100, 1, 100, 74.093, 238.329},
    {100, 1, 120, 120.919, 237.907},
    {100, 1, 140, 166.040, 237.522},
    {100, 1, 165, 216.405, 237.506},
    {100, 1, 190, 238.320, 237.600},
    {100, 1, 239, 238.320, 237.600},
    {1, 1, 0, 237.600, 238.320},
    {1, 1, 50, 237.600, 238.320},
    {1, 1, 75, 237.774, 238.411},
    {1, 1, 100, 238.194, 238.329},
    {1, 1, 120, 238.107, 237.907},
    {1, 1, 140, 237.877, 237.522},
    {1, 1, 165, 238.107, 237.506},
    {1, 1, 190, 238.320, 237.600},
    {1, 1, 239, 238.320, 237.600},
    {50, 50, 0, 120.000, 156.000},
    {50, 50, 50, 120.000, 156.000},
    {50, 50, 75, 124.394, 154.788},
    {50, 50, 100, 135.107, 148.132},
    {50, 50, 120, 139.759, 137.364},
    {50, 50, 140, 142.705, 127.041},
    {50, 50, 165, 151.135, 121.183},
    {50, 50, 190, 156.000, 120.000},
    {50, 50, 239, 156.000, 120.000},
    {0, 54, 0, 240.000, 240.000},
    {0, 54, 50, 240.000, 240.000},
    {0, 54, 75, 240.000, 230.900},
    {0, 54, 100, 240.000, 204.844},
    {0, 54, 120, 240.000, 174.564},
    {0, 54, 140, 240.000, 144.730},
    {0, 54, 165, 240.000, 119.471},
    {0, 54, 190, 240.000, 110.400},
    {0, 54, 239, 240.000, 110.400},
    {54, 0, 0, 110.400, 240.000},
    {54, 0, 50, 110.400, 240.000},
    {54, 0, 75, 122.682, 240.000},
    {54, 0, 100, 152.796, 240.000},
    {54, 0, 120, 176.959, 240.000},
    {54, 0, 140, 199.417, 240.000},
    {54, 0, 165, 227.247, 240.000},
    {54, 0, 190, 240.000, 240.000},
    {54, 0, 239, 240.000, 240.000},
    {7, 30, 0, 223.200, 228.240},
    {7, 30, 50, 223.200, 228.240},
    {7, 30, 75, 224.418, 224.985},
    {7, 30, 100, 227.359, 213.305},
    {7, 30, 120, 226.746, 197.484},
    {7, 30, 140, 225.138, 182.108},
    {7, 30, 165, 226.747, 171.225},
    {7, 30, 190, 228.240, 168.000},
    {7, 30, 239, 228.240, 168.000},
};

static void testShape() {
  for (const RefRow &w : kRef) {
    Face f;
    f.v[0] = w.l ? Face::on(w.l) : Face::off(60);
    f.v[1] = w.r ? Face::on(w.r) : Face::off(60);
    f.draw(1000);
    const bool ok = fabs(f.row(0, w.x) - held(w.left)) < 0.03 && fabs(f.row(1, w.x) - held(w.right)) < 0.03;
    if (!ok) {
      fprintf(stderr, "%d/%d at %d: %.3f %.3f, reference %.3f %.3f\n", w.l, w.r, w.x, f.row(0, w.x), f.row(1, w.x), w.left,
              w.right);
    }
    CHECK(ok);
  }
  // Every column of every pair of levels.
  double worst = 0;
  for (int l = 0; l <= 100; l += 1) {
    for (int r = 0; r <= 100; r += (l % 10 ? 9 : 1)) {
      const float pct[2] = {(float)l, (float)r};
      for (uint8_t s = 0; s < 2; s++) {
        uint16_t row[kSeaPx];
        seaRows(s, seaWaveOf(s, pct, 0, 0), row);
        for (int x = 0; x < kSeaPx; x++) {
          const double d = fabs(row[x] / 256.0 - held(seaRef(s, x, l, r)));
          worst = d > worst ? d : worst;
        }
      }
    }
  }
  if (worst >= 0.06) {
    fprintf(stderr, "farthest from the formula: %.3f px\n", worst);
  }
  CHECK(worst < 0.06);  // the edge is blended in steps of 1/32
}

static void testLevels() {
  static const int kLevels[] = {0, 1, 50, 100};
  for (int l : kLevels) {
    for (int r : kLevels) {
      Face f;
      f.v[0] = l ? Face::on(l) : Face::off(60);
      f.v[1] = r ? Face::on(r) : Face::off(60);
      f.draw(1000);
      // Each light at its own side, on the whole flat part.
      for (int x : {0, 25, 50}) {
        CHECK(fabs(f.row(0, x) - (240 - 2.4 * l)) < 0.03);
      }
      for (int x : {190, 215, 239}) {
        CHECK(fabs(f.row(1, x) - (240 - 2.4 * r)) < 0.03);
      }
      // An off light is no water anywhere, and counts as 0 for the other one.
      for (int x = 0; x < kSeaPx; x++) {
        CHECK(l > 0 || f.c->row[0][x] == kSeaPx * 256);
        CHECK(r > 0 || f.c->row[1][x] == kSeaPx * 256);
      }
      if (l == 0 && r > 0) {
        CHECK(fabs(f.row(1, 0) - 240) < 0.03);
      }
      CHECK((f.f.line[0] >= 0) == (l == 0) && (f.f.line[1] >= 0) == (r == 0));
      CHECK(f.asFull());
      // 1% is one light's water still seen.
      if (l == 1) {
        CHECK(f.g.get(20, 239) == f.t->fillOn);
      }
    }
  }
  // Both full: down to the middle from both sides, by as much on the left as on the right.
  Face f;
  f.v[0] = Face::on(100);
  f.v[1] = Face::on(100);
  f.draw(1000);
  CHECK(f.row(0, 0) == 0 && f.row(1, 239) == 0);
  CHECK(fabs(f.row(0, 239) - 72) < 0.03 && fabs(f.row(1, 0) - 72) < 0.03);
  for (int d = 0; d <= 120; d++) {  // the level part, without the ripple
    const int a = 120 - d < 0 ? 0 : 120 - d, b = 120 + d > 239 ? 239 : 120 + d;
    CHECK(kSeaTab.across[a] + kSeaTab.across[b] == 4096);
  }
  CHECK(f.row(0, 120) > 25 && f.row(1, 120) > 25 && f.g.get(120, 20) == f.t->bg);
}

static void testLines() {
  Face f;
  f.v[0] = Face::off(38);
  f.draw(1000);
  int16_t x0, x1;
  seaLineCols(0, f.f.line[0], &x0, &x1);
  CHECK(f.f.line[0] == 149 && f.f.line[1] == -1);
  CHECK(x1 - x0 + 1 == kSeaLineW && f.g.get(x0, 149) == f.t->mute && f.g.get(x1, 150) == f.t->mute);
  CHECK(f.g.get(x0 - 1, 149) == f.t->bg && f.g.get(x0, 151) == f.t->bg && f.g.get(x0, 148) == f.t->bg);
  // Both off: the background, two lines, the text.
  f.v[1] = Face::off(54);
  f.draw(1100);
  CHECK(f.asFull());
  CHECK(f.f.line[1] == 110 && f.f.scene[0] == 0);
  for (int y = 170; y < 190; y++) {
    for (int x = 0; x < kSeaPx; x++) {
      CHECK(f.g.get(x, y) == f.t->bg);
    }
  }
  // Inside the round glass and in its own half, mirrored, at any level.
  for (int p = 1; p <= 100; p++) {
    const int16_t y = seaLineRow(p);
    int16_t a0, a1, b0, b1;
    seaLineCols(0, y, &a0, &a1);
    seaLineCols(1, y, &b0, &b1);
    CHECK(a0 < a1 && a1 < 120 && b0 > 119 && b0 == 239 - a1 && b1 == 239 - a0);
    for (int yy : {(int)y, y + kSeaLineH - 1}) {
      CHECK(hypot(a0 - 119.5, yy - 119.5) < 119 && hypot(b1 - 119.5, yy - 119.5) < 119);
    }
    if (p >= 5 && p <= 95) {
      CHECK(abs(y - (240 - 2.4 * p)) <= 1);
    }
  }
  // A level nobody knows has no line.
  f.v[0] = Face::off(0);
  f.draw(1200);
  CHECK(f.f.line[0] == -1);
}

// ---------------------------------------------------------------- motion

static bool same(const uint16_t *a, const uint16_t *b) { return memcmp(a, b, kSeaPx * 2) == 0; }

static void testMotion() {
  Face f;
  uint32_t now = 5000;
  f.draw(now);
  f.g.written();
  // At rest nothing is asked for, and a draw finds nothing.
  SeaClock clock;
  CHECK(!seaMoving(f.m[0], now) && !seaMoving(f.m[1], now) && !clock.due(false, now));
  CHECK(!f.draw(now + 50) && f.g.written() == 0);

  for (uint8_t s = 0; s < 2; s++) {
    const uint8_t o = 1 - s;
    f.v[s].confirmed = false;
    f.v[s].sinceMs = now;
    uint16_t still[kSeaPx], start[kSeaPx];
    memcpy(still, f.c->row[o], sizeof(still));
    memcpy(start, f.c->row[s], sizeof(start));
    f.draw(now);
    CHECK(seaMoving(f.m[s], now + 400) && !seaMoving(f.m[o], now + 400));
    CHECK(!f.draw(now + 299));  // the grace time: a fast answer shows nothing
    f.g.written();
    int frames = 0;
    double hi = 0;
    for (uint32_t t = 300 + 33; t < 4800; t += 33) {
      frames += f.draw(now + t);
      CHECK(same(still, f.c->row[o]));
      CHECK(f.asFull());
      for (int x = 0; x < kSeaPx; x++) {
        const double d = fabs((f.c->row[s][x] - start[x]) / 256.0);
        hi = d > hi ? d : hi;
      }
      // Only near the two rows it moved between: far from a whole face.
      const int n = f.g.written();
      CHECK(n > 0 && n < kSeaPx * kSeaPx / 6);
    }
    CHECK(frames > 130);
    CHECK(hi > (s ? 11 : 13) && hi <= (s ? 7.2 : 9) + 5 + 0.1);  // amplitude and bob of unconfirmed.h
    // The answer: damped, no jump, and at rest again.
    uint16_t before[kSeaPx];
    f.draw(now + 4800);
    memcpy(before, f.c->row[s], sizeof(before));
    f.v[s] = Face::on(s ? 20 : 90);
    f.v[s].sinceMs = now + 4800;
    f.draw(now + 4800);
    for (int x = 0; x < kSeaPx; x += 10) {
      CHECK(abs(before[x] - f.c->row[s][x]) < 256);
    }
    uint32_t t = now + 4800;
    while (seaMoving(f.m[s], t) && t < now + 20000) {
      t += 33;
      f.draw(t);
    }
    CHECK(t - (now + 4800) <= kUnconfSettleMs + 66);
    CHECK(fabs(f.row(s, s ? 239 : 0) - (240 - 2.4 * (s ? 20 : 90))) < 0.03);
    f.g.written();
    CHECK(!f.draw(t + 33) && !f.draw(t + 5000) && f.g.written() == 0);
    now = t + 6000;
  }
  // Never confirmed: the motion stops by itself, as one-light Fill's.
  f.v[0].confirmed = false;
  f.v[0].sinceMs = now;
  uint32_t t = now;
  int drawn = 0;
  while (t < now + 20000) {
    if (clock.due(seaMoving(f.m[0], t) || seaMoving(f.m[1], t), t)) {
      f.draw(t);
      clock.drew(t);
      drawn++;
    } else if (t == now) {
      f.draw(t);
    }
    t += 5;
    if (!unconfMoving(now, t) && t > now + 9000) {
      CHECK(!seaMoving(f.m[0], t));
    }
  }
  for (uint32_t a = 0; a < 20000; a += 7) {  // to the millisecond when the one-light water stops
    CHECK(seaMoving(f.m[0], now + a) == unconfMoving(0, a));
  }
  CHECK(drawn > 100 && drawn < 260);  // at most every 33 ms (the loop here passes every 5 ms)
  CHECK(!clock.due(false, t));
  CHECK(seaMotionK(f.m[0], t) == 0);
  uint16_t row[kSeaPx];
  const float pct[2] = {90, 20};
  seaRows(0, seaWaveOf(0, pct, 0, 0), row);
  CHECK(same(row, f.c->row[0]));  // calm water, at its level
  // The clock: one more frame when it ends, then none; held to its rate while it moves.
  SeaClock k;
  k.drew(100);
  CHECK(!k.due(true, 132) && k.due(true, 133));
  k.drew(133);
  CHECK(k.due(false, 134) && !k.due(false, 135) && !k.due(false, 9999));
}

static void testFastAnswer() {
  Face f;
  f.draw(1000);
  f.v[0].confirmed = false;
  f.v[0].sinceMs = 2000;
  f.draw(2000);
  f.v[0] = Face::on(38);
  f.v[0].sinceMs = 2200;
  f.g.written();
  CHECK(!f.draw(2200) && f.g.written() == 0 && !seaMoving(f.m[0], 2200));
}

// A scene: both waves wait, muted and shallow, under its name, and each comes up when it is read.
static void testScene() {
  Face f;
  f.draw(1000);
  const SideView wait = {true, 0, false, 0, false, true, false, 2000};
  f.v[0] = f.v[1] = wait;
  f.scene = "Relax";
  f.draw(2000);
  CHECK(strcmp(f.c->shown.scene, "Relax") == 0 && f.asFull());
  const uint16_t muted = colorMix565(f.t->mute, f.t->fillOff, 45);
  CHECK(f.f.col[0] == muted && f.f.col[1] == pageWaveBackCol(f.t, muted) && f.f.col[0] != f.f.col[1]);
  CHECK(f.f.line[0] == -1 && f.f.line[1] == -1);
  CHECK(fabs(f.row(0, 0) - (240 - 2.4 * kUnconfBlankPct)) < 0.03);
  CHECK(seaMoving(f.m[0], 2400) && seaMoving(f.m[1], 2400));
  f.draw(2500);
  const uint16_t a = f.c->row[0][100], b = f.c->row[1][140];
  f.draw(2900);
  CHECK(a != f.c->row[0][100] && b != f.c->row[1][140] && f.asFull());
  // The left one is read first: its colour comes back, the other one still waits.
  f.v[0] = Face::on(70);
  f.v[0].sinceMs = 3000;
  f.draw(3000);
  CHECK(f.f.col[0] == f.t->fillOn && f.f.col[1] == pageWaveBackCol(f.t, muted));
  CHECK(f.m[1].waits && f.asFull());
  f.v[1] = Face::off(44);
  f.v[1].sinceMs = 3100;
  for (uint32_t t = 3100; t < 6000; t += 33) {
    f.draw(t);
    CHECK(f.asFull());
  }
  CHECK(f.f.line[1] == seaLineRow(44) && f.c->row[1][239] == kSeaPx * 256 && !seaMoving(f.m[1], 6000));
}

// One light fails: only its wave goes back, at once (ui.h drops its motion).
static void testFailure() {
  Face f;
  f.draw(1000);
  f.v[0] = SideView{false, 0, true, 38, false, false, false, 2000};  // a tap: off, waiting
  f.v[1] = SideView{false, 0, true, 54, false, false, false, 2000};
  f.draw(2600);
  CHECK(f.c->row[0][0] == kSeaPx * 256 && f.c->row[1][239] == kSeaPx * 256);
  f.v[0] = Face::on(38);
  seaDrop(&f.m[0]);
  f.v[1].confirmed = true;
  f.draw(2700);
  CHECK(fabs(f.row(0, 0) - (240 - 2.4 * 38)) < 0.03 && !seaMoving(f.m[0], 2700));
  CHECK(f.c->row[1][239] == kSeaPx * 256 && f.asFull());
}

// ---------------------------------------------------------------- the drag

static void testDrag() {
  CHECK(tapSideAt(119) == TAP_LEFT && tapSideAt(120) == TAP_RIGHT);
  for (int8_t s : {0, 1}) {
    Face f;
    f.draw(1000);
    f.v[1 - s].confirmed = false;  // the other light waits, and keeps moving under the drag
    f.v[1 - s].sinceMs = 1000;
    f.draw(1400);
    f.drag = s;
    const int startX = s ? 120 : 119;
    CHECK(tapSideAt((int16_t)startX) == (s ? TAP_RIGHT : TAP_LEFT));
    f.dragPct = 80;
    f.draw(1500);
    const uint16_t other = f.c->row[1 - s][s ? 40 : 200];
    CHECK(f.f.num == 80 && f.asFull());
    CHECK(fabs(f.row(s, s ? 239 : 0) - (240 - 2.4 * 80)) < 0.03);
    // The number is on its side: ink left and right of its centre, none on the other half.
    int mine = 0, theirs = 0;
    for (int y = 138; y <= 170; y++) {
      for (int x = 0; x < kSeaPx; x++) {
        const int side = x < 120 ? 0 : 1;
        (side == s ? mine : theirs) += f.g.get(x, y) == f.t->ink;
      }
    }
    CHECK(mine > 200 && theirs == 0);
    // The finger crosses the middle: the frame does not know it, the same light is dimmed.
    f.dragPct = 30.4f;
    f.draw(1600);
    CHECK(f.f.num == 30 && fabs(f.row(s, s ? 239 : 0) - (240 - 2.4 * 30.4)) < 0.03);
    CHECK(other != f.c->row[1 - s][s ? 40 : 200] && f.asFull());
    CHECK(f.m[1 - s].waits && f.f.line[0] == -1 && f.f.line[1] == -1);
    // The lowest level, then the off zone: "Off" once it is empty, and the line at the level from before.
    f.dragPct = 0.2f;
    f.draw(1700);
    CHECK(f.f.num == 1);
    CHECK(fillDimLevelAt(60, (int16_t)(kSeaPx - 1), kSeaPx, kSeaPx) == kFillDimOff);
    f.dragOff = true;
    f.dragPct = 12;
    f.draw(1800);
    CHECK(f.f.num == 12 && f.f.line[s] == -1);
    f.dragPct = 0;
    f.draw(1900);
    CHECK(f.f.num == kSeaNumOff && f.f.line[s] == seaLineRow(s ? 54 : 38) && f.asFull());
    // Back up, and let go.
    f.dragOff = false;
    f.dragPct = 60;
    f.draw(2000);
    CHECK(f.f.num == 60 && f.asFull());
    f.drag = kSeaNoDrag;
    f.v[s] = Face::on(60);
    f.v[s].confirmed = false;
    f.v[s].sinceMs = 2100;
    f.draw(2100);
    CHECK(f.f.num == kSeaNumNone && fabs(f.row(s, s ? 239 : 0) - (240 - 2.4 * 60)) < 0.03 && f.asFull());
  }
}

// ---------------------------------------------------------------- colours

static double contrastOf(uint16_t a, uint16_t b) {
  const auto lum = [](uint16_t c) {
    const double ch[3] = {((c >> 11) & 31) / 31.0, ((c >> 5) & 63) / 63.0, (c & 31) / 31.0};
    double l[3];
    for (int i = 0; i < 3; i++) {
      l[i] = ch[i] <= 0.04045 ? ch[i] / 12.92 : pow((ch[i] + 0.055) / 1.055, 2.4);
    }
    return 0.2126 * l[0] + 0.7152 * l[1] + 0.0722 * l[2];
  };
  const double x = lum(a), y = lum(b);
  return x > y ? (x + 0.05) / (y + 0.05) : (y + 0.05) / (x + 0.05);
}

static void testColors() {
  struct Want {
    const char *id;
    uint32_t bright;
  };
  static const Want kWant[] = {
      {"ember", 0xbd6100},
      {"night", 0xa84a10},
      {"coal", 0x884115},
      {"graphite", 0x8f7957},
      {"ink", 0x22857d},
      {"ocean", 0x1d7aa6},
      {"nord", 0x658194},
      {"plum", 0x9f5f75},
      {"violet", 0x7d61ac},
      {"dracula", 0x8461ae},
      {"matrix", 0x068d27},
      {"forest", 0x766f1e},
      {"copper", 0xae582c},
      {"snow", 0x6d98ed},
      {"paper", 0xd48b5d},
      {"sand", 0xca8260},
      {"linen", 0x949b67},
      {"meadow", 0x6da66d},
      {"sky", 0x5fa6dd},
      {"porcelain", 0xd48494},
  };
  const size_t n = sizeof(kWant) / sizeof(kWant[0]);
  CHECK(n == 20 && n == kPageThemeCount);
  for (size_t i = 0; i < n; i++) {
    const PageTheme *t = &kPageThemes[i];
    CHECK(strcmp(t->id, kWant[i].id) == 0 && t->bright == hx(kWant[i].bright));
    Face f;
    f.t = t;
    f.scene = "Relax";
    f.draw(1000);
    CHECK(f.f.col[0] == t->fillOn && f.f.col[1] == t->bright);
    // The left wave is in front of the right one.
    CHECK(f.g.get(10, 238) == t->fillOn && f.g.get(230, 115) == t->bright && f.g.get(230, 238) == t->fillOn);
    // Text is ink, over both waves and the background.
    for (uint16_t under : {t->fillOn, t->bright, t->bg}) {
      const double c = contrastOf(t->ink, under);
      if (c < 3) {
        fprintf(stderr, "%s: ink over %04x is %.2f\n", t->id, under, c);
      }
      CHECK(c >= 3);
    }
    int ink = 0;
    for (int y = 138; y < 156; y++) {
      for (int x = 60; x < 180; x++) {
        ink += f.g.get(x, y) == t->ink;
      }
    }
    CHECK(ink > 30);  // the scene name
  }
}

// ---------------------------------------------------------------- what a frame repaints

static void testRepaint() {
  // A long walk through states: every frame is what a full paint would give.
  Face f;
  srand(7);
  uint32_t now = 1000;
  int drawn = 0;
  for (int i = 0; i < 1500; i++) {
    now += 5 + rand() % 60;
    const uint8_t s = rand() % 2;
    switch (rand() % 14) {
      case 0: f.v[s] = Face::on(1 + rand() % 100); f.v[s].sinceMs = now; break;
      case 1: f.v[s] = Face::off(rand() % 101); f.v[s].sinceMs = now; break;
      case 2: f.v[s].confirmed = false; f.v[s].sinceMs = now; break;
      case 3: f.v[s] = SideView{rand() % 2 == 0, 0, false, 0, false, true, false, now}; break;
      case 4: f.scene = rand() % 2 ? "" : (rand() % 2 ? "Relax" : "Tropical twilight and more"); break;
      case 5: f.icon[rand() % SEA_ICONS] = rand() % 3 - 1; break;
      case 6: f.drag = (int8_t)s; seaDrop(&f.m[s]); f.dragPct = (float)(rand() % 101); break;
      case 7: f.drag = kSeaNoDrag; break;
      case 8: f.dragOff = rand() % 2; f.dragPct = 0; break;
      case 9: f.t = rand() % 6 ? f.t : &kPageThemes[rand() % 20]; break;
      default: f.dragPct = f.dragPct > 3 ? f.dragPct - 2.3f : 70; break;
    }
    drawn += f.draw(now);
    if (!f.asFull()) {
      fprintf(stderr, "step %d\n", i);
      CHECK(false);
      return;
    }
  }
  CHECK(drawn > 700);
  // One light's level changes by one: a few rows at its side, nothing where neither wave moved.
  Face g;
  g.v[0] = Face::on(38);
  g.v[1] = Face::on(80);
  g.draw(1000);
  g.g.written();
  g.v[1] = Face::on(79);
  g.draw(2000);
  int left = 0, right = 0;
  for (int i = 0; i < kSeaPx * kSeaPx; i++) {
    (i % kSeaPx <= 50 ? left : right) += g.g.hit[i];
  }
  CHECK(left == 0 && right > 0 && right < 190 * 5);
  CHECK(g.asFull());
}

int main() {
  testShape();
  testLevels();
  testLines();
  testMotion();
  testFastAnswer();
  testScene();
  testFailure();
  testDrag();
  testColors();
  testRepaint();
  if (gFailures) {
    fprintf(stderr, "test_sea: %d of %d checks failed\n", gFailures, gChecks);
    return 1;
  }
  printf("test_sea: %d checks passed\n", gChecks);
  return 0;
}
