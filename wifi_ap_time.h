#pragma once
// Time on each access point since the start (contract tineira/hue-switch-console#124; console
// docs/device-api.md): the poll's `boot`, `ap`, `aps` and `no_wifi`.
//
// - The clock is the caller's: microseconds since the start in 64 bits (esp_timer_get_time, which
//   keeps time across light sleep), so the 49-day wrap of millis() does not matter.
// - Nothing here needs a timer. Each call credits the whole seconds that passed since the last call
//   to where the switch was (an access point at its last known signal, or no Wi-Fi), so a loop that
//   slept for a second or a minute loses nothing. Fractions of a second carry over: every second
//   since the start is counted once, in one place.
// - Seconds on a link before its first signal reading wait for that reading (`waiting`). They are in
//   no total until then; the loop reads the signal within a pass of the join.
// - Only the last three bytes of a BSSID are ever stored.
// - More than kWifiApMax access points: the one with the least time makes room, and its time goes to
//   `other`. If the switch returns to it, it starts again from zero.
//
// Plain C++ with no locks: the host tests include it. wifi_net.h owns the one instance and its lock.

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

constexpr uint8_t kWifiApMax = 6;

struct WifiApTotal {
  uint8_t id[3];     // the last three bytes of the BSSID
  uint32_t seconds;  // never 0 in the table
  uint64_t sum;      // of the signal's absolute value (dBm) over those seconds
};

struct WifiApTime {
  uint32_t boot = 0;  // the random number the totals belong to (here, so one copy has both)
  WifiApTotal ap[kWifiApMax] = {};
  uint8_t n = 0;
  uint32_t otherSeconds = 0;
  uint64_t otherSum = 0;
  uint32_t noWifi = 0;
  uint32_t creditedTo = 0;  // whole seconds since the start already counted
  bool joined = false;      // on a network, with an IP
  bool curKnown = false;
  uint8_t cur[3] = {};   // the access point of this association (kept while not joined)
  uint8_t signal = 0;    // the last known signal's absolute value, 0: none yet on this link
  uint32_t waiting = 0;  // seconds on this link before its first reading
};

// 1 to 127 for a reading in the driver's range, 0 for none (the driver reads 0 off a link).
inline uint8_t wifiApSignal(int rssi) { return rssi < 0 && rssi >= -127 ? static_cast<uint8_t>(-rssi) : 0; }

// The driver gives an all-zero BSSID when it has none.
inline bool wifiApBssidValid(const uint8_t *bssid) {
  static const uint8_t kNone[6] = {};
  return bssid && memcmp(bssid, kNone, 6) != 0;
}

inline int wifiApFind(const WifiApTime &t, const uint8_t id[3]) {
  for (uint8_t i = 0; i < t.n; i++) {
    if (memcmp(t.ap[i].id, id, 3) == 0) {
      return i;
    }
  }
  return -1;
}

// `seconds` on the current access point at `signal`.
inline void wifiApAdd(WifiApTime &t, uint32_t seconds, uint8_t signal) {
  if (!seconds) {
    return;
  }
  int k = wifiApFind(t, t.cur);
  if (k < 0) {
    if (t.n < kWifiApMax) {
      k = t.n++;
    } else {
      k = 0;
      for (uint8_t i = 1; i < t.n; i++) {
        if (t.ap[i].seconds < t.ap[k].seconds) {
          k = i;
        }
      }
      t.otherSeconds += t.ap[k].seconds;
      t.otherSum += t.ap[k].sum;
    }
    memcpy(t.ap[k].id, t.cur, 3);
    t.ap[k].seconds = 0;
    t.ap[k].sum = 0;
  }
  t.ap[k].seconds += seconds;
  t.ap[k].sum += static_cast<uint64_t>(seconds) * signal;
}

// Counts the time up to `nowUs` where the switch was. Never backwards.
inline void wifiApCredit(WifiApTime &t, uint64_t nowUs) {
  const uint32_t now = static_cast<uint32_t>(nowUs / 1000000ULL);
  if (now <= t.creditedTo) {
    return;
  }
  const uint32_t d = now - t.creditedTo;
  t.creditedTo = now;
  if (!t.joined) {
    t.noWifi += d;
  } else if (!t.signal || !t.curKnown) {
    t.waiting += d;
  } else {
    wifiApAdd(t, d, t.signal);
  }
}

// The link to the current access point ends: seconds still without a reading take `signal` (the
// disconnect's own reading), else that access point's average so far. With neither, the link never
// gave a reading: they count as no Wi-Fi, so an average is never pulled toward 0 dBm.
inline void wifiApCloseLink(WifiApTime &t, uint8_t signal) {
  if (t.waiting) {
    const int k = t.curKnown ? wifiApFind(t, t.cur) : -1;
    if (!signal && k >= 0) {
      signal = static_cast<uint8_t>(t.ap[k].sum / t.ap[k].seconds);
    }
    if (signal && t.curKnown) {
      wifiApAdd(t, t.waiting, signal);
    } else {
      t.noWifi += t.waiting;
    }
    t.waiting = 0;
  }
  t.signal = 0;
}

inline void wifiApSetCurrent(WifiApTime &t, const uint8_t *bssid) {
  t.curKnown = wifiApBssidValid(bssid);
  if (t.curKnown) {
    memcpy(t.cur, bssid + 3, 3);
  }
}

// Associated with `bssid` (6 bytes), no IP yet. While still joined it is a move the driver made by
// itself: the time goes on, on the new access point.
inline void wifiApOnAssociated(WifiApTime &t, uint64_t nowUs, const uint8_t *bssid) {
  wifiApCredit(t, nowUs);
  if (t.joined) {
    if (t.curKnown && wifiApBssidValid(bssid) && memcmp(t.cur, bssid + 3, 3) == 0) {
      return;
    }
    wifiApCloseLink(t, 0);
  }
  wifiApSetCurrent(t, bssid);
}

// Got an IP: joined from now. Again while joined (a renewed address): nothing changes.
inline void wifiApOnGotIp(WifiApTime &t, uint64_t nowUs) {
  wifiApCredit(t, nowUs);
  if (!t.joined) {
    t.joined = true;
    t.signal = 0;
    t.waiting = 0;
  }
}

// Off the network (a drop, a leave, the IP lost, the radio off). `rssi`: the disconnect's reading, 0
// for none.
inline void wifiApOnLeft(WifiApTime &t, uint64_t nowUs, int rssi) {
  wifiApCredit(t, nowUs);
  if (t.joined) {
    wifiApCloseLink(t, wifiApSignal(rssi));
    t.joined = false;
  }
}

// The loop's reading of the link. Without a BSSID or a signal it is no reading (the link just went
// down; its event follows). Another BSSID than the last one known is a move whose event did not come.
// It never joins or leaves: only the events do, so a reading taken just before a drop cannot undo it.
inline void wifiApSample(WifiApTime &t, uint64_t nowUs, const uint8_t *bssid, int rssi) {
  wifiApCredit(t, nowUs);
  const uint8_t signal = wifiApSignal(rssi);
  if (!t.joined || !signal || !wifiApBssidValid(bssid)) {
    return;
  }
  if (!t.curKnown) {
    wifiApSetCurrent(t, bssid);
  } else if (memcmp(t.cur, bssid + 3, 3) != 0) {
    wifiApCloseLink(t, 0);
    wifiApSetCurrent(t, bssid);
  }
  wifiApAdd(t, t.waiting, signal);
  t.waiting = 0;
  t.signal = signal;
}

// Forgets every access point and total (HUECLR): from `nowUs` on, time counts from zero under a new
// `boot`, as no Wi-Fi until the next join's events. The old link's late readings and its disconnect
// add nothing.
inline void wifiApReset(WifiApTime &t, uint64_t nowUs, uint32_t boot) {
  t = WifiApTime{};
  t.boot = boot;
  t.creditedTo = static_cast<uint32_t>(nowUs / 1000000ULL);
}

// The longest query, its end included: "&boot=" and 8 digits, "&ap=" and 6, "&aps=", per access point
// 6 + "." + 10 (32 bits) + "." + 12 (32 bits times 127) and a comma, "other" with 20 digits of sum
// (64 bits), "&no_wifi=" and 10.
constexpr size_t kWifiApQueryMax =
    (6 + 8) + (4 + 6) + 5 + kWifiApMax * (6 + 1 + 10 + 1 + 12 + 1) + (5 + 1 + 10 + 1 + 20) + (9 + 10) + 1;

// `&boot=…[&ap=…][&aps=…]&no_wifi=…` into `out`. `ap` only while joined; `aps` only once an access
// point has a second. Credit the time first (wifiApCredit). Returns false if `out` is too small, with
// `out` empty: a cut list is never sent.
inline bool wifiApQuery(char *out, size_t size, const WifiApTime &t) {
  if (!out || size == 0) {
    return false;
  }
  out[0] = '\0';
  size_t len = 0;
  auto took = [&](int n) { len = n < 0 ? size : len + static_cast<size_t>(n); };
  auto room = [&] { return len < size ? size - len : 0; };
  auto end = [&] { return len < size ? out + len : nullptr; };  // snprintf(nullptr, 0) only counts
  took(snprintf(end(), room(), "&boot=%08lx", static_cast<unsigned long>(t.boot)));
  if (t.joined && t.curKnown) {
    took(snprintf(end(), room(), "&ap=%02x%02x%02x", t.cur[0], t.cur[1], t.cur[2]));
  }
  const char *sep = "&aps=";
  for (uint8_t i = 0; i < t.n; i++) {
    const WifiApTotal &a = t.ap[i];
    took(snprintf(end(), room(), "%s%02x%02x%02x.%lu.%llu", sep, a.id[0], a.id[1], a.id[2],
                  static_cast<unsigned long>(a.seconds), static_cast<unsigned long long>(a.sum)));
    sep = ",";
  }
  if (t.otherSeconds) {
    took(snprintf(end(), room(), "%sother.%lu.%llu", sep, static_cast<unsigned long>(t.otherSeconds),
                  static_cast<unsigned long long>(t.otherSum)));
  }
  took(snprintf(end(), room(), "&no_wifi=%lu", static_cast<unsigned long>(t.noWifi)));
  if (len >= size) {
    out[0] = '\0';
    return false;
  }
  return true;
}
