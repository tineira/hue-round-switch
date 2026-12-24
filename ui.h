#pragma once

#include <math.h>
#include "battery_level.h"
#include "channels.h"
#include "power_policy.h"
#include "status_text.h"
#include "display.h"
#include "fill_dim.h"
#include "unconfirmed.h"
#include "hue_job.h"
#include "pages.h"
#include "recipes.h"
#include "page_target.h"
#include "sea.h"
#include "side_state.h"
#include "tap_sides.h"
#include "text_style.h"
#include "touch.h"
#include "wifi_listen.h"
#include "wifi_report.h"

// English copy. Ready does not teach gestures.

enum UiScreen {
  UI_BOOT = 0,
  UI_WIFI,
  UI_WIFI_FAIL,
  UI_NO_BRIDGE,
  UI_LOADING,
  UI_PAIRING,
  UI_EMPTY,
  UI_READY,
  UI_BUSY,
  UI_ERROR,
  UI_TOKEN,
  UI_UPDATING,  // Update over Wi-Fi (ota.h); touches wait for the restart
};

enum TouchMode { TOUCH_IDLE = 0, TOUCH_CENTER, TOUCH_RING };

// For the timing log (perf.h): which screen a full paint drew.
inline const char *uiScreenName(UiScreen s) {
  static const char *const kNames[] = {"paint boot",  "paint wifi",  "paint wifi fail", "paint no bridge",
                                       "paint loading", "paint pairing", "paint empty", "paint ready",
                                       "paint busy",  "paint error", "paint token",  "paint updating"};
  return (unsigned)s < sizeof(kNames) / sizeof(kNames[0]) ? kNames[s] : "paint";
}

static const int16_t kBtnRadius = 88;
static const int16_t kRingGrabInner = 96;
static const int16_t kRingOuter = 118;
static const int16_t kRingInner = 104;
static_assert(kBtnRadius == kStatusDiscR && kRingInner == kStatusRingIn && kRingOuter == kStatusRingOut,
              "status_text.h checks the status text against these circles");
static const float kLevelStartDeg = 135.0f;
static const float kLevelSpanDeg = 270.0f;
static const int16_t kDotsY = 197;
static_assert(kTapSplitX == kScreenCx, "the sides of a tap are the halves the split face draws");
// INT (D7) stays low while a finger is on the glass; Seeed's driver reads INT high as
// released. 30 ms of INT high ends the touch, even if the chip still repeats the last
// point. A fast double tap is then two touches, not one long press.
static const unsigned long kTouchLiftMs = 30;
static const unsigned long kTouchRearmMs = 15;
// A touch that starts this soon after a double tap fired (measured after its paint) is the
// same finger (the chip let INT go high for a moment), not a third tap: it is ignored until a
// real lift. Without this, the split touch became a tap whose toggle followed the double tap's
// scene and turned it off.
static const unsigned long kTouchAfterDoubleMs = 150;
// The CHSC6X's first report after a new touch-down can still carry the previous touch's point
// (seen on the board: the end of the last dim drag). The touch starts from the point read
// kTouchSettleMs after INT went low, not from the first report.
static const unsigned long kTouchSettleMs = 30;
// A report that jumps farther than this from the last accepted point is held, not used: it is
// accepted only when the next different report lands near it (a real fast move), or when it
// stays put with INT low for kTouchJumpHoldMs. A lone stale or garbage point around the lift
// never moves the level or starts a gesture.
static const int16_t kTouchJumpPx = 48;
// A slow pass between two reports allows a longer real step: the limit grows by this per ms
// since the last accepted report, up to kTouchJumpMaxPx.
static const int16_t kTouchJumpPerMs = 2;
static const int16_t kTouchJumpMaxPx = 96;
static const int16_t kTouchResyncPx = 12;
static const unsigned long kTouchJumpHoldMs = 40;
// A touch start that gets no point for this long is dropped (INT low, the chip silent).
static const unsigned long kTouchPendMaxMs = 200;
// A Fill dim drag that ends this fast, barely moved and at its starting level was a tap.
static const unsigned long kFillDimTapMs = 250;
// A touch that stays down with no movement this long is taken as a stuck report (INT
// held low, the chip repeating its last point), not a finger. No gesture here needs a
// still finger for more than a few seconds: tap and double tap fire on lift, a swipe
// moves, and the ring commits its level on lift. While a touch is down the console
// poll, the idle timeout and Hue state reads wait, so a stuck touch must end.
static const unsigned long kTouchStuckMs = 60000;
static const int16_t kSwipeMinPx = 40;
static const uint16_t kColYellow = 0xFFE0;
static const int16_t kTokenMarkY = 229;  // In the ring's gap at 6 o'clock
// Low-battery sign (TIN-1771): a small battery above the page name, at the top of the inner disc,
// the same on Classic and Fill. Body kBattSignW x kBattSignH, 1 px outline, 1 px gap, then the
// fill (kBattSignInner px wide at 100%); the nub on the right.
static const int16_t kBattSignY = 70;
static const int16_t kBattSignW = 17;
static const int16_t kBattSignH = 9;
static const int16_t kBattSignInner = kBattSignW - 4;
// The chip behind the sign when it lacks contrast (battSignLook): a pill 3 px above and below the
// body and 6 px left and right of body plus nub, fully round ends.
static const int16_t kBattChipPadY = 3;
static const int16_t kBattChipPadX = 6;
static const int16_t kBattChipH = kBattSignH + 2 * kBattChipPadY;
static const int16_t kBattChipW = kBattSignW + 2 + 2 * kBattChipPadX;  // + the 2 px nub
#if SERIAL_DEBUG
// Debug builds only, at the top of the circle on Ready, above the sign, whatever the level.
// Product builds have none of it.
// - Default (TIN-1774, TIN-1797): "87% w0 s93 u121": level before hysteresis, Wi-Fi drops since
//   boot, % of the time since the switch went on battery spent in light sleep (power.h), and
//   minutes since boot (a restart shows as a u lower than the time on the wall).
//   TIN-1972: then "p8", the transmit power cap in whole dBm (wifi_tx.h: 8, 14 or 20; 0 unknown).
//   TIN-1798: a second row above it, "b540 f71 t234 l10 q-52": the last battery run's minutes (from
//   the unplug, power.h), its Wi-Fi and timer light-sleep wakes per minute, the listen interval of
//   the current association (wifi_listen.h; 0: the driver's default) and, while on a network, the
//   received signal in dBm (TIN-1972). A part not known yet is left out. Kept once back on USB.
//   Fill only (the Classic button disc is too narrow there).
// - BATT_DBG_MV=1 (TIN-1771 calibration): "1995mV 4.02V 80% w0" (smoothed pin mV, the cell voltage
//   from kBattPinPerCell, the level before hysteresis, Wi-Fi drops); "no batt" below kBattNoneMv.
static const int16_t kBattDbgY = 50;
static const int16_t kBattDbgY2 = 36;
// 0.18.1: row 1 has "F1 C2" after p (u moves to the end, where a long run's ellipsis cuts it last), the
// transmit power floor and battery ceiling levels (wifi_tx.h:
// 0 is 8.5 dBm, 1 is 14, 2 is 20). A third row above the second, "d0 m2 r8" (Fill only): the Wi-Fi
// report's drops (unwanted disconnects, what the console shows), the links that ended with reason 8
// (the switch's own leaves: moves between access points, list changes; also an access point that
// sends 8 itself), and the last disconnect reason of any kind (ESP-IDF; failed joins too). w (row 1)
// counts every down edge, own leaves included.
static const int16_t kBattDbgY3 = 22;
#ifndef BATT_DBG_MV
#define BATT_DBG_MV 0
#endif
#if !BATT_DBG_MV
inline void uiBattDbgText(char *buf, size_t n) {
  snprintf(buf, n, "%d%% w%d s%d p%d F%u C%u u%lu", gBattDbgPct, gPowerDbgWifiDrops, gPowerDbgSleepPct,
           gWifiTxApplied / 4, gWifiTxDbgFloor, gWifiTxDbgCeiling, millis() / 60000UL);
}
inline void uiBattDbgText2(char *buf, size_t n) {
  if (!n) {
    return;
  }
  buf[0] = 0;
  int len = 0;
  const int parts[4] = {gPowerDbgRunMin, gPowerDbgWifiPerMin, gPowerDbgTimerPerMin, gWifiListenUp};
  const char tags[4] = {'b', 'f', 't', 'l'};
  for (int i = 0; i < 4; i++) {
    if (parts[i] < 0 || len < 0 || (size_t)len >= n) {
      continue;
    }
    len += snprintf(buf + len, n - len, "%s%c%d", len ? " " : "", tags[i], parts[i]);
  }
  // TIN-1972: the signal of the current association, dBm.
  if (WiFi.status() == WL_CONNECTED && len >= 0 && (size_t)len < n) {
    snprintf(buf + len, n - len, "%sq%d", len ? " " : "", (int)WiFi.RSSI());
  }
}
inline void uiBattDbgText3(char *buf, size_t n) {
  snprintf(buf, n, "d%lu m%lu r%ld", (unsigned long)gWifiReportDrops, (unsigned long)gWifiReportLeaves,
           (long)gWifiReportLastReason);
}
// The rows, hashed (FNV-1a): they repaint whenever any part changes.
inline int uiBattDbgKey() {
  if (gBattDbgMv < 0) {
    return -1;
  }
  char rows[3][32];
  uiBattDbgText(rows[0], sizeof(rows[0]));
  uiBattDbgText2(rows[1], sizeof(rows[1]));
  uiBattDbgText3(rows[2], sizeof(rows[2]));
  uint32_t h = 2166136261u;
  for (int r = 0; r < 3; r++) {
    for (const char *c = rows[r]; *c; c++) {
      h = (h ^ (uint8_t)*c) * 16777619u;
    }
    h = (h ^ 0x0Au) * 16777619u;  // the row break
  }
  return (int)(h & 0x7fffffffu);
}
#else
inline int uiBattDbgKey() {
  return gBattDbgMv < 0 ? -1 : (gBattDbgMv * 256 + (gBattDbgPct + 1)) * 64 + (gPowerDbgWifiDrops & 63);
}
inline void uiBattDbgText(char *buf, size_t n) {
  if (gBattDbgPct < 0) {
    snprintf(buf, n, "%dmV no batt w%d", gBattDbgMv, gPowerDbgWifiDrops);
  } else {
    const int cell = (int)(battCellMv((float)gBattDbgMv) + 5.0f) / 10;  // centivolts
    snprintf(buf, n, "%dmV %d.%02dV %d%% w%d", gBattDbgMv, cell / 100, cell % 100, gBattDbgPct,
             gPowerDbgWifiDrops);
  }
}
inline void uiBattDbgText2(char *buf, size_t n) {
  if (n) {
    buf[0] = 0;
  }
}
inline void uiBattDbgText3(char *buf, size_t n) {
  if (n) {
    buf[0] = 0;
  }
}
#endif
#endif
static const unsigned long kStateFreshMs = 5000;  // Older on/off state: a toggle asks the Bridge first
static const unsigned long kRefreshAfterCmdMs = 1500;
static const unsigned long kLightPollMs = 20000;
// Honest feedback while the Bridge answers (TIN-1503). A command that has no answer after
// kCometDelayMs gets a comet circling the rim until the result: a short arc with a fainter
// tail, over a halo, near the glass edge. A slow success ends with a brief thin ring; a
// failure turns the rim red for kFailRimMs. Fast answers show nothing extra.
static const unsigned long kCometDelayMs = 400;
static const unsigned long kCometRevMs = 1000;      // one turn per second
static const unsigned long kCometFrameMs = 20;
static const unsigned long kCometMaxMs = 20000;     // no answer at all: stop circling
static const unsigned long kConfirmRingMs = 250;
static const unsigned long kFailRimMs = 4000;
static const float kCometSpanDeg = 40.0f;
static const float kRimMarginDeg = 3.0f;            // restore a little past what was drawn
// fillArc radii (rOuter, rInner): rInner is lowered by one inside the library, so (117, 114)
// covers r 113.5..117.5, a 4 px band centred near r 116.
static const int16_t kRimCoreOuter = 117;
static const int16_t kRimCoreInner = 114;
static const int16_t kRimHaloOuter = 119;
static const int16_t kRimHaloInner = 112;
static const int16_t kRimThinOuter = 117;
static const int16_t kRimThinInner = 116;
static const int16_t kRimThinHaloOuter = 118;
static const int16_t kRimThinHaloInner = 115;
// Fill face (TIN-1507): the light fills the glass from the bottom up to its level.
static const int16_t kFillTextR = 116;     // text budget: the chord at this radius
// The dim drag's tunables (arming threshold, dead bands, travel speed) are in fill_dim.h.
// Without a dimmer a vertical move this long ends the gesture (no tap); shorter stays a tap.
static const int16_t kFillNoDimCancelPx = 40;
// What the rim restore repaints: a band one pixel wider than the halo on each side.
static const int16_t kRimRestoreOuter = kRimHaloOuter + 1;
static const int16_t kRimRestoreInner = kRimHaloInner - 1;

inline UiScreen gUi = UI_BOOT;
inline UiScreen gUiPainted = (UiScreen)255;
inline bool gUiPressed = false;
inline unsigned long gUiErrorUntilMs = 0;
inline unsigned long gUiPulseMs = 0;
inline bool gTouchDown = false;
inline bool gDimDragging = false;
inline bool gDimHavePct = false;
inline int gBriPct = 50;
inline bool gBriKnown = false;
inline char gBriRid[40] = {0};
inline int gBriShown = -1;
inline int gBriLastSent = -1;
inline bool gLightOn = false;
inline bool gLightOnKnown = false;
inline bool gTapOn = false;
inline bool gTapOnKnown = false;
inline bool gDblOn = false;
inline bool gDblOnKnown = false;
inline unsigned long gLightPollMs = 0;
// When each on/off value was last confirmed by the Bridge or set by a command here.
inline unsigned long gLightStateMs = 0;
inline unsigned long gTapStateMs = 0;
inline unsigned long gDblStateMs = 0;
enum UiRimMode : uint8_t { RIM_NONE = 0, RIM_COMET, RIM_CONFIRM, RIM_FAIL };
inline UiRimMode gRimMode = RIM_NONE;
inline bool gRimDrawn = false;     // overlay pixels are on the canvas
inline bool gRimDirty = false;     // the face drew since the overlay was drawn
inline float gRimHeadDrawn = 0;    // comet head angle on the canvas (fillArc degrees)
inline unsigned long gRimStartMs = 0;
inline unsigned long gRimFrameMs = 0;
inline unsigned long gRimUntilMs = 0;
// The last user command (tap, double tap, dim release) still waiting for the Bridge.
inline bool gFbPending = false;
inline uint32_t gFbGen = 0;
inline unsigned long gFbSinceMs = 0;
// The face state before the optimistic paint of that command, put back if it fails.
struct UiFbSnap {
  bool lightOn, lightKnown, tapOn, tapKnown, dblOn, dblKnown, briKnown, sceneHave;
  int bri;
  char scene[49];
};
inline UiFbSnap gFbSnap{};
inline UiFbSnap gDragSnap{};  // taken when a dim drag starts
// What the Fill face shows on the canvas; uiFillDraw repaints only what differs.
struct UiFillShown {
  bool valid;
  bool lit;
  int16_t top;   // first filled row; kScreenH = no fill (with waves: the mean surface row)
  int16_t line;  // the 1 px level line while off; -1 = none
  uint16_t col;  // the water colour: fillOn, or muted while nothing is confirmed (TIN-1874)
  bool wave;     // the surface moves (TIN-1874): rows waveTop..waveBot are drawn per column
  int16_t waveTop, waveBot;
  UnconfWave wv;
  bool drag;
  int num;       // level number while dragging; -1 = none, kFillNumOff = "Off"
  bool token;
  int batt;      // the battery sign (battSignKey); -1 = hidden
#if SERIAL_DEBUG
  int battDbg;   // uiBattDbgKey()
#endif
  char scene[49];
};
inline UiFillShown gFillShown{};
static const int kFillNumOff = -2;  // UiFillShown::num: "Off" instead of the level (TIN-1518)
// The face uiPaint last drew on Ready (true = Fill). A poll that changes the recipes can flip
// the same page between Fill and the split face (uiFaceFlipTick).
inline bool gFacePaintedFill = false;
inline int gFillDragStartPct = 0;
// A Fill dim drag (TIN-1519): the level under the finger (kFillDimOff in the off zone, TIN-1518),
// the level the fill shows (it travels to the finger at kFillDimTravelPxPerS, then sticks to it;
// 0 is empty), and when it last moved.
inline int gFillDimTarget = 0;
inline float gFillDimDrawn = 0;
inline bool gFillDimStuck = false;
inline uint32_t gFillDimStepUs = 0;
inline bool gRefreshAt = false;
inline unsigned long gRefreshAtMs = 0;
inline unsigned long gTouchLastPtMs = 0;
inline unsigned long gTouchIrqLowMs = 0;
// INT seen high since this time (first high sample after a low one). A lift needs INT high
// over kTouchLiftMs between two samples, so one high sample after a slow loop pass is not a lift.
inline bool gTouchIrqHigh = false;
inline unsigned long gTouchIrqHighMs = 0;
inline uint8_t gTouchNoPtPasses = 0;  // loop passes in a row without a point
// Wrap-safe timers: a stamp plus a window, compared as now - stamp < window.
inline bool gTouchAfterDoubleArmed = false;
inline unsigned long gTouchAfterDoubleAt = 0;
inline bool gTouchWaitLift = false;  // ignore the glass until INT is high for kTouchLiftMs
inline unsigned long gTouchRearmAt = 0;
inline unsigned long gTouchRearmFor = 0;
// Touch start while the first point settles.
inline bool gTouchPend = false;
inline unsigned long gTouchPendMs = 0;
inline int16_t gTouchPendX = 0;
inline int16_t gTouchPendY = 0;
inline unsigned long gTouchDownMs = 0;
inline unsigned long gTouchPendPtMs = 0;  // last report with a point while the start settles
inline unsigned long gTouchAcceptMs = 0;  // when the last report was accepted
inline bool gTouchAfterDoubleStamp = false;  // stamp the window after this pass's commit
inline int16_t gFillDragMaxDy = 0;       // largest |dy| from the start during a Fill dim
inline bool gFillDragSavedBriKnown = false;
inline int gFillDragSavedBri = 0;
inline int16_t gTouchFirstX = -1;  // the first report (may be stale), for the log
inline int16_t gTouchFirstY = -1;
// The jump filter.
inline bool gTouchCandHave = false;
inline int16_t gTouchCandX = 0;
inline int16_t gTouchCandY = 0;
inline unsigned long gTouchCandMs = 0;
inline int16_t gTouchPrevRawX = -1;  // last report read, to tell a new report from a repeat
inline int16_t gTouchPrevRawY = -1;
inline uint16_t gTouchRejected = 0;
// New reports read with INT high while the touch was down (their positions are not used). A
// few near the lift are normal; many mid-drag would mean the chip pulses INT during a touch.
inline uint16_t gTouchHighPts = 0;
inline int16_t gTouchMaxJump = 0;
inline const char *gTouchGesture = "none";
// Fill dim start: two accepted reports past the threshold, moving the same way.
inline uint8_t gFillDimArm = 0;
inline int8_t gFillDimArmSign = 0;
inline bool gFillDragStartLit = false;
inline bool gFillDragHadSecond = false;
inline bool gFillDragHadWait = false;
// A value on the face the Bridge has not confirmed (TIN-1874, unconfirmed.h). LEVEL: the page's
// remembered lit state (or the level before a tap turned the light on). BLANK: nothing to show
// (no memory, a remembered off, a scene): shallow muted water on Fill, the muted track on Classic.
// The logical state stays honest: remembered on/off is loaded with a state time of 0, so a tap
// still asks the Bridge first (kStateFreshMs).
enum UiUnconf : uint8_t { UNCONF_NONE = 0, UNCONF_LEVEL, UNCONF_BLANK };
inline UiUnconf gUnconf = UNCONF_NONE;
inline unsigned long gUnconfSinceMs = 0;
inline unsigned long gUnconfFrameMs = 0;
inline bool gUnconfDrawnMoving = false;  // the last frame drawn had motion: one still frame is owed
// The Bridge answered: the motion fades out and the level glides from what was drawn.
inline bool gSettle = false;
inline unsigned long gSettleMs = 0;
inline float gSettleFromPct = 0;
inline float gSettleMotion = 0;
inline bool gSettleBlank = false;
// Classic: the level arc colour on the canvas (its breathing changes it), for the rim restore.
inline uint16_t gLevelColShown = 0;
inline uint16_t gLevelTrackShown = 0;
// The readback after a command that left the level unconfirmed (TIN-1874 decision 5): an early
// read kRefreshEarlyMs after the answer ends the wait; a second read at kRefreshAfterCmdMs checks
// it and logs both, so the board test shows whether the early read can be trusted.
static const unsigned long kRefreshEarlyMs = 200;
enum UiReadback : uint8_t { RB_NONE = 0, RB_EARLY_DUE, RB_EARLY_SENT, RB_LATE_DUE, RB_LATE_SENT };
inline UiReadback gReadback = RB_NONE;
inline bool gReadbackEarlyOn = false;
inline int gReadbackEarlyPct = -1;
inline unsigned long gReadbackCmdMs = 0;

// A page with sides (issue #120): what the switch knows of each light (side_state.h). 0 is left, 1 is
// right. Everything reads it through uiSide; the rest of it is further down ("a page with sides").
inline SideLight gSide[2];
inline char gSideRid[2][40] = {};  // the lights gSide is about (also loaded for the old pair)
inline bool gSidesLive = false;

// The one place to ask for a side's state: on, level, last level, confirmed.
inline SideView uiSide(uint8_t s) { return sideView(gSide[s]); }

// Its Fill face, the sea (sea.h): each light's own motion, and which side a drag dims (only while
// gDimDragging). What the canvas shows (2.6 KB) is in PSRAM, made at the first draw.
inline SeaMotion gSeaMotion[2];
inline SeaClock gSeaClock;
inline int8_t gSeaDragSide = 0;
inline SeaCanvas *gSea = nullptr;

inline void uiSeaMotionReset() {
  seaDrop(&gSeaMotion[0]);
  seaDrop(&gSeaMotion[1]);
}

// The canvas no longer holds a Fill face: the next draw is a full one.
inline void uiFillForget() {
  gFillShown.valid = false;
  if (gSea) {
    gSea->shown.valid = false;
  }
}

inline void uiTouchRearm(unsigned long now, unsigned long ms) {
  gTouchRearmAt = now;
  gTouchRearmFor = ms;
  gTouchPend = false;  // a start that was settling does not survive a re-arm
}

// After the loop's commit: the "same finger after a double tap" window starts once the double
// tap's paint has reached the panel.
inline void uiAfterCommit() {
  if (gTouchAfterDoubleStamp) {
    gTouchAfterDoubleStamp = false;
    gTouchAfterDoubleArmed = true;
    gTouchAfterDoubleAt = millis();
  }
}
inline unsigned long gTouchStillSinceMs = 0;  // Last touch start or movement
inline bool gTouchStuck = false;  // Ended by kTouchStuckMs; ignore touch until INT goes high
inline int16_t gTouchX = -1;
inline int16_t gTouchY = -1;
inline int16_t gTouchStartX = -1;
inline int16_t gTouchStartY = -1;
inline TouchMode gTouchMode = TOUCH_IDLE;
inline bool gSwipeDone = false;
inline TapSeq gTap;  // a first tap waiting for a second one (tap_sides.h)
inline bool gSceneHave = false;
inline char gSceneName[49] = {0};
inline bool gScreenIdle = false;  // Backlight off; the first touch only wakes
inline bool gIdleWakeHold = false;
inline unsigned long gIdleLastMs = 0;

inline UiScreen uiFromRecipes() { return gPageCount > 0 ? UI_READY : UI_EMPTY; }

inline bool uiPageHasDouble() { return recipesDouble(pagesActiveId()) != nullptr; }

// The active page has sides (issue #120): a tap acts on the light of the half it starts on.
inline bool uiPageHasSides() { return recipesSides(pagesActiveId(), nullptr, nullptr); }

inline bool uiHasDim() { return pagesHasDim(); }

inline bool uiSplitTwoLights() { return recipesTwoChildLights(pagesActiveId(), nullptr, nullptr); }

inline bool uiLightLit() {
  if (uiSplitTwoLights()) {
    return (gTapOnKnown && gTapOn) || (gDblOnKnown && gDblOn);
  }
  return gLightOnKnown && gLightOn;
}

inline const PageTheme *uiTheme() {
  if (gUi == UI_READY || gUi == UI_BUSY || gUi == UI_EMPTY) {
    return pagesActiveTheme();
  }
  return themeEmber();
}

// The active page DRAWS the Fill face (Ready only; status screens keep the classic layout).
// A Fill page with the old pair (rule 24) draws the split face instead: drawing, partial updates
// and gestures all follow this. The swipe axis follows the stored face (pagesSwipeAxis).
inline bool uiFillFace() { return gUi == UI_READY && recipesActiveDrawsFill(); }

// ... and it is a page with sides: a wave per light (sea.h), and a drag dims one side.
inline bool uiSeaFace() { return gUi == UI_READY && gSidesLive && pagesActiveIsFill(); }

// The Classic ring is being dragged: on a page with sides it sets both lights.
inline bool uiRingDragging() { return gDimDragging && !uiSeaFace(); }

inline uint16_t uiFillCol(const PageTheme *t) { return uiLightLit() ? t->fillOn : t->fillOff; }

inline uint16_t uiInkCol(const PageTheme *t) { return uiLightLit() ? t->ink : t->mute; }

inline uint16_t uiSceneCol(const PageTheme *t) {
  return colorMix565(t->ink, uiFillCol(t), 88);
}

inline uint16_t uiDotIdleCol(const PageTheme *t) {
  return colorMix565(t->ink, uiFillCol(t), 42);
}

// ---------------------------------------------------------------- unconfirmed level (TIN-1874)

inline int uiClampPct(int v);

// Starts (or keeps) showing an unconfirmed value; the grace time runs from the first start.
inline void uiUnconfBegin(UiUnconf kind) {
  if (gUnconf == UNCONF_NONE) {
    gUnconfSinceMs = millis();
    gUnconfFrameMs = 0;
  }
  gUnconf = kind;
  gSettle = false;
}

// Forgets it without a settle (page change, a dim drag, a failed command).
inline void uiUnconfDrop() {
  gUnconf = UNCONF_NONE;
  gSettle = false;
  gUnconfDrawnMoving = false;
}

// Motion 0..1 now: the unconfirmed timeline, or the fade-out of a settle.
inline float uiUnconfMotion(unsigned long now) {
  if (gUnconf != UNCONF_NONE) {
    return unconfMotion(gUnconfSinceMs, now);
  }
  if (gSettle) {
    return gSettleMotion * unconfDamp(now - gSettleMs);
  }
  return 0.0f;
}

// BLANK during its grace time draws what the face had (no muted water yet, no "Off"); after it,
// the muted water rises over the ramp.
inline float uiUnconfBlankK(unsigned long now) {
  if (uiLightLit()) {
    return 1.0f;  // lit with no known level (a scene, a tap from an unknown level): any height would be made up
  }
  const unsigned long t = now - gUnconfSinceMs;
  if (t < kUnconfGraceMs) {
    return 0.0f;
  }
  return t >= kUnconfGraceMs + kUnconfRampMs ? 1.0f : (float)(t - kUnconfGraceMs) / (float)kUnconfRampMs;
}

inline bool uiUnconfBlankShown(unsigned long now) {
  return gUnconf == UNCONF_BLANK && uiUnconfBlankK(now) > 0.0f;
}

// The level the face draws now (Fill water height or Classic arc), before the answer is applied:
// where a settle glides from.
inline float uiLevelDrawnPct(unsigned long now);

// The Bridge confirmed the state: glide from what is drawn to it. Call before the new state is
// applied, so the drawn level is still the old one.
inline void uiUnconfConfirmFrom(unsigned long now, float fromPct) {
  if (gUnconf == UNCONF_NONE) {
    return;
  }
  if ((now - gUnconfSinceMs) < kUnconfGraceMs) {
    // A fast answer shows no animation: the confirmed state is drawn as it is.
    gUnconf = UNCONF_NONE;
    gSettle = false;
    gUnconfDrawnMoving = true;  // one frame with the confirmed state
    return;
  }
  gSettleFromPct = fromPct;
  gSettleMotion = unconfMotion(gUnconfSinceMs, now);
  gSettleBlank = uiUnconfBlankShown(now);
  gSettleMs = now;
  gSettle = true;
  gUnconf = UNCONF_NONE;
  gUnconfFrameMs = 0;
  gUnconfDrawnMoving = true;  // at least one frame with the confirmed state
}

inline void uiUnconfConfirm(unsigned long now) {
  if (gUnconf != UNCONF_NONE) {
    uiUnconfConfirmFrom(now, uiLevelDrawnPct(now));
  }
}

// What the page's dimmer level is when known (100 without a dimmer: the fill is full when on).
inline int uiLevelTargetPct() {
  if (!uiHasDim()) {
    return 100;
  }
  return gBriKnown ? uiClampPct(gBriPct) : 100;
}

// The settle glide, 0..1.
inline float uiSettleGlide(unsigned long now) {
  return unconfEaseInOut(unconfProgress(gSettleMs, now, kUnconfGlideMs));
}

inline bool uiSettleDone(unsigned long now) {
  const unsigned long span = kUnconfSettleMs > kUnconfGlideMs ? kUnconfSettleMs : kUnconfGlideMs;
  return (now - gSettleMs) >= span;
}

// The page's confirmed state, kept for the next swipe to it (unconfirmed.h).
inline void uiRememberActive() {
  LevelMem *m = levelMemSlot(pagesActiveId());
  if (!m) {
    return;
  }
  m->onKnown = gLightOnKnown;
  m->on = gLightOn;
  m->tapKnown = gTapOnKnown;
  m->tapOn = gTapOn;
  m->dblKnown = gDblOnKnown;
  m->dblOn = gDblOn;
  m->briKnown = gBriKnown;
  m->bri = gBriPct;
}

inline float uiClockDeg(int16_t x, int16_t y) {
  const float deg = atan2f((float)(x - kScreenCx), (float)(kScreenCy - y)) * (180.0f / 3.14159265f);
  return deg < 0 ? deg + 360.0f : deg;
}

inline int uiClampPct(int v) {
  if (v < 1) {
    return 1;
  }
  if (v > 100) {
    return 100;
  }
  return v;
}

inline int16_t uiDiscChord(int16_t y, int16_t r) {
  const int32_t dy = (int32_t)y - kScreenCy;
  const int32_t r2 = (int32_t)r * r;
  const int32_t d2 = dy * dy;
  if (d2 >= r2) {
    return 0;
  }
  return (int16_t)(2.0f * sqrtf((float)(r2 - d2)));
}

inline void uiFillDiscSide(bool right, int16_t radius, uint16_t color) {
  if (!gDisplayOk || radius <= 0) {
    return;
  }
  for (int16_t y = kScreenCy - radius; y <= kScreenCy + radius; y++) {
    const int16_t w = uiDiscChord(y, radius);
    if (w <= 1) {
      continue;
    }
    const int16_t xL = kScreenCx - w / 2;
    const int16_t xR = xL + w - 1;
    if (right) {
      if (xR >= kScreenCx) {
        dispHLine(kScreenCx, y, xR - kScreenCx + 1, color);
      }
    } else if (xL < kScreenCx) {
      const int16_t xEnd = xR < kScreenCx ? xR : (int16_t)(kScreenCx - 1);
      dispHLine(xL, y, xEnd - xL + 1, color);
    }
  }
}

// fillArc: 0° = 3 o'clock, clockwise. The brightness ring runs from 135° to 135+270°.
inline bool uiTouchToPct(int16_t x, int16_t y, int *pct) {
  if (!pct) {
    return false;
  }
  float fill = uiClockDeg(x, y) - 90.0f;
  if (fill < 0) {
    fill += 360.0f;
  }
  float a = fill - kLevelStartDeg;
  if (a < 0) {
    a += 360.0f;
  }
  if (a > kLevelSpanDeg) {
    return false;
  }
  *pct = uiClampPct((int)(a / kLevelSpanDeg * 99.0f + 1.5f));
  return true;
}

inline void uiFillArcSpan(float start, float end, uint16_t color) {
  if (!gDisplayOk || end <= start + 0.4f) {
    return;
  }
  while (start >= 360.0f && end >= 360.0f) {
    start -= 360.0f;
    end -= 360.0f;
  }
  if (end <= 360.0f) {
    dispFillArc(kScreenCx, kScreenCy, kRingOuter, kRingInner, start, end, color);
    return;
  }
  if (start < 359.5f) {
    dispFillArc(kScreenCx, kScreenCy, kRingOuter, kRingInner, start, 359.6f, color);
  }
  const float wrap = end - 360.0f;
  if (wrap > 0.4f) {
    dispFillArc(kScreenCx, kScreenCy, kRingOuter, kRingInner, 0, wrap, color);
  }
}

inline float uiLevelAngle(int pct) {
  return kLevelStartDeg + (kLevelSpanDeg * (float)uiClampPct(pct)) / 100.0f;
}

inline void uiFillDraw();

// Classic: the level the arc shows now (0 = track only). Unconfirmed BLANK shows the track only;
// a settle glides from what was drawn.
inline int uiClassicPct(unsigned long now) {
  const int base = gBriKnown ? uiClampPct(gBriPct) : 0;
  if (gUnconf == UNCONF_BLANK && uiUnconfBlankShown(now)) {
    return 0;
  }
  if (gSettle) {
    const float g = uiSettleGlide(now);
    const int v = (int)lroundf(gSettleFromPct + ((float)base - gSettleFromPct) * g);
    return v <= 0 ? 0 : uiClampPct(v);
  }
  return base;
}

// Fill: the water height now, in % (0 = empty).
inline float uiFillPct(unsigned long now) {
  if (gUnconf == UNCONF_BLANK && uiUnconfBlankShown(now)) {
    return (float)kUnconfBlankPct * uiUnconfBlankK(now);
  }
  const float to = uiLightLit() ? (float)uiLevelTargetPct() : 0.0f;
  if (gSettle) {
    return gSettleFromPct + (to - gSettleFromPct) * uiSettleGlide(now);
  }
  return to;
}

inline float uiLevelDrawnPct(unsigned long now) { return uiFillFace() ? uiFillPct(now) : (float)uiClassicPct(now); }

// Classic: the level arc and track colours now. The arc breathes while its level is unconfirmed
// (K2); with nothing to show the whole track breathes in the muted colour (K3).
inline void uiClassicLevelCols(const PageTheme *t, unsigned long now, uint16_t *arc, uint16_t *track) {
  *arc = uiLightLit() ? t->accent : colorMix565(t->accent, t->ringTrack, 40);
  *track = t->ringTrack;
  const float motion = uiUnconfMotion(now);
  if (gUnconf == UNCONF_BLANK && uiUnconfBlankShown(now)) {
    *track = colorMix565(t->mute, t->ringTrack, (uint8_t)unconfBreathPct(motion, now));
  } else if (motion > 0.0f) {
    *arc = colorMix565(*arc, t->ringTrack, (uint8_t)unconfBreathPct(motion, now));
  }
}

inline void uiDrawLevel() {
  if (uiSeaFace()) {
    return;  // the water is the level, and the face has just been drawn
  }
  if (gDisplayOk && !gScreenIdle && uiFillFace()) {
    uiFillDraw();  // on Fill the level is the fill height
    return;
  }
  if (!gDisplayOk || gUi != UI_READY || !uiHasDim()) {
    return;
  }
  CRUMB_STEP(STEP_LEVEL);
  PERF_SCOPE("level");
  gRimDirty = true;
  const PageTheme *t = uiTheme();
  const unsigned long now = millis();
  const int pct = uiClassicPct(now);
  uint16_t fillCol, track;
  uiClassicLevelCols(t, now, &fillCol, &track);
  if (fillCol != gLevelColShown || track != gLevelTrackShown) {
    gBriShown = -1;  // a colour change repaints the whole arc
  }
  gLevelColShown = fillCol;
  gLevelTrackShown = track;
  if (gBriShown < 0) {
    uiFillArcSpan(kLevelStartDeg, kLevelStartDeg + kLevelSpanDeg, track);
    if (pct > 0) {
      uiFillArcSpan(kLevelStartDeg, uiLevelAngle(pct), fillCol);
    }
    gBriShown = pct;
    return;
  }
  if (pct == gBriShown) {
    return;
  }
  const bool nearEnd = pct <= 10 || pct >= 90 || gBriShown <= 10 || gBriShown >= 90;
  const bool crossWrap = (gBriShown < 84) != (pct < 84);
  if (nearEnd || crossWrap) {
    gBriShown = -1;
    uiDrawLevel();
    return;
  }
  if (pct > gBriShown) {
    uiFillArcSpan(uiLevelAngle(gBriShown), uiLevelAngle(pct), fillCol);
  } else {
    uiFillArcSpan(uiLevelAngle(pct), uiLevelAngle(gBriShown), track);
  }
  gBriShown = pct;
}

inline void uiPaint();
inline void otaPaintScreen();  // ota.h

inline void uiIdleEnter() {
  if (gScreenIdle) {
    return;
  }
  gScreenIdle = true;
  gIdleWakeHold = false;
  gTap.drop();
  gUiPressed = false;
  displayIdlePanel();
  gRimDrawn = false;  // the canvas is black now
  pagesFlushLazy(true);
  LOG("display idle\n");
}

inline void uiIdleWake(unsigned long now) {
  PERF_INPUT_EDGE("wake touch");
  displayWakePanel();
  gScreenIdle = false;
  gIdleWakeHold = true;
  gNeedFullPaint = false;
  gNeedHueState = true;
  gIdleLastMs = now;
  gTap.drop();
  uiPaint();
  LOG("display wake\n");
}

inline void uiIdleNoteTouch(unsigned long now) { gIdleLastMs = now; }

// Quiet boot: the chip restarted after an hour without a network (wifi_net.h), maybe at night.
// The screen stays dark on every screen until a touch, or until the page is up (then the usual
// asleep page: a touch wakes it).
inline bool gScreenQuiet = false;

inline void uiQuietBegin() {
  gScreenQuiet = true;
  gScreenIdle = true;
  displayIdlePanel();
  LOG("display dark (quiet boot)\n");
}

inline void uiQuietTick(unsigned long now) {
  if (!gScreenQuiet) {
    return;
  }
  if (gUi == UI_READY || gUi == UI_EMPTY || gUi == UI_UPDATING) {
    gScreenQuiet = false;  // asleep like after the screen timeout; a touch wakes it there
    return;
  }
  if (touchIrqPressed()) {
    gScreenQuiet = false;
    displayWakePanel();
    gScreenIdle = false;
    gIdleLastMs = now;
    uiPaint();
    LOG("display wake (quiet boot)\n");
  }
}

inline void uiSet(UiScreen s) {
  if (s == UI_ERROR) {
    gUiErrorUntilMs = millis() + 2000;
  }
  // The Updating screen starts asleep when the screen was (ota-round spec §4.2).
  if (gScreenIdle && !gScreenQuiet && s != UI_READY && s != UI_EMPTY && s != UI_UPDATING) {
    displayWakePanel();
    gScreenIdle = false;
    gIdleWakeHold = false;
  }
  if (gUi != s) {
    gUi = s;
    if (s == UI_READY || s == UI_EMPTY) {
      gIdleLastMs = millis();
    }
  }
}

inline uint16_t uiRingColor(UiScreen s, unsigned long now) {
  const PageTheme *t = uiTheme();
  switch (s) {
    case UI_LOADING:
      return ((now / 400) % 2) ? t->mute : colorMix565(t->accent, t->bg, 50);
    case UI_PAIRING:
      return ((now / 280) % 2) ? kColYellow : t->accent;
    case UI_BUSY:
      return ((now / 180) % 2) ? t->ink : t->accent;
    case UI_ERROR:
    case UI_WIFI_FAIL:
    case UI_NO_BRIDGE:
    case UI_TOKEN:
      return t->error;
    case UI_EMPTY:
      return t->mute;
    case UI_READY:
      if (!uiLightLit()) {
        return gUiPressed ? t->mute : t->ringTrack;
      }
      return gUiPressed ? t->ink : t->accent;
    default:
      return t->mute;
  }
}

inline void uiDrawRings(unsigned long now) {
  if (!gDisplayOk || uiFillFace()) {  // Fill has no button ring
    return;
  }
  PERF_SCOPE("rings");
  gRimDirty = true;
  const PageTheme *t = uiTheme();
  const uint16_t ring = uiRingColor(gUi, now);
  if (!(gUi == UI_READY && uiHasDim())) {
    dispDrawCircle(kScreenCx, kScreenCy, kRingOuter, ring);
  }
  dispDrawCircle(kScreenCx, kScreenCy, kBtnRadius, ring);
  dispDrawCircle(kScreenCx, kScreenCy, kBtnRadius - 1, ring);
  if (gUiPressed && (gUi == UI_READY || gUi == UI_EMPTY)) {
    dispDrawCircle(kScreenCx, kScreenCy, kBtnRadius - 2, t->ink);
    dispDrawCircle(kScreenCx, kScreenCy, kBtnRadius - 3, t->ink);
  } else {
    uint16_t rest = t->bg;
    if (gUi == UI_READY || gUi == UI_BUSY) {
      rest = uiLightLit() ? colorMix565(t->fillOn, t->accent, 70) : colorMix565(t->fillOff, t->ink, 85);
    }
    dispDrawCircle(kScreenCx, kScreenCy, kBtnRadius - 2, rest);
    dispDrawCircle(kScreenCx, kScreenCy, kBtnRadius - 3, rest);
  }
}

// ---------------------------------------------------------------- rim feedback (TIN-1503)

// WCAG relative luminance of an RGB565 colour (expanded to 8-bit sRGB).
inline float uiLum565(uint16_t c) {
  const float ch[3] = {(float)((((c >> 11) & 0x1F) * 527 + 23) >> 6), (float)((((c >> 5) & 0x3F) * 259 + 33) >> 6),
                       (float)(((c & 0x1F) * 527 + 23) >> 6)};
  float lin[3];
  for (int i = 0; i < 3; i++) {
    const float v = ch[i] / 255.0f;
    lin[i] = v <= 0.04045f ? v / 12.92f : powf((v + 0.055f) / 1.055f, 2.4f);
  }
  return 0.2126f * lin[0] + 0.7152f * lin[1] + 0.0722f * lin[2];
}

inline float uiContrast565(uint16_t a, uint16_t b) {
  const float la = uiLum565(a), lb = uiLum565(b);
  return la > lb ? (la + 0.05f) / (lb + 0.05f) : (lb + 0.05f) / (la + 0.05f);
}

// Black under a light colour, white under a dark one.
inline uint16_t uiHaloFor(uint16_t c) {
  return uiContrast565(c, 0x0000) >= uiContrast565(c, 0xFFFF) ? 0x0000 : 0xFFFF;
}

// The comet colour: the theme colour with the best worst-case contrast against both bg and
// fillOn, so it reads with the light on or off. accent when it reaches 3:1, else the best of
// ink, white and black. Computed once per theme.
inline void uiCometColors(const PageTheme *t, uint16_t *core, uint16_t *halo) {
  static const PageTheme *cached = nullptr;
  static uint16_t cCore = 0, cHalo = 0;
  if (t != cached) {
    auto worst = [&](uint16_t c) {
      const float a = uiContrast565(c, t->bg), b = uiContrast565(c, t->fillOn);
      return a < b ? a : b;
    };
    if (worst(t->accent) >= 3.0f) {
      cCore = t->accent;
    } else {
      const uint16_t cands[3] = {t->ink, 0xFFFF, 0x0000};
      cCore = cands[0];
      float best = worst(cands[0]);
      for (int i = 1; i < 3; i++) {
        const float w = worst(cands[i]);
        if (w > best) {
          best = w;
          cCore = cands[i];
        }
      }
    }
    cHalo = uiHaloFor(cCore);
    cached = t;
  }
  *core = cCore;
  *halo = cHalo;
}

inline float uiNormDeg(float a) {
  a = fmodf(a, 360.0f);
  return a < 0 ? a + 360.0f : a;
}

// An arc band over [s, s + len) in fillArc degrees, any start, split at 360 like
// uiFillArcSpan (the library reads an end of 360 as 0).
inline void uiArcWin(int16_t rOut, int16_t rIn, float s, float e, uint16_t color) {
  const float len = e - s;
  if (len <= 0.05f) {
    return;
  }
  if (len >= 359.9f) {
    dispFillArc(kScreenCx, kScreenCy, rOut, rIn, 0, 360, color);
    return;
  }
  s = uiNormDeg(s);
  e = s + len;
  if (e <= 359.9f) {
    dispFillArc(kScreenCx, kScreenCy, rOut, rIn, s, e, color);
    return;
  }
  if (s < 359.85f) {
    dispFillArc(kScreenCx, kScreenCy, rOut, rIn, s, 359.9f, color);
  }
  if (e - 360.0f > 0.05f) {
    dispFillArc(kScreenCx, kScreenCy, rOut, rIn, 0, e - 360.0f, color);
  }
}

// Redraws the part of the level arc [a, b] (as uiFillArcSpan draws it) inside the window
// [s, e): the same segments, cut at the window edges only.
inline void uiLevelArcInWin(float a, float b, float s, float e, uint16_t color) {
  if (b <= a + 0.4f) {
    return;
  }
  float seg[2][2];
  int n = 0;
  if (b <= 360.0f) {
    seg[n][0] = a;
    seg[n][1] = b;
    n++;
  } else {
    if (a < 359.5f) {
      seg[n][0] = a;
      seg[n][1] = 359.6f;
      n++;
    }
    if (b - 360.0f > 0.4f) {
      seg[n][0] = 0;
      seg[n][1] = b - 360.0f;
      n++;
    }
  }
  float win[2][2];
  int m = 0;
  if (e - s >= 359.9f) {
    win[m][0] = 0;
    win[m][1] = 360.0f;
    m++;
  } else {
    const float ws = uiNormDeg(s);
    const float we = ws + (e - s);
    win[m][0] = ws;
    win[m][1] = we < 360.0f ? we : 360.0f;
    m++;
    if (we > 360.0f) {
      win[m][0] = 0;
      win[m][1] = we - 360.0f;
      m++;
    }
  }
  for (int i = 0; i < n; i++) {
    for (int j = 0; j < m; j++) {
      const float lo = seg[i][0] > win[j][0] ? seg[i][0] : win[j][0];
      const float hi = seg[i][1] < win[j][1] ? seg[i][1] : win[j][1];
      if (hi - lo > 0.05f) {
        dispFillArc(kScreenCx, kScreenCy, kRingOuter, kRingInner, lo, hi, color);
      }
    }
  }
}

// Puts back what the face shows in the rim band over [s, e), from the face state (never
// from saved pixels): background, then the level arc or the outer ring, then the token mark.
inline void uiFillRimRestore(float s, float e);

inline void uiRimRestore(float s, float e) {
  CRUMB_STEP(STEP_RIM_RESTORE);
  if (uiFillFace()) {
    uiFillRimRestore(s, e);
    return;
  }
  const PageTheme *t = uiTheme();
  uiArcWin(kRimRestoreOuter, kRimRestoreInner, s, e, t->bg);
  if (uiHasDim()) {
    const int pct = gBriShown >= 0 ? gBriShown : (gBriKnown ? gBriPct : 0);
    // The colours on the canvas (the arc breathes while unconfirmed, TIN-1874).
    uint16_t fillCol = uiLightLit() ? t->accent : colorMix565(t->accent, t->ringTrack, 40);
    uint16_t track = t->ringTrack;
    if (gBriShown >= 0) {
      fillCol = gLevelColShown;
      track = gLevelTrackShown;
    }
    uiLevelArcInWin(kLevelStartDeg, kLevelStartDeg + kLevelSpanDeg, s, e, track);
    if (pct > 0) {
      uiLevelArcInWin(kLevelStartDeg, uiLevelAngle(pct), s, e, fillCol);
    }
  } else {
    dispDrawCircle(kScreenCx, kScreenCy, kRingOuter, uiRingColor(gUi, millis()));
  }
  if (gConsoleAuthRejected) {
    dispFillCircle(kScreenCx, kTokenMarkY, 4, t->error);
  }
}

inline bool uiRimVisible() { return gDisplayOk && !gScreenIdle && gUi == UI_READY && gUiPainted == UI_READY; }

// Removes the overlay and goes back to no rim feedback.
inline void uiRimClear() {
  if (gRimDrawn && uiRimVisible()) {
    PERF_SCOPE("rim clear");
    uiRimRestore(0, 360.0f);
  }
  gRimMode = RIM_NONE;
  gRimDrawn = false;
}

inline float uiCometHead(unsigned long now) {
  // Starts at 12 o'clock (270 in fillArc degrees) and turns clockwise.
  return uiNormDeg(270.0f + (float)((now - gRimStartMs) % kCometRevMs) * (360.0f / (float)kCometRevMs));
}

// The comet with its head at `head`: halo first, then the core in five steps that fade
// from the full colour at the head to mostly halo at the tail.
inline void uiDrawComet(float head) {
  CRUMB_STEP(STEP_COMET_DRAW);
  uint16_t core, halo;
  uiCometColors(uiTheme(), &core, &halo);
  const float tail = head - kCometSpanDeg;
  uiArcWin(kRimHaloOuter, kRimHaloInner, tail, head, halo);
  static const uint8_t kFade[5] = {18, 35, 55, 78, 100};  // % of the core colour, tail to head
  const float step = kCometSpanDeg / 5.0f;
  for (int i = 0; i < 5; i++) {
    uiArcWin(kRimCoreOuter, kRimCoreInner, tail + step * i, tail + step * (i + 1), colorMix565(core, halo, kFade[i]));
  }
}

inline void uiDrawRimRing(uint16_t core, uint16_t halo, bool thin) {
  if (thin) {
    uiArcWin(kRimThinHaloOuter, kRimThinHaloInner, 0, 360.0f, halo);
    uiArcWin(kRimThinOuter, kRimThinInner, 0, 360.0f, core);
  } else {
    uiArcWin(kRimHaloOuter, kRimHaloInner, 0, 360.0f, halo);
    uiArcWin(kRimCoreOuter, kRimCoreInner, 0, 360.0f, core);
  }
}

// A failed command: the rim turns red for kFailRimMs. Ready stays and keeps taking touches;
// the next tap simply retries.
inline void uiFlashError() {
  // The failure is the newest news: an older command still waiting must not bring the comet
  // back over the red rim.
  gFbPending = false;
  if (gRimMode != RIM_FAIL && gRimMode != RIM_NONE) {
    uiRimClear();
  }
  gRimMode = RIM_FAIL;
  gRimUntilMs = millis() + kFailRimMs;
}

inline void uiFbTake(UiFbSnap *s) {
  s->lightOn = gLightOn;
  s->lightKnown = gLightOnKnown;
  s->tapOn = gTapOn;
  s->tapKnown = gTapOnKnown;
  s->dblOn = gDblOn;
  s->dblKnown = gDblOnKnown;
  s->briKnown = gBriKnown;
  s->bri = gBriPct;
  s->sceneHave = gSceneHave;
  memcpy(s->scene, gSceneName, sizeof(s->scene));
}

// The command failed: back to the state before its optimistic paint. The on/off state is
// marked old, so the next toggle asks the Bridge first.
inline void uiFbRestore(const UiFbSnap &s) {
  gLightOn = s.lightOn;
  gLightOnKnown = s.lightKnown;
  gTapOn = s.tapOn;
  gTapOnKnown = s.tapKnown;
  gDblOn = s.dblOn;
  gDblOnKnown = s.dblKnown;
  gBriKnown = s.briKnown;
  gBriPct = s.bri;
  gBriLastSent = -1;  // the same level sent again is a retry, not a repeat
  gSceneHave = s.sceneHave;
  memcpy(gSceneName, s.scene, sizeof(gSceneName));
  gLightStateMs = 0;
  gTapStateMs = 0;
  gDblStateMs = 0;
}

// A user command was just posted to the Hue job (its gen is the current one).
inline void uiFbArm(const UiFbSnap &before) {
  if (gRimMode == RIM_FAIL || gRimMode == RIM_CONFIRM) {
    uiRimClear();
  }
  if (!(gFbPending && gRimMode == RIM_COMET)) {
    gFbSinceMs = millis();  // a comet already circling keeps circling for the newer command
  }
  gFbSnap = before;
  gFbGen = hueJobGen();
  gFbPending = true;
}

inline void uiFbCancel() {
  gFbPending = false;
  gRimMode = RIM_NONE;
  gRimDrawn = false;
}

// Once per loop pass, after everything else drew: start, move, redraw or end the overlay.
// Redrawn whenever the face drew under it (gRimDirty), so it always ends up on top.
inline void uiRimTick(unsigned long now) {
  CRUMB_STEP(STEP_RIM_TICK);
  if (gFbPending && (now - gFbSinceMs) >= kCometMaxMs) {
    gFbPending = false;
    if (gRimMode == RIM_COMET) {
      uiRimClear();
    }
  }
  if (gFbPending && gRimMode != RIM_COMET && (now - gFbSinceMs) >= kCometDelayMs) {
    if (gRimMode != RIM_NONE) {
      uiRimClear();
    }
    gRimMode = RIM_COMET;
    gRimStartMs = now;
  }
  if ((gRimMode == RIM_CONFIRM || gRimMode == RIM_FAIL) && (long)(now - gRimUntilMs) >= 0) {
    uiRimClear();
  }
  if (!uiRimVisible()) {
    gRimDrawn = false;  // another screen or sleep: the next face paint starts clean
    gRimDirty = false;
    return;
  }
  if (gRimMode == RIM_NONE) {
    gRimDirty = false;
    return;
  }
  if (gRimMode == RIM_COMET) {
    if (gRimDrawn && !gRimDirty && (now - gRimFrameMs) < kCometFrameMs) {
      return;
    }
    PERF_SCOPE("comet");
    const float head = uiCometHead(now);
    if (gRimDrawn) {
      // Erase only the trailing part the comet left; the new comet is drawn over the rest.
      const float moved = uiNormDeg(head - gRimHeadDrawn);
      const float oldTail = gRimHeadDrawn - kCometSpanDeg;
      if (moved > kCometSpanDeg) {
        uiRimRestore(oldTail - kRimMarginDeg, gRimHeadDrawn + kRimMarginDeg);
      } else if (moved > 0) {
        uiRimRestore(oldTail - kRimMarginDeg, oldTail + moved + 1.0f);
      }
    }
    uiDrawComet(head);
    gRimHeadDrawn = head;
    gRimFrameMs = now;
    gRimDrawn = true;
    gRimDirty = false;
    return;
  }
  if (gRimDrawn && !gRimDirty) {
    return;
  }
  PERF_SCOPE("rim ring");
  const PageTheme *t = uiTheme();
  if (gRimMode == RIM_FAIL) {
    uiDrawRimRing(t->error, uiHaloFor(t->error), false);
  } else {
    uint16_t core, halo;
    uiCometColors(t, &core, &halo);
    uiDrawRimRing(core, halo, true);
  }
  gRimDrawn = true;
  gRimDirty = false;
}

// The page dots: one row that fits the inner disc. False: they do not fit.
inline bool uiDotsPlace(SeaDots *p) {
  const uint8_t n = gPageCount;
  const int16_t y = kDotsY;
  const int16_t budget = uiDiscChord(y, kBtnRadius) - 16;
  int d = 6;
  int gap = 10;
  auto width = [&]() { return n * d + (n - 1) * gap; };
  if (width() > budget) {
    gap = 4;
  }
  if (width() > budget) {
    d = 4;
    gap = 4;
  }
  if (width() > budget || budget < 8) {
    return false;
  }
  *p = SeaDots{n, gPageIndex, (int16_t)(kScreenCx - (int16_t)width() / 2 + d / 2), y, (int16_t)(d + gap), (int16_t)(d / 2)};
  return true;
}

inline void uiDrawPageDotsCols(uint16_t on, uint16_t idle) {
  if (!gDisplayOk || gPageCount < 2) {
    return;
  }
  SeaDots p;
  if (!uiDotsPlace(&p)) {
    char buf[8];
    snprintf(buf, sizeof(buf), "%u/%u", gPageIndex + 1, gPageCount);
    displayTextCenter(buf, kDotsY, kFontStatus, idle);
    return;
  }
  for (uint8_t i = 0; i < p.n; i++) {
    dispFillCircle((int16_t)(p.x0 + (int16_t)i * p.step), p.y, p.r, i == p.active ? on : idle);
  }
}

inline void uiDrawPageDots(const PageTheme *t) { uiDrawPageDotsCols(t->ink, uiDotIdleCol(t)); }

// ---------------------------------------------------------------- Fill face (TIN-1507)

inline void uiFillWant(UiFillShown *w) {
  const unsigned long now = millis();
  const PageTheme *th = uiTheme();
  w->valid = true;
  w->lit = uiLightLit();
  const bool dim = uiHasDim();
  // Without a dimmer the fill is full when on. With one, an unknown level shows full too.
  int pct = 100;
  if (dim && gBriKnown) {
    pct = uiClampPct(gBriPct);
  }
  int16_t h = (int16_t)((pct * kScreenH + 50) / 100);
  // The off face's 1 px line marks the level the light comes back at.
  bool lineKnown = dim && gBriKnown;
  int16_t lineH = h;
  w->drag = gDimDragging;
  w->num = -1;
  w->col = th->fillOn;
  w->wave = false;
  w->waveTop = w->waveBot = -1;
  // Unconfirmed (TIN-1874): the water at its drawn height, muted while nothing is shown, moving
  // while the motion lasts; a settle glides to the real level (or drains before the off face).
  bool blank = false;
  if (!w->drag && (gUnconf != UNCONF_NONE || gSettle)) {
    blank = uiUnconfBlankShown(now);
    const float fp = uiFillPct(now);
    const bool draining = gSettle && !w->lit && fp > 0.5f;
    if (blank || draining) {
      w->lit = true;
      if (blank || gSettleBlank) {
        w->col = colorMix565(th->mute, th->fillOff, 45);
      }
    }
    if (w->lit) {
      h = (int16_t)lroundf(fp * (float)kScreenH / 100.0f);
      const float motion = uiUnconfMotion(now);
      if (motion > 0.0f) {
        w->wave = true;
        w->wv = unconfWaveAt((float)(kScreenH - h), motion, now);
        unconfWaveRows(w->wv, &w->waveTop, &w->waveBot);
        h = (int16_t)(kScreenH - lroundf(w->wv.mean));  // the text and the rows outside the band
      }
    }
  }
  if (w->drag) {
    // A Fill dim drag draws the level the fill has travelled to, not the finger's (TIN-1519); the
    // large % follows it. Emptied in the off zone, it shows "Off" and the line at the level from
    // before the drag, as the face will after the lift (TIN-1518).
    h = (int16_t)lroundf(gFillDimDrawn * (float)kScreenH / 100.0f);
    w->num = uiClampPct((int)lroundf(gFillDimDrawn));
    if (gFillDimTarget == kFillDimOff && h <= 0) {
      w->num = kFillNumOff;
    }
    lineKnown = dim && gFillDragSavedBriKnown;
    lineH = (int16_t)((uiClampPct(gFillDragSavedBri) * kScreenH + 50) / 100);
  }
  if (h < 0) {
    h = 0;
  } else if (h > kScreenH) {
    h = kScreenH;
  }
  w->top = w->lit ? (int16_t)(kScreenH - h) : kScreenH;
  w->line = -1;
  // No level line and no "Off" while the face waits for the Bridge with nothing to show.
  const bool waiting = !w->drag && gUnconf == UNCONF_BLANK;
  if (waiting) {
    lineKnown = false;
  }
  if ((!w->lit || w->num == kFillNumOff) && lineKnown) {
    const int16_t y = (int16_t)(kScreenH - lineH);
    w->line = y < 0 ? 0 : (y >= kScreenH ? (int16_t)(kScreenH - 1) : y);
  }
  w->token = gConsoleAuthRejected;
  w->batt = battSignKey(gBattShownPct, kBattSignInner);
  if (w->batt >= 0) {
    const PageTheme *t = uiTheme();
    w->batt = battSignKeyLook(w->batt, battFillSignLook(battSignWarn(w->batt), t->ink, t->error, t->fillOn));
  }
#if SERIAL_DEBUG
  w->battDbg = uiBattDbgKey();
#endif
  if (waiting || (gSettle && w->lit && !uiLightLit())) {
    w->scene[0] = 0;  // no claim while waiting; "Off" comes once the water has drained
  } else if (!w->lit) {
    pageCopyField(w->scene, sizeof(w->scene), "Off");
  } else if (gSceneHave && gSceneName[0]) {
    pageCopyField(w->scene, sizeof(w->scene), gSceneName);
  } else {
    w->scene[0] = 0;
  }
}

inline uint16_t uiFillRowCol(const PageTheme *t, const UiFillShown &w, int16_t y) {
  if (w.lit && y >= w.top) {
    return w.col;
  }
  return y == w.line ? t->ringTrack : t->bg;
}

// The moving surface (TIN-1874): rows ya..yb drawn column by column. Under the front wave the
// water colour; between a higher back wave and the front, the back wave's colour
// (pageWaveBackCol); above both the background. Each edge's partly covered pixel is blended
// (no stair steps).
inline void uiFillWaveRows(const PageTheme *t, const UiFillShown &w, int16_t ya, int16_t yb) {
  if (ya > yb) {
    return;
  }
  const uint16_t backCol = pageWaveBackCol(t, w.col);
  auto span = [&](int16_t x, int a, int b, uint16_t c) {
    if (a < ya) {
      a = ya;
    }
    if (b > yb) {
      b = yb;
    }
    if (a <= b) {
      dispFillRect(x, (int16_t)a, 1, (int16_t)(b - a + 1), c);
    }
  };
  for (int16_t x = 0; x < kScreenW; x++) {
    const float yf = unconfFrontRow(w.wv, x);
    const float yk = unconfBackRow(w.wv, x);
    const int fTop = (int)ceilf(yf);  // first row fully under the front wave
    const int kTop = (int)ceilf(yk);
    const bool back = kTop < fTop;
    // Background down to the first surface, the back wave, then the water.
    const int firstSurf = back ? kTop : fTop;
    span(x, ya, firstSurf - 2, t->bg);
    if (back) {
      const uint8_t ck = (uint8_t)lroundf(((float)kTop - yk) * 100.0f);  // back edge coverage
      span(x, kTop - 1, kTop - 1, colorMix565(backCol, t->bg, ck));
      span(x, kTop, fTop - 2, backCol);
    }
    const uint16_t above = back && fTop - 1 >= kTop ? backCol : t->bg;
    const uint8_t cf = (uint8_t)lroundf(((float)fTop - yf) * 100.0f);  // front edge coverage
    span(x, fTop - 1, fTop - 1, colorMix565(w.col, above, cf));
    span(x, fTop, yb, w.col);
  }
}

// Text whose glyphs take one colour over the background and another over the fill. When the
// fill edge crosses the text, the rows from the edge down are drawn in the fill colour and the
// rows above it in the background colour; each glyph pixel is blended over what is under it.
inline void uiFillText(const char *s, int16_t cy, const DispFont &f, uint16_t overBg, uint16_t overFill,
                       const UiFillShown &w, uint8_t minChars) {
  const int16_t budget = uiDiscChord(cy, kFillTextR) - 24;
  if (!w.lit || w.top > fontInkBottom(f, cy)) {
    displayTextEllipsis(s, cy, f, overBg, budget, minChars);
    return;
  }
  if (w.top <= fontInkTop(f, cy)) {
    displayTextEllipsis(s, cy, f, overFill, budget, minChars);
    return;
  }
  dispTextClipRows(w.top, kScreenH - 1);
  displayTextEllipsis(s, cy, f, overFill, budget, minChars);
  dispTextClipRows(0, (int16_t)(w.top - 1));
  displayTextEllipsis(s, cy, f, overBg, budget, minChars);
  dispTextClipReset();
}

struct UiFillElem {
  int16_t y0, y1;
};

// Row ranges the Fill elements can touch: a text's from its font's tallest and deepest glyph.
inline constexpr UiFillElem uiFillTextElem(const DispFont &f, int16_t cy) {
  return {fontInkTop(f, cy), fontInkBottom(f, cy)};
}
static const UiFillElem kFillElemName = uiFillTextElem(kFontNameFill, kFillNameY);
static const UiFillElem kFillElemScene = uiFillTextElem(kFontSceneFill, kFillSceneY);
// The level number, or "Off" in its place: the rows either can touch.
static const UiFillElem kFillElemNum = {
    uiFillTextElem(kFontLevelFill, kFillNumY).y0 < uiFillTextElem(kFontOffFill, kFillNumY).y0
        ? uiFillTextElem(kFontLevelFill, kFillNumY).y0
        : uiFillTextElem(kFontOffFill, kFillNumY).y0,
    uiFillTextElem(kFontLevelFill, kFillNumY).y1 > uiFillTextElem(kFontOffFill, kFillNumY).y1
        ? uiFillTextElem(kFontLevelFill, kFillNumY).y1
        : uiFillTextElem(kFontOffFill, kFillNumY).y1};
// The dots, or the "2/5" text that replaces them when they do not fit.
static const UiFillElem kFillElemDots = {
    fontInkTop(kFontStatus, kDotsY) < kDotsY - 6 ? fontInkTop(kFontStatus, kDotsY) : (int16_t)(kDotsY - 6),
    fontInkBottom(kFontStatus, kDotsY) > kDotsY + 6 ? fontInkBottom(kFontStatus, kDotsY) : (int16_t)(kDotsY + 6)};
static const UiFillElem kFillElemToken = {kTokenMarkY - 5, kTokenMarkY + 5};
static const UiFillElem kFillElemBatt = {kBattSignY - kBattChipH / 2 - 1, kBattSignY + kBattChipH / 2 + 1};
#if SERIAL_DEBUG
// The rows: the third (kBattDbgY3) above the second (kBattDbgY2), above the first.
static const UiFillElem kFillElemBattDbg = {uiFillTextElem(kFontSceneClassic, kBattDbgY3).y0,
                                            uiFillTextElem(kFontSceneClassic, kBattDbgY).y1};
#endif

// A battery outline centred on (cx, cy): body w x h with a stroke-wide outline, a nub on the right
// (stroke * 2 wide, about half the height), and inside, after a gap of stroke px, fillPx columns
// of fill from the left.
inline void uiBattIcon(int16_t cx, int16_t cy, int16_t w, int16_t h, int16_t stroke, int16_t fillPx,
                       uint16_t outline, uint16_t fill) {
  const int16_t nubW = (int16_t)(stroke * 2);
  int16_t nubH = (int16_t)(h / 2 + 1);
  if ((nubH & 1) != (h & 1)) {
    nubH++;  // centred on the body: same parity
  }
  const int16_t x0 = (int16_t)(cx - (w + nubW) / 2);
  const int16_t y0 = (int16_t)(cy - h / 2);
  dispFillRect(x0, y0, w, stroke, outline);
  dispFillRect(x0, (int16_t)(y0 + h - stroke), w, stroke, outline);
  dispFillRect(x0, y0, stroke, h, outline);
  dispFillRect((int16_t)(x0 + w - stroke), y0, stroke, h, outline);
  dispFillRect((int16_t)(x0 + w), (int16_t)(y0 + (h - nubH) / 2), nubW, nubH, outline);
  if (fillPx > 0) {
    const int16_t in = (int16_t)(stroke * 2);
    dispFillRect((int16_t)(x0 + in), (int16_t)(y0 + in), fillPx, (int16_t)(h - 2 * in), fill);
  }
}

// The Ready sign: hidden above kBattSignPct; the theme's ink, or its error colour at
// kBattWarnPct and below. No number and no text.
inline void uiDrawBattSign(const PageTheme *t, int key, uint16_t bgA, uint16_t bgB) {
  if (key < 0) {
    return;
  }
  const BattSignLook l = battSignLook(battSignWarn(key), t->ink, t->error, bgA, bgB);
  if (l.chip) {
    const int16_t r = kBattChipH / 2;
    const int16_t x0 = (int16_t)(kScreenCx - kBattChipW / 2);
    const int16_t y0 = (int16_t)(kBattSignY - r);
    dispFillRect((int16_t)(x0 + r), y0, (int16_t)(kBattChipW - 2 * r), kBattChipH, l.chipCol);
    dispFillCircle((int16_t)(x0 + r), kBattSignY, r, l.chipCol);
    dispFillCircle((int16_t)(x0 + kBattChipW - 1 - r), kBattSignY, r, l.chipCol);
  }
  uiBattIcon(kScreenCx, kBattSignY, kBattSignW, kBattSignH, 1, (int16_t)battSignFillPx(key), l.iconCol, l.iconCol);
}

// ---------------------------------------------------------------- the sea (a Fill page with sides)

// sea.h draws the face; this gives it the canvas, the state of each light and the icons on top.
static const SeaBox kSeaIcons[SEA_ICONS] = {
    {kScreenCx - 5, kScreenCx + 5, kTokenMarkY - 5, kTokenMarkY + 5},
    {kScreenCx - kBattChipW / 2 - 2, kScreenCx + kBattChipW / 2 + 2, kFillElemBatt.y0, kFillElemBatt.y1},
#if SERIAL_DEBUG
    {20, 219, kFillElemBattDbg.y0, kFillElemBattDbg.y1},
#else
    {0, 0, 0, 0},
#endif
};

struct UiSeaSurf {
  const SeaFrame &f;
  void vspan(int x, int y0, int y1, uint16_t c) { dispVSpan((int16_t)x, (int16_t)y0, (int16_t)y1, c); }
  uint16_t get(int x, int y) { return dispPixel((int16_t)x, (int16_t)y); }
  void put(int x, int y, uint16_t c) { dispSetPixel((int16_t)x, (int16_t)y, c); }
  void icon(uint8_t i) {
    if (i == SEA_TOKEN) {
      dispFillCircle(kScreenCx, kTokenMarkY, 4, f.t->error);
    } else if (i == SEA_BATT) {
      uiDrawBattSign(f.t, f.icon[SEA_BATT], f.t->fillOn, f.t->bright);
    }
#if SERIAL_DEBUG
    if (i == SEA_DBG) {
      char buf[32];
      uiBattDbgText(buf, sizeof(buf));
      displayTextCenter(buf, kBattDbgY, kFontSceneClassic, f.t->ink);
      uiBattDbgText2(buf, sizeof(buf));
      displayTextCenter(buf, kBattDbgY2, kFontSceneClassic, f.t->ink);
      uiBattDbgText3(buf, sizeof(buf));
      displayTextCenter(buf, kBattDbgY3, kFontSceneClassic, f.t->ink);
    }
#endif
  }
};

inline void uiSeaDraw() {
  if (!gDisplayOk || gScreenIdle) {
    return;
  }
  PERF_SCOPE("sea face");
  CRUMB_STEP(STEP_FILL_DRAW);
  if (!gSea) {
    gSea = (SeaCanvas *)heap_caps_calloc(1, sizeof(SeaCanvas), MALLOC_CAP_SPIRAM);
    gSea = gSea ? gSea : (SeaCanvas *)calloc(1, sizeof(SeaCanvas));
    if (!gSea) {
      return;
    }
  }
  if (gFillShown.valid) {
    uiFillForget();  // the canvas holds the one-light face
  }
  const PageTheme *t = uiTheme();
  const uint32_t now = millis();
  const int8_t drag = gDimDragging ? gSeaDragSide : kSeaNoDrag;
  SideView v[2];
  for (uint8_t s = 0; s < 2; s++) {
    v[s] = uiSide(s);
    if (s != drag) {
      seaSync(&gSeaMotion[s], v[s], now);
    }
  }
  SeaFrame w;
  seaFrameOf(&w, t, v, gSeaMotion, drag, gFillDimDrawn, gFillDimTarget == kFillDimOff, now);
  // A scene shows its name at once, while the waves still wait for its levels.
  if (drag < 0 && gSceneHave && (v[0].on || v[1].on)) {
    pageCopyField(w.scene, sizeof(w.scene), gSceneName);
  }
  w.icon[SEA_TOKEN] = gConsoleAuthRejected ? 1 : -1;
  const int batt = battSignKey(gBattShownPct, kBattSignInner);
  if (batt >= 0) {
    w.icon[SEA_BATT] = battSignKeyLook(batt, battSignLook(battSignWarn(batt), t->ink, t->error, t->fillOn, t->bright));
  }
#if SERIAL_DEBUG
  w.icon[SEA_DBG] = uiBattDbgKey();
#endif
  SeaDots dots{};
  if (gPageCount < 2 || !uiDotsPlace(&dots)) {
    dots.n = 0;  // kMaxPages dots always fit
  }
  const Page *p = pagesActive();
  UiSeaSurf surf{w};
  CRUMB_STEP(STEP_FILL_ROWS);
  if (seaDraw(surf, gSea, w, p && p->name[0] ? p->name : "Page", dots, kSeaIcons)) {
    gRimDirty = true;
  }
  gSeaClock.drew(now);
}

// Draws the Fill face, repainting only the rows that changed since the last draw: the band
// between the old and new fill edge, plus every text, the dots or the token mark that overlaps
// a repainted row (whole element height, so nothing is left half drawn). A full paint after
// uiPaint, a page change or an on/off change.
inline void uiFillDraw() {
  if (!gDisplayOk || gScreenIdle) {
    return;
  }
  if (uiSeaFace()) {
    uiSeaDraw();
    return;
  }
  if (gSea) {
    gSea->shown.valid = false;  // the canvas gets another face
  }
  PERF_SCOPE("fill face");
  CRUMB_STEP(STEP_FILL_DRAW);
  const PageTheme *t = uiTheme();
  static UiFillShown w;
  uiFillWant(&w);
  const UiFillShown &o = gFillShown;
  static bool rows[kScreenH];
  memset(rows, 0, sizeof(rows));
  auto mark = [&](int a, int b) {
    if (a < 0) {
      a = 0;
    }
    if (b >= kScreenH) {
      b = kScreenH - 1;
    }
    for (int y = a; y <= b; y++) {
      rows[y] = true;
    }
  };
  auto marked = [&](const UiFillElem &e) {
    for (int y = e.y0 < 0 ? 0 : e.y0; y <= e.y1 && y < kScreenH; y++) {
      if (rows[y]) {
        return true;
      }
    }
    return false;
  };
  if (!o.valid || o.lit != w.lit || o.col != w.col) {
    mark(0, kScreenH - 1);
  } else {
    // A moving surface repaints its band every frame, and the band it left (TIN-1874).
    if (o.wave) {
      mark(o.waveTop, o.waveBot);
    }
    if (w.wave) {
      mark(w.waveTop, w.waveBot);
    }
    if (o.top != w.top) {
      mark(o.top < w.top ? o.top : w.top, (o.top > w.top ? o.top : w.top) - 1);
    }
    if (o.line != w.line) {
      if (o.line >= 0) {
        mark(o.line, o.line);
      }
      if (w.line >= 0) {
        mark(w.line, w.line);
      }
    }
    if (o.drag != w.drag) {
      mark(kFillElemName.y0, kFillElemName.y1);
      mark(kFillElemScene.y0, kFillElemScene.y1);
      mark(kFillElemNum.y0, kFillElemNum.y1);
    } else if (o.num != w.num) {
      mark(kFillElemNum.y0, kFillElemNum.y1);
    }
    if (strcmp(o.scene, w.scene) != 0) {
      mark(kFillElemScene.y0, kFillElemScene.y1);
    }
    if (o.token != w.token) {
      mark(kFillElemToken.y0, kFillElemToken.y1);
    }
    if (o.batt != w.batt) {
      mark(kFillElemBatt.y0, kFillElemBatt.y1);
    }
#if SERIAL_DEBUG
    if (o.battDbg != w.battDbg) {
      mark(kFillElemBattDbg.y0, kFillElemBattDbg.y1);
    }
#endif
  }
  // An element touched anywhere is repainted whole. Ranges may overlap (the scene and the
  // level number do; text sizes are tuned in text_style.h), so repeat until nothing new is hit.
  const UiFillElem *elems[] = {&kFillElemName, &kFillElemScene, &kFillElemNum,
                               &kFillElemDots, &kFillElemToken, &kFillElemBatt
#if SERIAL_DEBUG
                               , &kFillElemBattDbg
#endif
  };
  static const int kElems = sizeof(elems) / sizeof(elems[0]);
  bool draw[kElems] = {};
  for (bool grew = true; grew;) {
    grew = false;
    for (int i = 0; i < kElems; i++) {
      if (!draw[i] && marked(*elems[i])) {
        draw[i] = true;
        mark(elems[i]->y0, elems[i]->y1);
        grew = true;
      }
    }
  }
  bool any = false;
  CRUMB_STEP(STEP_FILL_ROWS);
  for (int y = 0; y < kScreenH;) {
    if (!rows[y]) {
      y++;
      continue;
    }
    int y1 = y;
    while (y1 + 1 < kScreenH && rows[y1 + 1]) {
      y1++;
    }
    any = true;
    // The run in up to three pieces: background, the level line, the fill.
    auto flat = [&](int a, int b) {
      if (a > b) {
        return;
      }
      const int split = w.lit ? (w.top < a ? a : (w.top > b + 1 ? b + 1 : w.top)) : b + 1;
      if (split > a) {
        dispFillRect(0, a, kScreenW, split - a, t->bg);
      }
      if (split <= b) {
        dispFillRect(0, split, kScreenW, b - split + 1, w.col);
      }
      if (w.line >= a && w.line <= b && !(w.lit && w.line >= w.top)) {
        dispHLine(0, w.line, kScreenW, t->ringTrack);
      }
    };
    if (w.wave && w.waveTop <= y1 && w.waveBot >= y) {
      // The surface band per column; flat above and below it.
      const int a = w.waveTop > y ? w.waveTop : y;
      const int b = w.waveBot < y1 ? w.waveBot : y1;
      flat(y, a - 1);
      uiFillWaveRows(t, w, (int16_t)a, (int16_t)b);
      flat(b + 1, y1);
    } else {
      flat(y, y1);
    }
    y = y1 + 1;
  }
  gFillShown = w;
  if (!any) {
    return;
  }
  gRimDirty = true;
  CRUMB_STEP(STEP_FILL_TEXT);
  if (draw[0]) {
    const Page *p = pagesActive();
    const char *name = p && p->name[0] ? p->name : "Page";
    const uint16_t overBg = w.drag ? colorMix565(t->ink, t->bg, 45) : t->ink;
    const uint16_t overFill = w.drag ? colorMix565(t->ink, t->fillOn, 45) : t->ink;
    uiFillText(name, kFillNameY, kFontNameFill, overBg, overFill, w, 1);
  }
  if (draw[1] && !w.drag && w.scene[0]) {
    uiFillText(w.scene, kFillSceneY, kFontSceneFill, t->mute, t->ink, w, 3);
  }
  if (draw[2] && w.drag && w.num >= 0) {
    char buf[12];
    snprintf(buf, sizeof(buf), "%d%%", w.num);
    uiFillText(buf, kFillNumY, kFontLevelFill, t->ink, t->ink, w, 1);
  } else if (draw[2] && w.drag && w.num == kFillNumOff) {
    uiFillText("Off", kFillNumY, kFontOffFill, t->ink, t->ink, w, 1);
  }
  if (draw[3]) {
    CRUMB_STEP(STEP_FILL_DOTS);
    const uint16_t under = uiFillRowCol(t, w, kDotsY);
    uiDrawPageDotsCols(t->ink, colorMix565(t->ink, under, 42));
  }
  if (draw[4] && w.token) {
    dispFillCircle(kScreenCx, kTokenMarkY, 4, t->error);
  }
  if (draw[5]) {
    // The page's fill colour, not the rows under the sign: the chip stays the same while dimming.
    uiDrawBattSign(t, w.batt, t->fillOn, t->fillOn);
  }
#if SERIAL_DEBUG
  if (draw[6] && w.battDbg >= 0) {
    char buf[32];
    uiBattDbgText(buf, sizeof(buf));
    uiFillText(buf, kBattDbgY, kFontSceneClassic, t->mute, t->ink, w, 1);
    uiBattDbgText2(buf, sizeof(buf));
    if (buf[0]) {
      uiFillText(buf, kBattDbgY2, kFontSceneClassic, t->mute, t->ink, w, 1);
    }
    uiBattDbgText3(buf, sizeof(buf));
    if (buf[0]) {
      uiFillText(buf, kBattDbgY3, kFontSceneClassic, t->mute, t->ink, w, 1);
    }
  }
#endif
}

// Rim restore on Fill: every pixel of the rim band inside [s, e) gets its row's colour (fill,
// background or the level line; on a page with sides, what the sea shows there); the token mark goes back on top. Only the bounding box of the
// window is scanned, and a pixel is tested against the two window edges with cross products
// (no trigonometry per pixel). Windows of 180 degrees or more are split in halves.
inline void uiFillRimRestoreSector(float s, float len, bool full) {
  const PageTheme *t = uiTheme();
  const UiFillShown &w = gFillShown;
  const bool sea = uiSeaFace();
  if (sea && !(gSea && gSea->shown.valid)) {
    return;  // a full paint comes
  }
  const int32_t rIn = kRimRestoreInner - 1;
  const int32_t rOut = kRimRestoreOuter;
  const int32_t ir2 = rIn * rIn + rIn;
  const int32_t or2 = rOut * rOut + rOut;
  const float k = 3.14159265f / 180.0f;
  const float c0 = cosf(s * k), s0 = sinf(s * k);
  const float c1 = cosf((s + len) * k), s1 = sinf((s + len) * k);
  int16_t x0 = 0, x1 = kScreenW - 1, y0 = (int16_t)(kScreenCy - rOut), y1 = (int16_t)(kScreenCy + rOut);
  if (!full) {
    // Bounding box: both edges at both radii, plus the outer rim where the window crosses an axis.
    float bx0 = 1e6f, bx1 = -1e6f, by0 = 1e6f, by1 = -1e6f;
    auto add = [&](float px, float py) {
      bx0 = px < bx0 ? px : bx0;
      bx1 = px > bx1 ? px : bx1;
      by0 = py < by0 ? py : by0;
      by1 = py > by1 ? py : by1;
    };
    add(c0 * rIn, s0 * rIn);
    add(c0 * rOut, s0 * rOut);
    add(c1 * rIn, s1 * rIn);
    add(c1 * rOut, s1 * rOut);
    for (int a = 0; a < 360; a += 90) {
      if (uiNormDeg((float)a - s) <= len) {
        add(cosf(a * k) * rOut, sinf(a * k) * rOut);
      }
    }
    x0 = (int16_t)(kScreenCx + floorf(bx0) - 1);
    x1 = (int16_t)(kScreenCx + ceilf(bx1) + 1);
    y0 = (int16_t)(kScreenCy + floorf(by0) - 1);
    y1 = (int16_t)(kScreenCy + ceilf(by1) + 1);
  }
  x0 = x0 < 0 ? 0 : x0;
  x1 = x1 >= kScreenW ? (int16_t)(kScreenW - 1) : x1;
  y0 = y0 < 0 ? 0 : y0;
  y1 = y1 >= kScreenH ? (int16_t)(kScreenH - 1) : y1;
  for (int16_t y = y0; y <= y1; y++) {
    const int32_t dy = y - kScreenCy;
    const uint16_t col = uiFillRowCol(t, w, y);
    int16_t runX = -1;
    for (int16_t x = x0; x <= x1 + 1; x++) {
      bool in = false;
      if (x <= x1) {
        const int32_t dx = x - kScreenCx;
        const int32_t d2 = dx * dx + dy * dy;
        // Inside the sector: angle(p) - s and (s + len) - angle(p) both in [0, 180].
        in = d2 >= ir2 && d2 < or2 &&
             (full || ((float)dy * c0 - (float)dx * s0 >= -0.5f && (float)dx * s1 - (float)dy * c1 >= -0.5f));
      }
      if (sea) {
        if (in) {
          dispSetPixel(x, y, seaColorAt(*gSea, x, y));
        }
        continue;
      }
      if (in && runX < 0) {
        runX = x;
      } else if (!in && runX >= 0) {
        dispHLine(runX, y, x - runX, col);
        runX = -1;
      }
    }
  }
}

inline void uiFillRimRestore(float s, float e) {
  CRUMB_STEP(STEP_FILL_RIM_RESTORE);
  const float len = e - s;
  if (len >= 359.9f) {
    uiFillRimRestoreSector(0, 360.0f, true);
  } else if (len >= 179.0f) {
    uiFillRimRestoreSector(s, len / 2, false);
    uiFillRimRestoreSector(s + len / 2, len - len / 2, false);
  } else if (len > 0) {
    uiFillRimRestoreSector(s, len, false);
  }
  if (uiSeaFace() ? gSea && gSea->shown.valid && gSea->shown.icon[SEA_TOKEN] >= 0 : gFillShown.token) {
    dispFillCircle(kScreenCx, kTokenMarkY, 4, uiTheme()->error);
  }
}

// Moves the drawn fill toward the finger's level for the time since its last step, or keeps it
// on the finger once it got there.
inline void uiFillDimAdvance() {
  const uint32_t nowUs = micros();
  const uint32_t dtUs = nowUs - gFillDimStepUs;
  gFillDimStepUs = nowUs;
  if (gFillDimStuck) {
    gFillDimDrawn = (float)gFillDimTarget;
    return;
  }
#if DISPLAY_TIMING
  const int16_t fromPx = (int16_t)lroundf(gFillDimDrawn * (float)kScreenH / 100.0f);
#endif
  gFillDimStuck = fillDimTravel(&gFillDimDrawn, gFillDimTarget, fillDimTravelLevels(dtUs, kScreenH));
#if DISPLAY_TIMING
  const int16_t toPx = (int16_t)lroundf(gFillDimDrawn * (float)kScreenH / 100.0f);
  if (toPx != fromPx || gFillDimStuck) {
    PERF_FILL_TRAVEL(dtUs, fromPx, toPx, (int16_t)((gFillDimTarget * kScreenH + 50) / 100), gFillDimStuck);
  }
#endif
}

// Where the finger is sets the level, or off (absolute, fill_dim.h); the drawn fill travels to it.
inline void uiFillDimFromPoint(int16_t x, int16_t y) {
  uiIdleNoteTouch(millis());
  gFillDimTarget = fillDimLevelAt(x, y, kScreenW, kScreenH);
  uiFillDimAdvance();
  if (uiSeaFace()) {
    uiFillDraw();  // one side's water; what the switch knows of the light changes at the lift
    return;
  }
  if (gFillDimTarget == kFillDimOff) {
    // The off zone: the lift turns the light off (uiFillDimOffRelease). Nothing else changes now,
    // so the drag can still come back up.
    uiFillDraw();
    return;
  }
  gBriPct = gFillDimTarget;  // what the lift sends
  gBriKnown = true;
  gDimHavePct = true;
  if (!uiLightLit()) {  // dragging from off turns the light on
    gLightOn = true;
    gLightOnKnown = true;
    if (uiSplitTwoLights()) {
      gTapOn = true;
      gTapOnKnown = true;
      gDblOn = true;
      gDblOnKnown = true;
    }
  }
  uiFillDraw();
}

inline bool uiTrySwipe(int16_t x, int16_t y);
inline bool uiFireEvent(const char *event);
inline bool uiFireTap(bool dbl, TapSide side);

// The touch now down is a drag or a swipe, not a tap. If it was the second tap of a double tap across the
// middle, the first one was a single tap on the other light: it runs now, before anything else.
inline void uiTapMoved() {
  if (gTap.moved()) {
    uiFireTap(false, gTap.side);
  }
}

// A finger moving on a Fill page: vertical = dim (the finger's height is the level, once armed),
// horizontal = page swipe. Without a dimmer a vertical drag does nothing (and is not a tap). On a page
// with sides the drag dims the light of the side where the finger went down, wherever it goes then.
inline void uiFillMove(int16_t x, int16_t y) {
  CRUMB_STEP(STEP_FILL_MOVE);
  if (gSwipeDone) {
    return;
  }
  const int16_t dx = (int16_t)(x - gTouchStartX);
  const int16_t dy = (int16_t)(y - gTouchStartY);
  const int16_t ax = (int16_t)abs(dx);
  const int16_t ay = (int16_t)abs(dy);
  // Axis lock with a margin: one axis must lead the other by 1.5x, so a wobbly swipe does not
  // turn into a dim and a slanted drag does not turn into a swipe.
  const bool vertical = 2 * ay > 3 * ax;
  const bool horizontal = 2 * ax > 3 * ay;
  const bool sea = uiSeaFace();
  const uint8_t side = tapSideAt(gTouchStartX);
  const bool dim = sea ? gSide[side].dims : uiHasDim();
  const bool wantDim = dim && vertical && ay >= (gTap.second ? kFillDimStartSecondPx : kFillDimStartPx);
  if (!wantDim) {
    gFillDimArm = 0;  // "two in a row" means in a row
  }
  if (!dim) {
    if (vertical && ay >= kFillNoDimCancelPx) {
      // Ends the gesture: no tap on lift, no page change, and a waiting first tap is dropped (one
      // on the other side runs, uiTapMoved).
      gSwipeDone = true;
      uiTapMoved();
      gTouchGesture = "none (vertical, no dimmer)";
      return;
    }
  } else if (wantDim) {
    // Sustained movement only: two accepted reports in a row past the threshold, same way.
    const int8_t sign = dy < 0 ? -1 : 1;
    if (gFillDimArm == 0 || gFillDimArmSign != sign) {
      gFillDimArm = 1;
      gFillDimArmSign = sign;
      return;
    }
    gFillDimArm = 0;
    // A pending first tap is dropped, never fired: the person wanted to dim, not toggle. Kept
    // aside in case the drag turns out to be a tap (uiTouchEnd). One on the other side was for the
    // other light: it runs now (uiTapMoved), so there is nothing to keep.
    gFillDragHadSecond = gTap.second && !gTap.crossed;
    gFillDragHadWait = gTap.wait && !gTap.crossed;
    uiTapMoved();
    PERF_INPUT("fill drag");
    gTouchGesture = "dim";
    gFillDragSavedBriKnown = gBriKnown;
    gFillDragSavedBri = gBriPct;
    gFillDragMaxDy = ay;
    uiFbTake(&gDragSnap);
    gFillDragStartLit = uiLightLit();
    gFillDragStartPct = uiLightLit() ? (gBriKnown ? uiClampPct(gBriPct) : 100) : 0;
    if (gUnconf != UNCONF_NONE || gSettle) {
      // Moving or muted water: the fill starts where it is drawn, not where it would settle.
      gFillDragStartPct = (int)lroundf(uiFillPct(millis()));
    }
    // The fill starts where it is drawn now (empty when off) and travels to the finger.
    gFillDimDrawn = (float)gFillDragStartPct;
    if (sea) {
      gSeaDragSide = (int8_t)side;
      gFillDragStartLit = uiSide(side).on;
      gFillDimDrawn = seaPct(gSeaMotion[side], millis());
      gFillDragStartPct = (int)lroundf(gFillDimDrawn);
      seaDrop(&gSeaMotion[side]);  // the finger sets its level now; the other wave goes on
    }
    gFillDimStuck = false;
    gFillDimStepUs = micros();
    PERF_FILL_TRAVEL_BEGIN();
    gTouchMode = TOUCH_RING;  // a dim drag: the lift sends the level, never a tap
    gUiPressed = false;
    gDimDragging = true;
    uiUnconfDrop();  // the finger sets the level now (TIN-1874)
    gDimHavePct = false;
    uiFillDimFromPoint(x, y);
    return;
  }
  if (horizontal) {
    uiTrySwipe(x, y);  // still needs kSwipeMinPx along x
    return;
  }
  // A slanted drag that locks neither axis and goes far is not a tap either: end the gesture
  // without a tap, and drop a waiting first tap (uiTapMoved). With a dimmer the vertical axis can still win
  // as the finger straightens, so only a much longer slanted drag ends it there.
  const int16_t far = dim ? (int16_t)(2 * kSwipeMinPx) : kSwipeMinPx;
  if (!vertical && (ax >= far || ay >= far)) {
    gSwipeDone = true;
    uiTapMoved();
    gTouchGesture = "none (slanted)";
  }
}

inline void uiUnconfLoadActive();
inline void uiSidesEnsure();

// An unknown state on Ready (the first Ready after boot, a wake, a failed command that put back an
// unknown state) waits for the read instead of drawing "Off" (TIN-1874).
inline void uiUnconfEnsure() {
  if (uiPageHasSides()) {
    uiSidesEnsure();
    return;
  }
  if (gUi == UI_READY && gUnconf == UNCONF_NONE && !gSettle && !gDimDragging && !gLightOnKnown &&
      !gTapOnKnown && !gDblOnKnown) {
    uiUnconfLoadActive();
  }
}

inline void uiDrawReadyFace() {
  if (!gDisplayOk || gScreenIdle) {
    return;
  }
  uiUnconfEnsure();
  if (uiFillFace()) {
    uiFillDraw();
    return;
  }
  CRUMB_STEP(STEP_FACE);
  PERF_SCOPE("face");
  gRimDirty = true;
  const PageTheme *t = uiTheme();
  const bool split = uiSplitTwoLights();
  const bool tapLit = !gTapOnKnown || gTapOn;
  const bool dblLit = !gDblOnKnown || gDblOn;
  const bool lit = uiLightLit();
  const int16_t innerR = kBtnRadius - (gUiPressed ? 4 : 6);
  if (split) {
    const uint16_t left = gTapOnKnown && gTapOn ? t->fillOn : t->fillOff;
    const uint16_t right = gDblOnKnown && gDblOn ? t->fillOn : t->fillOff;
    uiFillDiscSide(false, kBtnRadius, left);
    uiFillDiscSide(true, kBtnRadius, right);
    const uint16_t leftIn =
        gUiPressed ? (tapLit ? t->accent : colorMix565(left, t->ink, 80)) : left;
    const uint16_t rightIn =
        gUiPressed ? (dblLit ? t->accent : colorMix565(right, t->ink, 80)) : right;
    uiFillDiscSide(false, innerR, leftIn);
    uiFillDiscSide(true, innerR, rightIn);
  } else {
    const uint16_t fill = uiFillCol(t);
    const uint16_t inner = gUiPressed ? (lit ? t->accent : colorMix565(fill, t->ink, 80)) : fill;
    dispFillCircle(kScreenCx, kScreenCy, kBtnRadius, fill);
    if (inner != fill) {  // same pixels either way; skips 21k canvas writes when not pressed
      dispFillCircle(kScreenCx, kScreenCy, innerR, inner);
    }
  }
  uiDrawRings(millis());

  const Page *p = pagesActive();
  const char *name = p && p->name[0] ? p->name : "Page";
  const int16_t nameBudget = uiDiscChord(kNameY, kBtnRadius) - 16;
  displayTextEllipsis(name, kNameY, kFontNameClassic, uiInkCol(t), nameBudget, 1);
  {
    // Behind the sign: the inner disc (both halves on the split face).
    uint16_t bgA, bgB;
    if (split) {
      const uint16_t left = gTapOnKnown && gTapOn ? t->fillOn : t->fillOff;
      const uint16_t right = gDblOnKnown && gDblOn ? t->fillOn : t->fillOff;
      bgA = gUiPressed ? (tapLit ? t->accent : colorMix565(left, t->ink, 80)) : left;
      bgB = gUiPressed ? (dblLit ? t->accent : colorMix565(right, t->ink, 80)) : right;
    } else {
      const uint16_t fill = uiFillCol(t);
      bgA = bgB = gUiPressed ? (lit ? t->accent : colorMix565(fill, t->ink, 80)) : fill;
    }
    uiDrawBattSign(t, battSignKey(gBattShownPct, kBattSignInner), bgA, bgB);
  }
#if SERIAL_DEBUG
  if (gBattDbgMv >= 0) {
    char buf[32];
    uiBattDbgText(buf, sizeof(buf));
    displayTextCenter(buf, kBattDbgY, kFontSceneClassic, uiSceneCol(t));
    // Row 2 (TIN-1798) only on Fill: above row 1 the Classic button disc is too narrow for it.
  }
#endif

  if ((!split || uiPageHasSides()) && gSceneHave && gSceneName[0] && lit) {
    const int16_t sceneBudget = uiDiscChord(kSceneY, kBtnRadius) - 16;
    displayTextEllipsis(gSceneName, kSceneY, kFontSceneClassic, uiSceneCol(t), sceneBudget, 8);
  }
  uiDrawPageDots(t);
  // Console token rejected: a quiet marker; the switch keeps working from NVS.
  if (gConsoleAuthRejected) {
    dispFillCircle(kScreenCx, kTokenMarkY, 4, t->error);
  }
}

// A status screen's text (status_text.h): each line centred, in the theme's ink or muted colour.
inline void uiDrawStatusLines(StatusScreen st, const char *version) {
  const PageTheme *t = uiTheme();
  StatusLine lines[2];
  const uint8_t n = statusLines(st, version, lines);
  for (uint8_t i = 0; i < n; i++) {
    displayTextCenter(lines[i].text, lines[i].cy, *lines[i].font, lines[i].mute ? t->mute : t->ink);
  }
}

inline void uiPaint() {
  if (gScreenIdle && (gUi == UI_READY || gUi == UI_EMPTY || gUi == UI_UPDATING)) {
    return;
  }
  if (!gDisplayOk) {
    gUiPainted = gUi;
    return;
  }

  CRUMB_STEP(STEP_PAINT);
  PERF_SCOPE(uiScreenName(gUi));
  const unsigned long now = millis();
  const PageTheme *t = uiTheme();
  {
    PERF_SCOPE("fillScreen");
    dispFill(t->bg);
  }
  gRimDrawn = false;  // the canvas no longer holds the rim overlay
  gRimDirty = true;
  uiFillForget();
  gFacePaintedFill = uiFillFace();

  if (gUi == UI_UPDATING) {
    otaPaintScreen();
    gUiPainted = gUi;
    gUiPulseMs = now;
    return;
  }
  if (gUi == UI_READY || gUi == UI_EMPTY) {
    uiDrawReadyFace();
  } else {
    const uint16_t ring = uiRingColor(gUi, now);
    dispFillCircle(kScreenCx, kScreenCy, kBtnRadius, t->bg);
    dispDrawCircle(kScreenCx, kScreenCy, kBtnRadius, ring);
    dispDrawCircle(kScreenCx, kScreenCy, kBtnRadius - 1, ring);
    dispDrawCircle(kScreenCx, kScreenCy, kRingOuter, ring);
  }

#ifndef FIRMWARE_VERSION
#define FIRMWARE_VERSION "?"
#endif
  // The lines come from status_text.h, which the host tests render (TIN-1516).
  StatusScreen st = ST_COUNT;
  switch (gUi) {
    case UI_WIFI:
      st = ST_WIFI;
      break;
    case UI_WIFI_FAIL:
      st = ST_WIFI_FAIL;
      break;
    case UI_NO_BRIDGE:
      st = ST_NO_BRIDGE;
      break;
    case UI_LOADING:
      st = ST_LOADING;
      break;
    case UI_PAIRING:
      st = ST_PAIRING;
      break;
    case UI_BUSY:
      st = ST_BUSY;
      break;
    case UI_ERROR:
      st = ST_ERROR;
      break;
    case UI_TOKEN:
      st = ST_TOKEN;
      break;
    case UI_BOOT:
      st = ST_BOOT;
      break;
    default:
      break;
  }
  if (st != ST_COUNT) {
    uiDrawStatusLines(st, FIRMWARE_VERSION);
  }

  if (gUi == UI_READY) {
    gBriShown = -1;
    uiDrawLevel();
  }

  gUiPainted = gUi;
  gUiPulseMs = now;
}

// "Charge battery" (TIN-1771): a system state like "No Wi-Fi", not a page. battery.h paints it
// and then sleeps; nothing here reads touch.
inline void uiPaintBatteryEmpty() {
  if (!gDisplayOk) {
    return;
  }
  const PageTheme *t = uiTheme();
  dispFill(t->bg);
  gRimDrawn = false;
  uiFillForget();
  gUiPainted = (UiScreen)255;  // whatever runs next repaints its own screen
  dispDrawCircle(kScreenCx, kScreenCy, kBtnRadius, t->error);
  dispDrawCircle(kScreenCx, kScreenCy, kBtnRadius - 1, t->error);
  dispDrawCircle(kScreenCx, kScreenCy, kRingOuter, t->error);
  uiBattIcon(kScreenCx, 112, 48, 24, 2, 4, t->ink, t->error);
  uiDrawStatusLines(ST_CHARGE, "");
#if SERIAL_DEBUG
  // Debug builds: what the halt read at the last wake, and the wakes since it began.
  if (gBattWakeMv >= 0) {
    char buf[40];
    const int cell = (int)(battCellMv((float)gBattWakeMv) + 5.0f) / 10;  // centivolts
    if (gBattWakePct < 0) {
      snprintf(buf, sizeof(buf), "%dmV no batt", gBattWakeMv);
    } else {
      snprintf(buf, sizeof(buf), "%dmV %d.%02dV %d%%", gBattWakeMv, cell / 100, cell % 100, gBattWakePct);
    }
    displayTextCenter(buf, 172, kFontSceneClassic, t->mute);
    snprintf(buf, sizeof(buf), "1st %dmV t%d g%d", gBattWakeFirstMv, gBattTimerWakes, gBattTouchWakes);
    displayTextCenter(buf, 188, kFontSceneClassic, t->mute);
  }
#endif
}

inline bool uiNeedsPulse(UiScreen s) { return s == UI_PAIRING || s == UI_LOADING; }

inline void uiApplyLastSceneName() {
  gSceneHave = false;
  gSceneName[0] = 0;
  const HueRecipe *r = recipesFindScene(pagesActiveId());
  const char *rid = pagesLastSceneRid();
  if (!r || !rid || !rid[0]) {
    return;
  }
  for (uint8_t i = 0; i < r->sceneCount; i++) {
    if (strcmp(r->scenes[i].rid, rid) == 0) {
      recipeCopyField(gSceneName, sizeof(gSceneName), r->scenes[i].name);
      gSceneHave = gSceneName[0] != 0;
      return;
    }
  }
}

inline void uiLoadLevel() {
  const char *id = pagesActiveId();
  if (id && id[0] && !hueJobArmRefresh(id, true)) {
    gNeedHueState = true;
  }
}

inline void uiSyncFace() {
  if (gScreenIdle || (gUi != UI_READY && gUi != UI_EMPTY)) {
    return;
  }
  uiDrawReadyFace();
  if (uiHasDim()) {
    gBriShown = -1;
    uiDrawLevel();
  }
}

inline void uiSetLightOn(bool on) {
  const bool changed = !gLightOnKnown || on != gLightOn;
  gLightOn = on;
  gLightOnKnown = true;
  gLightStateMs = millis();
  if (!on) {
    gSceneHave = false;
    gSceneName[0] = 0;
  }
  if (changed) {
    uiSyncFace();
  }
}

inline void uiRefreshSoon(unsigned long delayMs) {
  gRefreshAt = true;
  gRefreshAtMs = millis() + delayMs;
}

// A command turned a dimmable light on (TIN-1874): its level is not confirmed until the readback.
// A plain toggle keeps the level it had (unconfirmed LEVEL); a scene sets its own (BLANK). Off is
// known at once: a settle drains whatever was waiting.
// drawnBefore: uiLevelDrawnPct from before the command changed the state.
inline void uiUnconfAfterOn(bool on, bool isScene, float drawnBefore) {
  if (!on) {
    uiUnconfConfirmFrom(millis(), drawnBefore);
    return;
  }
  if (!uiHasDim()) {
    uiUnconfDrop();  // full when on: nothing left to confirm
    return;
  }
  uiUnconfBegin(isScene || !gBriKnown ? UNCONF_BLANK : UNCONF_LEVEL);
}

inline void uiReadbackSoon(unsigned long now, bool waits = gUnconf != UNCONF_NONE) {
  // The Bridge is the truth: read it back once the transition settled. A level the face shows as
  // unconfirmed is read early, and checked again at the usual time (TIN-1874 decision 5).
  if (waits) {
    gReadback = RB_EARLY_DUE;
    gReadbackCmdMs = now;
    uiRefreshSoon(kRefreshEarlyMs);
  } else {
    gReadback = RB_NONE;
    uiRefreshSoon(kRefreshAfterCmdMs);
  }
}

// ---------------------------------------------------------------- a page with sides (issue #120)
//
// gSide is what the switch knows of each light (side_state.h): 0 is left, 1 is right. The faces and
// the drag read it through uiSide. It is only live while gSidesLive; the old pair and pages with one
// target keep using the globals above. The sea draws from gSide. uiSidesShow copies it to those globals,
// which the Classic split face and its ring still draw from. A drag, on the ring or on the sea, does not
// change gSide: it keeps the truth, so letting go without sending puts the face back by itself.
// All of this belongs to the loop; the hueJob task only sees HueJob and answers with HueJobResult.

inline int uiSideOfRid(const char *rid) {
  for (uint8_t s = 0; s < 2; s++) {
    if (rid[0] && strcmp(gSideRid[s], rid) == 0) {
      return s;
    }
  }
  return -1;
}

inline void uiSceneNameClear() {
  gSceneHave = false;
  gSceneName[0] = 0;
}

// gSide to the globals. The page is lit while one of its lights is; with both off no scene is on. The
// scene cursor stays: a side does not restart the cycle. During a ring drag the face shows what the
// release will do: the level on the lights that are on, or on all of the dimmer set when none is.
inline void uiSidesShow() {
  bool on[2];
  for (uint8_t s = 0; s < 2; s++) {
    on[s] = gSide[s].known && gSide[s].on;
  }
  if (uiRingDragging()) {
    const bool takes[2] = {sideRingTakes(gSide, 0), sideRingTakes(gSide, 1)};
    on[0] = on[0] || takes[0];
    on[1] = on[1] || takes[1];
  }
  gTapOnKnown = gSide[0].known || on[0];
  gTapOn = on[0];
  gDblOnKnown = gSide[1].known || on[1];
  gDblOn = on[1];
  gLightOnKnown = gTapOnKnown || gDblOnKnown;
  gLightOn = on[0] || on[1];
  if (!gLightOn) {
    uiSceneNameClear();
  }
  if (!uiRingDragging()) {
    const RingShow ring = sidesRing(gSide);
    gBriKnown = ring.known;
    gBriPct = ring.known ? ring.pct : gBriPct;
  }
}

// The ring's motion follows the light whose level it shows. drawnBefore: uiLevelDrawnPct from before
// the change (where a settle starts). On Fill each wave has its own motion instead, which follows gSide
// by itself at every draw (seaSync).
inline void uiSidesUnconf(unsigned long now, float drawnBefore) {
  if (pagesActiveIsFill()) {
    uiUnconfDrop();
    return;
  }
  if (gDimDragging) {
    return;
  }
  const SideConf c = sidesRing(gSide).conf;
  if (c == SIDE_CONFIRMED) {
    uiUnconfConfirmFrom(now, drawnBefore);
  } else {
    uiUnconfBegin(c == SIDE_BLANK ? UNCONF_BLANK : UNCONF_LEVEL);
  }
}

// A drag ended, sent or not: the face shows gSide again.
inline void uiSidesAfterDrag() {
  const unsigned long now = millis();
  const float drawnBefore = uiLevelDrawnPct(now);
  uiSidesShow();
  uiSidesUnconf(now, drawnBefore);
  gBriShown = -1;  // the arc on the canvas is the finger's
}

// Takes the active page's two lights (none on a page with one target), and which of them its dimmer
// set has, found by rid. True: the lights changed.
inline bool uiSidesLoadRids() {
  const HueRecipe *lights[2] = {nullptr, nullptr};
  recipesTwoChildLights(pagesActiveId(), &lights[0], &lights[1]);
  gSidesLive = uiPageHasSides();
  const Page *p = pagesActive();
  bool changed = false;
  for (uint8_t s = 0; s < 2; s++) {
    const char *rid = lights[s] ? lights[s]->rid : "";
    if (strcmp(gSideRid[s], rid) != 0) {
      changed = true;
      recipeCopyField(gSideRid[s], sizeof(gSideRid[0]), rid);
    }
    bool dims = false;
    for (uint8_t i = 0; p && p->dimMode == PAGE_DIM_LIGHTS && i < p->dimLightCount && i < kMaxDimLights; i++) {
      dims = dims || (rid[0] && strcmp(p->dimLights[i], rid) == 0);
    }
    gSide[s].dims = dims;
  }
  return changed;
}

// A poll gave the active page other lights: what the face knew was about the old ones, and so are the
// answers on their way. True then. The same two lights in the new shape (the first poll after an
// update) keep their on/off, and the shared level goes to the light it came from; the read follows.
inline bool uiSidesConfigTick() {
  const bool was = gSidesLive;
  const bool changed = uiSidesLoadRids();
  if (!changed && (was == gSidesLive || !gSidesLive)) {
    return false;
  }
  const unsigned long now = millis();
  if (gDimDragging && (was || gSidesLive)) {
    // The finger was setting a level for the old lights: nothing is sent, and the rest of the touch
    // does nothing (as when the face changes, uiFaceFlipTick).
    gDimDragging = false;
    gDimHavePct = false;
    gTouchMode = TOUCH_IDLE;
    gSwipeDone = true;
    gTouchGesture = "dim (dropped: lights changed)";
  }
  if (changed && !gSidesLive) {
    gTapOn = gTapOnKnown = gDblOn = gDblOnKnown = false;
    gTapStateMs = gDblStateMs = 0;
  } else if (gSidesLive) {
    LevelMem m;
    memset(&m, 0, sizeof(m));
    if (!changed) {
      m.tapKnown = gTapOnKnown;
      m.tapOn = gTapOnKnown && gTapOn;
      m.dblKnown = gDblOnKnown;
      m.dblOn = gDblOnKnown && gDblOn;
      m.sidePct[!m.tapOn && m.dblOn ? 1 : 0] = static_cast<uint8_t>(gBriKnown ? uiClampPct(gBriPct) : 0);
    }
    sidesRecall(&m, gSide, now);
    uiSeaMotionReset();
    const float drawnBefore = uiLevelDrawnPct(now);
    uiSidesShow();
    uiSidesUnconf(now, drawnBefore);
  }
  hueJobForgetReads();
  uiFbCancel();  // the answer it waited for will not be shown
  gNeedHueState = true;
  gNeedFullPaint = true;
  return true;
}

// A command's answer. Each light it was for shows it only if no newer command for that light is on
// its way; a light that did not take it goes back to the last state the Bridge confirmed, and the other
// one is not touched.
// snapOurs: gFbSnap is from before this command; slow: its comet was running.
inline void uiApplySided(const HueJobResult &r, bool snapOurs, bool slow) {
  const unsigned long now = millis();
  const float drawnBefore = uiLevelDrawnPct(now);
  const SideCmd cmd = r.isScene ? SIDE_CMD_SCENE
                      : r.kind == HUE_JOB_DIM && strcmp(r.event, "off") != 0 ? SIDE_CMD_LEVEL
                                                                            : SIDE_CMD_ONOFF;
  bool newest = false;
  bool back = false;
  bool changed = false;
  bool waits = false;
  bool newer = false;  // a light of it has a newer command on its way
  for (uint8_t i = 0; i < r.lightCount; i++) {
    const int s = uiSideOfRid(r.lights[i]);
    if (s < 0) {
      continue;
    }
    const SideAnswer a = sideAnswer(&gSide[s], r.gen, cmd, r.ok, r.lightOut[i], now);
    newest = newest || a.newest;
    back = back || a.back;
    changed = changed || a.changed;
    waits = waits || gSide[s].conf != SIDE_CONFIRMED;
    newer = newer || sideBusy(gSide[s]);
    if (a.back) {
      seaDrop(&gSeaMotion[s]);  // only this wave goes back, at once
    }
  }
  if (!newest) {
    return;  // newer commands for the same lights are on their way: their answers tell
  }
  if (r.isScene && r.ok) {
    if (!newer) {  // else that command already ended this scene on the face
      gSceneHave = r.sceneHave;
      recipeCopyField(gSceneName, sizeof(gSceneName), r.sceneName);
    }
  } else if (changed) {
    uiSceneNameClear();  // a light was switched or dimmed here: the scene is over
  } else if (back && (r.isScene || snapOurs)) {
    // Nothing changed: the name from before this gesture; the read corrects it.
    gSceneHave = snapOurs && gFbSnap.sceneHave;
    recipeCopyField(gSceneName, sizeof(gSceneName), gSceneHave ? gFbSnap.scene : "");
  }
  uiSidesShow();
  if (gUi != UI_READY && gUi != UI_EMPTY) {
    return;
  }
  // Red also when only one of two lights failed. Not when the one that failed already has a newer
  // command on its way: that one's answer tells. A light that is gone is no failure if the other
  // one took the command.
  const bool failed = !r.ok && back;
  if (failed) {
    uiUnconfDrop();
    uiFlashError();
  } else if (slow) {
    gRimMode = RIM_CONFIRM;
    gRimUntilMs = millis() + kConfirmRingMs;
  }
  uiSidesUnconf(now, drawnBefore);
  if (!gScreenIdle) {
    uiSyncFace();
  }
  if (back) {
    gReadback = RB_NONE;
    uiRefreshSoon(300);
  } else {
    uiReadbackSoon(now, waits && uiHasDim());
  }
}

// What a read found for each light. A light that did not answer stays as it was, confirmed or not;
// the other one is confirmed all the same. True: at least one answered.
inline bool uiSidesRead(const HueJobResult &r, unsigned long now) {
  bool any = false;
  LevelMem *mem = nullptr;
  for (uint8_t i = 0; i < r.lightCount; i++) {
    const int s = uiSideOfRid(r.lights[i]);
    if (s < 0 || !sideRead(&gSide[s], r.lightOut[i], now)) {
      continue;
    }
    any = true;
    mem = mem ? mem : levelMemSlot(pagesActiveId());
    if (mem) {
      sideRemember(mem, static_cast<uint8_t>(s), gSide[s]);  // only from reads, as uiRememberActive
    }
  }
  return any;
}

// A tap or a double tap: painted at once, unless the queue refused it or the task must read first.
inline bool uiFireSided(bool dbl, TapSide side) {
  const char *id = pagesActiveId();
  const unsigned long now = millis();
  const float drawnBefore = uiLevelDrawnPct(now);
  uiSidesConfigTick();  // a config applied in this same pass: forget what was known of other lights
  const HueRecipe *lr[2] = {nullptr, nullptr};
  recipesSides(id, &lr[0], &lr[1]);
  const uint8_t first = dbl ? 0 : static_cast<uint8_t>(side);
  const uint8_t n = dbl ? 2 : 1;
  const char *rids[2] = {nullptr, nullptr};
  LightNow state[2] = {};
  for (uint8_t i = 0; i < n; i++) {
    rids[i] = lr[first + i]->rid;
    state[i] = sideNow(gSide[first + i], now, kStateFreshMs);
  }
  UiFbSnap before;
  uiFbTake(&before);
  HueArmInfo info;
  const HueArmResult fr = hueJobArmLights(id, dbl ? recipesDouble(id) : lr[first], rids, state, n, &info);
  if (fr != HUE_ARM_OK) {
    uiSyncFace();
    if (fr == HUE_ARM_ERR) {
      uiFlashError();
    }
    return fr == HUE_ARM_NONE;
  }
  uiFbArm(before);
  gRefreshAt = false;
  const uint32_t gen = hueJobGen();
  bool changes = false;
  for (uint8_t i = 0; i < n; i++) {
    SideLight &l = gSide[first + i];
    changes = changes || !l.known || l.on != info.on;
    if (info.isScene) {
      sideSentScene(&l, gen, now);
    } else {
      sideSentOn(&l, gen, info.haveOn, info.on, now);
    }
  }
  if (info.haveOn) {
    if (info.isScene) {
      uiApplyLastSceneName();  // the cursor already points at the scene being recalled
    } else if (changes) {
      uiSceneNameClear();
    }
    uiSidesShow();
    uiSidesUnconf(now, drawnBefore);
  }
  uiSyncFace();
  return true;
}

// The ring let go: one level for the lights that are on, or for all of the dimmer set when none is.
// Always sent: either light may have changed since the last level.
inline bool uiSidesDimPut(int pct) {
  if (uiSidesConfigTick()) {
    return false;  // the page got other lights under the finger
  }
  const unsigned long now = millis();
  const char *rids[2] = {nullptr, nullptr};
  uint8_t n = 0;
  for (uint8_t s = 0; s < 2; s++) {
    if (gSide[s].dims) {
      rids[n++] = gSideRid[s];
    }
  }
  if (n == 0 || !hueJobArmLevel(pagesActiveId(), rids, n, pct, false)) {
    uiFlashError();  // nothing was sent: the touch end shows gSide again (uiSidesAfterDrag)
    return false;
  }
  uiFbArm(gDragSnap);
  gRefreshAt = false;
  sidesSentRing(gSide, hueJobGen(), pct, now, kStateFreshMs);
  uiSceneNameClear();
  return true;
}

enum UiSidePut : uint8_t {
  SIDE_PUT_SENT = 0,
  SIDE_PUT_SAME,     // the light already has it, confirmed and recent: nothing to send
  SIDE_PUT_NO_DIM,   // the light is not in the dimmer set
  SIDE_PUT_STALE,    // the page or its lights changed under the finger, or the screen sleeps
  SIDE_PUT_REFUSED,  // no Bridge, or the queue is full (red rim)
};

// One side's drag let go (Fill, TIN-1970): its light alone, by rid. pct is fillDimLevelAt's answer:
// 1-100, or kFillDimOff for the off zone. The rules are the ones of a Fill page with one light: sent
// once, on release; from off it turns the light on; the off zone turns it off and it keeps its last
// level; what the light already has is not sent again. An off is only skipped if the light is known to
// be off now (sideOffSame): one that shows off from memory or an old read gets it. gSide must still
// be from before the drag, and gDimDragging already false.
inline UiSidePut uiSideLevelPut(uint8_t side, int pct) {
  if (gScreenIdle || gIdleWakeHold || !gSidesLive || uiSidesConfigTick()) {
    return SIDE_PUT_STALE;
  }
  SideLight &l = gSide[side];
  if (!l.dims) {
    return SIDE_PUT_NO_DIM;
  }
  const unsigned long now = millis();
  const bool off = pct == kFillDimOff;
  if (off ? sideOffSame(l, now, kDimSameFreshMs) : sideLevelSame(l, uiClampPct(pct), now, kDimSameFreshMs)) {
    return SIDE_PUT_SAME;
  }
  pct = off ? 0 : uiClampPct(pct);
  UiFbSnap before;
  uiFbTake(&before);
  const float drawnBefore = uiLevelDrawnPct(now);
  const char *rid = gSideRid[side];
  if (!hueJobArmLevel(pagesActiveId(), &rid, 1, pct, off)) {
    uiFlashError();
    return SIDE_PUT_REFUSED;
  }
  uiFbArm(before);
  gRefreshAt = false;
  if (off) {
    sideSentOn(&l, hueJobGen(), true, false, now);
  } else {
    sideSentLevel(&l, hueJobGen(), pct, now);
  }
  uiSceneNameClear();
  uiSidesShow();
  uiSidesUnconf(now, drawnBefore);
  return SIDE_PUT_SENT;  // the touch end repaints
}

// The lift of a drag on a side of the sea.
inline void uiSeaRelease() {
  const uint8_t side = (uint8_t)gSeaDragSide;
  gDimDragging = false;  // gSide is the face again
  const UiSidePut put = uiSideLevelPut(side, gFillDimTarget);
  seaDrop(&gSeaMotion[side]);  // no glide: the water is where the finger left it, or back
  LOG("dim %s %d%% (%s)\n", side == 0 ? "left" : "right", gFillDimTarget,
      put == SIDE_PUT_SENT ? "sent" : (put == SIDE_PUT_SAME ? "nothing to send" : "not sent"));
}

inline void uiApplyUserResult(const HueJobResult &r) {
  PERF_HUE_RESULT(r.ok);
  PERF_INPUT("hue result");
  const int pageIdx = pagesIndexOf(r.pageId);
  // The answer to the command the rim is waiting for: the comet stops here.
  const bool mine = gFbPending && r.gen == gFbGen;
  bool slow = false;
  if (mine) {
    gFbPending = false;
    slow = gRimMode == RIM_COMET;
    if (slow) {
      uiRimClear();
    }
  }
  // gFbSnap is from before this command, also once its comet gave up (kCometMaxMs) or an older
  // command's failure ended it.
  const bool snapOurs = r.gen == gFbGen;
  // Scene cursor bookkeeping runs even when this result is not painted (newer tap, other page).
  if (r.isScene && pageIdx >= 0) {
    const bool cursorOurs = strcmp(pagesSceneRidAt(pageIdx), r.chosenRid) == 0;
    if (!r.ok && cursorOurs) {
      pagesSetSceneRidAt(pageIdx, r.prevRid);
    } else if (r.ok && cursorOurs && r.sceneRid[0] && strcmp(r.sceneRid, r.chosenRid) != 0) {
      pagesSetSceneRidAt(pageIdx, r.sceneRid);  // 404 skipped to the next scene
    }
  }
  if (r.sided) {
    if (pageIdx >= 0 && pageIdx == gPageIndex && gSidesLive) {
      uiApplySided(r, snapOurs, slow);
    }
    return;
  }
  if (pageIdx < 0 || pageIdx != gPageIndex || r.gen != hueJobGen()) {
    return;
  }
  if (gUi != UI_READY && gUi != UI_EMPTY) {
    return;
  }
  if (!r.ok) {
    uiUnconfDrop();  // the red rim tells it; the next read shows the truth
    if (snapOurs) {
      // Back to what the face showed before this command (the scene cursor is back too).
      uiFbRestore(gFbSnap);
      if (!gScreenIdle) {
        uiSyncFace();
      }
    } else if (r.isScene) {
      uiApplyLastSceneName();
      uiSyncFace();
    }
    uiFlashError();
    uiRefreshSoon(300);
    return;
  }
  if (slow) {
    gRimMode = RIM_CONFIRM;
    gRimUntilMs = millis() + kConfirmRingMs;
  }
  const unsigned long now = millis();
  const float drawnBefore = uiLevelDrawnPct(now);  // where a settle starts (TIN-1874)
  bool paint = false;
  if (r.haveOn) {
    const bool split = uiSplitTwoLights();
    if (split && r.kind == HUE_JOB_RECIPE) {
      if (strcmp(r.event, "double_click") == 0) {
        paint = paint || !gDblOnKnown || gDblOn != r.on;
        gDblOn = r.on;
        gDblOnKnown = true;
        gDblStateMs = now;
      } else {
        paint = paint || !gTapOnKnown || gTapOn != r.on;
        gTapOn = r.on;
        gTapOnKnown = true;
        gTapStateMs = now;
      }
      gLightOn = (gTapOnKnown && gTapOn) || (gDblOnKnown && gDblOn);
      gLightOnKnown = true;
    } else {
      paint = paint || !gLightOnKnown || gLightOn != r.on;
      gLightOn = r.on;
      gLightOnKnown = true;
      gLightStateMs = now;
      if (!r.on) {
        paint = paint || gSceneHave;
        gSceneHave = false;
        gSceneName[0] = 0;
        if (!split) {
          pagesSetLastSceneRid("");
        }
      } else if (!r.isScene && !gSceneHave) {
        uiApplyLastSceneName();
        paint = paint || gSceneHave;
      }
    }
  }
  if (r.isScene && r.haveScene) {
    paint = paint || gSceneHave != r.sceneHave || strcmp(gSceneName, r.sceneName) != 0;
    gSceneHave = r.sceneHave;
    recipeCopyField(gSceneName, sizeof(gSceneName), r.sceneName);
  }
  if (r.haveOn && r.kind == HUE_JOB_RECIPE) {
    uiUnconfAfterOn(r.on, r.isScene, drawnBefore);
  }
  if (paint && !gScreenIdle) {
    uiSyncFace();
  }
  uiReadbackSoon(now);
}

// The readback experiment (TIN-1874 decision 5): the early read's answer, and whether the usual
// read agrees with it. Debug builds log both; the late read corrects the face if they differ.
inline void uiReadbackNote(const HueJobResult &r, bool haveState, unsigned long now) {
  const char *state = !haveState ? "no read" : (gLightOnKnown && gLightOn ? "on" : "off");
  if (gReadback == RB_EARLY_SENT) {
    gReadbackEarlyOn = haveState && gLightOnKnown && gLightOn;
    gReadbackEarlyPct = haveState && r.haveBri ? uiClampPct(r.pct) : -1;
    LOG("readback early +%lums: %s %d%%\n", now - gReadbackCmdMs, state, gReadbackEarlyPct);
    // The check always follows, also after a failed early read: it is what confirms the level then.
    // It runs kRefreshAfterCmdMs after the answer, however long the early read took.
    gReadback = RB_LATE_DUE;
    const unsigned long since = now - gReadbackCmdMs;
    uiRefreshSoon(since < kRefreshAfterCmdMs ? kRefreshAfterCmdMs - since : 0);
  } else if (gReadback == RB_LATE_SENT) {
    const bool on = haveState && gLightOnKnown && gLightOn;
    const int pct = haveState && r.haveBri ? uiClampPct(r.pct) : -1;
    LOG("readback late +%lums: %s %d%% (%s)\n", now - gReadbackCmdMs, state, pct,
        !haveState ? "no read" : (on == gReadbackEarlyOn && pct == gReadbackEarlyPct ? "same as early" : "DIFFERS from early"));
    gReadback = RB_NONE;
  }
}

inline void uiApplyRefresh(const HueJobResult &r) {
  // A command since this read was queued: its state is newer than the read.
  if (!pageReadCurrent(r.pageId, r.gen, pagesActiveId(), hueJobGen())) {
    return;
  }
  if (gUi != UI_READY && gUi != UI_EMPTY) {
    return;
  }
  if (r.sided != gSidesLive) {
    return;  // the page got the other shape since; another read follows
  }
  // Every command before this read has answered; one whose answer got lost ends here.
  sideForgetCmds(&gSide[0]);
  sideForgetCmds(&gSide[1]);
  const unsigned long now = millis();
  const float drawnBefore = uiLevelDrawnPct(now);  // where a settle starts (TIN-1874)
  bool paint = false;
  bool sideState = false;
  if (r.sided) {
    const auto shown = []() {
      return (gTapOnKnown ? 1 : 0) | (gTapOn ? 2 : 0) | (gDblOnKnown ? 4 : 0) | (gDblOn ? 8 : 0) |
             (gBriKnown ? 16 + 32 * gBriPct : 0);
    };
    const int old = shown();
    sideState = uiSidesRead(r, now);
    uiSidesShow();
    paint = shown() != old || uiSeaFace();  // the sea finds by itself what changed, if anything
  }
  if (r.haveTapOn) {
    paint = paint || !gTapOnKnown || r.tapOn != gTapOn;
    gTapOn = r.tapOn;
    gTapOnKnown = true;
    gTapStateMs = now;
  }
  if (r.haveDblOn) {
    paint = paint || !gDblOnKnown || r.dblOn != gDblOn;
    gDblOn = r.dblOn;
    gDblOnKnown = true;
    gDblStateMs = now;
  }
  if (r.haveTapOn || r.haveDblOn) {
    const bool any = (gTapOnKnown && gTapOn) || (gDblOnKnown && gDblOn);
    paint = paint || !gLightOnKnown || any != gLightOn;
    gLightOn = any;
    gLightOnKnown = true;
    gLightStateMs = now;
  } else if (r.haveOn && !r.sided) {
    paint = paint || !gLightOnKnown || r.on != gLightOn;
    gLightOn = r.on;
    gLightOnKnown = true;
    gLightStateMs = now;
    if (!r.on) {
      paint = paint || gSceneHave;
      gSceneHave = false;
      gSceneName[0] = 0;
    }
  }
  if (r.haveBri && uiHasDim() && !gDimDragging && !r.sided) {
    const int pct = uiClampPct(r.pct);
    paint = paint || !gBriKnown || pct != gBriPct;
    gBriPct = pct;
    gBriKnown = true;
    gBriLastSent = pct;
  }
  if (r.haveScene && gLightOnKnown && gLightOn) {
    if (r.sceneHave != gSceneHave || strcmp(gSceneName, r.sceneName) != 0) {
      gSceneHave = r.sceneHave;
      recipeCopyField(gSceneName, sizeof(gSceneName), r.sceneName);
      paint = true;
    }
    // The next tap cycles on from the scene that is really on.
    if (r.sceneHave && r.sceneRid[0] && strcmp(pagesLastSceneRid(), r.sceneRid) != 0) {
      pagesSetLastSceneRid(r.sceneRid);
    }
  }
  if (r.haveOn && !r.on && !r.haveBri) {
    // An off room gives no level: the last sent one may no longer be the Bridge's, so the next
    // dim to it is sent again (hueDimSkipRepeat).
    gBriLastSent = -1;
  }
  // The old pair is read only when both lights answered; half an answer confirms nothing. On a page
  // with sides each light is confirmed on its own (uiSidesRead).
  const bool haveState = r.sided              ? sideState
                         : uiSplitTwoLights() ? (r.haveTapOn && r.haveDblOn)
                                              : (r.haveOn || r.haveTapOn || r.haveDblOn);
  if (r.sided) {
    uiSidesUnconf(now, drawnBefore);
  } else if (haveState && !gDimDragging) {
    uiRememberActive();  // memory comes only from reads, never from a finger or a command
    // Confirmed once on/off is read and, for a lit dimmable page, its level (TIN-1874).
    if (gUnconf != UNCONF_NONE && gLightOnKnown && (!uiHasDim() || !uiLightLit() || r.haveBri)) {
      uiUnconfConfirmFrom(now, drawnBefore);
    }
  }
  uiReadbackNote(r, haveState, now);
  if (paint && !gScreenIdle) {
    uiSyncFace();
  }
}

inline void uiHueJobPoll() {
  CRUMB_STEP(STEP_HUE_RESULTS);
  HueJobResult r;
  while (hueJobTakeResult(&r)) {
    if (r.kind == HUE_JOB_REFRESH) {
      uiApplyRefresh(r);
    } else {
      uiApplyUserResult(r);
    }
  }
}

// The state the active page had when the switch last saw it, shown at once but unconfirmed until
// the read lands (TIN-1874). Loaded with a state time of 0: old, so a tap asks the Bridge first.
// A remembered off is not loaded: the face waits with nothing rather than show "Off".
inline void uiUnconfLoadActive() {
  uiUnconfDrop();
  const LevelMem *mem = levelMemFind(pagesActiveId());
  if (gSidesLive) {
    const unsigned long now = millis();
    sidesRecall(mem, gSide, now);
    uiSeaMotionReset();
    uiSidesShow();
    uiSidesUnconf(now, 0);
    return;
  }
  if (mem && mem->briKnown) {
    // The level the lights come back at, also for a page remembered off.
    gBriKnown = true;
    gBriPct = mem->bri;
  }
  if (levelMemShowsLit(mem)) {
    gLightOn = mem->onKnown && mem->on;
    gLightOnKnown = mem->onKnown;
    gTapOn = mem->tapOn;
    gTapOnKnown = mem->tapKnown;
    gDblOn = mem->dblOn;
    gDblOnKnown = mem->dblKnown;
    if (gTapOnKnown || gDblOnKnown) {
      gLightOn = (gTapOnKnown && gTapOn) || (gDblOnKnown && gDblOn);
      gLightOnKnown = true;
    }
    uiUnconfBegin(UNCONF_LEVEL);
  } else {
    uiUnconfBegin(UNCONF_BLANK);
  }
}

// The same for a page with sides: the face is about to be drawn, so the globals must say what gSide
// says (the first Ready after boot, a gesture dropped by a status screen).
inline void uiSidesEnsure() {
  if (gUi != UI_READY || gDimDragging) {
    return;
  }
  uiSidesConfigTick();
  const unsigned long now = millis();
  const float drawnBefore = uiLevelDrawnPct(now);
  uiSidesShow();
  if (gUnconf == UNCONF_NONE && !gSettle) {
    uiSidesUnconf(now, drawnBefore);
  }
}

inline PageTargetWatch gPageTarget;

// Everything the face knows about the page's lights.
inline void uiForgetState() {
  gLightOn = false;
  gLightOnKnown = false;
  gTapOn = false;
  gTapOnKnown = false;
  gDblOn = false;
  gDblOnKnown = false;
  gLightStateMs = 0;
  gTapStateMs = 0;
  gDblStateMs = 0;
  gBriKnown = false;
  gBriRid[0] = 0;
  gBriShown = -1;
  gBriLastSent = -1;
  gSceneHave = false;
  gSceneName[0] = 0;
  gRefreshAt = false;
  gReadback = RB_NONE;
}

// A poll gave the active page other targets (page_target.h, TIN-2004): the reads on their way are
// about the old ones, and so is the state shown, except per light on a page with sides
// (uiSidesConfigTick did those). Commands already sent still run, once; their results stop painting.
// Right after a config can land, before touch: the first tap finds no state and asks the Bridge.
inline void uiTargetConfigTick() {
  if (!gPageTarget.changed(pageTargetSig(pagesActive()))) {
    return;
  }
  LOGLN("page targets changed: state forgotten");
  hueJobForgetReads();
  gNeedHueState = true;
  if (gSidesLive) {
    return;
  }
  if (gDimDragging) {
    // The finger was setting a level for the old lights: as in uiSidesConfigTick.
    gDimDragging = false;
    gDimHavePct = false;
    gTouchMode = TOUCH_IDLE;
    gSwipeDone = true;
    gTouchGesture = "dim (dropped: lights changed)";
  }
  uiForgetState();
  uiFbCancel();  // the answer it waited for will not be shown
  if (!gScreenIdle && (gUi == UI_READY || gUi == UI_EMPTY)) {
    uiUnconfLoadActive();
  } else {
    uiUnconfDrop();  // the next Ready face starts the wait (uiUnconfEnsure)
  }
  gNeedFullPaint = true;
}

inline void uiOnPageChanged() {
  gUiPressed = false;
  uiForgetState();
  gPageTarget.changed(pageTargetSig(pagesActive()));  // this is the page's start, not a change
  uiSidesLoadRids();
  hueJobClearPending();
  uiFbCancel();  // the old page's comet or red rim does not follow; uiPaint repaints
  gNeedHueState = true;
  uiUnconfLoadActive();
  const Page *p = pagesActive();
  LOG("page %u/%u %s (%s)\n", gPageIndex + 1, gPageCount, p ? p->name : "",
      gUnconf == UNCONF_LEVEL || (uiSeaFace() && levelMemShowsLit(levelMemFind(pagesActiveId()))) ? "remembered"
                                                                                                  : "nothing remembered");
  if (!gScreenIdle && (gUi == UI_READY || gUi == UI_EMPTY)) {
    uiPaint();
  }
}

// Paints the gesture's local result at once (fill, scene name); the PUT follows in the
// hueJob task. Always repaints the face (clears the press invert).
inline bool uiFireEvent(const char *event) {
  if (gScreenIdle || gIdleWakeHold) {
    return false;
  }
  if (gUi != UI_READY && gUi != UI_EMPTY) {
    return false;
  }
  PERF_FIRE(event);
  const unsigned long now = millis();
  const float drawnBefore = uiLevelDrawnPct(now);  // where a settle starts (TIN-1874)
  const bool split = uiSplitTwoLights();
  const bool dbl = event && strcmp(event, "double_click") == 0;
  bool known = gLightOnKnown;
  bool on = gLightOn;
  unsigned long stateMs = gLightStateMs;
  if (split) {
    known = dbl ? gDblOnKnown : gTapOnKnown;
    on = dbl ? gDblOn : gTapOn;
    stateMs = dbl ? gDblStateMs : gTapStateMs;
  }
  const bool fresh = known && stateMs != 0 && (now - stateMs) < kStateFreshMs;
  UiFbSnap before;
  uiFbTake(&before);
  HueArmInfo info;
  const HueArmResult fr = hueJobArmRecipe(pagesActiveId(), event, fresh, known && on, &info);
  if (fr == HUE_ARM_OK) {
    uiFbArm(before);
  }
  if (fr == HUE_ARM_ERR) {
    uiSyncFace();
    uiFlashError();
    return false;
  }
  if (fr == HUE_ARM_NONE || !info.haveOn) {
    // No recipe, or a toggle the task resolves with a GET first: paint on the result.
    uiSyncFace();
    return true;
  }
  gRefreshAt = false;
  if (split) {
    if (dbl) {
      gDblOn = info.on;
      gDblOnKnown = true;
      gDblStateMs = now;
    } else {
      gTapOn = info.on;
      gTapOnKnown = true;
      gTapStateMs = now;
    }
    gLightOn = (gTapOnKnown && gTapOn) || (gDblOnKnown && gDblOn);
    gLightOnKnown = true;
    uiUnconfAfterOn(info.on, info.isScene, drawnBefore);
    uiSyncFace();
    return true;
  }
  gLightOn = info.on;
  gLightOnKnown = true;
  gLightStateMs = now;
  if (!info.on) {
    gSceneHave = false;
    gSceneName[0] = 0;
  } else {
    // For a scene tap the cursor already points at the scene being recalled.
    uiApplyLastSceneName();
  }
  uiUnconfAfterOn(info.on, info.isScene, drawnBefore);
  uiSyncFace();
  return true;
}

// A tap ran out its wait or did not need one (dbl: the second one landed). On a page with sides,
// side picks the light. The recipes decide now, so a poll that lands while a tap waits loses nothing.
inline bool uiFireTap(bool dbl, TapSide side) {
  if (!uiPageHasSides()) {
    return uiFireEvent(dbl ? "double_click" : "short");
  }
  if (gScreenIdle || gIdleWakeHold || (gUi != UI_READY && gUi != UI_EMPTY)) {
    return false;
  }
  PERF_FIRE(dbl ? "double_click" : (side == TAP_LEFT ? "left" : "right"));
  return uiFireSided(dbl, side);
}

// While a Fill dim drag's fill is still travelling to the finger, it moves every loop pass, not
// only when a touch report arrives (a still finger sends none).
inline void uiFillDimTick() {
  if (!gDimDragging || gFillDimStuck || !uiFillFace() || gScreenIdle) {
    return;
  }
  uiFillDimAdvance();
  uiFillDraw();
}

inline void uiTickMain(unsigned long now) {
  uiHueJobPoll();
  if (gDimDragging) {
    uiFillDimTick();
    return;
  }
  if (gTap.due(gTouchDown || gTouchPend, now)) {
    uiFireTap(false, gTap.side);
  }
  if (gUi == UI_ERROR && now >= gUiErrorUntilMs) {
    uiSet(uiFromRecipes());
  }
  if (!gScreenIdle && (gUi == UI_READY || gUi == UI_EMPTY) && gScreenTimeoutSec > 0 && !gTouchDown &&
      !gIdleWakeHold) {
    if (gIdleLastMs == 0) {
      gIdleLastMs = now;
    } else if (now - gIdleLastMs >= (unsigned long)gScreenTimeoutSec * 1000UL) {
      uiIdleEnter();
    }
  }
  if (gNeedFullPaint) {
    gNeedFullPaint = false;
    if (!gScreenIdle) {
      uiPaint();
    }
  }
  if (gUi != gUiPainted) {
    if (gScreenIdle && (gUi == UI_READY || gUi == UI_EMPTY || gUi == UI_UPDATING)) {
      displayBl(false);
      return;
    }
    if (gUi == UI_READY) {
      gNeedHueState = true;
    }
    uiPaint();
    return;
  }
  if (gScreenIdle) {
    // No Hue reads while asleep.
    displayBl(false);
    return;
  }
  if (uiNeedsPulse(gUi) && (now - gUiPulseMs) >= 180) {
    uiDrawRings(now);
    gUiPulseMs = now;
  }
  if ((gUi == UI_READY || gUi == UI_EMPTY) && !gTouchDown && hueLinkUsable()) {
    const char *id = pagesActiveId();
    if (gNeedHueState) {
      if (hueJobArmRefresh(id, true)) {
        gNeedHueState = false;
        gRefreshAt = false;
        gLightPollMs = now;
        gReadback = RB_NONE;  // this read replaces the readback
      }
    } else if (gRefreshAt && (long)(now - gRefreshAtMs) >= 0) {
      if (hueJobArmRefresh(id, true)) {
        gRefreshAt = false;
        gLightPollMs = now;
        if (gReadback == RB_EARLY_DUE) {
          gReadback = RB_EARLY_SENT;
        } else if (gReadback == RB_LATE_DUE) {
          gReadback = RB_LATE_SENT;
        }
      }
    } else if (now - gLightPollMs >= kLightPollMs) {
      if (hueJobArmRefresh(id, true)) {
        gLightPollMs = now;
      }
    }
  }
}

// Frames for an unconfirmed level and its settle (TIN-1874), at most every kUnconfFrameMs, only
// while something moves; one more still frame when the motion ends.
inline void uiUnconfTick(unsigned long) {
  if (gUnconf == UNCONF_NONE && !gSettle && !gUnconfDrawnMoving) {
    return;
  }
  // Sampled here, not the loop's time: a result handled earlier in this pass may have started a
  // settle after the loop read the clock, and now - gSettleMs would wrap.
  const unsigned long now = millis();
  if (gScreenIdle || gUi != UI_READY || gUiPainted != UI_READY || gDimDragging) {
    return;
  }
  if (gSettle && uiSettleDone(now)) {
    gSettle = false;
    gUnconfDrawnMoving = true;  // the final frame
  }
  const bool moving = gSettle || (gUnconf != UNCONF_NONE && unconfMoving(gUnconfSinceMs, now));
  if (!moving && !gUnconfDrawnMoving) {
    return;
  }
  if (moving && gUnconfFrameMs != 0 && (now - gUnconfFrameMs) < kUnconfFrameMs) {
    return;
  }
  CRUMB_STEP(STEP_LEVEL);
  PERF_SCOPE("unconfirmed");
  gUnconfFrameMs = now;
  gUnconfDrawnMoving = moving;
  if (uiFillFace()) {
    uiFillDraw();
  } else {
    uiDrawLevel();
  }
}

// The same for the sea: at most every kUnconfFrameMs, only while a wave moves or settles, and one more
// still frame at the end. A drag does not stop the other side's wave.
inline void uiSeaTick() {
  if (!uiSeaFace() || gScreenIdle || gUiPainted != UI_READY) {
    return;
  }
  const uint32_t now = millis();  // sampled here, as uiUnconfTick does
  bool moving = false;
  for (uint8_t s = 0; s < 2; s++) {
    moving = moving || (!(gDimDragging && s == gSeaDragSide) && seaMoving(gSeaMotion[s], now));
  }
  if (gSeaClock.due(moving, now)) {
    uiSeaDraw();
  }
}

inline void uiTick(unsigned long now) {
  uiTickMain(now);
  uiUnconfTick(now);
  uiSeaTick();
  uiRimTick(now);  // last: the overlay goes on top of whatever this pass drew
}

inline bool uiDimPut(int pct) {
  if (gScreenIdle || gIdleWakeHold) {
    return false;
  }
  const Page *p = pagesActive();
  if (!p || !uiHasDim()) {
    return false;
  }
  pct = uiClampPct(pct);
  if (uiPageHasSides()) {
    return uiSidesDimPut(pct);
  }
  // The same level again is skipped only when the light was already on, and that is recent: from
  // off the PUT is what turns it on, even at the level the Bridge last had, and a light turned off
  // elsewhere since the last read gets the PUT too (TIN-1521).
  const unsigned long age = gLightStateMs ? millis() - gLightStateMs : ~0UL;
  if (hueDimSkipRepeat(pct, gBriLastSent, gDragSnap.lightKnown, gDragSnap.lightOn, age)) {
    return true;
  }
  if (!hueJobArmDim(p->id, pct, false, gDragSnap.lightKnown, gDragSnap.lightOn)) {
    // Nothing was sent: put back what the face showed before the drag.
    uiFbRestore(gDragSnap);
    uiSyncFace();
    uiFlashError();
    return false;
  }
  uiFbArm(gDragSnap);
  gRefreshAt = false;
  gBriLastSent = pct;
  gBriPct = pct;
  gBriKnown = true;
  uiSetLightOn(true);
  return true;
}

// A Fill dim released in the off zone (TIN-1518). Started off: nothing is sent and the face goes
// back to what it showed. Started on: only on: false goes to the page's dimmer set; the level
// from before the drag stays, so the light comes back there (as after a tap off) and the off
// face's line marks it. Like any command, a failure puts back the face from before the drag.
inline void uiFillDimOffRelease() {
  if (!gFillDragStartLit) {
    gLightOn = gDragSnap.lightOn;
    gLightOnKnown = gDragSnap.lightKnown;
    gTapOn = gDragSnap.tapOn;
    gTapOnKnown = gDragSnap.tapKnown;
    gDblOn = gDragSnap.dblOn;
    gDblOnKnown = gDragSnap.dblKnown;
    gBriKnown = gDragSnap.briKnown;
    gBriPct = gDragSnap.bri;
    LOG("dim off: was off, nothing sent\n");
    return;
  }
  gBriKnown = gFillDragSavedBriKnown;
  gBriPct = gFillDragSavedBri;
  if (gScreenIdle || gIdleWakeHold) {
    return;
  }
  const Page *p = pagesActive();
  if (!p || !uiHasDim()) {
    return;
  }
  if (!hueJobArmDim(p->id, 0, true)) {
    // Nothing was sent: put back what the face showed before the drag.
    uiFbRestore(gDragSnap);
    uiFlashError();
    return;
  }
  uiFbArm(gDragSnap);
  gRefreshAt = false;
  // The face shows off at once; the touch end repaints it (as uiFireEvent does for a tap off).
  const bool split = uiSplitTwoLights();
  gLightOn = false;
  gLightOnKnown = true;
  gLightStateMs = millis();
  if (split) {
    gTapOn = false;
    gTapOnKnown = true;
    gTapStateMs = gLightStateMs;
    gDblOn = false;
    gDblOnKnown = true;
    gDblStateMs = gLightStateMs;
  } else {
    pagesSetLastSceneRid("");  // as an off recipe does: no scene is on now
  }
  gSceneHave = false;
  gSceneName[0] = 0;
  LOG("dim off\n");
}

inline void uiDimFromPoint(int16_t x, int16_t y) {
  int pct = 0;
  if (!uiTouchToPct(x, y, &pct)) {
    return;
  }
  uiIdleNoteTouch(millis());
  if (gDimHavePct && abs(pct - gBriPct) > 18) {
    return;
  }
  gDimHavePct = true;
  gBriPct = pct;
  gBriKnown = true;
  if (!uiLightLit()) {
    gLightOn = true;
    gLightOnKnown = true;
    if (gSidesLive) {
      uiSidesShow();
    } else if (uiSplitTwoLights()) {
      gTapOn = true;
      gTapOnKnown = true;
      gDblOn = true;
      gDblOnKnown = true;
    }
    uiDrawReadyFace();
    gBriShown = -1;
  }
  if (pct != gBriShown) {
    uiDrawLevel();
  }
}

inline bool uiTrySwipe(int16_t x, int16_t y) {
  if (gScreenIdle || gIdleWakeHold || gSwipeDone || gTouchMode != TOUCH_CENTER) {
    return false;
  }
  const int16_t dx = (int16_t)(x - gTouchStartX);
  const int16_t dy = (int16_t)(y - gTouchStartY);
  if (gPageCount <= 1) {
    // One page: a swipe-length drag along the axis changes nothing, and is not a tap either.
    const int16_t along = pagesSwipeAxis() == PAGE_SWIPE_VERTICAL ? dy : dx;
    if (abs(along) >= kSwipeMinPx) {
      gSwipeDone = true;
      uiTapMoved();
      gTouchGesture = "swipe (one page)";
    }
    return false;
  }
  if (pagesSwipeAxis() == PAGE_SWIPE_VERTICAL) {
    if (abs(dy) < kSwipeMinPx) {
      return false;
    }
    gSwipeDone = true;
    uiTapMoved();  // before the page changes: the tap is this page's
    if (dy < 0) {
      pagesNext();
    } else {
      pagesPrev();
    }
  } else {
    if (abs(dx) < kSwipeMinPx) {
      return false;
    }
    gSwipeDone = true;
    uiTapMoved();
    if (dx < 0) {
      pagesNext();
    } else {
      pagesPrev();
    }
  }
  PERF_INPUT("swipe");
  gTouchGesture = "swipe";
  uiOnPageChanged();
  return true;
}

// One line per touch for the board tests: where it started (after settling), the first report,
// where it ended, how long, the largest jump between reports, how many reports the jump filter
// held back, how many new reports came with INT high (not used), and what it became.
// Non-blocking like every log line.
inline void uiTouchLog(unsigned long now) {
  LOG("touch %s: start %d,%d first %d,%d end %d,%d %lums jump %d rejected %u inthigh %u\n", gTouchGesture,
      gTouchStartX, gTouchStartY, gTouchFirstX, gTouchFirstY, gTouchX, gTouchY, now - gTouchDownMs,
      gTouchMaxJump, (unsigned)gTouchRejected, (unsigned)gTouchHighPts);
}

inline void uiTouchEnd(unsigned long now) {
  gTouchNoPtPasses = 0;
  gTouchCandHave = false;
  gFillDimArm = 0;
  PERF_REARM_EDGE();
  PERF_INPUT("lift");
  uiIdleNoteTouch(now);
  if (gIdleWakeHold) {
    gIdleWakeHold = false;
    gTouchDown = false;
    gUiPressed = false;
    gTouchMode = TOUCH_IDLE;
    gSwipeDone = false;
    gDimDragging = false;
    gDimHavePct = false;
    gTap.drop();
    uiTouchRearm(now, kTouchRearmMs);
    gTouchGesture = "wake";
    uiTouchLog(now);
    return;
  }
  // A Fill dim that ended fast and barely moved was a tap: nothing is sent, and a double tap
  // whose second touch it was still fires. A dim started as the second touch of a double tap
  // never qualifies: it only starts after kFillDimStartSecondPx of vertical travel (a real
  // drag), past the 2 * kFillDimStartPx limit. The level is absolute (TIN-1519), so the level
  // under the finger says nothing about a tap and is not checked: the jitter of a tap that armed
  // a dim lands anywhere on the level scale.
  if (gDimDragging && uiFillFace() && gFillDragStartLit && (now - gTouchDownMs) < kFillDimTapMs &&
      gFillDragMaxDy < 2 * kFillDimStartPx && abs(gTouchY - gTouchStartY) < kFillDimStartPx &&
      abs(gTouchX - gTouchStartX) < kFillDimStartPx) {
    gDimDragging = false;
    gDimHavePct = false;
    if (!uiSeaFace()) {  // a side's drag changed nothing
      gBriKnown = gFillDragSavedBriKnown;  // exactly the level state before the drag
      gBriPct = gFillDragSavedBri;
    }
    gTouchMode = TOUCH_CENTER;
    gTap.second = gFillDragHadSecond;
    gTap.wait = gFillDragHadWait;
    LOG("fill dim taken back as a tap\n");
  }
  if (gDimDragging) {
    if (uiFillFace() && !gFillDimStuck) {
      // Lifted before the fill reached the finger: the finger's level is sent and the fill
      // jumps to it (the repaint below no longer draws the travelling level).
      PERF_FILL_TRAVEL_CUT();
      gFillDimStuck = true;
    }
    if (uiSeaFace()) {
      uiSeaRelease();
    } else if (uiFillFace() && gFillDimTarget == kFillDimOff) {
      uiFillDimOffRelease();
    } else {
      if (gBriKnown) {
        uiDimPut(gBriPct);
      }
      LOG("dim %d%%\n", gBriPct);
    }
    if (gTouchMode == TOUCH_RING && !uiFillFace()) {
      gTouchGesture = "ring dim";
    }
    gDimDragging = false;
    gDimHavePct = false;
    if (gSidesLive) {
      uiSidesAfterDrag();
    }
  }

  const bool wasCenter = gTouchMode == TOUCH_CENTER;
  const bool swiped = gSwipeDone;
  gTouchDown = false;
  gUiPressed = false;
  gTouchMode = TOUCH_IDLE;
  gSwipeDone = false;
  uiTouchRearm(now, kTouchRearmMs);

  bool fired = false;
  if (wasCenter && !swiped && (gUi == UI_READY || gUi == UI_EMPTY)) {
    const TapSide side = tapSideAt(gTouchStartX);
    switch (gTap.lift(uiPageHasDouble(), now)) {
      case TAP_LIFT_DOUBLE:
        uiFireTap(true, side);
        fired = true;
        gTouchGesture = "double";
        // Stamped after this pass's commit (uiAfterCommit), so drawing and sending cannot eat it.
        gTouchAfterDoubleStamp = true;
        break;
      case TAP_LIFT_WAIT:
        gTouchGesture = "tap (waits for a double)";
        break;
      case TAP_LIFT_FIRE:
        uiFireTap(false, side);
        fired = true;
        gTouchGesture = "tap";
        break;
    }
  } else {
    gTap.second = false;
  }

  if (!fired && (gUi == UI_READY || gUi == UI_EMPTY)) {
    uiDrawReadyFace();
    if (uiHasDim()) {
      uiDrawLevel();
    }
  }
  uiTouchLog(now);
}

// End a touch that has been still for kTouchStuckMs. Nothing fires for the circle (a
// minute-long press is not a tap, and the pending first tap of a double tap is
// dropped, also one on the other side: a light must not change a minute after its tap); the ring keeps
// the level under the finger, as on a lift.
inline void uiTouchEndStuck(unsigned long now) {
  LOG("touch stuck %lums, released\n", now - gTouchStillSinceMs);
  if (gTouchMode == TOUCH_CENTER) {
    gTouchMode = TOUCH_IDLE;
  }
  gTap.drop();
  uiTouchEnd(now);
  gTouchStuck = true;
}

// A poll changed the active page's recipes so it now draws the other face (Fill <-> split,
// rule 24). The whole screen is repainted this pass: no mix of faces, no stale fill level or
// ring. A dim drag started on the old face is dropped without sending and its level put back;
// the rest of that touch does nothing (no tap, no level on lift). Any other touch carries on
// and fires on the new face, as a waiting first tap does.
inline void uiFaceFlipTick() {
  uiSidesConfigTick();
  uiTargetConfigTick();
  if (gUi != UI_READY || gUiPainted != UI_READY) {
    return;
  }
  const bool fill = uiFillFace();
  if (fill == gFacePaintedFill) {
    return;
  }
  gFacePaintedFill = fill;  // asleep too: the wake paint draws the new face
  LOG("face now %s (recipes changed)\n", fill ? "fill" : "split");
  gFillDimArm = 0;
  if (gDimDragging) {
    uiFbRestore(gDragSnap);
    gDimDragging = false;
    gDimHavePct = false;
    if (gSidesLive) {
      uiSidesAfterDrag();
    }
    gTouchMode = TOUCH_IDLE;
    gSwipeDone = true;
    gTouchGesture = "dim (dropped: face changed)";
  }
  gNeedFullPaint = true;
}

inline void uiPollTouch(unsigned long now) {
  const bool irq = touchIrqPressed();
  if (irq) {
    gTouchIrqLowMs = now;
    gTouchIrqHigh = false;
  } else if (!gTouchIrqHigh) {
    gTouchIrqHigh = true;
    gTouchIrqHighMs = now;
  }
  if (gTouchAfterDoubleArmed && millis() - gTouchAfterDoubleAt >= kTouchAfterDoubleMs) {
    gTouchAfterDoubleArmed = false;
  }
  if (gTouchWaitLift) {
    // The same finger as the double tap: wait for a real lift (INT high for kTouchLiftMs).
    if (irq || !gTouchIrqHigh || (now - gTouchIrqHighMs) < kTouchLiftMs) {
      return;
    }
    gTouchWaitLift = false;
  }
  if (gTouchStuck) {
    // After a stuck touch, only a real lift (INT high) re-arms the glass. Otherwise
    // the same stuck report would start a new touch, or wake the idle screen, at once.
    if (irq) {
      return;
    }
    gTouchStuck = false;
  }
  int16_t x = 0, y = 0;
  bool hasPt = false;
  if (irq || gTouchDown || gTouchPend) {
    hasPt = touchReadXY(&x, &y);
  }
  // A new report, not the chip repeating the last one to a faster read.
  const bool fresh = hasPt && (x != gTouchPrevRawX || y != gTouchPrevRawY);
  if (hasPt) {
    gTouchPrevRawX = x;
    gTouchPrevRawY = y;
  }
  if (gTouchDown && fresh && !irq && gTouchHighPts < 65535) {
    gTouchHighPts++;
  }
  // Positions move only on reports read while INT is low: around the lift (INT high, lift not
  // confirmed yet) the chip's reports can be stale or garbage.
  const bool moved = hasPt && irq && (abs(x - gTouchX) + abs(y - gTouchY) >= 2);

  if (gScreenIdle) {
    if (!irq && !hasPt) {
      return;
    }
    uiIdleWake(now);
    gTouchDown = true;
    gTouchPend = false;
    gTouchDownMs = now;
    gTouchFirstX = hasPt ? x : -1;
    gTouchFirstY = hasPt ? y : -1;
    gTouchHighPts = 0;
    gIdleWakeHold = true;
    gTouchLastPtMs = now;
    gTouchStillSinceMs = now;
    gTouchX = hasPt ? x : -1;
    gTouchY = hasPt ? y : -1;
    gTouchStartX = gTouchX;
    gTouchStartY = gTouchY;
    gSwipeDone = false;
    gDimDragging = false;
    gDimHavePct = false;
    gUiPressed = false;
    gTouchMode = TOUCH_IDLE;
    return;
  }

  if (gTouchDown) {
    if (!irq && gTouchIrqHigh && (now - gTouchIrqHighMs) >= kTouchLiftMs) {
      LOG("lift int-high %lums\n", now - gTouchIrqLowMs);
      uiTouchEnd(now);
      return;
    }
    gTouchNoPtPasses = hasPt ? 0 : (uint8_t)(gTouchNoPtPasses < 255 ? gTouchNoPtPasses + 1 : 255);
    if (!hasPt && gTouchNoPtPasses >= 2 && (now - gTouchLastPtMs) >= 80) {
      LOG("lift no-point %lums\n", now - gTouchLastPtMs);
      uiTouchEnd(now);
      return;
    }
    if (!moved && (now - gTouchStillSinceMs) >= kTouchStuckMs) {
      uiTouchEndStuck(now);
      return;
    }
  }

  if (!gTouchDown) {
    if (gTouchPend && !irq) {
      // Lifted before the point settled: a short tap at the latest point.
      x = gTouchPendX;
      y = gTouchPendY;
    } else {
      if (!irq || (now - gTouchRearmAt) < gTouchRearmFor) {
        gTouchPend = false;
        if (gUiPressed && !gTouchDown) {
          gUiPressed = false;
          uiDrawRings(now);
        }
        return;
      }
      if (!hasPt) {
        if (gTouchPend && (now - gTouchPendPtMs) > kTouchPendMaxMs) {
          gTouchPend = false;  // INT low but the chip says nothing: no touch
          if (gUiPressed) {
            gUiPressed = false;
            uiDrawRings(now);
          }
        }
        return;  // a read without a point keeps a pending start
      }
      gTouchPendPtMs = now;
      if (!gTouchPend) {
        if (gTouchAfterDoubleArmed && (millis() - gTouchAfterDoubleAt) < kTouchAfterDoubleMs) {
          gTouchAfterDoubleArmed = false;
          gTouchWaitLift = true;
          LOGLN("touch right after a double tap: same finger, ignored until lift");
          return;
        }
        gTouchPend = true;
        gTouchPendMs = now;
        gTouchFirstX = x;
        gTouchFirstY = y;
        gTouchPendX = x;
        gTouchPendY = y;
        // Classic: the pressed ring shows at once, as in 0.7.0; the gesture waits for the settle.
        if (!uiFillFace() && (gUi == UI_READY || gUi == UI_EMPTY) &&
            touchHitButton(x, y, (uiHasDim() ? kBtnRadius : (int16_t)(kRingOuter + 8)))) {
          gUiPressed = true;
          uiDrawRings(now);
        }
        return;
      }
      gTouchPendX = x;
      gTouchPendY = y;
      if (now - gTouchPendMs < kTouchSettleMs) {
        return;
      }
    }
    gTouchPend = false;
    gTouchDownMs = gTouchPendMs;
    gTouchAcceptMs = now;
    gTouchCandHave = false;
    gTouchRejected = 0;
    gTouchHighPts = 0;
    gTouchMaxJump = 0;
    gFillDimArm = 0;
    gTouchGesture = "none";
    // With a dimmer the ring starts right outside the button; without one the button
    // takes the whole face. No dead band either way.
    // On Fill the whole glass is the button; a vertical drag turns into a dim (uiFillMove).
    const bool hasDim = uiHasDim() && !uiFillFace();
    const bool inBtn = touchHitButton(x, y, hasDim ? kBtnRadius : kRingOuter + 8);
    const bool inRing = hasDim && !inBtn && touchHitRing(x, y, kBtnRadius, kRingOuter + 8);
    if (gUi != UI_READY && gUi != UI_EMPTY) {
      return;
    }
    // The ring, or the other side of a page with sides and not near: the waiting tap was a single one,
    // and runs before this touch does anything.
    if (inRing && gTap.wait) {
      gTap.wait = false;
      uiFireTap(false, gTap.side);
    } else if (inBtn && gTap.down(uiPageHasSides(), x, y)) {
      uiFireTap(false, gTap.side);
    }
    PERF_INPUT_EDGE(inRing ? "ring down" : "button down");
    gTouchDown = true;
    gTouchLastPtMs = now;
    gTouchStillSinceMs = now;
    gTouchX = x;
    gTouchY = y;
    gTouchStartX = x;
    gTouchStartY = y;
    gSwipeDone = false;
    uiIdleNoteTouch(now);
    if (inRing) {
      if (gUiPressed) {
        gUiPressed = false;  // the early pressed ring was for a point that settled on the ring
        uiDrawRings(now);
      }
      gTouchMode = TOUCH_RING;
      uiFbTake(&gDragSnap);
      gDimDragging = true;
      uiUnconfDrop();  // the finger sets the level now (TIN-1874)
      gDimHavePct = false;
      gTap.second = false;
      LOG("ring raw %u,%u xy %d,%d full=%d\n", gTouchRawX, gTouchRawY, x, y,
                    (int)gTouchFullRange);
      uiDimFromPoint(x, y);
      return;
    }
    if (inBtn) {
      gTouchMode = TOUCH_CENTER;
      gUiPressed = true;
      uiDrawRings(now);
      return;
    }
    gTouchMode = TOUCH_IDLE;
    gTouchDown = false;
    if (gUiPressed) {
      gUiPressed = false;  // the early pressed ring was for a point that settled off the button
      uiDrawRings(now);
    }
    return;
  }

  if (moved) {
    gTouchLastPtMs = now;
    gTouchStillSinceMs = now;
    // Jump filter: a report far from the last accepted point is held until the next different
    // report confirms it, or it stays put with INT low; a lone bogus point is never used.
    const int16_t jx = (int16_t)abs(x - gTouchX);
    const int16_t jy = (int16_t)abs(y - gTouchY);
    const int16_t jump = jx > jy ? jx : jy;
    // The limit grows with the time since the last accepted report (a slow pass, a fast finger).
    const unsigned long dt = now - gTouchAcceptMs;
    const int32_t grow = (int32_t)kTouchJumpPx + (int32_t)kTouchJumpPerMs * (int32_t)(dt > 1000 ? 1000 : dt);
    const int16_t limit = (int16_t)(grow > kTouchJumpMaxPx ? kTouchJumpMaxPx : grow);
    if (jump > limit) {
      bool confirm = false;
      if (gTouchCandHave) {
        const int16_t cx = (int16_t)abs(x - gTouchCandX);
        const int16_t cy = (int16_t)abs(y - gTouchCandY);
        // The finger keeps going the same way past the held report: a real fast move. A lone
        // outlier is followed by reports back near the accepted point, not beyond it.
        const int32_t ax1 = gTouchCandX - gTouchX, ay1 = gTouchCandY - gTouchY;
        const int32_t ax2 = x - gTouchCandX, ay2 = y - gTouchCandY;
        const int32_t step1 = ax1 * ax1 + ay1 * ay1, step2 = ax2 * ax2 + ay2 * ay2;
        const bool inLine = ax1 * ax2 + ay1 * ay2 > 0 && step2 <= 4 * step1;
        if (fresh && (x != gTouchCandX || y != gTouchCandY) &&
            ((cx > cy ? cx : cy) <= kTouchResyncPx || inLine)) {
          confirm = true;  // the next report agrees: a real fast move
        } else if (x == gTouchCandX && y == gTouchCandY && irq && (now - gTouchCandMs) >= kTouchJumpHoldMs) {
          confirm = true;  // the finger really is there
        } else if (!(x == gTouchCandX && y == gTouchCandY)) {
          gTouchCandX = x;  // a different far report: hold this one instead
          gTouchCandY = y;
          gTouchCandMs = now;
          gTouchRejected++;
        }
      } else {
        gTouchCandHave = true;
        gTouchCandX = x;
        gTouchCandY = y;
        gTouchCandMs = now;
        gTouchRejected++;
      }
      if (!confirm) {
        return;
      }
    }
    gTouchCandHave = false;
    if (jump > gTouchMaxJump) {
      gTouchMaxJump = jump;
    }
    gTouchX = x;
    gTouchY = y;
    gTouchAcceptMs = now;
    if (gDimDragging && uiFillFace()) {
      const int16_t ady = (int16_t)abs(y - gTouchStartY);
      gFillDragMaxDy = ady > gFillDragMaxDy ? ady : gFillDragMaxDy;
    }
    if (gDimDragging) {
      if (uiFillFace()) {
        PERF_INPUT("fill drag");
        uiFillDimFromPoint(x, y);
      } else {
        PERF_INPUT("ring drag");
        uiDimFromPoint(x, y);
      }
    } else if (gTouchMode == TOUCH_CENTER) {
      if (uiFillFace()) {
        uiFillMove(x, y);
      } else {
        uiTrySwipe(x, y);
      }
    }
  } else if (irq) {
    gTouchLastPtMs = now;
    if (hasPt) {
      gTouchCandHave = false;  // back at the accepted point: a held far report was an outlier
    }
  }
}
