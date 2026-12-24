#pragma once
// TLS client for every HTTPS request the switch makes (Hue Bridge, console, OTA).
#include <Arduino.h>
#include <NetworkClientSecure.h>
#include "tls_mem.h"
#include "wifi_listen.h"

// A TLS client that gives the CPU away for a tick each time it polls and finds no data. The core's
// Stream::timedRead (HTTPClient reads a body through it) spins on available() without yielding, so
// a Bridge that stalls mid-response kept the hueJob task (core 0, above idle) busy past the 8 s
// task watchdog (crumb.h) and reset the switch (TIN-1798 bench, 2026-12-19). With the yield the idle task
// runs and the wait costs no CPU. The console and OTA requests (consoleJob, also core 0) use it too.
// The yield alone let a stalled body wait for ever: HTTPClient has no deadline on a known-length
// body while the socket stays open, so hueJob held its locks, ignored taps and kept the switch
// awake (fix check 3, Astra). arm() starts a request: once it has seen no data for stallMs, the
// client closes the socket, the read ends, and stalled() tells the caller to drop the result.
class YieldTlsClient : public NetworkClientSecure {
public:
  // The core's default is 120 s, all of it with the worker's locks held (fix check 4, Mythos).
  YieldTlsClient() {
    setHandshakeTimeout(15);
  }
  void arm(uint32_t stallMs) {
    wifiPsForIo();  // a request never waits on the dark Wi-Fi pace (wifi_listen.h)
    stallMs_ = stallMs;
    started_ = false;  // the clock starts at the first poll, before connecting: it covers the handshake too
    stalled_ = false;
  }
  void disarm() {
    stallMs_ = 0;
  }
  bool stalled() const {
    return stalled_;
  }
  int available() override {
    const int n = NetworkClientSecure::available();
    if (stallMs_ && !started_) {
      started_ = true;
      lastDataMs_ = millis();
    }
    if (n > 0) {
      lastDataMs_ = millis();
      return n;
    }
    if (stallMs_ && millis() - lastDataMs_ >= stallMs_) {
      stalled_ = true;
      stallMs_ = 0;
      stop();
      return 0;
    }
    vTaskDelay(1);
    return n;
  }

private:
  uint32_t stallMs_ = 0;
  uint32_t lastDataMs_ = 0;
  bool started_ = false;
  bool stalled_ = false;
};

