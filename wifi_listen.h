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
// YieldTlsClient::arm in tls_yield.h), and for kWifiIoHoldMs after a request starts the loop does
// not set MAX_MODEM; by then it sees the work as busy. One lock orders the two.
//
// An access point may refuse a listen interval it finds too large (hostapd's max_listen_interval).
// While joins fail, the join cycle's attempts alternate in blocks of kWifiListenBlock between 10 and
// the driver's default; Improv's attempts (one network) alternate one by one (wifiListenAsk). An
// association made with the default keeps MIN_MODEM when dark, as in 0.14.0. A join that works
// resets the counts.

#include <WiFi.h>
#include <esp_wifi.h>
#include <mbedtls/platform_util.h>
#include <mutex>
#include "log.h"
#include "wifi_tx.h"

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
// The last join set the longer beacon timeout (wifiStaBegin); MAX_MODEM needs it. Loop task.
inline bool gWifiListenTimeoutSet = false;
// The transmit power cap in the driver, units of 0.25 dBm (TIN-1972, wifi_tx.h); -1 when unknown
// (a set failed), so the next tick sets it again. Loop task.
inline int8_t gWifiTxApplied = -1;
// The tick since the last join applied the level (wifi_net.h); a join clears it. Loop task.
inline bool gWifiTxTicked = false;
// Debug readout (ui.h): the transmit power floor and battery ceiling levels. Loop task.
inline uint8_t gWifiTxDbgFloor = 0;
inline uint8_t gWifiTxDbgCeiling = kWifiTxFull;

// Sets the driver's transmit power cap. Loop task.
inline void wifiTxSetDriver(int8_t qdbm) {
  const esp_err_t err = esp_wifi_set_max_tx_power(qdbm);
  if (err == ESP_OK) {
    gWifiTxApplied = qdbm;
  } else {
    gWifiTxApplied = -1;
    LOG("wifi: tx cap %d not set (%s)\n", qdbm, esp_err_to_name(err));
  }
}

// Joins since the last Wi-Fi up edge (wifiStaBegin; loop task): the join cycle's, and Improv's.
inline uint32_t gWifiListenJoins = 0;
inline uint32_t gWifiListenImprov = 0;
// A block is at least as long as the join cycle's plan (kWifiMaxCreds, 7; static_assert in
// wifi_net.h), so every candidate is tried both ways within two blocks, whatever the plan's size.
static const uint32_t kWifiListenBlock = 8;

// The power save while the screen is dark on battery. busy: a console call or Hue work is in
// flight or queued.
inline wifi_ps_type_t wifiDarkPs(bool busy) {
#if WIFI_LISTEN_INTERVAL
  return (busy || gWifiListenUp != WIFI_LISTEN_INTERVAL || !gWifiListenTimeoutSet) ? WIFI_PS_MIN_MODEM
                                                                                     : WIFI_PS_MAX_MODEM;
#else
  (void)busy;
  return WIFI_PS_MIN_MODEM;
#endif
}

// The power save and the requests, ordered by gWifiPsMux (power.h's powerWifiPsSet on the loop,
// wifiPsForIo on the Hue, console and OTA tasks). Under the lock: MAX_MODEM is set now; a request
// lifted it (the loop sets its choice again); when the last request started.
inline std::mutex gWifiPsMux;
inline bool gWifiPsMax = false;
inline bool gWifiPsLifted = false;
inline bool gWifiIoSeen = false;
inline uint32_t gWifiIoAtMs = 0;
static const uint32_t kWifiIoHoldMs = 3000;

// Any task, before a network request: under MAX_MODEM, lift the radio to MIN_MODEM now.
inline void wifiPsForIo() {
  std::lock_guard<std::mutex> lock(gWifiPsMux);
  gWifiIoSeen = true;
  gWifiIoAtMs = millis();
  if (gWifiPsMax) {
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    gWifiPsMax = false;
    gWifiPsLifted = true;
  }
}

// Under gWifiPsMux: no MAX_MODEM within kWifiIoHoldMs of a request's start.
inline wifi_ps_type_t wifiPsAfterIo(wifi_ps_type_t ps, uint32_t nowMs) {
  if (ps == WIFI_PS_MAX_MODEM && gWifiIoSeen && (nowMs - gWifiIoAtMs) < kWifiIoHoldMs) {
    return WIFI_PS_MIN_MODEM;
  }
  return ps;
}

// The interval the next join asks for: WIFI_LISTEN_INTERVAL, or 0 (the driver's default) in every
// second block of the join cycle's attempts, and on every second Improv attempt.
inline uint8_t wifiListenAsk(bool improv) {
  const uint32_t k = improv ? gWifiListenImprov++ : gWifiListenJoins++;
  const uint32_t step = improv ? k : k / kWifiListenBlock;
  return (step % 2) ? 0 : WIFI_LISTEN_INTERVAL;
}

// Loop task: Setup forgot the networks; the next joins start with 10 again.
inline void wifiListenReset() {
  gWifiListenJoins = 0;
  gWifiListenImprov = 0;
}

// Loop task, at each Wi-Fi up edge.
inline void wifiListenOnUp() {
  wifiListenReset();
  wifi_config_t conf;
  gWifiListenUp = esp_wifi_get_config(WIFI_IF_STA, &conf) == ESP_OK ? conf.sta.listen_interval : -1;
  mbedtls_platform_zeroize(&conf, sizeof(conf));  // it held the password
  LOG("wifi: listen interval %d (this build asks for %d)\n", gWifiListenUp, WIFI_LISTEN_INTERVAL);
}

// Every join of the firmware (the join cycle and Improv) goes through here. Auto-reconnect is off
// (wifi_net.h), so no other join starts.
// improv: an Improv join (Setup over USB), not the join cycle's.
// txQdbm: the transmit power cap for the join (wifi_tx.h, wifiTxJoinLevel); full when unknown.
inline void wifiStaBegin(const char *ssid, const char *pass, int32_t channel = 0, const uint8_t *bssid = nullptr,
                         bool improv = false, int8_t txQdbm = kWifiTxQdbm[kWifiTxFull]) {
#if WIFI_LISTEN_INTERVAL
  // The core's WiFi.begin() returns the station's last status, which can still say a past join
  // failed: use its two steps and their results. connect = false: the core sets the config without
  // connecting, so the listen interval goes into the association request.
  if (!WiFi.STA.begin() || !WiFi.STA.connect(ssid, pass, channel, bssid, false)) {
    LOG("wifi: join not started\n");  // the core logged why; the join cycle times out and tries again
    return;
  }
  const uint8_t ask = wifiListenAsk(improv);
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
  const bool longer = ask && err == ESP_OK;
  err = esp_wifi_set_inactive_time(WIFI_IF_STA, longer ? 6 + ask : 6);
  gWifiListenTimeoutSet = longer && err == ESP_OK;
  if (err != ESP_OK) {
    LOG("wifi: beacon timeout not set (%s)\n", esp_err_to_name(err));
  }
  wifiTxSetDriver(txQdbm);  // the join's power (wifi_tx.h); the cap follows once up
  gWifiTxTicked = false;
  err = esp_wifi_connect();
  if (err != ESP_OK) {
    LOG("wifi: connect failed (%s)\n", esp_err_to_name(err));  // the join cycle times out and tries again
  }
#else
  (void)improv;
  WiFi.begin(ssid, pass, channel, bssid);
  wifiTxSetDriver(txQdbm);  // the join's power (wifi_tx.h); the cap follows once up
  gWifiTxTicked = false;
#endif
}
