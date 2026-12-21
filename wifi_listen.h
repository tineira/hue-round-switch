#pragma once

// Wi-Fi listen interval while dark on battery (TIN-1798).
//
// WIFI_LISTEN_INTERVAL N (1-10, default 10): each join asks the access point for a listen interval
// of N beacon intervals (wifi_sta_config_t.listen_interval, set before esp_wifi_connect, so the
// association request carries it), and the dark power save is MAX_MODEM: the station wakes every
// N beacons instead of every DTIM beacon (IDF esp_wifi_types_generic.h:383-384). Unicast frames
// wait in the access point until the next wake; broadcast frames sent at a DTIM the station sleeps
// through are lost (IDF wifi.rst). The station's beacon timeout (6 s by default, esp_wifi.h) grows
// by N seconds, so a few missed wakes about 1 s apart do not end the association.
// WIFI_LISTEN_INTERVAL 0: every join is WiFi.begin() and the dark power save is MIN_MODEM, as in
// 0.14.0.
//
// While a console call or Hue work is in flight the power save is MIN_MODEM (the DTIM pace), so a
// TLS exchange does not wait up to N beacons per round trip: at the N-beacon pace a Hue snapshot
// kept the Hue task reading past the task watchdog (TIN-1798 bench, 2026-12-19).

#include <WiFi.h>
#include <esp_wifi.h>
#include <string.h>
#include "log.h"

#ifndef WIFI_LISTEN_INTERVAL
#define WIFI_LISTEN_INTERVAL 10
#endif
#if WIFI_LISTEN_INTERVAL < 0 || WIFI_LISTEN_INTERVAL > 10
#error "WIFI_LISTEN_INTERVAL is 0 (off) or 1-10 beacon intervals"
#endif

// The power save while the screen is dark on battery. busy: a console call or Hue work is in
// flight or queued.
inline wifi_ps_type_t wifiDarkPs(bool busy) {
#if WIFI_LISTEN_INTERVAL
  return busy ? WIFI_PS_MIN_MODEM : WIFI_PS_MAX_MODEM;
#else
  (void)busy;
  return WIFI_PS_MIN_MODEM;
#endif
}

// Debug readout: the listen interval the driver holds for the station, read at each Wi-Fi up
// edge; -1 before the first read or if the read fails.
inline int gWifiListenReadback = -1;
inline void wifiListenRead() {
  wifi_config_t conf;
  if (esp_wifi_get_config(WIFI_IF_STA, &conf) == ESP_OK) {
    gWifiListenReadback = conf.sta.listen_interval;
  } else {
    gWifiListenReadback = -1;
  }
  memset(&conf, 0, sizeof(conf));  // it held the password
  LOG("wifi: listen interval %d (asked %d)\n", gWifiListenReadback, WIFI_LISTEN_INTERVAL);
}

// Every join of the firmware (the join cycle and Improv) goes through here.
inline void wifiStaBegin(const char *ssid, const char *pass, int32_t channel = 0, const uint8_t *bssid = nullptr) {
#if WIFI_LISTEN_INTERVAL
  // connect = false: the core sets the config and starts the station without connecting, so the
  // listen interval goes into the association request.
  // It returns the station's status on success (WL_IDLE_STATUS is 0), WL_CONNECT_FAILED on failure.
  if (WiFi.begin(ssid, pass, channel, bssid, false) == WL_CONNECT_FAILED) {
    return;  // the core logged why; the join cycle times out and tries again
  }
  wifi_config_t conf;
  if (esp_wifi_get_config(WIFI_IF_STA, &conf) == ESP_OK) {
    conf.sta.listen_interval = WIFI_LISTEN_INTERVAL;
    esp_wifi_set_config(WIFI_IF_STA, &conf);  // RAM only (the core keeps persistent off)
  }
  memset(&conf, 0, sizeof(conf));  // it held the password
  esp_wifi_set_inactive_time(WIFI_IF_STA, 6 + WIFI_LISTEN_INTERVAL);
  esp_wifi_connect();
#else
  WiFi.begin(ssid, pass, channel, bssid);
#endif
}
