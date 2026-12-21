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
// kept the Hue task reading past the task watchdog (TIN-1798 bench, 2026-12-19). The loop sees that
// work only on its next pass, so each request also lifts MAX_MODEM itself (wifiPsForIo, from
// YieldTlsClient::arm in tls_yield.h); the loop then sets its own choice again.
//
// An access point may refuse a listen interval it finds too large (hostapd's max_listen_interval).
// While joins fail, every second attempt from the third on asks for the driver's default instead
// (wifiListenAsk); an association made that way keeps MIN_MODEM when dark, as in 0.14.0. A join
// that works resets the count.

#include <WiFi.h>
#include <esp_wifi.h>
#include <mbedtls/platform_util.h>
#include <atomic>
#include "log.h"

#ifndef WIFI_LISTEN_INTERVAL
#define WIFI_LISTEN_INTERVAL 10
#endif
#if WIFI_LISTEN_INTERVAL < 0 || WIFI_LISTEN_INTERVAL > 10
#error "WIFI_LISTEN_INTERVAL is 0 (off) or 1-10 beacon intervals"
#endif

// The listen interval of the current association, read from the driver at the Wi-Fi up edge
// (wifiListenOnUp): what this switch asked for, which the access point accepted by associating.
// 0: the driver's default. -1: not up yet. Loop task.
inline int gWifiListenUp = -1;
// Joins since the last Wi-Fi up edge (wifiStaBegin; loop task: the join cycle and Improv).
inline uint8_t gWifiListenJoins = 0;

// The power save while the screen is dark on battery. busy: a console call or Hue work is in
// flight or queued.
inline wifi_ps_type_t wifiDarkPs(bool busy) {
#if WIFI_LISTEN_INTERVAL
  return (busy || gWifiListenUp != WIFI_LISTEN_INTERVAL) ? WIFI_PS_MIN_MODEM : WIFI_PS_MAX_MODEM;
#else
  (void)busy;
  return WIFI_PS_MIN_MODEM;
#endif
}

// MAX_MODEM is set now (power.h's powerWifiPsSet keeps it); a request lifted it (wifiPsForIo).
inline std::atomic<bool> gWifiPsMax{false};
inline std::atomic<bool> gWifiPsLifted{false};

// Any task, before a network request: under MAX_MODEM, lift the radio to MIN_MODEM now. The loop
// applies its own choice again on its next pass (powerWifiPsSet sees gWifiPsLifted).
inline void wifiPsForIo() {
  if (gWifiPsMax.exchange(false)) {
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    gWifiPsLifted = true;
  }
}

// The interval the next join asks for: WIFI_LISTEN_INTERVAL, or 0 (the driver's default) on every
// second attempt from the third on while joins fail.
inline uint8_t wifiListenAsk() {
  const uint8_t k = gWifiListenJoins;
  if (gWifiListenJoins < 255) {
    gWifiListenJoins++;
  }
  return (k >= 2 && (k % 2) == 0) ? 0 : WIFI_LISTEN_INTERVAL;
}

// Loop task, at each Wi-Fi up edge.
inline void wifiListenOnUp() {
  gWifiListenJoins = 0;
  wifi_config_t conf;
  gWifiListenUp = esp_wifi_get_config(WIFI_IF_STA, &conf) == ESP_OK ? conf.sta.listen_interval : -1;
  mbedtls_platform_zeroize(&conf, sizeof(conf));  // it held the password
  LOG("wifi: listen interval %d (this build asks for %d)\n", gWifiListenUp, WIFI_LISTEN_INTERVAL);
}

// Every join of the firmware (the join cycle and Improv) goes through here. Auto-reconnect is off
// (wifi_net.h), so no other join starts.
inline void wifiStaBegin(const char *ssid, const char *pass, int32_t channel = 0, const uint8_t *bssid = nullptr) {
#if WIFI_LISTEN_INTERVAL
  // The core's WiFi.begin() returns the station's last status, which can still say a past join
  // failed: use its two steps and their results. connect = false: the core sets the config without
  // connecting, so the listen interval goes into the association request.
  if (!WiFi.STA.begin() || !WiFi.STA.connect(ssid, pass, channel, bssid, false)) {
    LOG("wifi: join not started\n");  // the core logged why; the join cycle times out and tries again
    return;
  }
  const uint8_t ask = wifiListenAsk();
  esp_err_t err = ESP_OK;
  if (ask) {
    wifi_config_t conf;
    err = esp_wifi_get_config(WIFI_IF_STA, &conf);
    if (err == ESP_OK) {
      conf.sta.listen_interval = ask;
      err = esp_wifi_set_config(WIFI_IF_STA, &conf);  // RAM only (the core keeps persistent off)
    }
    mbedtls_platform_zeroize(&conf, sizeof(conf));  // it held the password
    if (err != ESP_OK) {
      LOG("wifi: listen interval not set (%s)\n", esp_err_to_name(err));
    }
  }
  // The beacon timeout: 6 s (the driver's default), plus the interval when it is set.
  esp_wifi_set_inactive_time(WIFI_IF_STA, (ask && err == ESP_OK) ? 6 + ask : 6);
  err = esp_wifi_connect();
  if (err != ESP_OK) {
    LOG("wifi: connect failed (%s)\n", esp_err_to_name(err));  // the join cycle times out and tries again
  }
#else
  WiFi.begin(ssid, pass, channel, bssid);
#endif
}
