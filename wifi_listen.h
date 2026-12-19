#pragma once

// Experiment (TIN-1798): Wi-Fi listen interval. Off by default (WIFI_LISTEN_INTERVAL 0): every
// join is WiFi.begin() as before, and the dark power save is MIN_MODEM (the station wakes for
// every DTIM beacon).
//
// WIFI_LISTEN_INTERVAL N (1-10): each join asks the access point for a listen interval of N beacon
// intervals (wifi_sta_config_t.listen_interval, set before esp_wifi_connect, so the association
// request carries it), and the dark power save is MAX_MODEM (the station wakes every N beacons,
// IDF esp_wifi_types_generic.h:384). Broadcast frames sent at a DTIM the station sleeps through
// are lost (IDF wifi.rst:2144); unicast frames wait in the access point until the next wake.
// The station's beacon timeout (6 s by default, esp_wifi.h:1381) grows by N seconds, so a few
// missed wakes at N = 10 (about 1 s apart) do not end the association.

#include <WiFi.h>
#include <esp_wifi.h>

#ifndef WIFI_LISTEN_INTERVAL
#define WIFI_LISTEN_INTERVAL 0
#endif
#if WIFI_LISTEN_INTERVAL < 0 || WIFI_LISTEN_INTERVAL > 10
#error "WIFI_LISTEN_INTERVAL is 0 (off) or 1-10 beacon intervals"
#endif

// The power save while the screen is dark on battery. call: a console call or Hue work (a job, a
// snapshot, a link retry) is in flight; with a listen interval it waits for the DTIM pace instead,
// so a TLS exchange does not stall up to N beacons per round trip. Hue work counts too: a snapshot
// read at the N-beacon pace kept the Hue task polling the socket past the 5 s task watchdog
// (TIN-1798 bench, 2026-12-19).
inline wifi_ps_type_t wifiDarkPs(bool call) {
#if WIFI_LISTEN_INTERVAL
  return call ? WIFI_PS_MIN_MODEM : WIFI_PS_MAX_MODEM;
#else
  (void)call;
  return WIFI_PS_MIN_MODEM;
#endif
}

// The listen interval the driver holds for the station, read back at each Wi-Fi up edge (debug
// readout, TIN-1798); -1 before the first read or if the read fails.
inline int gWifiListenReadback = -1;
inline void wifiListenRead() {
  wifi_config_t conf;
  if (esp_wifi_get_config(WIFI_IF_STA, &conf) == ESP_OK) {
    gWifiListenReadback = conf.sta.listen_interval;
    memset(&conf, 0, sizeof(conf));
  } else {
    gWifiListenReadback = -1;
  }
}

// Every join of the firmware (the join cycle and Improv) goes through here.
inline void wifiStaBegin(const char *ssid, const char *pass, int32_t channel = 0, const uint8_t *bssid = nullptr) {
#if WIFI_LISTEN_INTERVAL
  if (!WiFi.begin(ssid, pass, channel, bssid, false)) {
    return;  // the core logged why; the join cycle times out and tries again
  }
  wifi_config_t conf;
  if (esp_wifi_get_config(WIFI_IF_STA, &conf) == ESP_OK) {
    conf.sta.listen_interval = WIFI_LISTEN_INTERVAL;
    esp_wifi_set_config(WIFI_IF_STA, &conf);  // RAM only (persistent off)
    memset(&conf, 0, sizeof(conf));
  }
  esp_wifi_set_inactive_time(WIFI_IF_STA, 6 + WIFI_LISTEN_INTERVAL);
  esp_wifi_connect();
#else
  WiFi.begin(ssid, pass, channel, bssid);
#endif
}
