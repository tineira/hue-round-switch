#include <WiFi.h>
#include "config.h"
#include "log.h"

#define FIRMWARE_VERSION "0.21.0"

SET_LOOP_TASK_STACK_SIZE(24576);

String gHueBridgeIp;
String gHueAppKey;

#include "hue.h"
#include "hue_discover.h"
#include "pages.h"
#include "recipes.h"
#include "display.h"
#include "touch.h"
#include "channels.h"
#include "ui.h"
#include "console.h"
#include "usb_setup.h"
#include "battery.h"
#include "power.h"

// The core would confirm a freshly updated image at startup; this firmware confirms it after
// its first successful console poll instead (ota.h), so a new image that cannot get that far
// goes back to the previous one on the next restart.
extern "C" bool verifyRollbackLater() { return true; }

// Ownership (see docs/archive/specs/stability.md §4.9):
// - loop (core 1): UI, gestures, pages / recipes in RAM and their NVS.
// - hueJob task: the Bridge connection, the link state, Bridge IP / key / id.
// - consoleJob task: the Vercel connection; the config body reaches the loop via a queue.
//   Updates over Wi-Fi download there too; the loop only paints their screen (ota.h).

static const unsigned long kWifiConnectingMs = 15000;  // "Wi-Fi..." before "No Wi-Fi" at boot
static const unsigned long kWifiDropGraceMs = 5000;    // A short drop keeps Ready on screen

static bool gWifiWasUp = false;
static bool gWifiEverUp = false;
static unsigned long gWifiBeginMs = 0;
static unsigned long gWifiDownMs = 0;
static String gBoundBridgeId;
static bool gTokenMarkShown = false;

static void usbPump(unsigned long ms) {
  const unsigned long start = millis();
  usbPoll();
  while (millis() - start < ms) {
    delay(10);
    usbPoll();
  }
}

void setup() {
  // Before anything can touch the radio (an Improv scan below is served from the first usbPoll):
  // the driver keeps its settings in RAM only, so no join this boot is stored in its NVS copy
  // (core 3.3.12 reads this once, at the first WiFi.mode(); TIN-1537 N1).
  WiFi.persistent(false);
  // Before the first TLS session (tls_mem.h). Kept for the log below: Serial is not up yet.
  [[maybe_unused]] const bool tlsMem = tlsMemBegin();
  // The chip restart after an hour without a network: backlight off before anything else.
  wifiNetQuietCheck();
  // 2 KB TX ring (core default 256 B): Improv replies and bursts of log lines fit without
  // waiting. Must be set before begin.
  [[maybe_unused]] const bool txRing = Serial.setTxBufferSize(2048) != 0;
  Serial.begin(115200);
  // USB CDC: without a PC, write() waits for the host. 100 ms: 0 dropped writes when tx_lock was busy.
  Serial.setTxTimeoutMs(100);
  // The home Wi-Fi list from NVS before USB is served, so a HUENET or Improv write in the first
  // seconds plans from the stored list, not an empty one (TIN-1537 N1). NVS only, never the radio:
  // the battery's first reading below still has no radio load.
  wifiNetEarly();
  improvHello();
  usbPoll();
  usbPump(200);
  improvHello();

  pinMode(LED_BUILTIN, OUTPUT);
  digitalWrite(LED_BUILTIN, LOW);

#if SERIAL_DEBUG
  if (!txRing && HWCDC::isPlugged()) {
    // The core fell back to a 256 B ring, less than the room log lines leave free
    // (kLogTxReserve), so every log line is dropped. Say so once, directly.
    Serial.println("log: no 2 KB USB TX ring, log lines are dropped");
  }
#endif
  LOGLN("hue-round-switch");
  LOG("firmware %s\n", FIRMWARE_VERSION);
  if (!tlsMem) {
    LOGLN("tls: no PSRAM, buffers stay in internal RAM");
  }
  crumbBoot();
  // The battery before Wi-Fi: the first reading has no radio load (battery.h).
  battBegin();

  consoleLoadNvs();
  otaBootCheck();
  recipesLoad();
  pagesLoad();
  // Updated from firmware that stored the config without a page field this one reads (face):
  // ask for the whole config once, as after a Bridge change, even at an equal rev. The marker
  // is written only after that config is applied and saved, so a failed fetch retries.
  if (pagesSchemaOld() && gRecipeRev > 0) {
    gRecipesBidReset = true;
    LOGLN("pages stored by older firmware: full config fetch");
  }
  hueLoadStore();
  bootBegin();
  usbPoll();
  displayBegin(!gWifiQuietBoot);
  if (gWifiQuietBoot) {
    uiQuietBegin();
  }
  touchBegin();
  // Power management (power.h): the locks, esp_pm_configure, the touch INT wake. Before "Charge
  // battery" and the tasks; the loop holds full speed and no sleep until its first plan.
  powerPmBegin();
  // Started with an empty battery: "Charge battery" (dark after a quiet boot), then sleep. Before
  // the tasks and Wi-Fi start; never returns unless the battery is back (then it restarts). With a
  // computer on USB (it may take a moment to show up) the switch starts normally.
  if (battEmpty()) {
    if (battHostWait(kBattHostWaitMs)) {
      LOG("battery: empty (%d%%), USB host: start normally\n", gBattShownPct);
    } else {
      battEmptyHalt(!gWifiQuietBoot);
    }
  }
  hueJobBegin();
  consoleJobBegin();
  usbPoll();

  uiSet(UI_BOOT);
  uiPaint();
  dispCommit();
  usbPump(1000);

  // Home Wi-Fi list, migration of the driver's network, key pair (wifi_net.h). The join cycle
  // runs in the loop (wifiTick) and waits while an Improv scan or join has the radio.
  wifiNetBegin();
  wifiNetRefreshCreds();
  gWifiBeginMs = millis();
  uiSet(wifiNetHasCreds() ? UI_WIFI : UI_WIFI_FAIL);
  uiPaint();
  dispCommit();
  LOGLN("tap/double = recipe. swipe = page. ring = dim. BOOT hold 3s = re-pair.");
  loopWdtBegin();  // last: setup's own waits (USB pump, panel init) are not watched
}

static void gestureDrop() {
  gTouchDown = false;
  gTouchPend = false;
  gTouchNoPtPasses = 0;
  gTouchIrqHigh = false;
  gUiPressed = false;
  gTap.drop();
  gDimDragging = false;
  gSwipeDone = false;
  gTouchMode = TOUCH_IDLE;
}

// Never blocks. Which network to join, and when, is wifi_join.h's (no driver auto-reconnect).
static void wifiTick(unsigned long now) {
  gWifiTxOnBattery.store(gPowerLast.onBattery);  // the Wi-Fi event task reads it at a drop (wifi_tx.h)
  gBattReportPct.store(battReportPct(gBattShownPct, gPowerLast.onBattery));  // the poll sends it (console.h)
  if (gWifiStaForgotten) {
    wifiKeepForgotten();
  }
  // Busy: an update, a console call or a Hue call in flight: no scan or move while connected
  // (a lost network is still rejoined), except an urgent one after failures (wifi_join.h);
  // updating holds back even that.
  const bool busy = gUi == UI_UPDATING || consoleJobBusy() || !hueJobUserIdle();
  const bool updating = gUi == UI_UPDATING || gOtaUiPhase.load() != OTA_UI_NONE;
  wifiNetTick(now, usbWifiBusy(), busy, updating);
  const bool up = !gWifiStaForgotten && WiFi.status() == WL_CONNECTED;
  if (up) {
    if (!gWifiWasUp) {
      gWifiWasUp = true;
      gWifiEverUp = true;
      LOG("IP: %s\n", WiFi.localIP().toString().c_str());
      LOG("mac %s\n", deviceMacHex().c_str());
      wifiListenOnUp();  // the listen interval of this association decides the dark power save (TIN-1798)
      wifiTxOnUp();
      digitalWrite(LED_BUILTIN, HIGH);
      gHueWifiEpoch++;
      hueJobNotify();
    }
    wifiTxTick(now, usbWifiBusy());  // the transmit power follows the signal (TIN-1972)
    return;
  }
  if (gWifiWasUp) {
    gWifiWasUp = false;
    gWifiDownMs = now;
    gPowerDbgWifiDrops++;  // debug readout: the light sleep test counts these (TIN-1774)
    digitalWrite(LED_BUILTIN, LOW);
    LOGLN("WiFi down");
  }
}

// The hueJob task reached READY through setup or pairing: bind pages / recipes to the
// Bridge and sync the console.
static void hueBindTick() {
  if (!gHueBindPending) {
    return;
  }
  gHueBindPending = false;
  const bool paired = gHueBindPaired.exchange(false);
  hueStrLock();
  const String bid = gHueBridgeId;
  const String ip = gHueBridgeIp;
  hueStrUnlock();
  LOG("Using Bridge %s id=%s\n", ip.c_str(), bid.c_str());
  recipesBindBridge(bid);
  pagesBindBridge(bid);
  const bool bridgeChanged = gBoundBridgeId.length() && bid.length() && !gBoundBridgeId.equalsIgnoreCase(bid);
  if (bid.length()) {
    gBoundBridgeId = bid;
  }
  if (!gConsoleBooted) {
    gConsoleBooted = true;
    consoleBootSync();
  } else if (paired || bridgeChanged) {
    gNeedConsoleSync = true;
  }
  gNeedHueState = true;
  gNeedFullPaint = true;
}

// One place picks the screen. Tasks only publish state.
static void applyScreen(unsigned long now) {
  if (gUi == UI_UPDATING) {
    return;  // ota.h leaves it, after a failure; success restarts
  }
  UiScreen want = gUi;
  if (gConsoleAuthRejected && gRecipeCount == 0) {
    // Nothing to run locally: the token is the problem to show.
    want = UI_TOKEN;
  } else if (gWifiStaForgotten || WiFi.status() != WL_CONNECTED) {
    if (!gWifiEverUp || gWifiStaForgotten) {
      const bool connecting = !gWifiStaForgotten && (now - gWifiBeginMs) < kWifiConnectingMs && wifiNetHasCreds();
      want = connecting ? UI_WIFI : UI_WIFI_FAIL;
    } else if (now - gWifiDownMs >= kWifiDropGraceMs) {
      want = UI_WIFI_FAIL;
    } else if (gUi != UI_READY && gUi != UI_EMPTY) {
      want = UI_WIFI_FAIL;
    }
  } else {
    switch (gHueLink.load()) {
      case LINK_START:
        want = UI_LOADING;
        break;
      case LINK_SEARCHING:
        want = UI_NO_BRIDGE;
        break;
      case LINK_PAIRING:
        want = UI_PAIRING;
        break;
      default:
        want = uiFromRecipes();
        break;
    }
  }
  if (want == gUi) {
    return;
  }
  if (gUi == UI_READY || gUi == UI_EMPTY) {
    gestureDrop();
  }
  uiSet(want);
}

// The battery: a reading every 30 s, the Ready sign repainted when what it shows changes, and
// the "Charge battery" stop (battery.h).
static int gBattSignShown = -1;
static bool gBattHostSeen = false;
static unsigned long gBattHostMs = 0;
static bool gBattHostKept = false;  // empty, kept running for a USB host (logged once)

static void batteryTick(unsigned long now) {
  const bool touching = gTouchDown || gTouchPend || gDimDragging || touchIrqPressed();
  const bool radioBusy = consoleJobBusy() || !hueJobUserIdle();
  battTick(now, touching, radioBusy);
  if (battHostPresent()) {
    gBattHostSeen = true;
    gBattHostMs = now;
  }
  const bool empty = battEmpty();
  if (empty && !gBattHostKept && gBattHostSeen && now - gBattHostMs < kBattHostGoneMs) {
    gBattHostKept = true;
    LOG("battery: empty (%d%%), USB host: keep running\n", gBattShownPct);
  }
  if (!empty) {
    gBattHostKept = false;
  }
  if (battRunHalt(empty, gBattHostSeen, now, gBattHostMs, kBattHostGoneMs) && gUi != UI_UPDATING) {
    if (gBattHostKept) {
      LOGLN("battery: USB host gone: Charge battery");
    }
    // Shown only if the screen is awake; asleep, it stays dark until a touch.
    gestureDrop();
    battEmptyHalt(!gScreenIdle && !gScreenQuiet);
  }
  const int key = battSignKey(gBattShownPct, kBattSignInner);
#if SERIAL_DEBUG
  // Debug builds: the readout on Ready changes with each reading, so repaint for it too.
  static int dbgShown = -1;
  const int dbg = uiBattDbgKey();
  if (dbg != dbgShown && !touching) {
    dbgShown = dbg;
    if ((gUi == UI_READY || gUi == UI_EMPTY) && !gScreenIdle) {
      gNeedFullPaint = true;
    }
  }
#endif
  if (key == gBattSignShown || touching) {
    return;
  }
  gBattSignShown = key;
  LOG("battery sign %s\n", key < 0 ? "hidden" : (battSignWarn(key) ? "error" : "ink"));
  if ((gUi == UI_READY || gUi == UI_EMPTY) && !gScreenIdle) {
    gNeedFullPaint = true;
  }
}

// Battery life (TIN-1774, TIN-1797): the state power.h decides from, at the end of each pass. It
// may wait (the CPU idles) or block with its locks given back, so the chip can light-sleep.
static void powerLoopTick(unsigned long now) {
  PowerIn in;
  memset(&in, 0, sizeof(in));
  in.usbHost = powerUsbHostNow(now);
  in.battery = gBattHave && gBattPct >= 0;
  in.screenDark = gScreenIdle;
  in.quietBoot = gScreenQuiet;
  in.wifiUp = gWifiWasUp && !gWifiStaForgotten;
  in.wifiJoining = gWifiJoin.joining() || gWifiJoin.scanning() || gWifiScanOurs;
  in.usbWifiBusy = usbWifiBusy();
  in.updating = gUi == UI_UPDATING || gOtaUiPhase.load() != OTA_UI_NONE;
  in.otaWaiting = gWifiOtaWaiting.load();
  in.touch = gTouchDown || gTouchPend || gDimDragging || gUiPressed || gTap.wait || touchIrqPressed();
  in.consoleBusy = consoleJobBusy();
  // The worker holds its own locks inside a pass, and its timeouts keep time across light sleep,
  // so only queued work, a pass in flight and link setup keep the loop from sleeping.
  in.hueBusy = !hueJobWorkerIdle();
  in.battEmpty = battEmpty();
  (void)powerTick(in, now, gBattPct, gBattDbgMv);
}

static void tokenMarkTick() {
  const bool rejected = gConsoleAuthRejected;
  if (rejected == gTokenMarkShown) {
    return;
  }
  gTokenMarkShown = rejected;
  LOG("console token %s\n", rejected ? "rejected" : "ok");
  if (gUi == UI_READY && !gScreenIdle) {
    gNeedFullPaint = true;
  }
}

// Someone pressed Restart in the console (restart_offer.h): once nothing is under way, and the loop
// took what that poll brought. Nothing is erased. A dark screen stays dark through the restart.
static void restartTick(unsigned long now) {
  const RestartAsk ask = restartAskGet();
  if (!ask.wanted) {
    return;
  }
  const bool touchQuiet = !gTouchDown && !gTouchPend && !gIdleWakeHold && !gDimDragging && !gTap.wait && !gUiPressed &&
                          !touchIrqPressed() && (gScreenIdle || now - gIdleLastMs >= kOtaQuietMs);
  // Someone may be on their way to the Bridge's button (the first 90 s of pairing). Later it only waits.
  const bool pairing = gHueLink == LINK_PAIRING && millis() - gPairStartMs < kPairFastMs;
  const bool hueQuiet = hueJobUserIdle() && !gHueWorkerBusy && gHueSnapReqSeq == gHueSnapDoneSeq && !pairing;
  const bool wifiQuiet = WiFi.status() == WL_CONNECTED && !gWifiJoin.joining() && !gWifiJoin.scanning() &&
                         !gWifiScanOurs && !usbWifiBusy();
  const bool consoleQuiet = !consoleJobBusy() && (!gConsoleConfigQ || uxQueueMessagesWaiting(gConsoleConfigQ) == 0);
  const bool screenQuiet = gUi != UI_UPDATING && gOtaUiPhase.load() == OTA_UI_NONE;
  if (!restartDue(ask, wifiApSnapshot().boot, touchQuiet && hueQuiet && wifiQuiet && consoleQuiet && screenQuiet)) {
    return;
  }
  LOG("console: restart asked, restarting%s\n", gScreenIdle ? " (dark)" : "");
  pagesFlushLazy(true);  // the page shown now is the one after the restart
  if (gScreenIdle) {
    gWifiRtcMarker = kWifiRtcDark;
  }
  delay(50);
  ESP.restart();
}

void loop() {
  PERF_LOOP_START();
  gCrumb.pass++;
  CRUMB(CRUMB_LOOP_START);
  const unsigned long now = millis();
  CRUMB(CRUMB_USB);
  usbPoll();
  CRUMB(CRUMB_BOOT_BUTTON);
  bootPoll(now);
  if (gBootPairWant) {
    gBootPairWant = false;
    if (gUi != UI_UPDATING) {
      huePairRequest();
    }
  }
  CRUMB(CRUMB_WIFI);
  wifiTick(now);
  CRUMB(CRUMB_HUE_BIND);
  hueBindTick();
  CRUMB(CRUMB_CONSOLE);
  if (gWifiWasUp) {
    consolePollTick(now);
  } else {
    consoleApplyConfigIfReady();
  }
  // Right after a config can land, before touch and drawing use the face.
  uiFaceFlipTick();
  CRUMB(CRUMB_PAGES_FLUSH);
  pagesFlushLazy(false);
  CRUMB(CRUMB_OTA);
  otaLoopTick(now);
  restartTick(now);
  CRUMB(CRUMB_SCREEN);
  applyScreen(now);
  uiQuietTick(now);
  CRUMB(CRUMB_TOKEN);
  tokenMarkTick();
  batteryTick(now);
  CRUMB(CRUMB_TOUCH);
  if (gUi == UI_READY || gUi == UI_EMPTY) {
    uiPollTouch(now);
  }
  CRUMB(CRUMB_TICK);
  uiTick(now);
  // The one normal commit: everything this pass drew reaches the panel together.
  CRUMB(CRUMB_COMMIT);
  dispCommit();
  uiAfterCommit();
  CRUMB(CRUMB_LOOP_END);
  crumbReportTick(now);
  PERF_LOOP_END();
  CRUMB(CRUMB_POWER);
  powerLoopTick(now);
}
