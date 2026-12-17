// Host tests for the text metrics (font.h): atlas coverage, measuring, the ellipsis cut and
// the colour blend; the glyph walk (fontDraw) clipped at all four canvas edges and at the Fill
// edge rows; names with bad UTF-8; and every status screen rendered (status_text.h) with its text
// inside the ring (TIN-1516). Plain C++ on a PC, no board: see run.sh. display.h only blends the
// pixels fontDraw gives it into the canvas.

#include "log.h"
#include "json_util.h"
#include "status_text.h"
#include "text_style.h"

#include <math.h>
#include <map>
#include <string>
#include <utility>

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

#define CHECK_STR(got, want)                                                                  \
  do {                                                                                        \
    gChecks++;                                                                                \
    const std::string g_ = (got);                                                             \
    const std::string w_ = (want);                                                            \
    if (g_ != w_) {                                                                           \
      gFailures++;                                                                            \
      fprintf(stderr, "%s:%d: %s\n  got:  \"%s\"\n  want: \"%s\"\n", __FILE__, __LINE__, #got, \
              g_.c_str(), w_.c_str());                                                        \
    }                                                                                         \
  } while (0)

static const DispFont *const kTextFonts[] = {&kFontNameClassic, &kFontSceneClassic, &kFontNameFill,
                                             &kFontSceneFill,   &kFontStatus,       &kFontStatusLarge};

// Every byte circleToCp437 can produce has a glyph in every text atlas; the level atlas has
// the digits and '%'.
static void testCoverage() {
  for (const DispFont *f : kTextFonts) {
    for (int c = 0x20; c < 0x7F; c++) {
      if (!fontGlyph(*f, (uint8_t)c)) {
        CHECK(fontGlyph(*f, (uint8_t)c) != nullptr);
        fprintf(stderr, "  %u px: no glyph for 0x%02X\n", f->px, c);
      }
    }
    for (const CircleGlyph &g : kCircleSet) {
      if (!fontGlyph(*f, g.cp437)) {
        CHECK(fontGlyph(*f, g.cp437) != nullptr);
        fprintf(stderr, "  %u px: no glyph for circle byte 0x%02X\n", f->px, g.cp437);
      }
    }
    CHECK(fontGlyph(*f, 0x1F) == nullptr);
    CHECK(f->capH > 0 && f->inkAbove >= f->capH && f->avgAdv > 0);
  }
  for (const char *p = "0123456789%"; *p; p++) {
    CHECK(fontGlyph(kFontLevelFill, (uint8_t)*p) != nullptr);
  }
  CHECK(fontGlyph(kFontLevelFill, 'A') == nullptr);
}

// Every glyph's bitmap lies inside the rows fontInkTop..fontInkBottom say a text can touch,
// and inside the atlas.
static void testInkRows() {
  const DispFont *all[] = {&kFontNameClassic, &kFontSceneClassic, &kFontNameFill, &kFontSceneFill,
                           &kFontStatus,      &kFontStatusLarge,  &kFontLevelFill};
  for (const DispFont *f : all) {
    const int16_t cy = 100;
    const int16_t base = fontBaseline(*f, cy);
    CHECK(base - f->capH <= cy && base >= cy);
    for (int c = 0x20; c < 0x100; c++) {
      const DispGlyph *g = fontGlyph(*f, (uint8_t)c);
      if (!g || !g->w) {
        continue;
      }
      CHECK(base + g->dy >= fontInkTop(*f, cy));
      CHECK(base + g->dy + g->h - 1 <= fontInkBottom(*f, cy));
    }
  }
}

// Ink width from the glyph records, written out by hand for a two-letter string.
static void testMeasure() {
  const DispFont &f = kFontNameFill;
  CHECK(fontMeasure(f, "") == 0);
  CHECK(fontMeasure(f, "   ") == 0);
  CHECK(fontMeasure(f, nullptr) == 0);
  const DispGlyph *h = fontGlyph(f, 'H');
  const DispGlyph *i = fontGlyph(f, 'i');
  int16_t l = 0, r = 0;
  const int16_t w = fontMeasure(f, "Hi", &l, &r);
  CHECK(l == h->dx);
  CHECK(r == h->adv + i->dx + i->w);
  CHECK(w == r - l);
  // A space moves the pen but adds no ink of its own.
  const DispGlyph *sp = fontGlyph(f, ' ');
  CHECK(sp && sp->w == 0 && sp->adv > 0);
  CHECK(fontMeasure(f, "H i") == fontMeasure(f, "Hi") + sp->adv);
  CHECK(fontMeasure(f, " Hi") == fontMeasure(f, "Hi"));
  // A byte with no glyph is skipped.
  CHECK(fontMeasure(kFontLevelFill, "5A0%") == fontMeasure(kFontLevelFill, "50%"));
  // Proportional: 'W' is wider than 'i'.
  CHECK(fontMeasure(f, "W") > fontMeasure(f, "i") * 2);
}

static void testEllipsis() {
  const DispFont &f = kFontNameClassic;
  char buf[64];
  // Fits: unchanged.
  strcpy(buf, "Kitchen");
  CHECK(fontFitEllipsis(f, buf, fontMeasure(f, "Kitchen")));
  CHECK_STR(buf, "Kitchen");
  // Cut: the longest prefix that fits with the ellipsis.
  const char *name = "Living room lamps";
  for (int16_t maxW = 8; maxW < fontMeasure(f, name); maxW += 3) {
    strcpy(buf, name);
    if (!fontFitEllipsis(f, buf, maxW)) {
      CHECK(fontMeasure(f, kFontEllipsis) > maxW);
      continue;
    }
    const size_t n = strlen(buf);
    CHECK(n >= 1 && buf[n - 1] == '.');
    CHECK(strncmp(buf, name, n - 1) == 0);
    CHECK(fontMeasure(f, buf) <= maxW);
    CHECK(n < 2 || buf[n - 2] != ' ');  // no space before the dot
    // One more letter would not fit (unless it is a space, which is dropped).
    std::string longer(name, n);
    longer.back() = '.';
    longer.insert(n - 1, 1, name[n - 1]);
    if (name[n - 1] != ' ') {
      CHECK(fontMeasure(f, longer.c_str()) > maxW);
    }
  }
  // The space before a cut goes: "Living." rather than "Living .".
  strcpy(buf, "Living room");
  CHECK(fontFitEllipsis(f, buf, fontMeasure(f, "Living.")));
  CHECK_STR(buf, "Living.");
  // Too narrow for minChars average letters: skipped, text untouched.
  strcpy(buf, "Relax");
  CHECK(!fontFitEllipsis(f, buf, (int16_t)(3 * f.avgAdv - 1), 3));
  CHECK_STR(buf, "Relax");
  CHECK(fontFitEllipsis(f, buf, (int16_t)(3 * f.avgAdv), 3) || fontMeasure(f, ".") > 3 * f.avgAdv);
  // Circle-set bytes measure like any glyph ("Niños" in font bytes).
  char ninos[16];
  circleToCp437(ninos, sizeof(ninos), "Niños");
  CHECK(fontMeasure(f, ninos) > fontMeasure(f, "Nios"));
  // Nothing fits.
  strcpy(buf, "Relax");
  CHECK(!fontFitEllipsis(f, buf, 0));
  // The digits-only atlas has no '.': a level that fits is drawn, one that does not is skipped
  // rather than cut to nothing.
  strcpy(buf, "100%");
  CHECK(fontFitEllipsis(kFontLevelFill, buf, fontMeasure(kFontLevelFill, "100%")));
  CHECK(!fontFitEllipsis(kFontLevelFill, buf, (int16_t)(fontMeasure(kFontLevelFill, "100%") - 1)));
  CHECK_STR(buf, "100%");
}

static void testBlend() {
  CHECK(fontBlend565(0xFFFF, 0x0000, 32) == 0xFFFF);
  CHECK(fontBlend565(0xFFFF, 0x0000, 0) == 0x0000);
  CHECK(fontBlend565(0x1234, 0xABCD, 32) == 0x1234);
  CHECK(fontBlend565(0x1234, 0xABCD, 0) == 0xABCD);
  // White over black at half: about half of each channel (R 15/31, G 31/63, B 15/31).
  CHECK(fontBlend565(0xFFFF, 0x0000, 16) == ((15 << 11) | (31 << 5) | 15));
  // Channels do not leak into each other: pure red over pure blue at half.
  const uint16_t m = fontBlend565(0xF800, 0x001F, 16);
  CHECK((m >> 11) == 15 && ((m >> 5) & 0x3F) == 0 && (m & 0x1F) == 15);
  CHECK(kFontAlpha32[0] == 0 && kFontAlpha32[15] == 32);
  for (int a = 1; a < 16; a++) {
    CHECK(kFontAlpha32[a] > kFontAlpha32[a - 1]);
  }
}

// ---------------------------------------------------------------- drawing (TIN-1516)

static const int16_t kW = 240;  // the canvas
static const int16_t kH = 240;

typedef std::map<std::pair<int, int>, int> Ink;  // (x, y) -> alpha

static Ink render(const DispFont &f, const char *s, int16_t x, int16_t base, int16_t xLo, int16_t xHi, int16_t yLo,
                  int16_t yHi, bool *outside = nullptr) {
  Ink ink;
  bool bad = false;
  fontDraw(f, s, x, base, xLo, xHi, yLo, yHi, [&](int16_t px, int16_t py, uint8_t a) {
    // Outside the bounds, an alpha that is not 1..15, or a pixel twice: the walk is broken.
    bad = bad || px < xLo || px > xHi || py < yLo || py > yHi || a < 1 || a > 15 || ink.count({px, py}) > 0;
    ink[{px, py}] = a;
  });
  CHECK(!bad);
  if (outside) {
    *outside = bad;
  }
  return ink;
}

// The clipped render is exactly the unclipped render's pixels inside the bounds.
static void checkClip(const DispFont &f, const char *s, int16_t x, int16_t base, int16_t yLo, int16_t yHi,
                      const char *what) {
  const Ink all = render(f, s, x, base, -2000, 2000, -2000, 2000);
  bool outside = false;
  const Ink cut = render(f, s, x, base, 0, kW - 1, yLo, yHi, &outside);
  CHECK(!outside);
  size_t inside = 0;
  bool same = true;
  for (const auto &kv : all) {
    const int px = kv.first.first, py = kv.first.second;
    if (px >= 0 && px < kW && py >= yLo && py <= yHi) {
      inside++;
      auto it = cut.find(kv.first);
      same = same && it != cut.end() && it->second == kv.second;
    }
  }
  if (!same || inside != cut.size()) {
    fprintf(stderr, "  clip %s: %zu inside, %zu drawn\n", what, inside, cut.size());
  }
  CHECK(same);
  CHECK(inside == cut.size());
}

static void testDrawClip() {
  const DispFont &f = kFontNameFill;
  const char *s = "Kitchen Wy";  // capitals, a descender, an ascender
  int16_t l = 0, r = 0;
  const int16_t w = fontMeasure(f, s, &l, &r);
  CHECK(w > 40);
  const int16_t base = fontBaseline(f, 120);
  // Unclipped in the middle: every pixel inside, and some ink.
  bool outside = false;
  const Ink mid = render(f, s, fontCenterX(f, s, 120), base, 0, kW - 1, 0, kH - 1, &outside);
  CHECK(!outside && mid.size() > 100);
  // Left and right edges: the text straddles each, then lies wholly outside.
  for (int16_t x : {(int16_t)(-w / 2), (int16_t)(-l - 1), (int16_t)(-r + 1), (int16_t)(-r - 5)}) {
    checkClip(f, s, x, base, 0, kH - 1, "left");
  }
  for (int16_t x : {(int16_t)(kW - w / 2), (int16_t)(kW - l - 1), (int16_t)(kW - r + 1), (int16_t)(kW + 5)}) {
    checkClip(f, s, x, base, 0, kH - 1, "right");
  }
  // Top and bottom edges: the baseline moves across them.
  const int16_t x = fontCenterX(f, s, 120);
  for (int16_t b : {(int16_t)0, (int16_t)5, (int16_t)(f.inkAbove / 2), (int16_t)f.inkAbove, (int16_t)-3}) {
    checkClip(f, s, x, b, 0, kH - 1, "top");
  }
  for (int16_t b : {(int16_t)(kH - 1), (int16_t)(kH - 3), (int16_t)(kH + f.inkAbove / 2), (int16_t)(kH + 1),
                    (int16_t)(kH + f.inkAbove + 2)}) {
    checkClip(f, s, x, b, 0, kH - 1, "bottom");
  }
  // A corner: left and top at once.
  checkClip(f, s, (int16_t)(-w / 3), 4, 0, kH - 1, "corner");
  // The Fill edge: rows clipped inside the screen (dispTextClipRows).
  checkClip(f, s, x, base, (int16_t)(base - f.capH / 2), (int16_t)(kH - 1), "rows from mid-capital");
  checkClip(f, s, x, base, 0, (int16_t)(base - 3), "rows to above the baseline");
  checkClip(f, s, x, base, (int16_t)(base + 1), (int16_t)(base + 1), "one row");
  // A row band that misses the text draws nothing.
  const Ink none = render(f, s, x, base, 0, kW - 1, (int16_t)(base + f.inkBelow + 2), (int16_t)(kH - 1));
  CHECK(none.empty());
}

// Names as the console could store them with broken UTF-8 (a cut sequence, stray continuation
// bytes, an overlong form, a surrogate, bytes that never start a sequence, control bytes):
// folding never writes past its buffer or leaves a byte the atlases cannot handle, and measuring
// and drawing stay on the canvas.
static void testBadUtf8() {
  const char *bad[] = {
      "Ni\xC3",                 // cut 2-byte sequence at the end
      "Ni\xC3o",                // cut, then ASCII
      "\x80\x80Kitchen",        // stray continuation bytes
      "\xC0\xAFroom",           // overlong '/'
      "\xED\xA0\x80Hall",       // a surrogate in UTF-8
      "\xFF\xFE\xFD\xFC",       // never valid
      "A\xE2\x82",              // cut 3-byte sequence
      "\xF0\x9F\x92",           // cut 4-byte sequence
      "\xF4\x90\x80\x80x",      // past U+10FFFF
      "Tab\there\x01\x1F",       // control bytes
      "Ba\xC3\xB1o \xE2\x80\x94 ok",  // valid: n with tilde and an em dash outside the set
  };
  for (const char *name : bad) {
    for (size_t cap : {(size_t)1, (size_t)2, (size_t)4, (size_t)64}) {
      char buf[64 + 8];
      memset(buf, 0x5A, sizeof(buf));
      circleToCp437(buf, cap, name);
      const size_t n = strlen(buf);
      CHECK(n < cap);
      CHECK((uint8_t)buf[cap] == 0x5A);  // nothing past the buffer
      for (size_t i = 0; i < n; i++) {
        const uint8_t c = (uint8_t)buf[i];
        // ASCII printable, a control byte (no glyph: skipped), or a circle-set byte (has a glyph).
        CHECK(c < 0x80 || fontGlyph(kFontNameClassic, c) != nullptr);
      }
      if (cap != 64) {
        continue;
      }
      for (const DispFont *f : kTextFonts) {
        char cut[64];
        memcpy(cut, buf, n + 1);
        (void)fontMeasure(*f, cut);
        (void)fontFitEllipsis(*f, cut, 60);
        CHECK(strlen(cut) <= n + 1);
        bool outside = false;
        render(*f, cut, fontCenterX(*f, cut, 120), fontBaseline(*f, 120), 0, kW - 1, 0, kH - 1, &outside);
        CHECK(!outside);
      }
    }
  }
  // Control bytes have no glyph: "Tab\there" measures as "Tabhere".
  char a[32], b[32];
  circleToCp437(a, sizeof(a), "Tab\there");
  circleToCp437(b, sizeof(b), "Tabhere");
  CHECK(fontMeasure(kFontNameClassic, a) == fontMeasure(kFontNameClassic, b));
  // A cut sequence drops only itself.
  circleToCp437(a, sizeof(a), "Ni\xC3o");
  CHECK_STR(a, "Nio");
}

// Every status screen, rendered as uiPaint draws it, keeps its text inside the ring: no inked
// pixel at or beyond statusTextLimitR. The version lines take the longest plausible versions.
static void testStatusScreens() {
  const char *versions[] = {"0.13.0", "99.99.99", "0.13.0-dbg"};
  for (int st = 0; st < ST_COUNT; st++) {
    for (const char *v : versions) {
      StatusLine lines[2];
      const uint8_t n = statusLines((StatusScreen)st, v, lines);
      CHECK(n >= 1 && n <= 2);
      const int32_t lim = statusTextLimitR((StatusScreen)st);
      int worst = 0;
      bool any = false;
      for (uint8_t i = 0; i < n; i++) {
        char buf[64];
        circleToCp437(buf, sizeof(buf), lines[i].text);
        const DispFont &f = *lines[i].font;
        fontDraw(f, buf, fontCenterX(f, buf, 120), fontBaseline(f, lines[i].cy), 0, kW - 1, 0, kH - 1,
                 [&](int16_t px, int16_t py, uint8_t) {
                   any = true;
                   const int dx = px - 120, dy = py - 120;
                   // The pixel's far corner, so a pixel that only touches the ring counts.
                   const int fx = dx >= 0 ? dx + 1 : dx, fy = dy >= 0 ? dy + 1 : dy;
                   const int d2 = fx * fx + fy * fy;
                   worst = d2 > worst ? d2 : worst;
                 });
      }
      CHECK(any || st == ST_BUSY);
      if (worst >= lim * lim) {
        fprintf(stderr, "  status screen %d (version \"%s\"): ink reaches r=%.1f, limit %d\n", st, v,
                sqrt((double)worst), (int)lim);
      }
      CHECK(worst < lim * lim);
    }
  }
  // Lines of one screen do not overlap.
  for (int st = 0; st < ST_COUNT; st++) {
    StatusLine lines[2];
    if (statusLines((StatusScreen)st, "99.99.99", lines) == 2) {
      CHECK(fontInkBottom(*lines[0].font, lines[0].cy) < fontInkTop(*lines[1].font, lines[1].cy));
    }
  }
}

int main() {
  testDrawClip();
  testBadUtf8();
  testStatusScreens();
  testCoverage();
  testInkRows();
  testMeasure();
  testEllipsis();
  testBlend();
  if (gFailures) {
    fprintf(stderr, "%d of %d font checks failed\n", gFailures, gChecks);
    return 1;
  }
  printf("font host tests: %d checks passed\n", gChecks);
  return 0;
}
