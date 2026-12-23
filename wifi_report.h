#pragma once
// The Wi-Fi report each config poll carries: signal, drops since start, the last drop's reason
// and up time (console docs/device-api.md, "Wi-Fi report"; contract tineira/hue-switch-console#121).
// The Wi-Fi event handler (wifi_net.h) writes the counters; the console task reads them. Each is
// one 32-bit word, so no lock. The writer stores the reason before the count and the poll reads the
// count before the reason, so a poll never sends a new count with an old reason (at worst a new
// reason with the old count, until the next poll). Plain C++: the host tests include it.

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

inline volatile bool gWifiReportLinked = false;
inline volatile uint32_t gWifiReportDrops = 0;
inline volatile int32_t gWifiReportReason = -1;  // -1: no drop since start
// Debug readouts (0.18.1): working links the switch left on purpose (moves, list changes), and
// the reason of the last disconnect of any kind (failed joins included), -1 before the first.
inline volatile uint32_t gWifiReportLeaves = 0;
inline volatile int32_t gWifiReportLastReason = -1;

// The console stores counts up to 2 000 000 000.
constexpr uint32_t kWifiReportMax = 2000000000u;

// ESP-IDF's WIFI_REASON_ASSOC_LEAVE: the station left on purpose (WiFi.disconnect).
constexpr uint8_t kWifiReasonAssocLeave = 8;

// Got an IP: the switch is on a network.
inline void wifiReportOnGotIp() { gWifiReportLinked = true; }

// A disconnect with ESP-IDF `reason`. It is a drop only when it ends a working link and the switch
// did not leave on purpose (reason 8: a move to another network, a list change, Setup, power off).
// A failed join attempt (no IP yet) is never a drop, so the first join and retries while offline
// don't count. An access point that sends reason 8 itself is not counted either, which the report
// accepts. Returns whether it counted a drop.
inline bool wifiReportOnDisconnected(uint8_t reason) {
  const bool wasLinked = gWifiReportLinked;
  gWifiReportLinked = false;
  gWifiReportLastReason = reason;
  if (wasLinked && reason == kWifiReasonAssocLeave) {
    gWifiReportLeaves = gWifiReportLeaves + 1;
  }
  if (!wasLinked || reason == kWifiReasonAssocLeave) {
    return false;
  }
  gWifiReportReason = reason;
  if (gWifiReportDrops < kWifiReportMax) {
    gWifiReportDrops = gWifiReportDrops + 1;
  }
  return true;
}

// The report's query parameters, `&rssi=…&wifi_drops=…[&wifi_reason=…]&uptime=…`, into `out`.
// `rssi` is sent only while joined and in the console's range (-127 to -1; the driver reads 0 off
// a link). Returns false if `out` is too small, with `out` empty.
inline bool wifiReportQuery(char *out, size_t size, bool joined, int rssi, uint32_t drops, int32_t reason,
                            uint64_t uptimeMin) {
  if (!out || size == 0) {
    return false;
  }
  out[0] = '\0';
  size_t len = 0;
  auto add = [&](const char *fmt, long long value) {
    if (len >= size) {
      return;
    }
    const int n = snprintf(out + len, size - len, fmt, value);
    len = n < 0 ? size : len + static_cast<size_t>(n);
  };
  if (joined && rssi < 0 && rssi >= -127) {
    add("&rssi=%lld", rssi);
  }
  add("&wifi_drops=%lld", drops > kWifiReportMax ? kWifiReportMax : drops);
  if (reason >= 0 && reason <= 255) {
    add("&wifi_reason=%lld", reason);
  }
  add("&uptime=%lld", static_cast<long long>(uptimeMin > kWifiReportMax ? kWifiReportMax : uptimeMin));
  if (len >= size) {
    out[0] = '\0';
    return false;
  }
  return true;
}
