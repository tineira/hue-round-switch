#pragma once

// Pixel transport by DMA (TIN-1502). Included by display.h after gPanel and kScreenW.
//
// Arduino_ESP32SPI sends pixels by CPU, 32 at a time through the SPI FIFO, and polls after each
// load: on the board that overhead was as large as the wire time itself. Here the pixel payload of
// a rectangle goes out by GDMA from two internal-RAM bounce buffers: while one buffer is on the
// wire, the CPU copies the next rows from the PSRAM canvas into the other (byte-swapped to the
// panel's big-endian RGB565, the same bytes writePixels would send).
//
// Commands and address windows stay on the library's FIFO path, and CS is a GPIO the library holds
// low for the whole commit, so a RAMWR stream continues across DMA transactions. The flush is
// still synchronous: dispCommit returns when the pixels are out. No interrupt, no task: the loop
// polls the transaction-done bit, which keeps the library's SPI lock and the flash-cache rules
// exactly as in the FIFO path.
//
// Anything wrong (allocation, a transfer that does not finish, the boot self-test) switches the
// DMA off until restart; the FIFO path (dispSendRect) is the fallback at run time, and
// DISPLAY_DMA 0 builds without this file's code.

#ifndef DISPLAY_DMA
#define DISPLAY_DMA 1
#endif

#if DISPLAY_DMA

#include "esp_private/gdma.h"
#include "hal/dma_types.h"
#include "hal/spi_ll.h"
#include "soc/spi_struct.h"

// Arduino-ESP32 3.3.12 (ESP-IDF 5.5): esp_private/gdma.h and hal/spi_ll.h are not a stable API.
// A core update must pass the boot self-test again ("[disp] dma self-test ok").
#if !defined(ESP_ARDUINO_VERSION_MAJOR) || ESP_ARDUINO_VERSION_MAJOR != 3 || ESP_ARDUINO_VERSION_MINOR != 3
#error "display_dma.h was checked against Arduino-ESP32 3.3.x only; re-run the DMA self-test before changing the core"
#endif

static const int kDispDmaBufPx = 1024;            // 2 × 2 KB internal RAM
static const uint32_t kDispDmaMinRectPx = 512;    // smaller rectangles: FIFO path (not worth a setup)
static const uint32_t kDispDmaTimeoutUs = 20000;  // one 2 KB buffer takes 0.2 ms at 80 MHz, 0.4 at 40

inline gdma_channel_handle_t gDispDma = nullptr;
inline uint32_t *gDispDmaBuf[2] = {nullptr, nullptr};
inline dma_descriptor_t gDispDmaDesc;  // internal .bss: GDMA cannot read descriptors from PSRAM
inline bool gDispDmaOk = false;
// A stalled transfer left the SPI peripheral busy: the FIFO path would spin forever in the
// library's poll, so the display stops being updated (the switch keeps working) until restart.
inline bool gDispDmaBusStuck = false;
#if DISPLAY_TIMING
inline uint32_t gDispDmaBufs = 0;      // buffers sent in the current commit
inline uint32_t gDispDmaWaitUs = 0;    // time the CPU waited for the wire (refill was faster)
inline uint32_t gDispDmaCrcChecks = 0; // commits whose bounce-buffer CRC was compared with the canvas
inline uint32_t gDispDmaCrcBad = 0;
#endif

inline spi_dev_t *dispDmaHw() { return &GPSPI2; }

// Copies `rows` rows of a rectangle from the canvas into buffer i, as big-endian RGB565 (each
// 16-bit pixel's bytes swapped, two pixels per word). x and w are multiples of 8, so every row
// starts 16-byte aligned in the canvas.
inline uint32_t dispDmaFill(int i, const uint16_t *fb, int x, int y, int w, int rows) {
  uint32_t *dst = gDispDmaBuf[i];
  const uint32_t *row = (const uint32_t *)(fb + y * kScreenW + x);
  const int words = w / 2;
  for (int r = 0; r < rows; r++, row += kScreenW / 2) {
    for (int k = 0; k < words; k++) {
      const uint32_t v = row[k];
      *dst++ = ((v & 0xFF00FF00u) >> 8) | ((v & 0x00FF00FFu) << 8);
    }
  }
  return (uint32_t)rows * w * 2;
}

inline void dispDmaStart(int i, uint32_t bytes) {
  spi_dev_t *hw = dispDmaHw();
  gdma_reset(gDispDma);
  spi_ll_dma_tx_fifo_reset(hw);
  spi_ll_outfifo_empty_clr(hw);
  spi_ll_clear_intr(hw, SPI_LL_INTR_TRANS_DONE);
  gDispDmaDesc.dw0.size = bytes;
  gDispDmaDesc.dw0.length = bytes;
  gDispDmaDesc.dw0.suc_eof = 1;
  gDispDmaDesc.dw0.owner = DMA_DESCRIPTOR_BUFFER_OWNER_DMA;
  gDispDmaDesc.buffer = gDispDmaBuf[i];
  gDispDmaDesc.next = nullptr;
  spi_ll_dma_tx_enable(hw, true);
  gdma_start(gDispDma, (intptr_t)&gDispDmaDesc);
  spi_ll_set_mosi_bitlen(hw, bytes * 8);
  spi_ll_apply_config(hw);
  spi_ll_user_start(hw);
}

// Back to the state the library's FIFO path expects: DMA off, CPU FIFO reset, no transfer running.
inline void dispDmaToFifo() {
  spi_dev_t *hw = dispDmaHw();
  spi_ll_dma_tx_enable(hw, false);
  spi_ll_cpu_tx_fifo_reset(hw);
  spi_ll_clear_intr(hw, SPI_LL_INTR_TRANS_DONE);
}

// false: the transfer did not finish in time. The DMA is stopped and switched off for good.
inline bool dispDmaWait() {
  spi_dev_t *hw = dispDmaHw();
  const uint32_t t0 = micros();
  while (!spi_ll_usr_is_done(hw) || hw->cmd.usr) {
    if (micros() - t0 > kDispDmaTimeoutUs) {
      gdma_stop(gDispDma);
      gdma_reset(gDispDma);
      dispDmaToFifo();
      const uint32_t t1 = micros();
      while (hw->cmd.usr && micros() - t1 < 5000) {
      }
      gDispDmaOk = false;
      if (hw->cmd.usr) {
        gDispDmaBusStuck = true;
        LOGLN("[disp] dma transfer stalled and the SPI bus stays busy: display stopped until restart");
      } else {
        LOGLN("[disp] dma transfer stalled: DMA off, FIFO path until restart");
      }
      return false;
    }
  }
#if DISPLAY_TIMING
  gDispDmaWaitUs += micros() - t0;
#endif
  return true;
}

#if DISPLAY_TIMING
inline uint32_t dispCrc32(uint32_t crc, const uint8_t *p, uint32_t n) {
  crc = ~crc;
  while (n--) {
    crc ^= *p++;
    for (int b = 0; b < 8; b++) {
      crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
  }
  return ~crc;
}
// What the FIFO path would send for the same rectangle, built straight from the canvas.
inline uint32_t dispCrcRectFromCanvas(uint32_t crc, const uint16_t *fb, int x, int y, int w, int h) {
  for (int r = 0; r < h; r++) {
    const uint16_t *row = fb + (y + r) * kScreenW + x;
    for (int k = 0; k < w; k++) {
      const uint8_t be[2] = {(uint8_t)(row[k] >> 8), (uint8_t)row[k]};
      crc = dispCrc32(crc, be, 2);
    }
  }
  return crc;
}
#endif

// Sends one rectangle's pixels by DMA. The address window must already be set (RAMWR sent).
// false: the DMA failed part-way; the caller resends the rectangle by the FIFO path.
inline bool dispDmaSendRect(uint16_t *fb, int x, int y, int w, int h) {
  const int rowsPerBuf = kDispDmaBufPx / w;  // w <= 240, so at least 4 rows
#if DISPLAY_TIMING
  // The first commits after boot also check that the bounce buffers hold exactly the bytes the
  // FIFO path would send (stride, row order, byte order): nobody can look at the screen in a run.
  const bool check = gDispDmaCrcChecks < 20;
  uint32_t crcDma = 0;
#endif
  int row = 0;
  int cur = 0;
  int rows = h < rowsPerBuf ? h : rowsPerBuf;
  uint32_t bytes = dispDmaFill(cur, fb, x, y, w, rows);
  while (true) {
#if DISPLAY_TIMING
    if (check) {
      crcDma = dispCrc32(crcDma, (const uint8_t *)gDispDmaBuf[cur], bytes);
    }
    gDispDmaBufs++;
#endif
    dispDmaStart(cur, bytes);
    row += rows;
    const int next = cur ^ 1;
    uint32_t nextBytes = 0;
    int nextRows = 0;
    if (row < h) {
      nextRows = (h - row) < rowsPerBuf ? (h - row) : rowsPerBuf;
      nextBytes = dispDmaFill(next, fb, x, y + row, w, nextRows);  // behind the wire
    }
    if (!dispDmaWait()) {
      return false;
    }
    if (row >= h) {
      break;
    }
    cur = next;
    rows = nextRows;
    bytes = nextBytes;
  }
  dispDmaToFifo();
#if DISPLAY_TIMING
  if (check) {
    gDispDmaCrcChecks++;
    if (crcDma != dispCrcRectFromCanvas(0, fb, x, y, w, h)) {
      gDispDmaCrcBad++;
      Serial.printf("[disp] dma crc mismatch on %dx%d at %d,%d\n", w, h, x, y);
    }
  }
#endif
  return true;
}

// Boot self-test, with the panel deselected (CS high: the panel ignores the bus): 20 transfers of
// one full buffer must each finish and take at least their wire time. Then one FIFO command must
// still go through. Any failure keeps the FIFO path.
inline bool dispDmaSelfTest(int32_t spiHz) {
  memset(gDispDmaBuf[0], 0, kDispDmaBufPx * 2);
  const uint32_t bytes = kDispDmaBufPx * 2;
  const uint32_t minUs = (uint32_t)((uint64_t)bytes * 8 * 1000000 / spiHz);
  uint32_t worst = 0, best = 0xFFFFFFFFu;
  for (int n = 0; n < 20; n++) {
    const uint32_t t0 = micros();
    dispDmaStart(0, bytes);
    if (!dispDmaWait()) {
      return false;
    }
    const uint32_t us = micros() - t0;
    worst = us > worst ? us : worst;
    best = us < best ? us : best;
  }
  dispDmaToFifo();
  if (best + 2 < minUs) {
    LOG("[disp] dma self-test failed: %lu us per buffer, wire needs %lu\n", (unsigned long)best,
                  (unsigned long)minUs);
    return false;
  }
  LOG("[disp] dma self-test ok: 20/20, %lu-%lu us per %lu B (wire %lu us)\n", (unsigned long)best,
      (unsigned long)worst, (unsigned long)bytes, (unsigned long)minUs);
  return true;
}

// Called once from displayBegin, after the panel init and before the first frame.
inline bool dispDmaBegin(int32_t spiHz) {
  for (int i = 0; i < 2; i++) {
    if (!gDispDmaBuf[i]) {
      gDispDmaBuf[i] =
          (uint32_t *)heap_caps_aligned_alloc(4, kDispDmaBufPx * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    }
    if (!gDispDmaBuf[i]) {
      LOGLN("[disp] dma: no internal RAM for the buffers, FIFO path");
      return false;
    }
  }
  if (!gDispDma) {
    gdma_channel_alloc_config_t cfg = {};
    cfg.direction = GDMA_CHANNEL_DIRECTION_TX;
    if (gdma_new_ahb_channel(&cfg, &gDispDma) != ESP_OK) {
      gDispDma = nullptr;
      LOGLN("[disp] dma: no GDMA channel, FIFO path");
      return false;
    }
    if (gdma_connect(gDispDma, GDMA_MAKE_TRIGGER(GDMA_TRIG_PERIPH_SPI, 2)) != ESP_OK) {
      LOGLN("[disp] dma: GDMA connect to SPI2 failed, FIFO path");
      gdma_del_channel(gDispDma);
      gDispDma = nullptr;
      return false;
    }
  }
  // Self-test with the panel deselected: the library's CS is a GPIO, high between writes.
  return dispDmaSelfTest(spiHz);
}

#endif  // DISPLAY_DMA
