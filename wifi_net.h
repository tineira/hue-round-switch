#pragma once

// Home Wi-Fi networks on the board: the thin glue between the pure rules (wifi_list.h,
// wifi_seal.h, wifi_join.h) and the hardware (WiFi, esp_wifi, NVS, mbedTLS).
//
// Who runs what:
// - loop (core 1): the join state machine (wifiNetTick), USB writes (Improv, HUENET), HUECLR.
// - consoleJob task (core 0): register fields, poll fields, applying `networks` (opening sealed
//   blobs is a few X25519 operations; it stays off the loop).
// gWifiMx guards the list in RAM, the key and the pending net_error. A `networks` apply opens
// its blobs outside the lock and commits only if the list generation is still the one it read
// (a USB write or HUECLR in between makes it give up; the next poll brings the list again).
//
// Logs: SSIDs, ids, roles, RSSI and reasons. Never a password, a `sealed` value or a HUENET
// line, debug builds included.

#include <WiFi.h>
#include <Preferences.h>
#include <atomic>
#include <esp_attr.h>
#include <esp_ota_ops.h>
#include <esp_random.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <nvs.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <mbedtls/ecdh.h>
#include <mbedtls/ecp.h>
#include <mbedtls/gcm.h>
#include <mbedtls/hkdf.h>
#include <mbedtls/md.h>
#include <mbedtls/platform_util.h>
#include "log.h"
#include "power.h"
#include "hue_discover.h"
#include "touch.h"
#include "ui.h"
#include "wifi_ap_time.h"
#include "wifi_join.h"
#include "wifi_listen.h"
#include "wifi_report.h"
#include "wifi_list.h"
#include "wifi_seal.h"

// wifi_listen.h alternates the listen interval in blocks at least as long as a join round.
static_assert(kWifiListenBlock >= kWifiMaxCreds, "a listen-interval block must cover a whole join plan");

inline SemaphoreHandle_t gWifiMx = nullptr;
inline WifiList gWifiList;                 // gWifiMx
inline WifiList gWifiScratch;              // gWifiMx: the next list while a change is planned
inline std::atomic<uint32_t> gWifiGen{1};  // bumped on every change of gWifiList
inline uint8_t gWifiSk[32];                // gWifiMx
inline uint8_t gWifiPk[32];                // gWifiMx
inline bool gWifiKeyOk = false;            // gWifiMx
inline char gNetErrPending[kWifiErrMax + 1] = "";  // gWifiMx: sent as net_error until a 2xx
inline char gNetErrSent[kWifiErrMax + 1] = "";     // console task: what the poll in flight carries
inline uint32_t gNetRejectedRev = 0;               // console task: a rejected rev is not tried again
inline std::atomic<bool> gNetConfirmPoll{false};   // a list was applied: poll again at once
// A USB write (Improv, HUENET, migration, HUECLR) must reach the console in a register before a
// `networks` list is applied, or a list built without the new `u` id would drop it.
inline std::atomic<uint32_t> gWifiUsbSeq{0};
inline std::atomic<uint32_t> gWifiRegisteredSeq{0};
// The running image is a fresh update that waits for otaConfirm(): the driver's copy of the
// network is kept for a rollback, and the chip restart is suspended.
inline std::atomic<bool> gWifiOtaWaiting{false};
// The driver's copy waits to be erased until the update confirms. Atomic, with a store before
// each load on both sides (TIN-1537 N2): wifiDriverEraseWhenSafe (loop) and wifiNetOtaConfirmed
// (console task) can run at the same moment, and exactly one of them erases.
inline std::atomic<bool> gWifiDriverErasePending{false};
inline std::atomic<uint32_t> gStaGotIp{0};
inline std::atomic<uint32_t> gStaDisc{0};
inline portMUX_TYPE gWifiIdMux = portMUX_INITIALIZER_UNLOCKED;
inline char gWifiOnIdPub[kWifiIdMax + 1] = "";  // gWifiIdMux: the credential in use, for `wifi`
// gWifiIdMux: the credential last joined, kept while leaving it (WifiJoin::heldId). What a
// `networks` apply and a USB write must never erase (TIN-1537 item 7).
inline char gWifiHoldIdPub[kWifiIdMax + 1] = "";

// Loop only.
inline WifiJoin gWifiJoin;
inline uint32_t gWifiJoinGen = 0;
inline bool gWifiHaveCreds = false;
inline bool gWifiScanOurs = false;
inline uint32_t gWifiJoinGotIp = 0;
inline uint32_t gWifiJoinDisc = 0;
inline unsigned long gWifiJoinAt = 0;
inline bool gWifiJoinGone = false;
inline bool gWifiLastIrq = false;
inline bool gWifiLastTouch = false;
inline unsigned long gWifiLastInputMs = 0;
inline char gImprovPendSsid[kWifiSsidMax + 1] = "";
inline char gImprovPendPass[kWifiPassMax + 1] = "";

// gWifiQuietBoot: this boot keeps the screen dark (night use): the chip restart after 60 min without
// a network, or one asked from the console while the screen was dark. gWifiOutageBoot: only the
// first, so the state machine knows the outage began before.
inline bool gWifiQuietBoot = false;
inline bool gWifiOutageBoot = false;
static const uint32_t kWifiRtcMagic = 0x57514254;
static const uint32_t kWifiRtcDark = 0x4b524144;
RTC_NOINIT_ATTR static uint32_t gWifiRtcMarker;
static const unsigned long kWifiJoinFailMinMs = 4000;

struct WifiLock {
  WifiLock() {
    if (gWifiMx) {
      xSemaphoreTake(gWifiMx, portMAX_DELAY);
    }
  }
  ~WifiLock() {
    if (gWifiMx) {
      xSemaphoreGive(gWifiMx);
    }
  }
};

// ---------------------------------------------------------------- crypto (mbedTLS)

inline int wifiRng(void *, unsigned char *b, size_t n) {
  esp_fill_random(b, n);
  return 0;
}

inline void wifiClamp(uint8_t k[32]) {
  k[0] &= 248;
  k[31] &= 127;
  k[31] |= 64;
}

inline void wifiZero(void *p, size_t n) { mbedtls_platform_zeroize(p, n); }

// RFC 7748 X25519: scalars and u-coordinates are 32 little-endian bytes.
inline bool wifiX25519(uint8_t out[32], const uint8_t sk[32], const uint8_t pk[32]) {
  uint8_t k[32];
  memcpy(k, sk, 32);
  wifiClamp(k);
  mbedtls_ecp_group grp;
  mbedtls_mpi d, z;
  mbedtls_ecp_point q;
  mbedtls_ecp_group_init(&grp);
  mbedtls_mpi_init(&d);
  mbedtls_mpi_init(&z);
  mbedtls_ecp_point_init(&q);
  const bool ok = mbedtls_ecp_group_load(&grp, MBEDTLS_ECP_DP_CURVE25519) == 0 &&
                  mbedtls_mpi_read_binary_le(&d, k, 32) == 0 && mbedtls_ecp_point_read_binary(&grp, &q, pk, 32) == 0 &&
                  mbedtls_ecdh_compute_shared(&grp, &z, &q, &d, wifiRng, nullptr) == 0 &&
                  mbedtls_mpi_write_binary_le(&z, out, 32) == 0;
  mbedtls_ecp_point_free(&q);
  mbedtls_mpi_free(&z);
  mbedtls_mpi_free(&d);
  mbedtls_ecp_group_free(&grp);
  wifiZero(k, sizeof(k));
  if (!ok) {
    wifiZero(out, 32);
  }
  return ok;
}

inline bool wifiPublicKey(uint8_t pk[32], const uint8_t sk[32]) {
  static const uint8_t kBase[32] = {9};
  return wifiX25519(pk, sk, kBase);
}

inline bool wifiHkdf(uint8_t out[32], const uint8_t *salt, size_t saltLen, const uint8_t *ikm, size_t ikmLen,
                     const uint8_t *info, size_t infoLen) {
  const mbedtls_md_info_t *md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  return md && mbedtls_hkdf(md, salt, saltLen, ikm, ikmLen, info, infoLen, out, 32) == 0;
}

inline bool wifiGcmOpen(uint8_t *pt, const uint8_t key[32], const uint8_t iv[12], const uint8_t *aad, size_t aadLen,
                        const uint8_t *ct, size_t ctLen, const uint8_t tag[16]) {
  mbedtls_gcm_context g;
  mbedtls_gcm_init(&g);
  const bool ok = mbedtls_gcm_setkey(&g, MBEDTLS_CIPHER_ID_AES, key, 256) == 0 &&
                  mbedtls_gcm_auth_decrypt(&g, ctLen, iv, 12, aad, aadLen, tag, 16, ct, pt) == 0;
  mbedtls_gcm_free(&g);
  return ok;
}

inline const SealCrypto &wifiCrypto() {
  static const SealCrypto c = {wifiX25519, wifiHkdf, wifiGcmOpen, wifiZero};
  return c;
}

#if SERIAL_DEBUG
#include "tests/host/wifi_seal_doc_vector.h"
// Debug builds only: open the console docs' sealed test vector (device-api.md "Test vector",
// sealed by WebCrypto) with this board's mbedTLS. "ok" means the byte conventions (little-endian X25519, the
// HKDF salt and info, GCM with the AAD) match the browser's. Logs no password.
inline void wifiNetSelfTest() {
  uint8_t pk[32];
  char b64[kSealPkB64Len + 1];
  char pass[kWifiPassMax + 1];
  const bool pkOk = wifiPublicKey(pk, kDocSk) && sealB64Encode(pk, 32, b64, sizeof(b64)) == kSealPkB64Len &&
                    strcmp(b64, kDocPk) == 0;
  const SealResult r = sealOpen(wifiCrypto(), kDocSk, pk, kDocMac, kDocRole, kDocSsid, kDocSealed, pass, sizeof(pass));
  const bool openOk = r == SEAL_OK && strcmp(pass, kDocPassword) == 0;
  const SealResult wrong =
      sealOpen(wifiCrypto(), kDocSk, pk, kDocMac, "primary", kDocSsid, kDocSealed, pass, sizeof(pass));
  wifiZero(pass, sizeof(pass));
  LOG("wifi: seal self-test %s (public key %s, open %d, wrong role %d)\n",
      pkOk && openOk && wrong == SEAL_TAG ? "ok" : "FAILED", pkOk ? "matches" : "differs", static_cast<int>(r),
      static_cast<int>(wrong));
}
#endif

// ---------------------------------------------------------------- helpers

// An SSID for a log line: printable bytes as they are, anything below 0x20 as \xNN (a migrated
// 0.10.0 network can hold control bytes, TIN-1537 item 1). Use as wifiLogSsid(s).s in one LOG.
struct WifiLogSsid {
  char s[kWifiSsidMax * 4 + 1];
};
inline WifiLogSsid wifiLogSsid(const char *ssid) {
  WifiLogSsid o;
  size_t k = 0;
  for (const uint8_t *p = reinterpret_cast<const uint8_t *>(ssid ? ssid : ""); *p && k + 5 <= sizeof(o.s); p++) {
    if (*p < 0x20) {
      k += static_cast<size_t>(snprintf(o.s + k, sizeof(o.s) - k, "\\x%02X", *p));
    } else {
      o.s[k++] = static_cast<char>(*p);
    }
  }
  o.s[k] = 0;
  return o;
}

inline void wifiHoldId(char *out, size_t cap) {
  portENTER_CRITICAL(&gWifiIdMux);
  wifiCopyStr(out, cap, gWifiHoldIdPub);
  portEXIT_CRITICAL(&gWifiIdMux);
}

inline String wifiMacHex() {
  uint8_t mac[6];
  WiFi.macAddress(mac);
  char buf[13];
  snprintf(buf, sizeof(buf), "%02x%02x%02x%02x%02x%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  return String(buf);
}

inline bool wifiOtaPendingVerify() {
  esp_ota_img_states_t st;
  return esp_ota_get_state_partition(esp_ota_get_running_partition(), &st) == ESP_OK &&
         st == ESP_OTA_IMG_PENDING_VERIFY;
}

// The Wi-Fi driver's stored network (namespace nvs.net80211: STA and AP settings, mode and
// country, all set again by this firmware at runtime; PHY calibration lives in namespace phy).
inline bool wifiEraseDriverCopy() {
  nvs_handle_t h;
  if (nvs_open("nvs.net80211", NVS_READWRITE, &h) != ESP_OK) {
    return false;
  }
  esp_err_t e = nvs_erase_all(h);
  if (e == ESP_OK) {
    e = nvs_commit(h);
  }
  nvs_close(h);
  LOG("wifi: driver copy of the network erased (%d)\n", static_cast<int>(e));
  return e == ESP_OK;
}

// Caller holds gWifiMx. The key pair on demand: read sk, or create and store one.
inline bool wifiKeyEnsureLocked() {
  if (gWifiKeyOk) {
    return true;
  }
  Preferences p;
  if (!p.begin("wifi", false)) {
    return false;
  }
  uint8_t sk[32];
  bool have = false;
  if (!p.isKey("sk")) {
    // Only a missing key is created (first boot, after HUECLR). A key that exists but cannot be
    // read is an NVS fault: HUEERR key and no wifi_pk, never a silent new key.
    esp_fill_random(sk, sizeof(sk));
    wifiClamp(sk);
    have = p.putBytes("sk", sk, 32) == 32;
    LOG("wifi: new key pair %s\n", have ? "stored" : "NOT stored");
  } else {
    have = p.getBytesLength("sk") == 32 && p.getBytes("sk", sk, 32) == 32;
    if (!have) {
      LOGLN("wifi: stored key unreadable");
    }
  }
  p.end();
  if (have && wifiPublicKey(gWifiPk, sk)) {
    memcpy(gWifiSk, sk, 32);
    gWifiKeyOk = true;
  }
  wifiZero(sk, sizeof(sk));
  return gWifiKeyOk;
}

inline bool wifiNetKeyEnsure() {
  WifiLock l;
  return wifiKeyEnsureLocked();
}

// HUEPUB / register: the 43-character wifi_pk. false: no key pair.
inline bool wifiNetPublicKeyB64(char *out, size_t cap) {
  WifiLock l;
  return wifiKeyEnsureLocked() && sealB64Encode(gWifiPk, 32, out, cap) == kSealPkB64Len;
}

// Caller holds gWifiMx. A USB write's order: `last`, then `nrev` = 0, then the credentials.
inline bool wifiUsbCommitLocked(const WifiList &next) {
  Preferences p;
  if (!p.begin("wifi", false)) {
    return false;
  }
  const bool ok = wifiStoreUsbCommit(p, gWifiList, next);
  if (ok) {
    gWifiList = next;
    wifiClearStale(&gWifiList);
  } else {
    wifiStoreLoad(p, &gWifiList);
  }
  p.end();
  gWifiGen++;
  gWifiUsbSeq++;
  return ok;
}

// ---------------------------------------------------------------- boot

// The very first thing in setup, before Serial.begin: on a restart that keeps the screen dark
// the backlight goes off at once (the pad's pull-up would light it).
inline void wifiNetQuietCheck() {
  const bool sw = esp_reset_reason() == ESP_RST_SW;
  gWifiOutageBoot = sw && gWifiRtcMarker == kWifiRtcMagic;
  gWifiQuietBoot = gWifiOutageBoot || (sw && gWifiRtcMarker == kWifiRtcDark);
  gWifiRtcMarker = 0;
  if (gWifiQuietBoot) {
    displayBl(false);
  }
}

// Right after Serial.begin, before USB is served (TIN-1537 N1): the lock, the update state and
// the home Wi-Fi list from NVS (with the boot repair, wifi_list.h), so a HUENET or Improv write in
// setup's first seconds plans from the stored list. NVS only, never the radio.
inline void wifiNetEarly() {
  if (!gWifiMx) {
    gWifiMx = xSemaphoreCreateMutex();
  }
  gWifiOtaWaiting = wifiOtaPendingVerify();
  {
    WifiLock l;
    Preferences p;
    if (p.begin("wifi", true)) {
      wifiStoreLoad(p, &gWifiList);
      p.end();
    } else {
      wifiListClear(&gWifiList);
    }
    gWifiGen++;
  }
  if (gWifiOutageBoot) {
    LOG("wifi: restarted after 60 min without a network, screen stays dark\n");
  }
}

// Erases the driver's copy now, or once the update confirms (N2: store, then check; the confirm
// does the same in the other order, and exchange() lets exactly one of them erase). A failed
// erase stays pending.
inline void wifiDriverEraseWhenSafe() {
  gWifiDriverErasePending.store(true);
  if (gWifiOtaWaiting.load()) {
    LOGLN("wifi: driver copy kept until the update confirms");
    return;
  }
  if (gWifiDriverErasePending.exchange(false) && !wifiEraseDriverCopy()) {
    gWifiDriverErasePending.store(true);
  }
}

// The time on each access point (wifi_ap_time.h). Arduino's arduino_events task (wifiNetOnEvent)
// joins and leaves, the loop samples and resets (HUECLR), the console task takes a copy: each under
// gWifiApMux, and each reads the clock inside it, so the clock never goes back between them.
inline portMUX_TYPE gWifiApMux = portMUX_INITIALIZER_UNLOCKED;
inline WifiApTime gWifiApTime;  // gWifiApMux

// Since the start, light sleep included; 64 bits.
inline uint64_t wifiApNowUs() { return static_cast<uint64_t>(esp_timer_get_time()); }

inline void wifiApNoteAssociated(const uint8_t *bssid) {
  portENTER_CRITICAL(&gWifiApMux);
  wifiApOnAssociated(gWifiApTime, wifiApNowUs(), bssid);
  portEXIT_CRITICAL(&gWifiApMux);
}

inline void wifiApNoteGotIp() {
  portENTER_CRITICAL(&gWifiApMux);
  wifiApOnGotIp(gWifiApTime, wifiApNowUs());
  portEXIT_CRITICAL(&gWifiApMux);
}

inline void wifiApNoteLeft(int rssi) {
  portENTER_CRITICAL(&gWifiApMux);
  wifiApOnLeft(gWifiApTime, wifiApNowUs(), rssi);
  portEXIT_CRITICAL(&gWifiApMux);
}

inline void wifiApNoteSample(const uint8_t *bssid, int rssi) {
  portENTER_CRITICAL(&gWifiApMux);
  wifiApSample(gWifiApTime, wifiApNowUs(), bssid, rssi);
  portEXIT_CRITICAL(&gWifiApMux);
}

// HUECLR: another home may come next, without a restart. Nothing of this one is reported after it.
inline void wifiApNoteCleared() {
  const uint32_t boot = esp_random();
  portENTER_CRITICAL(&gWifiApMux);
  wifiApReset(gWifiApTime, wifiApNowUs(), boot);
  portEXIT_CRITICAL(&gWifiApMux);
}

// The totals up to now and their `boot`, as one copy.
inline WifiApTime wifiApSnapshot() {
  portENTER_CRITICAL(&gWifiApMux);
  wifiApCredit(gWifiApTime, wifiApNowUs());
  const WifiApTime t = gWifiApTime;
  portEXIT_CRITICAL(&gWifiApMux);
  return t;
}

inline void wifiNetOnEvent(arduino_event_id_t e, arduino_event_info_t info) {
  if (e == ARDUINO_EVENT_WIFI_STA_CONNECTED) {
    wifiApNoteAssociated(info.wifi_sta_connected.bssid);
  } else if (e == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
    gStaGotIp++;
    wifiReportOnGotIp();
    wifiApNoteGotIp();
  } else if (e == ARDUINO_EVENT_WIFI_STA_LOST_IP || e == ARDUINO_EVENT_WIFI_STA_STOP) {
    wifiApNoteLeft(0);  // as WiFi.status(): not connected without an IP
  } else if (e == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
    gStaDisc++;
    wifiApNoteLeft(info.wifi_sta_disconnected.rssi);
#if SERIAL_DEBUG
    // Why a join or a link ended (ESP-IDF wifi_err_reason_t), with the access point's RSSI.
    LOG("wifi: disconnected reason %u rssi %d\n", info.wifi_sta_disconnected.reason, info.wifi_sta_disconnected.rssi);
#endif
    if (wifiReportOnDisconnected(info.wifi_sta_disconnected.reason)) {
      wifiTxNoteDrop(info.wifi_sta_disconnected.reason);  // the transmit power reacts after the rejoin (wifi_tx.h)
    }
  }
}

// The transmit power cap follows the signal (TIN-1972, wifi_tx.h). Loop task.
inline WifiTx gWifiTx;
// The first tick after a join: the access point's own floor and the new signal (wifi_tx.h).
inline bool gWifiTxFreshPending = false;
// The level the join in flight got through at when failed joins came before it (0 otherwise).
inline uint8_t gWifiTxJoinFloor = 0;
inline uint32_t gWifiTxTickAt = 0;

// The Wi-Fi up edge: the next tick applies the level at once (the join ran at its own), and a
// new association starts with no host failing.
inline void wifiTxOnUp() {
  gWifiTxTicked = false;
  gWifiTxHueFailing.store(false);
  gWifiTxConsoleFailing.store(false);
  gWifiTxUpAtMs.store(millis());
  gWifiTxUpSet.store(true);
  gWifiTxFreshPending = true;
  gWifiTxFailNoted.store(false);  // a request that ended before this edge belongs to the old link
}

inline bool gWifiTxTickOnBattery = false;

// On a network, every kWifiTxTickMs, and at once after a failure or a drop. Not while a join runs
// (the core can still say connected during a rejoin) or USB setup has the radio (`busy`).
inline void wifiTxTick(uint32_t now, bool busy) {
  if (busy || gWifiJoin.joining()) {
    return;
  }
  const bool onBattery = gWifiTxOnBattery.load();
  const bool dropped = gWifiTxDropNoted.exchange(false);
  const bool failed = gWifiTxFailNoted.exchange(false);
  if (dropped) {
    // A failed request noted with it is the same outage: the drop alone counts.
    const uint8_t reason = gWifiTxDropReason.load();
    if (wifiTxOnDrop(gWifiTx, now, gWifiTxDropOnBattery.load(), reason, gBattShownPct)) {
      LOG("wifi: drops on battery above the signal's level (reason %u): at most %d.%02d dBm\n", reason,
          kWifiTxQdbm[gWifiTx.ceiling] / 4, (kWifiTxQdbm[gWifiTx.ceiling] % 4) * 25);
      LOG("wifi: limit learned at %d%%, a charge to %d%% clears it\n", gWifiTx.ceilingPct,
          wifiTxChargeMark(gWifiTx.ceilingPct));
    }
  } else if (failed) {
    wifiTxOnFailure(gWifiTx, now, onBattery);
  }
  const bool powerChanged = onBattery != gWifiTxTickOnBattery;  // an unplug applies the ceiling at once
  gWifiTxTickOnBattery = onBattery;
  if (!dropped && !failed && !powerChanged && gWifiTxTicked && now - gWifiTxTickAt < kWifiTxTickMs) {
    return;
  }
  gWifiTxTicked = true;
  gWifiTxTickAt = now;
  const int rssi = WiFi.RSSI();
  if (gWifiTxFreshPending) {
    // After the drop above was judged with the old connection's state.
    gWifiTxFreshPending = false;
    if (wifiTxOnAssociated(gWifiTx, now, rssi, WiFi.BSSID(), gWifiTxJoinFloor)) {
      LOG("wifi: tx on a new access point: signal %d dBm, floor %u\n", rssi, gWifiTx.floor);
    }
    gWifiTxJoinFloor = 0;
  }
  if (wifiTxChargeStep(gWifiTx, now, gBattShownPct)) {
    LOG("wifi: battery charged to %d%%: no transmit power limit\n", gBattShownPct);
  }
  const int8_t q = kWifiTxQdbm[wifiTxStep(gWifiTx, now, rssi, onBattery, wifiTxBothFailing())];
  gWifiTxLimitPub = gWifiTx.ceiling < kWifiTxFull ? kWifiTxQdbm[gWifiTx.ceiling] : -1;
  gWifiTxLowHeld.store(wifiTxLowHeld(gWifiTx, onBattery));
  gWifiTxDbgFloor = gWifiTx.floor;
  gWifiTxDbgCeiling = gWifiTx.ceiling;
  if (q != gWifiTxApplied) {
    wifiTxSetDriver(q);
    LOG("wifi: tx cap %d.%02d dBm (signal %d dBm, floor %u, ceiling %u)\n", q / 4, (q % 4) * 25, rssi,
        gWifiTx.floor, gWifiTx.ceiling);
  }
}

// Copies the driver's stored network into the list (the first boot of this firmware, or any boot
// while the driver still holds one), then erases the driver's copy, except while a fresh update
// waits for its confirmation (then otaConfirm() erases it, so a rollback still finds it).
inline void wifiMigrateDriverCopy() {
  wifi_config_t conf;
  memset(&conf, 0, sizeof(conf));
  if (esp_wifi_get_config(WIFI_IF_STA, &conf) != ESP_OK) {
    LOGLN("wifi: driver config unreadable, nothing migrated");
    return;
  }
  char ssid[kWifiSsidMax + 1];
  char pass[kWifiPassMax + 1];
  const size_t sl = strnlen(reinterpret_cast<const char *>(conf.sta.ssid), sizeof(conf.sta.ssid));
  const size_t pl = strnlen(reinterpret_cast<const char *>(conf.sta.password), sizeof(conf.sta.password));
  memcpy(ssid, conf.sta.ssid, sl);
  ssid[sl] = 0;
  memcpy(pass, conf.sta.password, pl);
  pass[pl] = 0;
  wifiZero(&conf, sizeof(conf));
  if (!ssid[0]) {
    wifiZero(pass, sizeof(pass));
    LOGLN("wifi: no driver network to migrate");
    return;
  }
  bool safe = false;
  {
    WifiLock l;
    WifiList &next = gWifiScratch;
    char id[kWifiIdMax + 1];
    WifiUsbResult r = WIFI_USB_OK;
    if (wifiPlanMigrate(gWifiList, ssid, pass, &next, id, sizeof(id), &r)) {
      safe = wifiUsbCommitLocked(next);
      LOG("wifi: driver network %s migrated as primary %s%s%s\n", wifiLogSsid(ssid).s, id,
          wifiSsidValid(ssid) ? "" : " (control bytes in the name: accepted at migration only)",
          safe ? "" : " (NVS write FAILED)");
    } else if (r == WIFI_USB_OK) {
      const WifiCred *p = wifiCurrentPrimary(gWifiList);
      safe = p && strcmp(p->ssid, ssid) == 0 && strcmp(p->pass, pass) == 0;
      LOG("wifi: driver network %s %s\n", wifiLogSsid(ssid).s, safe ? "already the primary" : "not migrated");
    } else {
      LOG("wifi: driver network %s not migrated (%d)\n", wifiLogSsid(ssid).s, static_cast<int>(r));
    }
    wifiZero(&next, sizeof(next));
  }
  wifiZero(pass, sizeof(pass));
  if (!safe) {
    return;  // never erase the only copy
  }
  wifiDriverEraseWhenSafe();
}

// Where setup used to start Wi-Fi. The list was loaded by wifiNetEarly().
inline void wifiNetBegin() {
  // Core 3.3.12 reads persistent() only at its low-level init, the first WiFi.mode(); setup()
  // already called it first thing (N1). Again here, harmless, for any other caller.
  WiFi.persistent(false);
  // Before mode() too: STA start applies the stored value, and the core's default is MIN_MODEM
  // (WiFiGeneric.cpp:388, STA.cpp:120-124).
  powerWifiPsNone();
  WiFi.mode(WIFI_STA);
  powerWifiPsNone();  // power.h: full radio; the loop lowers it on battery
  WiFi.setAutoReconnect(false);  // this firmware's own cycle decides (wifi_join.h)
  WiFi.onEvent(wifiNetOnEvent);
  // With the radio on (esp_random's noise source), before any poll can run. Not a reset: the time
  // since the start counts.
  const uint32_t boot = esp_random();
  portENTER_CRITICAL(&gWifiApMux);
  gWifiApTime.boot = boot;
  portEXIT_CRITICAL(&gWifiApMux);
  if (WiFi.status() == WL_CONNECTED) {
    wifiApNoteGotIp();  // Improv joined during setup, before the events were followed
  }
#if SERIAL_DEBUG
  wifiNetSelfTest();
#endif
  wifiMigrateDriverCopy();
  {
    WifiLock l;
    LOG("wifi: %u credentials, nrev %lu, key %s\n", gWifiList.n, static_cast<unsigned long>(gWifiList.nrev),
        wifiKeyEnsureLocked() ? "ok" : "MISSING");
    for (uint8_t i = 0; i < gWifiList.n; i++) {
      const WifiCred &c = gWifiList.c[i];
      LOG("wifi:   %s %s%s%s%s %s\n", c.id, wifiRoleName(c.role), c.next ? " next" : "", c.dropped ? " kept" : "",
          c.stale ? " (repaired at boot)" : "", wifiLogSsid(c.ssid).s);
    }
  }
  gWifiJoin.begin(millis(), gWifiOutageBoot);
  // begin() cleared the credentials: the next wifiNetRefreshCreds() must hand them over again,
  // even if an Improv join before this point already set gWifiJoinGen (the list loads in
  // wifiNetEarly since N1).
  gWifiJoinGen = gWifiGen - 1;
}

// otaConfirm(): this image works; the driver's copy is no longer needed for a rollback.
inline void wifiNetOtaConfirmed() {
  gWifiOtaWaiting.store(false);
  if (gWifiDriverErasePending.exchange(false) && !wifiEraseDriverCopy()) {
    gWifiDriverErasePending.store(true);
  }
}

// ---------------------------------------------------------------- USB (loop)

inline bool wifiNetHasCreds() { return gWifiHaveCreds; }

// HUESTA `ssid`: the current primary's SSID (not the network in use).
inline void wifiNetPrimarySsid(char *out, size_t cap) {
  WifiLock l;
  const WifiCred *p = wifiCurrentPrimary(gWifiList);
  wifiCopyStr(out, cap, p ? p->ssid : "");
}

enum WifiNetUsb : uint8_t { WIFI_NET_USB_OK = 0, WIFI_NET_USB_KEY, WIFI_NET_USB_NVS };

// HUENET (secondary, backup) and Improv (primary). An empty ssid removes the role.
inline WifiNetUsb wifiNetUsbWrite(uint8_t role, const char *ssid, const char *pass, char *newId, size_t cap) {
  WifiLock l;
  if (!wifiKeyEnsureLocked()) {
    return WIFI_NET_USB_KEY;
  }
  WifiList &next = gWifiScratch;
  char hold[kWifiIdMax + 1];
  wifiHoldId(hold, sizeof(hold));
  const WifiUsbResult r = wifiPlanUsbWrite(gWifiList, role, ssid, pass, &next, newId, cap, false, hold);
  const bool ok = r == WIFI_USB_OK && wifiUsbCommitLocked(next);
  wifiZero(&next, sizeof(next));
  if (ok) {
    LOG("wifi: usb set %s %s%s%s\n", wifiRoleName(role), ssid[0] ? wifiLogSsid(ssid).s : "(removed)",
        newId[0] ? " as " : "", newId);
  }
  return ok ? WIFI_NET_USB_OK : WIFI_NET_USB_NVS;
}

// Improv 0x01 started a join: keep the network until it is known to work.
inline void wifiNetImprovBegin(const char *ssid, const char *pass) {
  gWifiTxJoinFloor = 0;  // a join cycle's raised level is not this network's (wifi_tx.h)
  wifiCopyStr(gImprovPendSsid, sizeof(gImprovPendSsid), ssid);
  wifiCopyStr(gImprovPendPass, sizeof(gImprovPendPass), pass);
}

inline void wifiNetImprovAbandon() {
  wifiZero(gImprovPendSsid, sizeof(gImprovPendSsid));
  wifiZero(gImprovPendPass, sizeof(gImprovPendPass));
}

// Improv's join worked: store it as the current primary (new `u` id, its `next` erased,
// nrev = 0), erase the driver's copy, and register again. false: not stored.
inline bool wifiNetImprovJoined() {
  char id[kWifiIdMax + 1] = "";
  const WifiNetUsb r = wifiNetUsbWrite(WIFI_PRIMARY, gImprovPendSsid, gImprovPendPass, id, sizeof(id));
  wifiNetImprovAbandon();
  if (r != WIFI_NET_USB_OK || !id[0]) {
    return false;
  }
  // While a fresh update waits for its confirmation, the driver's copy stays for a rollback to
  // 0.10.0 or older; the confirmation erases it (TIN-1537 item 4, N2).
  wifiDriverEraseWhenSafe();
  {
    WifiLock l;
    const int k = wifiFind(gWifiList, id);
    JoinCred v[kWifiMaxCreds];
    for (uint8_t i = 0; i < gWifiList.n; i++) {
      const WifiCred &c = gWifiList.c[i];
      wifiCopyStr(v[i].id, sizeof(v[i].id), c.id);
      v[i].role = c.role;
      v[i].next = c.next;
      v[i].dropped = c.dropped;
      wifiCopyStr(v[i].ssid, sizeof(v[i].ssid), c.ssid);
    }
    gWifiJoin.setCreds(v, gWifiList.n, gWifiList.nrev);
    gWifiJoinGen = gWifiGen;
    gWifiHaveCreds = gWifiList.n > 0;
    (void)k;
  }
  gWifiJoin.adopt(id, millis());
  portENTER_CRITICAL(&gWifiIdMux);
  wifiCopyStr(gWifiOnIdPub, sizeof(gWifiOnIdPub), id);
  wifiCopyStr(gWifiHoldIdPub, sizeof(gWifiHoldIdPub), id);
  portEXIT_CRITICAL(&gWifiIdMux);
  gWifiStaForgotten = false;
  return true;
}

// HUECLR: every credential, nrev, the id counter and the key. A new key on demand.
// false: NVS did not erase (tried twice); the caller answers HUEERR nvs.
inline bool wifiNetClear() {
  wifiApNoteCleared();  // the caller already asked the driver to disconnect
  bool erased = false;
  {
    WifiLock l;
    for (int attempt = 0; attempt < 2 && !erased; attempt++) {
      Preferences p;
      if (p.begin("wifi", false)) {
        erased = p.clear();
        p.end();
      }
    }
    wifiListClear(&gWifiList);
    wifiZero(gWifiSk, sizeof(gWifiSk));
    wifiZero(gWifiPk, sizeof(gWifiPk));
    gWifiKeyOk = false;
    gNetErrPending[0] = 0;
    gWifiGen++;
    gWifiUsbSeq++;
  }
  gWifiDriverErasePending.store(false);
  const bool driverErased = wifiEraseDriverCopy();
  wifiNetImprovAbandon();
  portENTER_CRITICAL(&gWifiIdMux);
  gWifiOnIdPub[0] = 0;
  gWifiHoldIdPub[0] = 0;
  portEXIT_CRITICAL(&gWifiIdMux);
  LOG("wifi: list and key %s, driver copy %s\n", erased ? "cleared" : "NOT cleared",
      driverErased ? "erased" : "NOT erased");
  return erased && driverErased;
}

// ---------------------------------------------------------------- console (consoleJob task)

// Register: wifi_pk and wifi_list. *seq: the USB write sequence this register reports.
inline void wifiNetAppendRegister(String &payload, uint32_t *seq) {
  WifiLock l;
  *seq = gWifiUsbSeq;
  char pk[kSealPkB64Len + 1];
  if (!wifiKeyEnsureLocked() || sealB64Encode(gWifiPk, 32, pk, sizeof(pk)) != kSealPkB64Len) {
    return;  // no key: the console treats the register as from older firmware
  }
  payload += ",\"wifi_pk\":\"";
  payload += pk;
  payload += "\",\"wifi_list\":";
  wifiListJson(gWifiList, payload);
}

inline void wifiNetRegistered(uint32_t seq) { gWifiRegisteredSeq = seq; }

// Poll: net always, wifi when on a known credential, net_error once.
inline void wifiNetAppendQuery(String &path) {
  char buf[48];
  uint32_t nrev = 0;
  {
    WifiLock l;
    nrev = gWifiList.nrev;
    wifiCopyStr(gNetErrSent, sizeof(gNetErrSent), gNetErrPending);
  }
  snprintf(buf, sizeof(buf), "&net=%lu", static_cast<unsigned long>(nrev));
  path += buf;
  char id[kWifiIdMax + 1];
  portENTER_CRITICAL(&gWifiIdMux);
  memcpy(id, gWifiOnIdPub, sizeof(id));
  portEXIT_CRITICAL(&gWifiIdMux);
  if (id[0]) {
    path += "&wifi=";
    path += id;
  }
  if (gNetErrSent[0]) {
    path += "&net_error=";
    path += gNetErrSent;
  }
}

// The poll got a 2xx: the console has the net_error it carried.
inline void wifiNetPollAccepted() {
  WifiLock l;
  if (gNetErrSent[0] && strcmp(gNetErrSent, gNetErrPending) == 0) {
    gNetErrPending[0] = 0;
  }
  gNetErrSent[0] = 0;
}

inline void wifiNetReject(uint32_t rev, const char *err) {
  WifiLock l;
  wifiCopyStr(gNetErrPending, sizeof(gNetErrPending), err);
  gNetRejectedRev = rev;
  LOG("wifi: networks rev %lu rejected: %s\n", static_cast<unsigned long>(rev), err);
}

// A poll's 200 body: apply its `networks`, if any (console device-api.md, "Applying
// `networks`"): check, open, write and update, erase, nrev last; or none of it.
// complete: the body arrived whole (Content-Length and a closed JSON object); a cut body is no
// body. https: the console URL is https:// (a list is never taken over plain HTTP).
inline void wifiNetApplyFromBody(const char *body, bool complete, bool https) {
  static NetList nl;
  static char pass[kWifiMaxItems][kWifiPassMax + 1];
  static WifiList held;
  if (!complete || !wifiJsonComplete(body)) {
    LOGLN("wifi: poll body incomplete, networks not read");
    return;
  }
  const NetParse parsed = wifiParseNetworks(body, &nl);
  if (parsed == NET_ABSENT) {
    return;
  }
  if (!https) {
    LOGLN("wifi: networks ignored: console URL is not https");
    return;
  }
  if (gWifiRegisteredSeq.load() != gWifiUsbSeq.load()) {
    LOGLN("wifi: networks held until the console has the USB change");
    return;
  }
  if (parsed == NET_MALFORMED) {
    wifiNetReject(0, "list");
    return;
  }
  uint8_t sk[32];
  uint8_t pk[32];
  uint32_t gen = 0;
  bool keyOk = false;
  {
    WifiLock l;
    held = gWifiList;
    gen = gWifiGen;
    keyOk = wifiKeyEnsureLocked();
    memcpy(sk, gWifiSk, 32);
    memcpy(pk, gWifiPk, 32);
  }
  if (!keyOk) {
    wifiZero(sk, sizeof(sk));
    LOGLN("wifi: no key pair, networks not opened (next poll)");
    return;
  }
  char err[kWifiErrMax + 1];
  bool ok = nl.rev != held.nrev && nl.rev != gNetRejectedRev;
  if (ok && !wifiCheckNetworks(held, nl, err, sizeof(err))) {
    wifiNetReject(nl.rev, err);
    ok = false;
  }
  const String mac = wifiMacHex();
  if (ok) {
    const WifiOpenResult o = wifiOpenNetworks(wifiCrypto(), sk, pk, mac.c_str(), held, nl, pass, err, sizeof(err));
    if (o == WIFI_OPEN_REJECT) {
      wifiNetReject(nl.rev, err);
    } else if (o == WIFI_OPEN_FAULT) {
      LOGLN("wifi: local fault opening networks, next poll");  // no net_error, rev not blocked
    }
    ok = o == WIFI_OPEN_OK;
  }
  wifiZero(sk, sizeof(sk));
  if (ok) {
    // The held id, not the one in use: while leaving it (P_LEAVE, P_MOVE) the switch is on
    // nothing, and the credential it may go back to must survive (TIN-1537 item 7).
    char on[kWifiIdMax + 1];
    wifiHoldId(on, sizeof(on));
    WifiLock l;
    if (gWifiGen != gen) {
      LOGLN("wifi: list changed during the apply, next poll");
    } else {
      WifiList &next = gWifiScratch;
      wifiPlanApply(gWifiList, nl, pass, on[0] ? on : nullptr, &next);
      Preferences p;
      bool saved = false;
      if (p.begin("wifi", false)) {
        saved = wifiStoreApplyCommit(p, gWifiList, next);
        if (saved) {
          gWifiList = next;
          wifiClearStale(&gWifiList);
        } else {
          wifiStoreLoad(p, &gWifiList);
        }
        p.end();
      }
      gWifiGen++;
      LOG("wifi: networks rev %lu %s (%u credentials)\n", static_cast<unsigned long>(nl.rev),
          saved ? "applied" : "NVS write FAILED", gWifiList.n);
      gNetConfirmPoll = saved;
      wifiZero(&next, sizeof(next));
    }
  }
  for (uint8_t i = 0; i < kWifiMaxItems; i++) {
    wifiZero(pass[i], sizeof(pass[i]));
  }
  wifiZero(&held, sizeof(held));
  wifiZero(&nl, sizeof(nl));
}

// ---------------------------------------------------------------- joining (loop)

inline void wifiNetRefreshCreds() {
  const uint32_t gen = gWifiGen;
  if (gen == gWifiJoinGen) {
    return;
  }
  JoinCred v[kWifiMaxCreds];
  uint8_t n = 0;
  uint32_t nrev = 0;
  {
    WifiLock l;
    n = gWifiList.n;
    nrev = gWifiList.nrev;
    for (uint8_t i = 0; i < n; i++) {
      const WifiCred &c = gWifiList.c[i];
      wifiCopyStr(v[i].id, sizeof(v[i].id), c.id);
      v[i].role = c.role;
      v[i].next = c.next;
      v[i].dropped = c.dropped;
      wifiCopyStr(v[i].ssid, sizeof(v[i].ssid), c.ssid);
    }
  }
  gWifiJoin.setCreds(v, n, nrev);
  gWifiJoinGen = gen;
  gWifiHaveCreds = n > 0;
}

// The switch joined `id`: kept credentials that waited for it may go.
inline void wifiNetJoined(const char *id) {
  WifiLock l;
  WifiList &next = gWifiScratch;
  if (wifiPlanJoined(gWifiList, id, &next)) {
    Preferences p;
    if (p.begin("wifi", false)) {
      if (wifiStoreCommit(p, gWifiList, next)) {
        gWifiList = next;
        wifiClearStale(&gWifiList);
      } else {
        wifiStoreLoad(p, &gWifiList);
      }
      p.end();
    }
    gWifiGen++;
    LOG("wifi: kept credentials erased after joining %s\n", id);
  }
  wifiZero(&next, sizeof(next));
}

inline void wifiNetLookup(const char *id, char *ssid, size_t ssidCap, uint8_t *role, bool *next) {
  WifiLock l;
  const int k = wifiFind(gWifiList, id);
  wifiCopyStr(ssid, ssidCap, k >= 0 ? gWifiList.c[k].ssid : "?");
  *role = k >= 0 ? gWifiList.c[k].role : WIFI_ROLE_NONE;
  *next = k >= 0 && gWifiList.c[k].next;
}

inline void wifiNetCollectScan(int16_t n) {
  JoinSeen seen[kWifiMaxSeen];  // ~1 KB of the loop's 24 KB stack
  uint8_t k = 0;
  for (int16_t i = 0; i < n && k < kWifiMaxSeen; i++) {
    const String s = WiFi.SSID(i);
    if (!s.length() || s.length() > kWifiSsidMax) {
      continue;  // a hidden network without its name: nothing to match
    }
    wifiCopyStr(seen[k].ssid, sizeof(seen[k].ssid), s.c_str());
    seen[k].rssi = static_cast<int8_t>(WiFi.RSSI(i));
    const uint8_t *b = WiFi.BSSID(i);
    if (b) {
      memcpy(seen[k].bssid, b, 6);
    } else {
      memset(seen[k].bssid, 0, 6);
    }
    seen[k].channel = static_cast<uint8_t>(WiFi.channel(i));
    k++;
  }
  gWifiJoin.onScan(seen, k);
  LOG("wifi: scan %d networks, %u named\n", static_cast<int>(n), k);
}

inline void wifiNetDoJoin(const JoinAction &a) {
  WifiCred c;
  bool found = false;
  {
    WifiLock l;
    const int k = wifiFind(gWifiList, a.id);
    if (k >= 0) {
      c = gWifiList.c[k];
      found = true;
    }
  }
  if (!found) {
    gWifiJoinGone = true;  // erased since the plan: counts as a failed join
    return;
  }
  // The access point's last two BSSID bytes, so the log shows rotation (TIN-1537 item 2).
  char ap[8] = "any";
  if (a.hasBssid) {
    snprintf(ap, sizeof(ap), "%02x:%02x", a.bssid[4], a.bssid[5]);
  }
  LOG("wifi: join %s role=%s%s%s rssi=%d ap=%s reason=%s\n", wifiLogSsid(c.ssid).s, wifiRoleName(c.role),
      c.next ? " next" : "", c.dropped ? " kept" : "", static_cast<int>(a.rssi), ap, a.reason ? a.reason : "");
  (void)ap;
  if (gWifiScanOurs) {
    esp_wifi_scan_stop();
    WiFi.scanDelete();
    gWifiScanOurs = false;
  }
  WiFi.disconnect(false, false);
  gWifiJoinGotIp = gStaGotIp;
  gWifiJoinDisc = gStaDisc;
  gWifiJoinAt = millis();
  gWifiJoinGone = false;
  // The power the access point's scanned signal asks for, one level more per failed join to it
  // (wifi_tx.h): a Round can be refused at full power (TIN-1972).
  const uint8_t txLevel = wifiTxJoinLevel(a.hasBssid ? a.rssi : 0, a.apFails);
  gWifiTxJoinFloor = a.apFails > 0 ? txLevel : 0;  // the connection starts at the level that got through
  LOG("wifi: join tx cap %d.%02d dBm\n", kWifiTxQdbm[txLevel] / 4, (kWifiTxQdbm[txLevel] % 4) * 25);
  wifiStaBegin(c.ssid, c.pass, a.hasBssid ? a.channel : 0, a.hasBssid ? a.bssid : nullptr, false,
               kWifiTxQdbm[txLevel]);  // wifi_listen.h
  wifiZero(&c, sizeof(c));
}

inline void wifiNetDoScan(const JoinAction &a) {
  if (!a.whileConnected) {
    WiFi.disconnect(false, false);  // a join attempt still running blocks the scan
  }
  WiFi.scanDelete();
  const int16_t r = WiFi.scanNetworks(true, true, false, a.whileConnected ? kWifiScanDwellMs : kWifiScanDwellIdleMs);
  gWifiScanOurs = r == WIFI_SCAN_RUNNING;
  LOG("wifi: scan (%s)%s\n", a.reason ? a.reason : "", gWifiScanOurs ? "" : " did not start");
  if (!gWifiScanOurs) {
    gWifiJoin.onScan(nullptr, 0);
  }
}

// Each loop pass. usbBusy: Improv has the radio. busy: an update or a console or Hue call in
// flight (no scan or move while connected then, except an urgent one). updating: an update over
// Wi-Fi or its confirmation (not even an urgent one).
inline void wifiNetTick(unsigned long now, bool usbBusy, bool busy, bool updating) {
  const bool urgent = gWifiCmdFailed.exchange(false);  // taken every pass: never an old one later
  if (usbBusy) {
    gWifiJoin.pause();
    gWifiScanOurs = false;
    return;
  }
  wifiNetRefreshCreds();
  if (gWifiStaForgotten) {
    return;
  }
  const bool irq = touchIrqPressed();
  const bool touch = gTouchDown;
  const bool edge = irq != gWifiLastIrq || touch != gWifiLastTouch;
  gWifiLastIrq = irq;
  gWifiLastTouch = touch;
  if (edge) {
    gWifiLastInputMs = now;
  }
  if (gWifiScanOurs) {
    const int16_t n = WiFi.scanComplete();
    if (n >= 0) {
      wifiNetCollectScan(n);
      WiFi.scanDelete();
      gWifiScanOurs = false;
    } else if (n == WIFI_SCAN_FAILED) {
      gWifiJoin.onScan(nullptr, 0);
      WiFi.scanDelete();
      gWifiScanOurs = false;
    }
  }

  JoinIn in;
  memset(&in, 0, sizeof(in));
  in.now = static_cast<uint32_t>(now);
  const wl_status_t st = WiFi.status();
  // Associated, and with the network the state machine expects (a join is credited only to its
  // own SSID). WiFi.SSID() builds a String: compared on every pass only while joining; otherwise
  // the last good answer is reused until the IP, the expected SSID or the status changes, or 5 s
  // pass (TIN-1537 item 8). A failed read is never cached.
  const char *want = gWifiJoin.expectSsid();
  static bool ssidOk = false;
  static uint32_t ssidGotIp = 0;
  static wl_status_t ssidSt = WL_IDLE_STATUS;
  static char ssidWant[kWifiSsidMax + 1] = "";
  static unsigned long ssidAt = 0;
  bool match = false;
  if (st == WL_CONNECTED && want) {
    const uint32_t gotIp = gStaGotIp.load();
    const bool reuse = !gWifiJoin.joining() && ssidOk && ssidGotIp == gotIp && ssidSt == st &&
                       strcmp(ssidWant, want) == 0 && now - ssidAt < 5000;
    if (reuse) {
      match = true;
    } else {
      match = WiFi.SSID() == want;
      ssidOk = match;
      ssidGotIp = gotIp;
      ssidSt = st;
      wifiCopyStr(ssidWant, sizeof(ssidWant), want);
      ssidAt = now;
    }
  } else {
    ssidOk = false;
  }
  const bool staUp = st == WL_CONNECTED && (!want || match);
  if (gWifiJoin.joining()) {
    in.connected = staUp && gStaGotIp.load() != gWifiJoinGotIp;
    in.joinFailed = gWifiJoinGone || (gStaDisc.load() != gWifiJoinDisc && now - gWifiJoinAt >= kWifiJoinFailMinMs &&
                                      (st == WL_NO_SSID_AVAIL || st == WL_CONNECT_FAILED));
  } else {
    in.connected = staUp;
  }
  if (staUp) {
    in.rssi = static_cast<int8_t>(WiFi.RSSI());
    WiFi.BSSID(in.bssid);
    in.channel = static_cast<uint8_t>(WiFi.channel());
    // The same reading for the time on each access point: every pass, about one a second while the
    // switch sleeps in the dark. The time since the last pass counts at the signal known then.
    wifiApNoteSample(in.bssid, in.rssi);
  }
  in.lastInputMs = static_cast<uint32_t>(gWifiLastInputMs);
  in.inputEdge = edge;
  in.busy = busy;
  in.urgent = urgent;
  in.updating = updating || gWifiOtaWaiting;
  in.otaPending = gWifiOtaWaiting;

  const JoinAction a = gWifiJoin.tick(in);
  switch (a.kind) {
    case JOIN_SCAN:
      wifiNetDoScan(a);
      break;
    case JOIN_SCAN_STOP:
      if (gWifiScanOurs) {
        esp_wifi_scan_stop();
        WiFi.scanDelete();
        gWifiScanOurs = false;
        LOGLN("wifi: scan stopped");
      }
      break;
    case JOIN_CONNECT:
      wifiNetDoJoin(a);
      break;
    case JOIN_RESTART_DRIVER:
      LOG("wifi: driver restart (%s)\n", a.reason);
      gWifiScanOurs = false;
      WiFi.disconnect(true, false);
      WiFi.mode(WIFI_OFF);
      WiFi.mode(WIFI_STA);
      powerWifiPsNone();  // power.h: full radio; the loop lowers it on battery
      WiFi.setAutoReconnect(false);
      break;
    case JOIN_RESTART_CHIP:
      LOG("wifi: chip restart (%s)\n", a.reason);
      gWifiRtcMarker = kWifiRtcMagic;
      delay(50);
      ESP.restart();
      break;
    default:
      break;
  }

  char id[kWifiIdMax + 1];
  if (gWifiJoin.takeJoined(id, sizeof(id))) {
    char ssid[kWifiSsidMax + 1];
    uint8_t role = WIFI_ROLE_NONE;
    bool nx = false;
    wifiNetLookup(id, ssid, sizeof(ssid), &role, &nx);
    LOG("wifi: on %s (%s%s, %s) rssi=%d\n", wifiLogSsid(ssid).s, wifiRoleName(role), nx ? " next" : "", id,
        static_cast<int>(WiFi.RSSI()));
    wifiNetJoined(id);
  }
  if (gWifiJoin.takeFailed(id, sizeof(id))) {
    char ssid[kWifiSsidMax + 1];
    uint8_t role = WIFI_ROLE_NONE;
    bool nx = false;
    wifiNetLookup(id, ssid, sizeof(ssid), &role, &nx);
    LOG("wifi: join failed %s (%s, %s)\n", wifiLogSsid(ssid).s, wifiRoleName(role), id);
  }
  const char *on = gWifiJoin.connectedId();
  const char *hold = gWifiJoin.heldId();
  portENTER_CRITICAL(&gWifiIdMux);
  if (strcmp(gWifiOnIdPub, on) != 0) {
    wifiCopyStr(gWifiOnIdPub, sizeof(gWifiOnIdPub), on);
  }
  if (strcmp(gWifiHoldIdPub, hold) != 0) {
    wifiCopyStr(gWifiHoldIdPub, sizeof(gWifiHoldIdPub), hold);
  }
  portEXIT_CRITICAL(&gWifiIdMux);
}
