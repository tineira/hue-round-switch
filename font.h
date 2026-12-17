#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

// Antialiased text (TIN-1509): glyph atlases with 4-bit alpha, generated from Figtree by
// scripts/gen-font.py into font_figtree.h. This file holds the atlas format and everything that
// works on metrics only (measuring, the ellipsis cut, the colour blend), with no hardware headers,
// so tests/host can check it. display.h blends the glyphs into the canvas.
//
// Text is indexed by font byte: ASCII as is, the circle set (json_util.h kCircleSet) as its CP437
// code, the same bytes circleToCp437() produces. Which atlas each text uses, and where it sits,
// is set in text_style.h.

struct DispGlyph {
  uint32_t off;  // first byte of the bitmap in DispFont::bits
  uint8_t w, h;  // bitmap size; 0 for a space
  int8_t dx;     // left edge of the bitmap from the pen
  int8_t dy;     // top row of the bitmap from the baseline (negative: above it)
  uint8_t adv;   // pen advance
};

// Bitmaps: rows top to bottom, w*h pixels packed two per byte (high nibble first), no row
// padding; every glyph starts on a byte. 0 = transparent, 15 = full ink.
struct DispFont {
  const uint8_t *bits;
  const DispGlyph *glyphs;
  const uint8_t *map;  // font byte - 0x20 -> glyph index; 0xFF = no glyph (drawn as nothing)
  uint8_t px;          // em size in pixels
  uint8_t capH;        // height of 'H' (or '0' in a digits-only atlas) above the baseline
  uint8_t inkAbove;    // tallest ink above the baseline over all glyphs (accented capitals)
  uint8_t inkBelow;    // deepest ink below the baseline over all glyphs (descenders)
  uint8_t avgAdv;      // mean advance of a-z (of the digits in a digits-only atlas)
};

#include "font_figtree.h"

// Glyph of font byte c, or nullptr.
inline const DispGlyph *fontGlyph(const DispFont &f, uint8_t c) {
  if (c < 0x20) {
    return nullptr;
  }
  const uint8_t i = f.map[c - 0x20];
  return i == 0xFF ? nullptr : &f.glyphs[i];
}

// Text is centred vertically on cy by its capital height: the baseline sits capH/2 below cy,
// whatever letters the string holds, so a name and its scene keep their distance.
inline constexpr int16_t fontBaseline(const DispFont &f, int16_t cy) {
  return (int16_t)(cy + (f.capH + 1) / 2);
}
// First and last row any text of this font centred on cy can touch.
inline constexpr int16_t fontInkTop(const DispFont &f, int16_t cy) {
  return (int16_t)(fontBaseline(f, cy) - f.inkAbove);
}
inline constexpr int16_t fontInkBottom(const DispFont &f, int16_t cy) {
  return (int16_t)(fontBaseline(f, cy) + f.inkBelow - 1);
}

// Horizontal ink extent of s (font bytes) with the pen starting at 0: [*left, *right).
// Returns the ink width; 0 (and left = right = 0) when nothing has ink.
inline int16_t fontMeasure(const DispFont &f, const char *s, int16_t *left = nullptr, int16_t *right = nullptr) {
  int16_t pen = 0;
  int16_t l = 0, r = 0;
  bool any = false;
  for (const uint8_t *p = reinterpret_cast<const uint8_t *>(s ? s : ""); *p; p++) {
    const DispGlyph *g = fontGlyph(f, *p);
    if (!g) {
      continue;
    }
    if (g->w && g->h) {
      const int16_t a = (int16_t)(pen + g->dx);
      const int16_t b = (int16_t)(a + g->w);
      if (!any || a < l) {
        l = a;
      }
      if (!any || b > r) {
        r = b;
      }
      any = true;
    }
    pen = (int16_t)(pen + g->adv);
  }
  if (left) {
    *left = l;
  }
  if (right) {
    *right = r;
  }
  return (int16_t)(r - l);
}

// x of the pen that centres s's ink on cx.
inline int16_t fontCenterX(const DispFont &f, const char *s, int16_t cx) {
  int16_t l = 0, r = 0;
  fontMeasure(f, s, &l, &r);
  return (int16_t)(cx - (l + r) / 2);
}

// Walks every inked pixel of s (font bytes) drawn with the pen at x and the baseline at
// `baseline`, clipped to columns xLo..xHi and rows yLo..yHi (inclusive): plot(px, py, a) with the
// 4-bit alpha a (1..15). Glyphs wholly outside are skipped; glyphs across an edge are cut there.
// display.h blends with it; the host tests render into a plain array (TIN-1516).
template <class Plot>
inline void fontDraw(const DispFont &f, const char *s, int16_t x, int16_t baseline, int16_t xLo, int16_t xHi,
                     int16_t yLo, int16_t yHi, Plot plot) {
  int16_t pen = x;
  for (const uint8_t *p = reinterpret_cast<const uint8_t *>(s ? s : ""); *p; p++) {
    const DispGlyph *g = fontGlyph(f, *p);
    if (!g) {
      continue;
    }
    const int16_t gx = (int16_t)(pen + g->dx);
    const int16_t gy = (int16_t)(baseline + g->dy);
    pen = (int16_t)(pen + g->adv);
    if (!g->w || gx > xHi || gx + g->w <= xLo || gy > yHi || gy + g->h <= yLo) {
      continue;
    }
    const uint8_t *bits = f.bits + g->off;
    const int16_t c0 = gx < xLo ? (int16_t)(xLo - gx) : 0;
    const int16_t c1 = gx + g->w - 1 > xHi ? (int16_t)(xHi - gx + 1) : (int16_t)g->w;
    const int16_t r0 = gy < yLo ? (int16_t)(yLo - gy) : 0;
    const int16_t r1 = gy + g->h - 1 > yHi ? (int16_t)(yHi - gy + 1) : (int16_t)g->h;
    for (int16_t r = r0; r < r1; r++) {
      uint32_t i = (uint32_t)r * g->w + c0;
      for (int16_t c = c0; c < c1; c++, i++) {
        const uint8_t a = (bits[i >> 1] >> ((i & 1) ? 0 : 4)) & 0x0F;
        if (a) {
          plot((int16_t)(gx + c), (int16_t)(gy + r), a);
        }
      }
    }
  }
}

// What a cut name ends with. Today's rule (one '.') kept: names the console clips end the same
// way (circleFoldClip). Figtree has U+2026, but neither ASCII nor the circle set does.
static const char kFontEllipsis[] = ".";

// Cuts s (font bytes, in place) so its ink fits maxW: the longest prefix, trailing spaces
// dropped, plus kFontEllipsis. Returns false when even the ellipsis alone does not fit, when
// a cut is needed but the font has no ellipsis glyph, or when the budget is under minChars
// average letters (the caller then skips the text).
inline bool fontFitEllipsis(const DispFont &f, char *s, int16_t maxW, uint8_t minChars = 1) {
  if (!s || !s[0] || maxW <= 0) {
    return false;
  }
  if (minChars > 1 && maxW < (int16_t)minChars * (int16_t)f.avgAdv) {
    return false;
  }
  if (fontMeasure(f, s) <= maxW) {
    return true;
  }
  if (!fontGlyph(f, (uint8_t)kFontEllipsis[0])) {
    return false;  // no glyph to end a cut with (the digits-only atlas): skip the text
  }
  const size_t el = sizeof(kFontEllipsis) - 1;
  size_t n = strlen(s);
  while (n > 0) {
    n--;
    size_t k = n;
    while (k > 0 && s[k - 1] == ' ') {
      k--;
    }
    char tmp[96];
    if (k + el + 1 > sizeof(tmp)) {
      continue;
    }
    memcpy(tmp, s, k);
    memcpy(tmp + k, kFontEllipsis, el + 1);
    if (fontMeasure(f, tmp) <= maxW) {
      memcpy(s, tmp, k + el + 1);
      return true;
    }
  }
  return false;
}

// 4-bit alpha -> 0..32 for the blend.
static const uint8_t kFontAlpha32[16] = {0, 2, 4, 6, 9, 11, 13, 15, 17, 19, 21, 23, 26, 28, 30, 32};

// fg over bg (RGB565) at alpha a32 (0..32): the three channels in one 32-bit multiply each.
inline uint16_t fontBlend565(uint16_t fg, uint16_t bg, uint32_t a32) {
  const uint32_t f = (fg | ((uint32_t)fg << 16)) & 0x07E0F81Fu;
  const uint32_t b = (bg | ((uint32_t)bg << 16)) & 0x07E0F81Fu;
  const uint32_t r = ((f * a32 + b * (32 - a32)) >> 5) & 0x07E0F81Fu;
  return (uint16_t)(r | (r >> 16));
}
