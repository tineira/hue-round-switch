#pragma once
// Wi-Fi transmit power that follows the signal (TIN-1972). A Round on battery can lose the access
// point at full power: the supply dips during transmit bursts (Round 1: 14 drops in 79 min at full
// power, none in 17 h capped at 8.5 dBm). So the switch transmits only as strong as it needs:
//
//   received signal           cap
//   -60 dBm or better         8.5 dBm
//   -60 to -70 dBm            14 dBm
//   worse than -70 dBm        full (20 dBm, the driver's maximum)
//
// - Weaker signal raises the cap at once; a stronger one lowers it only kWifiTxHystDb past the
//   boundary, so it does not flap.
// - The received signal does not tell whether the access point hears the switch, so a failure
//   raises a floor one level above the cap in use: a Wi-Fi drop, or the first failed request to the
//   Bridge or the console after a success (one per outage of each, not one per retry). The floor
//   steps back down one level after each kWifiTxQuietMs without a failure.
// - The switch learns what its battery can give. A drop on battery, while it transmits above what
//   the signal asks for, with a reason that says the access point no longer heard it
//   (wifiTxUplinkReason), is likely the supply, not the signal. kWifiTxPowerDrops of those within
//   kWifiTxPowerDropWindowMs bring a ceiling down to one level below the level that dropped; on
//   battery the cap never goes above it. A lost beacon, a network that is gone or an idle kick never
//   teach a ceiling; an access point that restarts its radio can answer with 6 or 7 and so can, which
//   the give-way below repairs.
// - The ceiling gives way when it is in the way: a failure while held at it, with a signal that asks
//   for more, lifts it one level at once; kWifiTxStrikes failures held at it within kWifiTxQuietMs of
//   the first (at most one per kWifiTxStrikeGapMs) lift it one level too. If at least two of those
//   strikes were drops (a failed request just before a drop is the same strike, and a drop), less
//   power did not help: the ceiling goes back to full and is not learned again for
//   kWifiTxCeilingRetryMs. It also tries one level more after each kWifiTxCeilingRetryMs, and starts
//   at full at every restart. On USB from a computer it does not apply.
// - While the Bridge and the console both get no answer, a failed request notes a failure again at
//   most once per kWifiTxRenoteMs, and the floor does not come down.
// - A join runs at the level the access point's scanned signal asks for, one level more for each
//   failed join to it (wifiTxJoinLevel), full when the signal is unknown (a hidden network, Improv).
//   Round 1 was refused by a -47 dBm access point at full power (reason 4) and joined it at once at
//   8.5 dBm. The level applies once the switch has an IP and no join is running.
// - Each access point has its own floor (0.18.1): what one needed says nothing about the next. On a
//   join the level comes straight from the new signal (no hysteresis), and the floor is the one that
//   access point learned before (kWifiTxApFloors kept), less one level per kWifiTxQuietMs since,
//   or 0 for one it does not know; a join that only got through at a raised level (failed joins
//   before it) starts there. A request that fails within kWifiTxSettleMs of joining started on the
//   old connection (a move cuts it): it raises nothing.
//
// The rules are plain C++ (the host tests include this file). The loop owns WifiTx; other tasks
// (Hue job, console, Wi-Fi events) only note a failure or a drop through the atomics below.

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <atomic>

// Caps per level, in the driver's units of 0.25 dBm. esp_wifi_set_max_tx_power takes 8 to 84, but
// 80 to 84 all give 80 (20 dBm), so full is 80.
constexpr int8_t kWifiTxQdbm[3] = {34, 56, 80};
constexpr uint8_t kWifiTxFull = 2;
constexpr int kWifiTxRssiLow = -60;  // at or above: level 0
constexpr int kWifiTxRssiMid = -70;  // at or above: level 1
constexpr int kWifiTxHystDb = 3;
constexpr uint32_t kWifiTxQuietMs = 30UL * 60UL * 1000UL;
constexpr uint32_t kWifiTxCeilingRetryMs = 24UL * 60UL * 60UL * 1000UL;
constexpr uint32_t kWifiTxPowerDropWindowMs = 60UL * 60UL * 1000UL;
constexpr uint8_t kWifiTxPowerDrops = 2;
constexpr uint8_t kWifiTxStrikes = 3;
constexpr uint32_t kWifiTxStrikeGapMs = 60000;
// A drop is handled after its rejoin, so it can mark the failed request before it as a drop for longer.
constexpr uint32_t kWifiTxStrikeDropGapMs = 180000;
constexpr uint32_t kWifiTxRenoteMs = 60000;
constexpr uint32_t kWifiTxTickMs = 10000;
constexpr uint32_t kWifiTxSettleMs = 20000;  // longer than any request's timeout
constexpr uint8_t kWifiTxApFloors = 4;       // access points whose floor is remembered

struct WifiTxApFloor {
  uint8_t bssid[6];
  uint8_t floor;
  uint32_t floorAt;
  uint32_t usedAt;
  bool set;
};

struct WifiTx {
  uint8_t sig = kWifiTxFull;      // the level the signal asks for
  uint8_t floor = 0;              // the level failures ask for
  uint8_t ceiling = kWifiTxFull;  // the most the battery gives (learned from drops; battery only)
  uint8_t level = kWifiTxFull;    // the level on a network. A join runs at its own level
                                  // (wifiTxJoinLevel), and the next step applies this again.
  uint32_t floorAt = 0;           // when the floor last moved
  uint32_t ceilingAt = 0;         // when the ceiling last moved
  uint8_t powerDrops = 0;         // supply drops toward a lower ceiling, within the window
  uint32_t powerDropAt = 0;
  uint8_t strikes = 0;            // failures while held at the ceiling, within kWifiTxQuietMs
  uint8_t strikeDrops = 0;        // how many of those were drops
  bool lastStrikeDrop = false;    // the last strike was (or turned out to be) a drop
  uint32_t strikeAt = 0;          // the first of them
  uint32_t lastStrikeAt = 0;
  bool learnPaused = false;       // strikes that were drops undid a ceiling: no learning until
  uint32_t learnPausedAt = 0;     // kWifiTxCeilingRetryMs after this
  uint8_t bssid[6] = {0};         // the access point the floor belongs to
  bool bssidSet = false;
  WifiTxApFloor ap[kWifiTxApFloors] = {};  // other access points' floors
};

// --- Notes from other tasks ---

// A request failed while the switch was on a network (set once per outage of each host).
inline std::atomic<bool> gWifiTxFailNoted{false};
// A working link dropped (wifi_report.h's rule): its reason and whether the switch was on battery.
inline std::atomic<bool> gWifiTxDropNoted{false};
inline std::atomic<uint8_t> gWifiTxDropReason{0};
inline std::atomic<bool> gWifiTxDropOnBattery{false};
// On battery, as the loop last decided (power.h); the Wi-Fi event task reads it at a drop.
inline std::atomic<bool> gWifiTxOnBattery{false};
// Each host's task: the last request to it failed without an answer (one note per outage). The
// Wi-Fi up edge clears both (wifi_net.h).
inline std::atomic<bool> gWifiTxHueFailing{false};
inline std::atomic<bool> gWifiTxConsoleFailing{false};
inline std::atomic<uint32_t> gWifiTxRenoteAt{0};
// When the switch last joined (ms), set by the loop at the Wi-Fi up edge.
inline std::atomic<uint32_t> gWifiTxUpAtMs{0};
inline std::atomic<bool> gWifiTxUpSet{false};

inline void wifiTxNoteFailure() { gWifiTxFailNoted.store(true); }

// A request to the Bridge got no answer: with a poor signal, and a touch in the last minute, the
// join cycle scans at once (wifi_join.h, 0.18.2). Set by the Hue task (hue.h), taken by wifiNetTick.
inline std::atomic<bool> gWifiCmdFailed{false};

inline bool wifiTxBothFailing() { return gWifiTxHueFailing.load() && gWifiTxConsoleFailing.load(); }

// A request to one host ended at `now` (ms): `code` < 0 is no answer. Only the first failure after
// an answer counts, and only on a network (`joined`); while the `other` host fails too, a failure
// counts again at most once per kWifiTxRenoteMs.
inline void wifiTxNoteRequest(std::atomic<bool> &failing, const std::atomic<bool> &other, int code, bool joined,
                              uint32_t now) {
  if (code >= 0) {
    failing.store(false);
    return;
  }
  if (!joined) {
    return;
  }
  if (gWifiTxUpSet.load() &&
      static_cast<int32_t>(now - gWifiTxUpAtMs.load()) < static_cast<int32_t>(kWifiTxSettleMs)) {
    return;  // it started on the old connection: a move or a rejoin cut it
  }
  if (!failing.exchange(true)) {
    gWifiTxRenoteAt.store(now);
    wifiTxNoteFailure();
  } else if (other.load() && now - gWifiTxRenoteAt.load() >= kWifiTxRenoteMs) {
    gWifiTxRenoteAt.store(now);
    wifiTxNoteFailure();
  }
}

inline void wifiTxNoteDrop(uint8_t reason) {
  gWifiTxDropReason.store(reason);
  gWifiTxDropOnBattery.store(gWifiTxOnBattery.load());
  gWifiTxDropNoted.store(true);
}

// --- Rules ---

// The level the signal asks for, from `rssi` (dBm) and the level asked for before.
inline uint8_t wifiTxSignalLevel(int rssi, uint8_t current) {
  const uint8_t raw = rssi >= kWifiTxRssiLow ? 0 : rssi >= kWifiTxRssiMid ? 1 : 2;
  if (raw >= current) {
    return raw;  // weaker (or the same): at once
  }
  const uint8_t down = rssi >= kWifiTxRssiLow + kWifiTxHystDb ? 0 : rssi >= kWifiTxRssiMid + kWifiTxHystDb ? 1 : 2;
  return down < current ? down : current;
}

// Disconnect reasons that say the access point stopped hearing the switch (ESP-IDF
// wifi_err_reason_t): 2 auth expired, 6 and 7 class 2/3 frame from a station it no longer knew,
// 34 too many lost packets (no ACKs). Round 1's battery drops were 6.
inline bool wifiTxUplinkReason(uint8_t reason) { return reason == 2 || reason == 6 || reason == 7 || reason == 34; }

// A failure (`drop`: a Wi-Fi drop) on battery while held at the ceiling: lift it one level when the
// signal asks for more, or after kWifiTxStrikes such failures within kWifiTxQuietMs of the first
// (one per kWifiTxStrikeGapMs). Strikes of which at least kWifiTxStrikes - 1 were drops put it back to
// full and pause learning.
// Returns whether it lifted.
inline bool wifiTxCeilingGiveWay(WifiTx &t, uint32_t now, bool onBattery, bool drop) {
  if (!onBattery || t.ceiling >= kWifiTxFull || t.level < t.ceiling) {
    return false;
  }
  if (t.sig > t.ceiling) {
    t.ceiling++;
    t.ceilingAt = now;
    t.strikes = 0;
    t.strikeDrops = 0;
    t.lastStrikeDrop = false;
    return true;
  }
  if (t.strikes > 0 && now - t.strikeAt >= kWifiTxQuietMs) {
    t.strikes = 0;
    t.strikeDrops = 0;
    t.lastStrikeDrop = false;
  }
  const uint32_t gap = drop && !t.lastStrikeDrop ? kWifiTxStrikeDropGapMs : kWifiTxStrikeGapMs;
  if (t.strikes > 0 && now - t.lastStrikeAt < gap) {
    // The same event, seen twice: one strike, but a drop in it makes it a drop.
    if (drop && !t.lastStrikeDrop) {
      t.lastStrikeDrop = true;
      t.strikeDrops++;
    }
    return false;
  }
  if (t.strikes == 0) {
    t.strikeAt = now;
  }
  t.strikes++;
  t.strikeDrops += drop ? 1 : 0;
  t.lastStrikeDrop = drop;
  t.lastStrikeAt = now;
  if (t.strikes < kWifiTxStrikes) {
    return false;
  }
  if (t.strikeDrops + 1 >= kWifiTxStrikes) {
    t.ceiling = kWifiTxFull;
    t.learnPaused = true;
    t.learnPausedAt = now;
  } else {
    t.ceiling++;
  }
  t.ceilingAt = now;
  t.strikes = 0;
  t.strikeDrops = 0;
  t.lastStrikeDrop = false;
  return true;
}

// The level a join starts with: what the scanned signal `scanRssi` asks for (full when unknown, 0),
// one level more per failed join or move to that access point (`apFails`), and round again from the
// base after full: 8.5, 14, 20, 8.5, ... at -47 dBm. A switch that is refused at full power (Round 1)
// is not stuck there after a router restart failed its first tries.
inline uint8_t wifiTxJoinLevel(int scanRssi, uint8_t apFails) {
  const uint8_t base = scanRssi < 0 && scanRssi >= -127 ? wifiTxSignalLevel(scanRssi, kWifiTxFull) : kWifiTxFull;
  return static_cast<uint8_t>(base + apFails % (kWifiTxFull - base + 1));
}

// A failure (`drop`: a Wi-Fi drop): the ceiling may give way, and the floor goes one level above
// the level used on the network, up to full. The floor counts from the level that dropped, not
// the join's.
inline void wifiTxOnFailure(WifiTx &t, uint32_t now, bool onBattery, bool drop = false) {
  wifiTxCeilingGiveWay(t, now, onBattery, drop);
  const uint8_t up = t.level < kWifiTxFull ? t.level + 1 : kWifiTxFull;
  if (up > t.floor) {
    t.floor = up;
  }
  t.floorAt = now;
}

// A drop with ESP-IDF `reason`, on battery or not at the time. A supply drop (on battery, above
// what the signal asks for, an uplink reason) counts toward a lower ceiling and does not raise the
// floor: more power is what failed. Any other drop is a failure. Returns true when the ceiling came
// down.
inline bool wifiTxOnDrop(WifiTx &t, uint32_t now, bool onBattery, uint8_t reason) {
  if (t.learnPaused && now - t.learnPausedAt >= kWifiTxCeilingRetryMs) {
    t.learnPaused = false;
  }
  if (onBattery && !t.learnPaused && t.level > t.sig && wifiTxUplinkReason(reason)) {
    if (t.powerDrops == 0 || now - t.powerDropAt >= kWifiTxPowerDropWindowMs) {
      t.powerDrops = 0;
    }
    t.powerDrops++;
    t.powerDropAt = now;
    if (t.powerDrops < kWifiTxPowerDrops) {
      return false;
    }
    t.powerDrops = 0;
    t.strikes = 0;
    t.strikeDrops = 0;
    t.lastStrikeDrop = false;
    const uint8_t below = t.level - 1;
    if (below < t.ceiling) {
      t.ceiling = below;
    }
    t.ceilingAt = now;
    if (t.floor > t.ceiling) {
      t.floor = t.ceiling;
      t.floorAt = now;
    }
    return true;
  }
  wifiTxOnFailure(t, now, onBattery, true);
  return false;
}

// The level the signal asks for with no history: a new access point.
inline uint8_t wifiTxRawLevel(int rssi) { return rssi >= kWifiTxRssiLow ? 0 : rssi >= kWifiTxRssiMid ? 1 : 2; }

inline bool wifiTxSameBssid(const uint8_t *a, const uint8_t *b) {
  for (int i = 0; i < 6; i++) {
    if (a[i] != b[i]) {
      return false;
    }
  }
  return true;
}

// A remembered floor, less one level per kWifiTxQuietMs since it last moved (the rest kept).
inline void wifiTxDecayFloor(uint8_t &floor, uint32_t &floorAt, uint32_t now) {
  while (floor > 0 && now - floorAt >= kWifiTxQuietMs) {
    floor--;
    floorAt += kWifiTxQuietMs;
  }
}

// Just joined `bssid` with signal `rssi` (0: no reading); `joinLevel`: the level the join got
// through at after failed joins to it (0 otherwise). A different access point: the old one's floor
// is kept in the table, the new one's comes from it (or 0), never below `joinLevel`, and the level
// comes from the signal alone. The same one keeps its floor. Returns whether the access point changed.
inline bool wifiTxOnAssociated(WifiTx &t, uint32_t now, int rssi, const uint8_t *bssid, uint8_t joinLevel = 0) {
  const bool changed = !t.bssidSet || (bssid && !wifiTxSameBssid(t.bssid, bssid));
  if (!changed) {
    if (joinLevel > t.floor) {
      t.floor = joinLevel;
      t.floorAt = now;
    }
    return false;
  }
  // The new access point's floor first: saving the old one may take its slot.
  uint8_t newFloor = 0;
  uint32_t newFloorAt = now;
  if (bssid) {
    for (int i = 0; i < kWifiTxApFloors; i++) {
      if (t.ap[i].set && wifiTxSameBssid(t.ap[i].bssid, bssid)) {
        newFloor = t.ap[i].floor;
        newFloorAt = t.ap[i].floorAt;
        wifiTxDecayFloor(newFloor, newFloorAt, now);
        t.ap[i].usedAt = now;
      }
    }
  }
  if (t.bssidSet) {
    // Keep the old access point's floor: in its slot, else a free one, else the least used.
    int slot = -1;
    for (int i = 0; i < kWifiTxApFloors && slot < 0; i++) {
      if (t.ap[i].set && wifiTxSameBssid(t.ap[i].bssid, t.bssid)) {
        slot = i;
      }
    }
    for (int i = 0; i < kWifiTxApFloors && slot < 0; i++) {
      if (!t.ap[i].set) {
        slot = i;
      }
    }
    if (slot < 0) {
      slot = 0;
      for (int i = 1; i < kWifiTxApFloors; i++) {
        if (now - t.ap[i].usedAt > now - t.ap[slot].usedAt) {
          slot = i;
        }
      }
    }
    for (int i = 0; i < 6; i++) {
      t.ap[slot].bssid[i] = t.bssid[i];
    }
    t.ap[slot].floor = t.floor;
    t.ap[slot].floorAt = t.floorAt;
    t.ap[slot].usedAt = now;
    t.ap[slot].set = true;
  }
  t.floor = newFloor;
  t.floorAt = newFloorAt;
  if (bssid) {
    for (int i = 0; i < 6; i++) {
      t.bssid[i] = bssid[i];
    }
    t.bssidSet = true;
  }
  if (joinLevel > t.floor) {
    t.floor = joinLevel;
    t.floorAt = now;
  }
  if (rssi < 0 && rssi >= -127) {
    t.sig = wifiTxRawLevel(rssi);
  }
  return true;
}

// One step on a network with signal `rssi` at `now` (ms). `hold`: both hosts get no answer, so the
// floor stays. Returns the level to use.
inline uint8_t wifiTxStep(WifiTx &t, uint32_t now, int rssi, bool onBattery, bool hold = false) {
  if (hold) {
    t.floorAt = now;  // the quiet time starts once an answer comes
  } else if (t.floor > 0 && now - t.floorAt >= kWifiTxQuietMs) {
    t.floor--;
    t.floorAt = now;
  }
  if (t.ceiling < kWifiTxFull && now - t.ceilingAt >= kWifiTxCeilingRetryMs) {
    t.ceiling++;
    t.ceilingAt = now;
  }
  if (t.learnPaused && now - t.learnPausedAt >= kWifiTxCeilingRetryMs) {
    t.learnPaused = false;
  }
  if (rssi < 0 && rssi >= -127) {
    t.sig = wifiTxSignalLevel(rssi, t.sig);
  }
  uint8_t level = t.sig > t.floor ? t.sig : t.floor;
  if (onBattery && level > t.ceiling) {
    level = t.ceiling;
  }
  t.level = level;
  return level;
}

// --- Report (contract tineira/hue-switch-console#123) ---

// The battery ceiling in 0.25 dBm while it is below full power, -1 otherwise. The loop writes it
// (wifi_net.h), the console task reads it: one byte, no lock.
inline volatile int8_t gWifiTxLimitPub = -1;

// `qdbm` (0.25 dBm) as dBm with up to two decimals: 34 -> "8.5", 56 -> "14", 83 -> "20.75".
inline void wifiTxDbmText(char *out, size_t size, int qdbm) {
  static const char *const kFrac[4] = {"", ".25", ".5", ".75"};
  snprintf(out, size, "%d%s", qdbm / 4, kFrac[qdbm % 4]);
}

// `&tx_power=…[&tx_limit=…]` into `out`: the cap in use while on a network (`joined`), and the
// battery ceiling when the switch has one (`limitQdbm` >= 0). Values outside the driver's range
// (8 to 84) are left out. Returns false if `out` is too small, with `out` empty.
inline bool wifiTxQuery(char *out, size_t size, bool joined, int appliedQdbm, int limitQdbm) {
  if (!out || size == 0) {
    return false;
  }
  out[0] = '\0';
  size_t len = 0;
  auto add = [&](const char *name, int qdbm) {
    if (len >= size) {
      return;
    }
    char v[12];
    wifiTxDbmText(v, sizeof(v), qdbm);
    const int n = snprintf(out + len, size - len, "&%s=%s", name, v);
    len = n < 0 ? size : len + static_cast<size_t>(n);
  };
  if (joined && appliedQdbm >= 8 && appliedQdbm <= 84) {
    add("tx_power", appliedQdbm);
  }
  if (limitQdbm >= 8 && limitQdbm <= 84) {
    add("tx_limit", limitQdbm);
  }
  if (len >= size) {
    out[0] = '\0';
    return false;
  }
  return true;
}
