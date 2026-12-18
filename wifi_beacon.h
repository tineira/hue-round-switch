#pragma once

// Debug readout (TIN-1798, SERIAL_DEBUG and POWER_PM builds): the access point's beacon interval
// and DTIM period, read from one of its own beacons. The IDF does not report them to a station
// (wifi_event_sta_connected_t and wifi_ap_record_t have neither), so after each association the
// firmware listens in promiscuous mode, management frames only, for at most kBeaconSniffMs while
// the screen is lit (power save off, so no beacon is skipped) and parses the first beacon whose
// BSSID is the access point's: the beacon interval is the 2 bytes after the timestamp, the DTIM
// period the 4th byte of the TIM element (id 5). Shown on Ready as " d<DTIM>" (and " b<TU>" if
// the interval is not 100 TU); logged as "wifi: beacon ...". Product builds have none of it.

#include <WiFi.h>
#include <esp_wifi.h>
#include <string.h>
#include "log.h"
#include "power_policy.h"

#if SERIAL_DEBUG && defined(POWER_PM) && POWER_PM
static const unsigned long kBeaconSniffMs = 3000;
static const uint8_t kBeaconSniffTries = 3;  // per association

inline uint8_t gBeaconBssid[6];
inline volatile bool gBeaconFound = false;
inline volatile uint16_t gBeaconTu = 0;
inline volatile uint8_t gBeaconDtim = 0;
inline bool gBeaconSniffing = false;
inline bool gBeaconDone = false;  // read for this association, or out of tries
inline uint8_t gBeaconTries = 0;
inline unsigned long gBeaconStartMs = 0;

// Wi-Fi task: counters only.
static void beaconRx(void *buf, wifi_promiscuous_pkt_type_t type) {
  if (type != WIFI_PKT_MGMT || gBeaconFound) {
    return;
  }
  const wifi_promiscuous_pkt_t *pkt = static_cast<const wifi_promiscuous_pkt_t *>(buf);
  const uint8_t *f = pkt->payload;
  const int len = static_cast<int>(pkt->rx_ctrl.sig_len) - 4;  // without the FCS
  // Header 24 bytes (frame control 0x80 = beacon; BSSID at 16), timestamp 8, interval 2, capability 2.
  if (len < 36 || f[0] != 0x80 || memcmp(f + 16, gBeaconBssid, 6) != 0) {
    return;
  }
  const uint16_t tu = static_cast<uint16_t>(f[32] | (f[33] << 8));
  for (int i = 36; i + 2 <= len;) {
    const uint8_t id = f[i];
    const uint8_t n = f[i + 1];
    if (i + 2 + n > len) {
      return;
    }
    if (id == 5 && n >= 2) {  // TIM: DTIM count, DTIM period, ...
      gBeaconTu = tu;
      gBeaconDtim = f[i + 3];
      gBeaconFound = true;
      return;
    }
    i += 2 + n;
  }
}

inline void beaconSniffStop() {
  if (gBeaconSniffing) {
    esp_wifi_set_promiscuous(false);
    gBeaconSniffing = false;
  }
}

// From the loop at the Wi-Fi up edge: read the new access point's beacon again.
inline void beaconReset() {
  beaconSniffStop();
  gBeaconDone = false;
  gBeaconTries = 0;
}

// Each loop pass. ok: associated, screen lit (power save off), and nothing else uses the radio
// (no join, scan, Improv or update).
inline void beaconTick(unsigned long now, bool ok) {
  if (gBeaconSniffing) {
    if (gBeaconFound) {
      beaconSniffStop();
      gBeaconDone = true;
      gPowerDbgDtim = gBeaconDtim;
      gPowerDbgBeaconTu = gBeaconTu;
      LOG("wifi: beacon %u TU, DTIM %u\n", static_cast<unsigned>(gBeaconTu), static_cast<unsigned>(gBeaconDtim));
    } else if (!ok || now - gBeaconStartMs >= kBeaconSniffMs) {
      beaconSniffStop();
      if (++gBeaconTries >= kBeaconSniffTries) {
        gBeaconDone = true;
        LOGLN("wifi: no beacon read");
      }
    }
    return;
  }
  if (!ok || gBeaconDone) {
    return;
  }
  wifi_ap_record_t ap;
  if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) {
    return;
  }
  memcpy(gBeaconBssid, ap.bssid, 6);
  gBeaconFound = false;
  wifi_promiscuous_filter_t filter = {};
  filter.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT;
  esp_wifi_set_promiscuous_filter(&filter);
  esp_wifi_set_promiscuous_rx_cb(beaconRx);
  if (esp_wifi_set_promiscuous(true) != ESP_OK) {
    gBeaconDone = true;
    LOGLN("wifi: promiscuous mode refused, no beacon read");
    return;
  }
  gBeaconSniffing = true;
  gBeaconStartMs = now;
}
#else
inline void beaconReset() {}
inline void beaconTick(unsigned long, bool) {}
#endif
