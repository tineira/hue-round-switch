#pragma once

#include <WiFi.h>
#include "hue.h"
#include "hue_discover.h"
#include "pages.h"
#include "recipes.h"

// Round declares no GPIO. The register's channels[] is empty.
// Physical BOOT (GPIO 0, 3 s) is still Hue re-pair, not a recipe.

static const int kBootPin = 0;
static const unsigned long kDebounceMs = 50;

struct BootRuntime {
  int lastReading;
  int stable;
  unsigned long lastChangeMs;
  unsigned long pressStartMs;
  bool longPressHandled;
  bool primed;
};

inline BootRuntime gBoot;
inline bool gBootPairWant = false;

inline void channelsAppendJson(String &out) { out += "[]"; }

inline void bootBegin() {
  pinMode(kBootPin, INPUT_PULLUP);
  const int v = digitalRead(kBootPin);
  gBoot.lastReading = v;
  gBoot.stable = v;
  gBoot.lastChangeMs = millis();
  gBoot.pressStartMs = 0;
  gBoot.longPressHandled = false;
  gBoot.primed = true;
}

inline void bootPoll(unsigned long now) {
  if (!gBoot.primed) {
    return;
  }
  const int reading = digitalRead(kBootPin);
  if (reading != gBoot.lastReading) {
    gBoot.lastChangeMs = now;
    gBoot.lastReading = reading;
  }
  if ((now - gBoot.lastChangeMs) < kDebounceMs) {
    return;
  }

  if (reading == LOW && gBoot.stable == LOW && gBoot.pressStartMs && !gBoot.longPressHandled &&
      (now - gBoot.pressStartMs) >= kLongPressMs) {
    gBoot.longPressHandled = true;
    if (gWifiStaForgotten || WiFi.status() != WL_CONNECTED) {
      LOGLN("Re-pair skipped: WiFi down");
    } else if (huePairBusy()) {
      LOGLN("Re-pair skipped: already pairing");
    } else {
      // The loop hands it to the hueJob task (same path as HUEPAIR).
      gBootPairWant = true;
    }
    return;
  }

  if (reading == gBoot.stable) {
    return;
  }
  gBoot.stable = reading;
  if (reading == LOW) {
    // From the first reading that saw it down: while dark on battery the loop runs about once a
    // second, so the debounce alone would add a second to the 3 s hold.
    gBoot.pressStartMs = gBoot.lastChangeMs ? gBoot.lastChangeMs : now;
    gBoot.longPressHandled = false;
    return;
  }
  gBoot.pressStartMs = 0;
}
