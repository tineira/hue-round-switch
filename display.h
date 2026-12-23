#pragma once

#include <Arduino_GFX_Library.h>
#include <SPI.h>
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_memory_utils.h"
#include "json_util.h"
#include "perf.h"
#include "crumb.h"
#include "font.h"

// Round Display for XIAO: GC9A01 240×240. Seeed pins (no global User_Setup).
//
// Drawing goes into a retained 240×240 canvas in PSRAM, never straight to the panel. The canvas
// marks the 8×8 tiles each draw touches; dispCommit() sends only the tiles whose pixels really
// changed (a hash per tile of what the panel holds), in one SPI transaction. ui.h and ota.h use
// the disp* calls and the text helpers below and never see Arduino_GFX or the panel.
//
// Contract (a later renderer must keep it): the surface is retained; nothing reaches the panel
// before dispCommit(); draws between two commits appear together; callers never mark damage.
// Only the Arduino loop task draws and commits.

static const int16_t kScreenW = 240;
static const int16_t kScreenH = 240;
static const int16_t kScreenCx = 120;
static const int16_t kScreenCy = 120;
static const int kPinLcdDc = D3;
static const int kPinLcdCs = D1;
static const int kPinLcdBl = D6;
static const int kPinSdCs = D2;  // Round Display SD slot: held high, never used

// The one SPI clock. APB is 80 MHz, so the steps are 80, 40, 26.7, 20 MHz.
#ifndef DISPLAY_SPI_HZ
#define DISPLAY_SPI_HZ 80000000
#endif
static const int32_t kLcdSpiHz = DISPLAY_SPI_HZ;
// After sleep out: GRAM writes from 5 ms, backlight only after the panel's 120 ms settle time
// (GC9A01_SLPOUT_DELAY), so a not-yet-stable image is never lit.
static const uint32_t kLcdWakeSettleMs = 5;
static const uint32_t kLcdWakeBlMs = 120;

static const int kDispTilePx = 8;
static const int kDispTiles = 30;  // 240 / 8

inline Arduino_DataBus *gLcdBus = nullptr;
inline Arduino_TFT *gPanel = nullptr;
inline bool gDisplayOk = false;

inline uint32_t gDispDirty[kDispTiles];    // bit tx of row ty: touched since the last commit
inline uint32_t gDispVisible[kDispTiles];  // tiles that intersect the round glass
inline uint32_t *gDispTileHash = nullptr;  // 900 hashes of what the panel holds, in PSRAM
inline bool gDispDirtyAny = false;
inline bool gDispForce = true;  // panel content unknown: resend every visible tile
inline bool gDispBlPending = false;
inline uint32_t gDispWakeMs = 0;
inline bool gDispWakeSettle = false;
inline bool gDispWakeFrameSent = false;

inline void dispMark(int16_t x, int16_t y, int16_t w, int16_t h) {  // clipped, w and h >= 1
  const int tx0 = x >> 3;
  const int tx1 = (x + w - 1) >> 3;
  const uint32_t mask = (0xFFFFFFFFu >> (31 - tx1)) & (0xFFFFFFFFu << tx0);
  const int ty1 = (y + h - 1) >> 3;
  for (int ty = y >> 3; ty <= ty1; ty++) {
    gDispDirty[ty] |= mask;
  }
  gDispDirtyAny = true;
}

// Clip a span to the screen; false when nothing is left.
inline bool dispClipSpan(int16_t &a, int16_t &len, int16_t max) {
  if (len < 0) {
    a = a + len + 1;
    len = -len;
  }
  if (len == 0 || a >= max || a + len <= 0) {
    return false;
  }
  if (a < 0) {
    len += a;
    a = 0;
  }
  if (a + len > max) {
    len = max - a;
  }
  return len > 0;
}

// Arduino_Canvas with damage: every shape the UI uses ends in one of these four leaves
// (fillScreen/fillRect, drawCircle/pixels, fillCircle/fillArc/hlines, text glyphs as pixels). The bitmap
// calls (draw16bitRGBBitmap, drawIndexedBitmap, ...) write the framebuffer without marking:
// do not use them through disp*.
class DispCanvas final : public Arduino_Canvas {
 public:
  DispCanvas() : Arduino_Canvas(kScreenW, kScreenH, nullptr) {}

  // The framebuffer goes to PSRAM explicitly: the library's aligned_alloc may fall back to
  // internal RAM and take 115 KB from Wi-Fi and TLS. false = no PSRAM; begin() then uses the
  // library's own allocation and the boot log says where it landed.
  bool allocPsram() {
    if (!_framebuffer) {
      _framebuffer = (uint16_t *)heap_caps_aligned_alloc(16, (size_t)kScreenW * kScreenH * 2, MALLOC_CAP_SPIRAM);
    }
    return _framebuffer != nullptr;
  }

  void writePixelPreclipped(int16_t x, int16_t y, uint16_t color) override {
    gDispDirty[y >> 3] |= 1u << (x >> 3);
    gDispDirtyAny = true;
    Arduino_Canvas::writePixelPreclipped(x, y, color);
  }
  void writeFastHLine(int16_t x, int16_t y, int16_t w, uint16_t color) override {
    int16_t cx = x, cw = w;
    if (y >= 0 && y < kScreenH && dispClipSpan(cx, cw, kScreenW)) {
      dispMark(cx, y, cw, 1);
    }
    Arduino_Canvas::writeFastHLine(x, y, w, color);
  }
  void writeFastVLine(int16_t x, int16_t y, int16_t h, uint16_t color) override {
    int16_t cy = y, ch = h;
    if (x >= 0 && x < kScreenW && dispClipSpan(cy, ch, kScreenH)) {
      dispMark(x, cy, 1, ch);
    }
    Arduino_Canvas::writeFastVLine(x, y, h, color);
  }
  void writeFillRectPreclipped(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) override {
    if (w > 0 && h > 0) {
      dispMark(x, y, w, h);
    }
    Arduino_Canvas::writeFillRectPreclipped(x, y, w, h, color);
  }
};

inline DispCanvas *gCanvas = nullptr;

inline constexpr uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
  return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

// D6 = GPIO43 = U0TXD. Pull-up R18 on the Round: if the pad floats, the backlight stays ON.
// power.h: full CPU speed and no light sleep until the next loop pass. The display SPI is clocked
// from the APB, which drops below 80 MHz when both cores idle and no lock asks for full speed
// (TIN-1797); a frame waits on DMA, so dispCommit() takes it. Loop task only.
inline void powerCpuFull();

// On: analogWrite (LEDC, from the XTAL in this core). Off: the pad back on plain GPIO, written low,
// then held so the UART does not drive it HIGH again. Every off call writes it again (the loop
// asks for off on every dark pass, ui.h): holding only the earlier level kept the backlight lit
// on 0.14.0 (Round 2, 2026-12-19), and LEDC asked for duty 0 and then held at once could latch the
// last PWM level HIGH (fix check 3). pinMode detaches LEDC the first time; later dark passes find
// the pad on GPIO already, so nothing is attached or detached once a second.
inline int8_t gDispBlState = -1;  // -1 unknown (boot), 0 off, 1 on
inline void displayBl(bool on) {
  const gpio_num_t pin = static_cast<gpio_num_t>(kPinLcdBl);
  gDispBlState = on ? 1 : 0;
  gpio_hold_dis(pin);
  pinMode(kPinLcdBl, OUTPUT);
  if (!on) {
    digitalWrite(kPinLcdBl, LOW);
    gpio_hold_en(pin);
    return;
  }
  gpio_set_drive_capability(pin, GPIO_DRIVE_CAP_3);
  analogWrite(kPinLcdBl, 255);
}

// ---------------------------------------------------------------- damage and commit

// Tiles with at least one pixel centre within the glass radius (+1 px). The corners outside the
// round glass are never sent.
inline void dispBuildVisible() {
  const float r = 121.0f;
  for (int ty = 0; ty < kDispTiles; ty++) {
    uint32_t m = 0;
    for (int tx = 0; tx < kDispTiles; tx++) {
      const float x0 = tx * 8 + 0.5f, x1 = x0 + 7.0f;
      const float y0 = ty * 8 + 0.5f, y1 = y0 + 7.0f;
      const float c = kScreenCx;
      const float nx = c < x0 ? x0 : (c > x1 ? x1 : c);
      const float ny = c < y0 ? y0 : (c > y1 ? y1 : c);
      if ((nx - c) * (nx - c) + (ny - c) * (ny - c) <= r * r) {
        m |= 1u << tx;
      }
    }
    gDispVisible[ty] = m;
  }
}

// Hashes every tile of tile row ty whose bit is set in mask, into out[tx]. It walks the 8 pixel
// rows once, left to right, so the PSRAM reads are sequential (one tile at a time would stride
// 480 B per row and miss the cache on every row). Per tile the words are mixed in the same order
// as a tile-by-tile walk: row by row, 4 words per row.
inline void dispHashTileRow(const uint16_t *fb, int ty, uint32_t mask, uint32_t *out) {
  uint32_t bits = mask;
  while (bits) {
    const int tx = __builtin_ctz(bits);
    bits &= bits - 1;
    out[tx] = 0x811C9DC5u;
  }
  const uint32_t *row = (const uint32_t *)(fb + ty * 8 * kScreenW);
  for (int r = 0; r < 8; r++, row += kScreenW / 2) {
    bits = mask;
    while (bits) {
      const int tx = __builtin_ctz(bits);
      bits &= bits - 1;
      const uint32_t *p = row + tx * 4;
      uint32_t h = out[tx];
      for (int i = 0; i < 4; i++) {
        uint32_t k = p[i] * 0xCC9E2D51u;
        k = (k << 15) | (k >> 17);
        k *= 0x1B873593u;
        h ^= k;
        h = (h << 13) | (h >> 19);
        h = h * 5 + 0xE6546B64u;
      }
      out[tx] = h;
    }
  }
  bits = mask;
  while (bits) {
    const int tx = __builtin_ctz(bits);
    bits &= bits - 1;
    out[tx] ^= out[tx] >> 16;
  }
}

#include "display_dma.h"

inline void dispSendRect(uint16_t *fb, int x, int y, int w, int h) {  // w, h multiples of 8
  gPanel->writeAddrWindow(x, y, w, h);
  uint16_t *row = fb + y * kScreenW + x;
  if (w >= 32) {
    for (int r = 0; r < h; r++, row += kScreenW) {
      gPanel->writePixels(row, w);
    }
    return;
  }
  // Narrow rectangle: pack rows so every FIFO load is full.
  uint16_t acc[32];
  int n = 0;
  for (int r = 0; r < h; r++, row += kScreenW) {
    memcpy(acc + n, row, w * 2);
    n += w;
    if (n + w > 32) {
      gPanel->writePixels(acc, n);
      n = 0;
    }
  }
  if (n) {
    gPanel->writePixels(acc, n);
  }
}

// The panel content is unknown (after sleep out): the next commit resends every visible tile.
inline void dispInvalidate() {
  gDispForce = true;
}

inline void dispBlTick() {
  if (!gDispBlPending) {
    return;
  }
  const uint32_t since = millis() - gDispWakeMs;
  // Normally on once the frame is out and the panel has settled; never later than 150 ms after
  // the wake, even if no frame was sent.
  if ((gDispWakeFrameSent && since >= kLcdWakeBlMs) || since >= kLcdWakeBlMs + 30) {
    gDispBlPending = false;
    displayBl(true);
  }
}

// Sends what changed since the last commit, in one SPI transaction, top to bottom. Returns at
// once when nothing was drawn.
inline void dispCommit() {
  dispBlTick();
  if (!gDisplayOk || !gCanvas || (!gDispDirtyAny && !gDispForce)) {
    return;
  }
  powerCpuFull();  // the SPI clock assumes an 80 MHz APB
#if DISPLAY_TIMING
  const uint32_t t0 = micros();
#endif
  uint16_t *fb = gCanvas->getFramebuffer();
  uint32_t send[kDispTiles];
  uint32_t tilesChecked = 0;
  bool any = false;
  const bool force = gDispForce;
  for (int ty = 0; ty < kDispTiles; ty++) {
    uint32_t m = (force ? 0xFFFFFFFFu : gDispDirty[ty]) & gDispVisible[ty];
    uint32_t hashes[kDispTiles];
    CRUMB_STEP(STEP_COMMIT_HASH);
    if (m) {
      dispHashTileRow(fb, ty, m, hashes);
    }
    uint32_t bits = m;
    while (bits) {
      const int tx = __builtin_ctz(bits);
      bits &= bits - 1;
      tilesChecked++;
      const uint32_t h = hashes[tx];
      uint32_t &stored = gDispTileHash[ty * kDispTiles + tx];
      if (!force && h == stored) {
        m &= ~(1u << tx);
      } else {
        stored = h;
      }
    }
    send[ty] = m;
    gDispDirty[ty] = 0;
    any = any || m;
  }
  gDispDirtyAny = false;
  gDispForce = false;
  if (!any) {
    PERF_FLUSH(0, 0, tilesChecked, micros() - t0);
    return;
  }
  if (gDispWakeSettle) {
    gDispWakeSettle = false;
    const uint32_t since = millis() - gDispWakeMs;
    if (since < kLcdWakeSettleMs) {
      delay(kLcdWakeSettleMs - since);
    }
  }
  uint32_t px = 0, rects = 0;
  CRUMB_STEP(STEP_COMMIT_SEND);
  gPanel->startWrite();
  int ty = 0;
  while (ty < kDispTiles && gDisplayOk) {  // gDisplayOk drops only if the SPI bus got stuck
    const uint32_t m = send[ty];
    if (!m) {
      ty++;
      continue;
    }
    int rows = 1;
    while (ty + rows < kDispTiles && send[ty + rows] == m) {
      rows++;
    }
    uint32_t bits = m;
    while (bits) {
      const int tx0 = __builtin_ctz(bits);
      int run = 0;
      while (tx0 + run < kDispTiles && (bits & (1u << (tx0 + run)))) {
        bits &= ~(1u << (tx0 + run));
        run++;
      }
#if DISPLAY_DMA
      const int rx = tx0 * 8, ry = ty * 8, rw = run * 8, rh = rows * 8;
      if (gDispDmaOk && (uint32_t)rw * rh >= kDispDmaMinRectPx) {
        gPanel->writeAddrWindow(rx, ry, rw, rh);
        if (!dispDmaSendRect(fb, rx, ry, rw, rh)) {
          if (gDispDmaBusStuck) {
            gDisplayOk = false;  // the FIFO path would hang: stop drawing, keep the loop alive
            break;
          }
          // DMA failed part-way: raise and lower CS so the panel drops any partial byte, then
          // send the whole rectangle again by the FIFO path (RAMWR restarts at its first pixel).
          gPanel->endWrite();
          gPanel->startWrite();
          dispSendRect(fb, rx, ry, rw, rh);
          dispInvalidate();  // and resend every tile at the next commit, to be sure
        }
      } else {
        dispSendRect(fb, rx, ry, rw, rh);
      }
#else
      dispSendRect(fb, tx0 * 8, ty * 8, run * 8, rows * 8);
#endif
      px += (uint32_t)run * rows * 64;
      rects++;
    }
    ty += rows;
  }
  gPanel->endWrite();
  gDispWakeFrameSent = true;
  dispBlTick();
  PERF_FLUSH(px, rects, tilesChecked, micros() - t0);
#if DISPLAY_TIMING && DISPLAY_DMA
  if (gDispDmaBufs) {
    perfPrintf("[disp]   dma %lu buffers, cpu waited %lu us for the wire, crc checks %lu, bad %lu\n",
                  (unsigned long)gDispDmaBufs, (unsigned long)gDispDmaWaitUs, (unsigned long)gDispDmaCrcChecks,
                  (unsigned long)gDispDmaCrcBad);
  }
  gDispDmaBufs = 0;
  gDispDmaWaitUs = 0;
#endif
}

// ---------------------------------------------------------------- primitives (canvas only)

inline void dispFill(uint16_t color) {
  if (gCanvas) {
    gCanvas->fillScreen(color);
  }
}
inline void dispHLine(int16_t x, int16_t y, int16_t w, uint16_t color) {
  if (gCanvas) {
    gCanvas->drawFastHLine(x, y, w, color);
  }
}
inline void dispFillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) {
  if (gCanvas) {
    gCanvas->fillRect(x, y, w, h, color);
  }
}
inline void dispFillCircle(int16_t cx, int16_t cy, int16_t r, uint16_t color) {
  if (gCanvas) {
    gCanvas->fillCircle(cx, cy, r, color);
  }
}
inline void dispDrawCircle(int16_t cx, int16_t cy, int16_t r, uint16_t color) {
  if (gCanvas) {
    gCanvas->drawCircle(cx, cy, r, color);
  }
}
// 0° = 3 o'clock, clockwise (Arduino_GFX fillArc).
inline void dispFillArc(int16_t cx, int16_t cy, int16_t rOuter, int16_t rInner, float startDeg, float endDeg,
                        uint16_t color) {
  if (gCanvas) {
    gCanvas->fillArc(cx, cy, rOuter, rInner, startDeg, endDeg, color);
  }
}

// Pixels for a face that knows its own (sea.h): in bounds by contract, damage marked once per span.
inline void dispVSpan(int16_t x, int16_t y0, int16_t y1, uint16_t color) {
  dispMark(x, y0, 1, (int16_t)(y1 - y0 + 1));
  uint16_t *p = gCanvas->getFramebuffer() + y0 * kScreenW + x;
  for (int16_t y = y0; y <= y1; y++, p += kScreenW) {
    *p = color;
  }
}
inline uint16_t dispPixel(int16_t x, int16_t y) { return gCanvas->getFramebuffer()[y * kScreenW + x]; }
inline void dispSetPixel(int16_t x, int16_t y, uint16_t color) { gCanvas->writePixelPreclipped(x, y, color); }

// ---------------------------------------------------------------- lifecycle

// lit = false: the backlight stays off (the chip restart after an hour without a network).
inline bool displayBegin(bool lit = true) {
  pinMode(kPinSdCs, OUTPUT);
  digitalWrite(kPinSdCs, HIGH);
  displayBl(lit);

  if (!gLcdBus) {
    gLcdBus = new Arduino_ESP32SPI(kPinLcdDc, kPinLcdCs, SCK, MOSI, GFX_NOT_DEFINED, FSPI);  // write-only: half duplex
  }
  if (!gPanel) {
    gPanel = new Arduino_GC9A01(gLcdBus, GFX_NOT_DEFINED, 0 /* rotation */, true /* IPS */);
  }
  if (!gPanel->begin(kLcdSpiHz)) {
    LOGLN("display begin failed");
    gDisplayOk = false;
    return false;
  }
  if (!gCanvas) {
    gCanvas = new DispCanvas();
  }
  if (!gDispTileHash) {
    gDispTileHash = (uint32_t *)heap_caps_calloc(kDispTiles * kDispTiles, sizeof(uint32_t), MALLOC_CAP_SPIRAM);
  }
  if (gCanvas && !gCanvas->allocPsram()) {
    LOGLN("display: no PSRAM for the canvas, using internal RAM");
  }
  if (!gCanvas || !gCanvas->begin(GFX_SKIP_OUTPUT_BEGIN) || !gDispTileHash) {
    LOGLN("display canvas alloc failed");
    gDisplayOk = false;
    return false;
  }
  dispBuildVisible();
#if DISPLAY_DMA
  // DMA self-test inside the library's SPI transaction (clock, mode, lock) but with the panel
  // deselected, so the test bytes never reach it.
  gPanel->startWrite();
  digitalWrite(kPinLcdCs, HIGH);
  gDispDmaOk = dispDmaBegin(kLcdSpiHz);
  gPanel->endWrite();
  if (gDispDmaBusStuck) {
    LOGLN("display: SPI bus stuck after the DMA self-test");
    gDisplayOk = false;
    return false;
  }
#endif
  gDisplayOk = true;
  LOG("[disp] GC9A01 SPI %ld Hz, canvas in %s\n", (long)kLcdSpiHz,
      esp_ptr_external_ram(gCanvas->getFramebuffer()) ? "PSRAM" : "internal RAM");
  dispFill(RGB565_BLACK);
  dispInvalidate();
  dispCommit();
  return true;
}

inline void displayIdlePanel() {
  gDispBlPending = false;
  gDispWakeSettle = false;
  displayBl(false);
  if (gDisplayOk) {
    dispFill(RGB565_BLACK);
    dispCommit();
    gPanel->displayOff();  // sleep in + the library's wait, as before
  }
  displayBl(false);
}

// Sleep out without the library's 120 ms wait: the next commit writes the frame kLcdWakeSettleMs
// later, and dispBlTick switches the backlight on kLcdWakeBlMs after the wake, so the page
// appears finished and the panel is stable when it is lit.
inline void displayWakePanel() {
  powerCpuFull();
  if (!gDisplayOk) {
    displayBl(true);
    return;
  }
  gLcdBus->sendCommand(GC9A01_SLPOUT);
  gDispWakeMs = millis();
  gDispWakeSettle = true;
  gDispWakeFrameSent = false;
  gDispBlPending = true;
  dispInvalidate();
}


// ---------------------------------------------------------------- text (TIN-1509)

// Text arrives as UTF-8 (names keep ñ, é, ...). The atlases (font.h) are indexed by font byte,
// so every string goes through circleToCp437 before it is measured or drawn. Glyphs are blended
// over what the canvas already holds and written through the canvas leaf, which marks damage.
static const size_t kDisplayTextMax = 64;

inline int16_t gDispTextY0 = 0;               // rows text may draw on: [gDispTextY0, gDispTextY1]
inline int16_t gDispTextY1 = kScreenH - 1;

// s in font bytes; the pen starts at x on baseline y. Clipped to the screen and the text rows.
inline void dispTextDraw(const DispFont &f, const char *s, int16_t x, int16_t baseline, uint16_t color) {
  uint16_t *fb = gCanvas->getFramebuffer();
  const int16_t yLo = gDispTextY0 < 0 ? 0 : gDispTextY0;
  const int16_t yHi = gDispTextY1 >= kScreenH ? (int16_t)(kScreenH - 1) : gDispTextY1;
  // The walk and the clipping are font.h's (host-tested); this blends each pixel into the canvas.
  fontDraw(f, s, x, baseline, 0, (int16_t)(kScreenW - 1), yLo, yHi, [&](int16_t px, int16_t y, uint8_t a) {
    const uint16_t out = a == 15 ? color : fontBlend565(color, fb[y * kScreenW + px], kFontAlpha32[a]);
    gCanvas->writePixelPreclipped(px, y, out);
  });
}

// s is already in font bytes. Centred on x = kScreenCx by its ink, on cy by its capitals.
inline void displayTextCenterCp437(const char *s, int16_t cy, const DispFont &f, uint16_t color) {
  if (!gDisplayOk || !gCanvas || !s) {
    return;
  }
  dispTextDraw(f, s, fontCenterX(f, s, kScreenCx), fontBaseline(f, cy), color);
}

inline void displayTextCenter(const char *s, int16_t cy, const DispFont &f, uint16_t color) {
  if (!gDisplayOk || !gCanvas || !s) {
    return;
  }
  char buf[kDisplayTextMax];
  circleToCp437(buf, sizeof(buf), s);
  displayTextCenterCp437(buf, cy, f, color);
}

// Text drawn after this keeps to rows y0..y1 (each pixel row is clipped on its own, so text cut
// by the Fill edge is split exactly). Horizontal limits stay the screen's.
inline void dispTextClipRows(int16_t y0, int16_t y1) {
  gDispTextY0 = y0;
  gDispTextY1 = y1;
}

inline void dispTextClipReset() {
  gDispTextY0 = 0;
  gDispTextY1 = kScreenH - 1;
}

// UTF-8 in. Cut to maxW of ink with the ellipsis rule (font.h fontFitEllipsis). Returns false
// if not even minChars average letters fit (skip the scene).
inline bool displayTextEllipsis(const char *s, int16_t cy, const DispFont &f, uint16_t color, int16_t maxW,
                               uint8_t minChars = 1) {
  if (!gDisplayOk || !gCanvas || !s || !s[0] || maxW < 6) {
    return false;
  }
  char buf[kDisplayTextMax];
  circleToCp437(buf, sizeof(buf), s);
  if (!buf[0] || !fontFitEllipsis(f, buf, maxW, minChars)) {
    return false;
  }
  displayTextCenterCp437(buf, cy, f, color);
  return true;
}
