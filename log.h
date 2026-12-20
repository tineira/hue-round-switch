#pragma once

// SERIAL_DEBUG in config.h (0 = no USB log). Serial.begin always runs (Improv / HUESET).
#ifndef SERIAL_DEBUG
#define SERIAL_DEBUG 0
#endif

#include <stdint.h>

// Log lines dropped because the USB host was not reading (debug builds; 0 otherwise).
inline uint32_t gLogDropped = 0;
// Bytes of the USB TX ring that log and timing lines always leave free for Improv and HUESET
// replies, which write directly.
static const int kLogTxReserve = 512;

#if SERIAL_DEBUG

#include <Arduino.h>
#include <HWCDC.h>
#include <stdarg.h>

// Debug log lines never wait for the USB host. A host that stays plugged in but stops reading
// (a stalled serial monitor) makes a plain Serial write wait up to 20 x the TX timeout; a few
// such lines per loop pass stalled the switch. A line is written only when the TX buffer has
// room for all of it, otherwise it is dropped and counted (gLogDropped, in the [loop] line).
// availableForWrite only waits for the TX lock, which no gated writer holds for long.
// A line longer than the room left above kLogTxReserve is cut, ending in "...".

inline void logWrite(const char *s, size_t n, bool newline) {
  const size_t need = n + (newline ? 1 : 0);
  if (!need) {
    return;
  }
  // No USB host seen (the core's SOF monitor, a plain read): drop without touching the TX lock or
  // the ring, so a link that is up on paper but not read never stalls the loop or a job.
  if (!HWCDC::isPlugged()) {
    gLogDropped++;
    return;
  }
  const int room = Serial.availableForWrite() - kLogTxReserve;
  if (room < 16) {
    gLogDropped++;
    return;
  }
  if ((size_t)room < need) {
    // Too long for the room left: send what fits, marked as cut.
    const size_t keep = (size_t)room - 5;
    Serial.write((const uint8_t *)s, keep < n ? keep : n);
    Serial.write((const uint8_t *)"...", 3);
    Serial.write((uint8_t)'\n');
    gLogDropped++;
    return;
  }
  if (n) {
    Serial.write((const uint8_t *)s, n);
  }
  if (newline) {
    Serial.write((uint8_t)'\n');
  }
}

inline void logPrintf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
inline void logPrintf(const char *fmt, ...) {
  char buf[256];
  va_list ap;
  va_start(ap, fmt);
  const int n = vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  if (n > 0) {
    logWrite(buf, n < (int)sizeof(buf) ? (size_t)n : sizeof(buf) - 1, false);
  }
}

inline void logLine(const char *s) { logWrite(s ? s : "", s ? strlen(s) : 0, true); }
inline void logLine(const String &s) { logWrite(s.c_str(), s.length(), true); }

#define LOG(...) logPrintf(__VA_ARGS__)
#define LOGS(s) logPrintf("%s", s)
#define LOGLN(s) logLine(s)
#else
#define LOG(...) ((void)0)
#define LOGS(s) ((void)0)
#define LOGLN(s) ((void)0)
#endif
