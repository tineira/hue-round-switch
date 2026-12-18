#pragma once

#include <stdint.h>
#include "text_style.h"

// The text of the status screens (TIN-1516): which lines each one shows, where and in which
// atlas, and the circle the text must stay inside. ui.h, ota.h and the "Charge battery" screen
// draw from this table; tests/host/test_font.cpp renders every screen and checks that no inked
// pixel reaches the ring. Pure: no hardware headers.

enum StatusScreen : uint8_t {
  ST_BOOT = 0,
  ST_WIFI,
  ST_WIFI_FAIL,
  ST_NO_BRIDGE,
  ST_LOADING,
  ST_PAIRING,
  ST_BUSY,
  ST_ERROR,
  ST_TOKEN,
  ST_UPDATING,
  ST_RESTARTING,
  ST_UPDATE_FAILED,
  ST_CHARGE,
  ST_COUNT
};

struct StatusLine {
  const char *text;  // UTF-8 (the caller folds it to font bytes)
  int16_t cy;        // centre of the capitals (font.h fontBaseline)
  const DispFont *font;
  bool mute;         // the theme's muted colour; else its ink
};

// The circles the status screens draw (ui.h kBtnRadius and kRingInner hold the same values).
static const int16_t kStatusDiscR = 88;   // the disc's two outlines at 88 and 87 px
static const int16_t kStatusRingIn = 104;  // the update ring's inner edge
static const int16_t kStatusRingOut = 118;  // the outer outline ("Update failed")

// Every inked pixel of the screen's text must be closer to the centre than this.
inline int16_t statusTextLimitR(StatusScreen s) {
  switch (s) {
    case ST_UPDATING:
    case ST_RESTARTING:
      return kStatusRingIn;
    case ST_UPDATE_FAILED:
      return kStatusRingOut;
    default:
      return (int16_t)(kStatusDiscR - 1);  // inside the inner outline
  }
}

// The lines of screen s (at most 2). version: the firmware version (boot, Wi-Fi) or the version
// being installed (update screens).
inline uint8_t statusLines(StatusScreen s, const char *version, StatusLine out[2]) {
  const DispFont *small = &kFontStatus;
  const DispFont *large = &kFontStatusLarge;
  switch (s) {
    case ST_BOOT:
      out[0] = {"Round", 92, small, true};
      out[1] = {version, 120, large, false};
      return 2;
    case ST_WIFI:
      out[0] = {"Wi-Fi...", 148, small, false};
      out[1] = {version, 176, small, true};
      return 2;
    case ST_WIFI_FAIL:
      out[0] = {"No Wi-Fi", 148, small, false};
      out[1] = {"Plug the antenna", 168, small, true};
      return 2;
    case ST_NO_BRIDGE:
      out[0] = {"No Bridge", 148, small, false};
      out[1] = {"same LAN as Bridge", 166, small, true};
      return 2;
    case ST_LOADING:
      out[0] = {"Loading...", 148, small, false};
      out[1] = {"Connecting", 166, small, true};
      return 2;
    case ST_PAIRING:
      out[0] = {"Press Bridge button", 148, small, false};
      out[1] = {"on the Hue Bridge", 166, small, true};
      return 2;
    case ST_BUSY:
      out[0] = {"...", 148, small, false};
      return 1;
    case ST_ERROR:
      out[0] = {"Hue error", 148, small, false};
      return 1;
    case ST_TOKEN:
      // The second line is the widest: both lines sit 4 px higher so it clears the ring.
      out[0] = {"Token rejected", 144, small, false};
      out[1] = {"Set a new one in Setup", 162, small, true};
      return 2;
    case ST_UPDATING:
    case ST_RESTARTING:
      out[0] = {s == ST_RESTARTING ? "Restarting" : "Updating", 108, large, false};
      out[1] = {version, 138, small, true};
      return 2;
    case ST_UPDATE_FAILED:
      out[0] = {"Update failed", 120, small, false};
      return 1;
    case ST_CHARGE:
      out[0] = {"Charge battery", 148, small, false};
      return 1;
    default:
      return 0;
  }
}
