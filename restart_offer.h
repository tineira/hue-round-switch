#pragma once

// The console's `restart` (console docs/device-api.md, `restart`; contract #125): someone pressed
// Restart, and a poll's 200 carries `"restart":{"boot":"9f2c01ab"}` with the `boot` that poll sent.
// The switch restarts only while that is still its own number for this start, so a repeated or a
// late answer never restarts it twice: every start, and HUECLR, picks another one.
//
// Next to an `ota` offer: the restart is dropped only when that update starts now (it restarts the
// switch anyway). Held back after a failure, the update may need exactly this restart.
//
// Pure: no device includes, so the host tests build it. The console task parses, the loop restarts
// once the switch is idle.

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "json_util.h"

// Whether the poll that sent `sentBoot` was answered with a restart for it. `body` is a whole JSON
// object (the caller checked). Absent, malformed or for another start: no.
inline bool restartParse(const char *body, uint32_t sentBoot) {
  const char *p = body ? strstr(body, "\"restart\":") : nullptr;
  if (!p) {
    return false;
  }
  p += 10;
  while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') {
    p++;
  }
  // No nested objects and no braces in its strings: the block ends at the first '}'.
  const char *end = (*p == '{') ? strchr(p, '}') : nullptr;
  char block[128];
  if (!end || end - p + 2 > static_cast<int>(sizeof(block))) {
    return false;
  }
  const size_t n = static_cast<size_t>(end - p + 1);
  memcpy(block, p, n);
  block[n] = 0;
  char got[16];
  char want[9];
  snprintf(want, sizeof(want), "%08lx", static_cast<unsigned long>(sentBoot));
  return jsonGetString(block, "boot", got, sizeof(got)) && strcmp(got, want) == 0;
}

enum OtaGo : uint8_t {
  OTA_GO = 0,
  OTA_GO_SAME,     // this version is running
  OTA_GO_BLOCKED,  // failed with size or sha: not again until a restart
  OTA_GO_WAIT,     // failed less than retryMs ago
};

// Whether an offered version may be tried now. blocked / failed: "" when there is none.
inline OtaGo otaGo(const char *offered, const char *running, const char *blocked, const char *failed,
                   uint32_t sinceFailMs, uint32_t retryMs) {
  if (strcmp(offered, running) == 0) {
    return OTA_GO_SAME;
  }
  if (strcmp(offered, blocked) == 0) {
    return OTA_GO_BLOCKED;
  }
  if (strcmp(offered, failed) == 0 && sinceFailMs < retryMs) {
    return OTA_GO_WAIT;
  }
  return OTA_GO;
}

// The restart the loop still has to do. Set by the console task after a poll, read by the loop.
struct RestartAsk {
  bool wanted;
  uint32_t boot;
};

// What a poll's 2xx answer leaves to do. asked: restartParse; otaStarted: the offer in the same
// answer was tried. An answer without it withdraws an earlier one (cancelled in the console).
inline RestartAsk restartAfterPoll(bool asked, uint32_t sentBoot, bool otaStarted) {
  return RestartAsk{asked && !otaStarted, sentBoot};
}

// Loop: restart now? bootNow: this start's number now; idle: nothing is under way.
inline bool restartDue(const RestartAsk &a, uint32_t bootNow, bool idle) {
  return a.wanted && a.boot == bootNow && idle;
}
