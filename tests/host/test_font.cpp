// Host tests for the text metrics (font.h): atlas coverage, measuring, the ellipsis cut and
// the colour blend. Plain C++ on a PC, no board: see run.sh. The drawing itself (display.h)
// needs the canvas and is checked on the board.

#include "log.h"
#include "json_util.h"
#include "text_style.h"

#include <string>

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

int main() {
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
