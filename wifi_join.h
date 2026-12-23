#pragma once

// Which network to join, and when (contract hue-switch-console#101 "Joining and staying
// connected", design TIN-1526 rev 2 "Firmware rules the review added"). Pure: a state machine
// driven by a clock value, the credential list, scan results and the connection state. It asks
// for one action at a time (scan, stop the scan, join, restart the driver or the chip); the
// hardware glue (wifi_net.h) carries it out. No passwords pass through here.
//
// - Scan only ranks: visible home networks (primary, secondary) by signal, ties within 5 dB
//   keep primary before secondary, current before next; then the home credentials the scan did
//   not see (hidden SSIDs) directly; then the kept (dropped) ones; `backup` last, and only once
//   every home network has been down for 3 minutes in a row.
// - Connected to a home network below -70 dBm: scan every 3 minutes, doubling up to 15 while
//   scans find nothing better; move only to a home network at least 10 dB stronger. The Round is
//   portable (TIN-1972): it also scans when the signal (sampled once a second, smoothed) has been
//   10 dB below the best it held for 10 s on this association, for 20 s: a sign it was carried
//   away. Those scans come 1 min apart, doubling to 15 while they find nothing better; then the
//   lower level is the new normal. A stopped scan changes nothing, and a failed move back to the
//   same access point keeps the fall. #101's starting values were -75 dBm and 15 minutes, for wall
//   switches.
// - Urgent (0.18.2): a request to the Bridge with no answer (hue.h), while the person touched the switch within kWifiUrgentPresenceMs and the signal is poor or
//   fallen, scans at once: no 30 s wait, and neither touches nor Hue or console calls in flight stop
//   that scan or the move after it. Those presses fail anyway; waiting for 30 s without touches kept
//   a Round on a far access point while every tap failed. A move can still cut a later tap. At most
//   one urgent scan per kWifiUrgentScanGapMs; it uses the current signal (not the smoothed one,
//   which lags) and leaves the normal backoff alone. Never during an update or its confirmation.
// - On the backup: scan every 60 s; join a home network as soon as one shows up (or try one the
//   scan cannot see). If that join fails, rejoin the backup at once and retry that SSID with
//   backoff (10 min doubling to 60) until the list revision changes.
// - A scan while connected starts only after 30 s without input, and stops on any input edge
//   (except an urgent one, above).
// - Never give up: without a network, cycle through every credential; restart the Wi-Fi driver
//   every 30 minutes; restart the chip once per outage after 60 minutes, not while an updated
//   image waits for its confirmation.
// - Access points (TIN-1537 items 2 and 3, one table per credential id, up to 3 BSSIDs each):
//   - Rotation: a join to an access point the scan saw that fails (a refusal) ranks that BSSID
//     last: the next round picks the SSID's strongest access point without one, or else the one
//     whose refusal is oldest, so a refusing, rogue or wrong-password access point is passed over
//     whatever the reason. Every round still tries every credential once.
//   - Only for kWifiApRefusedMs after its latest refusal (0.19.1): an access point that was just
//     starting competes on signal again at the next outage, and one that always refuses costs one
//     try per window. The rank ends only on a home network: rounds, and tries from the backup, can
//     be so far apart that the same access point would be tried every time.
//   - The count of failed joins stays with the record: it sets the power of a join (wifi_tx.h).
//   - Roam window: a failed move (P_MOVE) keeps that BSSID out of roam targets for 15 min, then
//     30, 60 and 120 (capped), counted apart from rotation failures. A failed move goes back to
//     the exact access point it left, without a scan.
//   - An entry clears when the switch joins that credential on that BSSID, goes with its id, and
//     is pruned after 24 h without a new failure.
// - The held id: the credential last joined. Kept through leaving, rounds and rejoins (the
//   switch may go back to it), cleared only when its id goes. Erasing never takes it.

#include <stdint.h>
#include <string.h>
#include "wifi_list.h"

// ---------------------------------------------------------------- starting values (one place)

static const int8_t kWifiPoorRssi = -70;                             // dBm: below it, look around
static const int8_t kWifiRoamMarginDb = 10;                          // move only to this much stronger
static const int8_t kWifiTieDb = 5;                                  // within it, the fixed order decides
static const uint32_t kWifiRoamScanMs = 3UL * 60UL * 1000UL;         // poor signal: scan this often,
static const uint32_t kWifiRoamScanMaxMs = 15UL * 60UL * 1000UL;     //   doubling to this with no move
static const int8_t kWifiRoamFallDb = 10;                            // carried away: this much weaker
static const uint32_t kWifiRoamFallScanMs = 60UL * 1000UL;           //   first scan gap, doubling to
                                                                     //   kWifiRoamScanMaxMs with no move
static const uint32_t kWifiRoamFallHoldMs = 20UL * 1000UL;           //   once the fall lasted this long
static const uint32_t kWifiRoamFallResetMs = 15UL * 60UL * 1000UL;   //   the gap restarts after no fall this long
static const uint32_t kWifiRoamRiseHoldMs = 10UL * 1000UL;           // a higher level is the best once it lasted
static const uint32_t kWifiRssiSampleMs = 1000;                      // one signal sample per second
static const uint32_t kWifiRssiSettleMs = 10UL * 1000UL;             // after a join, before the best counts
static const uint32_t kWifiUrgentScanGapMs = 20UL * 1000UL;          // urgent: at most one scan per
static const uint32_t kWifiUrgentPresenceMs = 60UL * 1000UL;         //   a touch this recent: the person is there
static const uint32_t kWifiUrgentKeepMs = 60UL * 1000UL;             //   a pending urgent expires after
static const uint32_t kWifiBackupAfterMs = 3UL * 60UL * 1000UL;      // every home network down this long
static const uint32_t kWifiBackupScanMs = 60UL * 1000UL;             // on the backup: scan this often
static const uint32_t kWifiScanIdleMs = 30UL * 1000UL;               // no input this long before a scan
static const uint32_t kWifiDriverRestartMs = 30UL * 60UL * 1000UL;   // without a network
static const uint32_t kWifiChipRestartMs = 60UL * 60UL * 1000UL;     // once per outage
static const uint32_t kWifiLeaveBackoffMinMs = 10UL * 60UL * 1000UL; // leaving the backup failed
static const uint32_t kWifiLeaveBackoffMaxMs = 60UL * 60UL * 1000UL;
// Implementation values (not in the contract).
static const uint32_t kWifiJoinTimeoutMs = 15000;   // one join attempt, association and DHCP
static const uint32_t kWifiScanTimeoutMs = 8000;    // a scan that never reports
static const uint32_t kWifiCycleGapMs = 2000;       // between two rounds without a network
static const uint16_t kWifiScanDwellMs = 120;       // per channel, active, while connected
static const uint16_t kWifiScanDwellIdleMs = 300;   // per channel, without a network
static const uint8_t kWifiMaxSeen = 24;             // scan results kept
static const uint8_t kWifiApFailMax = 3;            // access points remembered per credential
static const uint32_t kWifiRoamBackoffMinMs = 15UL * 60UL * 1000UL;  // a failed move: first window
static const uint32_t kWifiRoamBackoffMaxMs = 120UL * 60UL * 1000UL;
static const uint32_t kWifiApRefusedMs = 5UL * 60UL * 1000UL;  // a refusal ranks it last this long
static const uint32_t kWifiApFailForgetMs = 24UL * 60UL * 60UL * 1000UL;  // no new failure this long

// ---------------------------------------------------------------- types

struct JoinCred {
  char id[kWifiIdMax + 1];
  uint8_t role;
  bool next;
  bool dropped;
  char ssid[kWifiSsidMax + 1];
};

struct JoinSeen {
  char ssid[kWifiSsidMax + 1];
  int8_t rssi;
  uint8_t bssid[6];
  uint8_t channel;
};

enum JoinKind : uint8_t {
  JOIN_NONE = 0,
  JOIN_SCAN,            // start an all-channel scan (hidden SSIDs included); `whileConnected`
  JOIN_SCAN_STOP,       // stop the scan in flight
  JOIN_CONNECT,         // join `id` (with bssid/channel when the scan saw it)
  JOIN_RESTART_DRIVER,  // Wi-Fi off and on again
  JOIN_RESTART_CHIP,    // restart the chip (once per outage)
};

struct JoinAction {
  JoinKind kind;
  bool whileConnected;
  char id[kWifiIdMax + 1];
  bool hasBssid;
  uint8_t bssid[6];
  uint8_t channel;
  int8_t rssi;         // as seen by the scan; 0 when not seen
  uint8_t apFails;     // failed joins to this access point (rotation), for the transmit power
  const char *reason;  // for the log line
};

struct JoinIn {
  uint32_t now;
  // During a join: associated with an IP *for this join*. Otherwise: associated with an IP.
  bool connected;
  int8_t rssi;           // when connected
  uint8_t bssid[6];      // when connected
  uint8_t channel;       // when connected
  bool joinFailed;       // the driver gave up on the join in flight
  uint32_t lastInputMs;  // last input edge (touch)
  bool inputEdge;        // an input edge since the last tick
  bool busy;             // an update or a console call in flight: no scan or move while connected,
                         // except an urgent one (below)
  bool urgent;           // a Bridge request with no answer since the last tick
  bool updating;         // an update over Wi-Fi or its confirmation: no urgent scan or move
  bool otaPending;       // the running image waits for its confirmation
};

class WifiJoin {
 public:
  enum Phase : uint8_t {
    P_IDLE = 0,  // no credentials
    P_START,     // about to scan without a network
    P_SCAN,
    P_NEXT,      // next candidate of the round
    P_JOIN,
    P_GAP,       // round over, short pause
    P_ON,        // connected
    P_ON_SCAN,   // connected, scanning
    P_MOVE,      // moving to a stronger home network
    P_LEAVE,     // leaving the backup for a home network
    P_REJOIN,    // back to the backup after that failed
  };

  void begin(uint32_t now, bool restartedInOutage) {
    memset(this, 0, sizeof(*this));
    phase_ = P_START;
    netDownSince_ = now;
    homeDownSince_ = now;
    homeDownForce_ = restartedInOutage;  // the outage began before the chip restart
    chipRestartUsed_ = restartedInOutage;
    lastDriverRestart_ = now;
  }

  void setCreds(const JoinCred *c, uint8_t n, uint32_t nrev) {
    nCreds_ = n > kWifiMaxCreds ? kWifiMaxCreds : n;
    for (uint8_t i = 0; i < nCreds_; i++) {
      creds_[i] = c[i];
    }
    if (nrev != nrev_) {
      nBackoff_ = 0;  // the list revision changed: retry every SSID
    }
    nrev_ = nrev;
    if (on_ && onId_[0] && credIndex(onId_) < 0) {
      onId_[0] = 0;  // replaced over USB while on it: still connected, id no longer known
    }
    if (heldId_[0] && credIndex(heldId_) < 0) {
      heldId_[0] = 0;
    }
    // Access point records go with their credential.
    for (uint8_t i = 0; i < kWifiMaxCreds; i++) {
      if (apFail_[i].id[0] && credIndex(apFail_[i].id) < 0) {
        memset(&apFail_[i], 0, sizeof(apFail_[i]));
      }
    }
  }

  void onScan(const JoinSeen *s, uint8_t n) {
    nSeen_ = n > kWifiMaxSeen ? kWifiMaxSeen : n;
    for (uint8_t i = 0; i < nSeen_; i++) {
      seen_[i] = s[i];
    }
    scanReady_ = true;
  }

  // USB (Improv) took the radio: forget a scan or a join in flight.
  void pause() {
    if (phase_ == P_IDLE) {
      return;
    }
    phase_ = on_ ? P_ON : P_START;
    scanReady_ = false;
    urgentScan_ = false;
  }

  // Connected by someone else (Improv) to `id`.
  void adopt(const char *id, uint32_t now) {
    wifiCopyStr(target_, sizeof(target_), id);
    arrived(now, nullptr);
  }

  bool connected() const { return on_; }
  const char *connectedId() const { return on_ ? onId_ : ""; }
  // The credential last joined, kept while leaving it (see the header). "": none known.
  const char *heldId() const { return heldId_; }
  bool onBackup() const { return on_ && onRole_ == WIFI_BACKUP; }
  bool joining() const { return phase_ == P_JOIN || phase_ == P_MOVE || phase_ == P_LEAVE || phase_ == P_REJOIN; }
  bool scanning() const { return phase_ == P_SCAN || phase_ == P_ON_SCAN; }
  Phase phase() const { return phase_; }
  bool chipRestartUsed() const { return chipRestartUsed_; }

  // The credential just joined, once (the glue erases the dropped ones that waited for it).
  bool takeJoined(char *id, size_t cap) {
    if (!joinedNote_) {
      return false;
    }
    joinedNote_ = false;
    wifiCopyStr(id, cap, onId_);
    return true;
  }

  // The join that just failed, once (for the log).
  bool takeFailed(char *id, size_t cap) {
    if (!failedNote_) {
      return false;
    }
    failedNote_ = false;
    wifiCopyStr(id, cap, failedId_);
    return true;
  }

  // The SSID the radio should be on: the network in use, or the one last asked for. nullptr:
  // unknown (the glue then cannot check it). The glue credits a connection only to this SSID.
  const char *expectSsid() const {
    const int k = credIndex(on_ ? onId_ : target_);
    return k >= 0 ? creds_[k].ssid : nullptr;
  }

  JoinAction tick(const JoinIn &in) {
    JoinAction a;
    memset(&a, 0, sizeof(a));
    const uint32_t now = in.now;

    // A join given up on (timeout) that connects late, before the next one starts: keep it.
    if (!on_ && in.connected && target_[0] &&
        (phase_ == P_NEXT || phase_ == P_GAP || phase_ == P_START || phase_ == P_SCAN)) {
      const bool wasScanning = phase_ == P_SCAN;
      arrived(now, in.bssid);
      if (wasScanning) {
        a.kind = JOIN_SCAN_STOP;
      }
      return a;
    }

    if ((phase_ == P_ON || phase_ == P_ON_SCAN) && !in.connected) {
      const bool wasScanning = phase_ == P_ON_SCAN;
      apPrune(now);  // the last tick may be long ago (light sleep)
      leaveNetwork(now);
      phase_ = P_START;
      if (wasScanning) {
        a.kind = JOIN_SCAN_STOP;
        return a;
      }
    }

    if (!on_ && nCreds_ && phase_ != P_IDLE) {
      const uint32_t down = now - netDownSince_;
      if (!chipRestartUsed_ && !in.otaPending && down >= kWifiChipRestartMs) {
        chipRestartUsed_ = true;
        a.kind = JOIN_RESTART_CHIP;
        a.reason = "60 min without a network";
        return a;
      }
      if (down >= kWifiDriverRestartMs && now - lastDriverRestart_ >= kWifiDriverRestartMs) {
        lastDriverRestart_ = now;
        phase_ = P_START;
        a.kind = JOIN_RESTART_DRIVER;
        a.reason = "30 min without a network";
        return a;
      }
    }

    switch (phase_) {
      case P_IDLE:
        if (nCreds_) {
          phase_ = P_START;
        }
        return a;

      case P_START:
        if (!nCreds_) {
          phase_ = P_IDLE;
          return a;
        }
        phase_ = P_SCAN;
        phaseAt_ = now;
        scanReady_ = false;
        a.kind = JOIN_SCAN;
        a.reason = "no network";
        return a;

      case P_SCAN:
        if (!scanReady_ && now - phaseAt_ < kWifiScanTimeoutMs) {
          return a;
        }
        if (!scanReady_) {
          nSeen_ = 0;
          a.kind = JOIN_SCAN_STOP;
        }
        scanReady_ = false;
        buildPlan(backupAllowed(now));
        planPos_ = 0;
        phase_ = P_NEXT;
        return a;

      case P_NEXT:
        if (planPos_ >= nPlan_) {
          phase_ = P_GAP;
          phaseAt_ = now;
          return a;
        }
        return startJoin(plan_[planPos_++], P_JOIN, now);

      case P_JOIN:
        if (in.connected) {
          arrived(now, in.bssid);
        } else if (in.joinFailed || now - phaseAt_ >= kWifiJoinTimeoutMs) {
          noteFailed();
          apJoinFailed(now);
          phase_ = P_NEXT;
        }
        return a;

      case P_GAP:
        if (now - phaseAt_ >= kWifiCycleGapMs) {
          phase_ = P_START;
        }
        return a;

      case P_ON: {
        apPrune(now);
        noteRssi(in, now);
        noteUrgent(in, now);
        if (urgentPending_ && onRole_ != WIFI_BACKUP && hasHome() && signalBad(in) &&
            now - lastConnScan_ >= kWifiUrgentScanGapMs) {
          urgentPending_ = false;
          fallScan_ = fell_;
          return startConnScan(SCAN_ROAM, now, true);
        }
        if (!idle(in)) {
          return a;
        }
        if (onRole_ == WIFI_BACKUP) {
          if (now - lastConnScan_ >= kWifiBackupScanMs && hasHome()) {
            return startConnScan(SCAN_LEAVE, now);
          }
        } else if (hasHome() && roamDue(now)) {
          // roamDue set fallScan_ for a fall scan.
          return startConnScan(SCAN_ROAM, now);
        }
        return a;
      }

      case P_ON_SCAN: {
        noteUrgent(in, now);
        if (urgentScan_ ? in.updating : (in.inputEdge || in.busy)) {
          urgentScan_ = false;
          phase_ = P_ON;  // retried once the switch is idle again
          a.kind = JOIN_SCAN_STOP;
          return a;
        }
        if (!scanReady_) {
          if (now - phaseAt_ >= kWifiScanTimeoutMs) {
            lastConnScan_ = now;
            phase_ = P_ON;
            a.kind = JOIN_SCAN_STOP;
          }
          return a;
        }
        scanReady_ = false;
        lastConnScan_ = now;
        phase_ = P_ON;
        const bool urgent = urgentScan_;
        urgentScan_ = false;
        if (urgent ? in.updating : !idle(in)) {
          return a;
        }
        Cand c;
        if (scanPurpose_ == SCAN_ROAM) {
          // An urgent scan compares with the weaker of the smoothed and the current signal: walking,
          // the smoothed one lags.
          int8_t cur = rssiAvgSet_ ? rssiAvg() : in.rssi;
          if (urgent && in.rssi < 0 && in.rssi < cur) {
            cur = in.rssi;
          }
          if (bestRoam(cur, in.bssid, now, &c)) {
            // Where to go back to if the move fails: this credential on this access point.
            wifiCopyStr(backId_, sizeof(backId_), onId_);
            memcpy(backBssid_, in.bssid, 6);
            backChannel_ = in.channel;
            leaveNetwork(now);
            return startJoin(c, P_MOVE, now);
          }
          // Nothing better: look less often while it stays so (not counted for an urgent scan:
          // the 20 s gap limits those, and the normal schedule must not be used up by them).
          if (!urgent) {
            roamPoorMs_ = roamPoorMs_ * 2 > kWifiRoamScanMaxMs ? kWifiRoamScanMaxMs : roamPoorMs_ * 2;
          }
          if (fallScan_ && !urgent) {
            const int8_t avg = rssiAvg();
            if (!fallFloorSet_ || avg < fallFloor_) {
              fallFloor_ = avg;
              fallFloorSet_ = true;
            }
            if (fallScanMs_ >= kWifiRoamScanMaxMs) {
              // Still nothing after the longest gap: this level is the new normal. The gap stays
              // long until kWifiRoamFallResetMs pass without a fall (a swinging signal).
              rssiBest_ = rssiAvg();
              fell_ = false;
              lastFallAt_ = now;
            } else {
              fallScanMs_ = fallScanMs_ * 2 > kWifiRoamScanMaxMs ? kWifiRoamScanMaxMs : fallScanMs_ * 2;
            }
          }
          fallScan_ = false;
        } else if (firstLeave(now, &c)) {
          wifiCopyStr(backId_, sizeof(backId_), onId_);
          leaveNetwork(now);
          return startJoin(c, P_LEAVE, now);
        }
        return a;
      }

      case P_MOVE:
        if (in.connected) {
          arrived(now, in.bssid);
        } else if (in.joinFailed || now - phaseAt_ >= kWifiJoinTimeoutMs) {
          noteFailed();
          apRoamFailed(now);
          // Back to the access point it left, directly (no scan); if that fails too, a round.
          const int b = credIndex(backId_);
          if (b < 0) {
            phase_ = P_START;
            return a;
          }
          Cand bc;
          memset(&bc, 0, sizeof(bc));
          bc.cred = static_cast<uint8_t>(b);
          bc.seen = true;
          memcpy(bc.bssid, backBssid_, 6);
          bc.channel = backChannel_;
          bc.rssi = rssiAvgSet_ ? rssiAvg() : 0;  // its signal before the move: the join's power
          bc.reason = "back after a failed move";
          keepSignal_ = true;  // back on the same access point: its signal state stays (fall pending)
          return startJoin(bc, P_REJOIN, now);
        }
        return a;

      case P_LEAVE:
        if (in.connected) {
          arrived(now, in.bssid);
          return a;
        }
        if (in.joinFailed || now - phaseAt_ >= kWifiJoinTimeoutMs) {
          noteFailed();
          apJoinFailed(now);
          const int t = credIndex(target_);
          if (t >= 0) {
            setBackoff(creds_[t].ssid, now);
          }
          const int b = credIndex(backId_);
          if (b < 0) {
            phase_ = P_START;
            return a;
          }
          Cand bc;
          candFor(static_cast<uint8_t>(b), &bc, "back to the backup");
          return startJoin(bc, P_REJOIN, now);
        }
        return a;

      case P_REJOIN:
        if (in.connected) {
          arrived(now, in.bssid);
        } else if (in.joinFailed || now - phaseAt_ >= kWifiJoinTimeoutMs) {
          noteFailed();
          phase_ = P_START;
        }
        return a;
    }
    return a;
  }

  // For tests: the round being tried, as credential ids in order.
  uint8_t planIds(const char **ids, uint8_t max) const {
    uint8_t n = 0;
    for (uint8_t i = 0; i < nPlan_ && n < max; i++) {
      ids[n++] = creds_[plan_[i].cred].id;
    }
    return n;
  }

  // For tests: the join (rotation) and move (roam window) failures recorded for an access point.
  uint8_t apJoinFails(const char *id, const uint8_t *bssid) const {
    const ApFail *e = apFind(id, bssid);
    return e ? e->joinFails : 0;
  }
  uint8_t apRoamFails(const char *id, const uint8_t *bssid) const {
    const ApFail *e = apFind(id, bssid);
    return e ? e->roamFails : 0;
  }

  // For tests: whether this SSID waits for its backoff.
  bool inBackoff(const char *ssid, uint32_t now) const {
    const int k = backoffIndex(ssid);
    return k >= 0 && static_cast<int32_t>(now - backoff_[k].nextAt) < 0;
  }

 private:
  enum ScanPurpose : uint8_t { SCAN_NONE = 0, SCAN_ROAM, SCAN_LEAVE };

  struct Cand {
    uint8_t cred;
    bool seen;
    int8_t rssi;
    uint8_t bssid[6];
    uint8_t channel;
    const char *reason;
  };

  struct Backoff {
    char ssid[kWifiSsidMax + 1];
    uint32_t nextAt;
    uint32_t delay;
  };

  // One access point of one credential (TIN-1537 items 2 and 3). F1: rotation and the roam window
  // count apart, so an access point briefly unjoinable after a power cut is not kept out of
  // roaming for hours.
  struct ApFail {
    bool used;
    uint8_t bssid[6];
    uint32_t at;        // last failure of either kind: eviction (oldest) and the 24 h prune
    uint8_t joinFails;  // failed joins in rounds or leaving the backup: the join's power, not its rank
    bool refused;       // ranked last (seenPick) until kWifiApRefusedMs after refusedAt
    uint32_t refusedAt;  // last failed join
    uint8_t roamFails;  // failed moves
    uint32_t roamAt;    // last failed move: the window runs from here
  };
  struct ApFailSet {
    char id[kWifiIdMax + 1];  // F3: keyed by credential id, not by slot
    ApFail e[kWifiApFailMax];
  };

  JoinCred creds_[kWifiMaxCreds];
  uint8_t nCreds_;
  uint32_t nrev_;
  JoinSeen seen_[kWifiMaxSeen];
  uint8_t nSeen_;
  bool scanReady_;
  Cand plan_[kWifiMaxCreds];
  uint8_t nPlan_;
  uint8_t planPos_;
  Phase phase_;
  uint32_t phaseAt_;
  uint8_t scanPurpose_;
  char target_[kWifiIdMax + 1];
  bool on_;
  char onId_[kWifiIdMax + 1];
  uint8_t onRole_;
  char backId_[kWifiIdMax + 1];  // what a failed leave or move goes back to
  uint8_t backBssid_[6];
  uint8_t backChannel_;
  char heldId_[kWifiIdMax + 1];
  ApFailSet apFail_[kWifiMaxCreds];
  bool targetSeen_;             // the join in flight went to a BSSID the scan saw
  uint8_t targetBssid_[6];
  uint32_t netDownSince_;
  uint32_t homeDownSince_;
  bool homeDownForce_;
  uint32_t lastDriverRestart_;
  bool chipRestartUsed_;
  uint32_t lastConnScan_;
  // The signal on this association (TIN-1972): smoothed, in 1/16 dB, one sample a second; the best
  // it held once settled; a pending fall; the scan intervals.
  int16_t rssiAvgQ_;
  bool rssiAvgSet_;
  uint32_t rssiAt_;
  int8_t rssiBest_;
  bool rssiBestSet_;
  bool rising_;      // above the best since risingAt_
  uint32_t risingAt_;
  bool fell_;        // kWifiRoamFallDb below the best since fellAt_
  uint32_t fellAt_;
  uint32_t lastFallAt_;  // the last sample that was fallen
  int8_t fallFloor_;     // the lowest level a fall scan found nothing better at
  bool fallFloorSet_;
  uint32_t fallScanMs_;
  bool fallScan_;    // the roam scan in flight is for a fall
  bool keepSignal_;  // the join in flight goes back after a failed move
  bool urgentPending_;  // a failed command waits for its scan (0.18.2)
  uint32_t urgentAt_;
  bool urgentScan_;     // the roam scan in flight is for a failed command: not stopped by input
  uint32_t onAt_;
  uint32_t roamPoorMs_;
  Backoff backoff_[kWifiMaxCreds];
  uint8_t nBackoff_;
  bool joinedNote_;
  bool failedNote_;
  char failedId_[kWifiIdMax + 1];

  int credIndex(const char *id) const {
    if (!id || !id[0]) {
      return -1;
    }
    for (uint8_t i = 0; i < nCreds_; i++) {
      if (strcmp(creds_[i].id, id) == 0) {
        return i;
      }
    }
    return -1;
  }

  bool idle(const JoinIn &in) const { return !in.busy && in.now - in.lastInputMs >= kWifiScanIdleMs; }

  // The smoothed signal in whole dB, rounded.
  int8_t rssiAvg() const { return static_cast<int8_t>((rssiAvgQ_ - 8) / 16); }

  // On a network, once a second: the smoothed signal (a step of 1/8 per sample), the best it held
  // for kWifiRoamRiseHoldMs once settled, and whether it has fallen kWifiRoamFallDb below that.
  void noteRssi(const JoinIn &in, uint32_t now) {
    if (in.rssi >= 0 || in.rssi < -127) {
      return;  // no reading
    }
    if (rssiAvgSet_ && now - rssiAt_ < kWifiRssiSampleMs) {
      return;
    }
    rssiAt_ = now;
    if (!rssiAvgSet_) {
      rssiAvgQ_ = static_cast<int16_t>(in.rssi * 16);
      rssiAvgSet_ = true;
    } else {
      rssiAvgQ_ = static_cast<int16_t>(rssiAvgQ_ + (in.rssi * 16 - rssiAvgQ_) / 8);
    }
    if (now - onAt_ < kWifiRssiSettleMs) {
      return;
    }
    const int8_t avg = rssiAvg();
    if (!rssiBestSet_) {
      rssiBest_ = avg;
      rssiBestSet_ = true;
    } else if (avg > rssiBest_) {
      if (!rising_) {
        rising_ = true;
        risingAt_ = now;
      } else if (now - risingAt_ >= kWifiRoamRiseHoldMs) {
        rssiBest_ = avg;
      }
    } else {
      rising_ = false;
    }
    if (avg <= rssiBest_ - kWifiRoamFallDb) {
      if (!fell_) {
        fell_ = true;
        fellAt_ = now;
      }
      lastFallAt_ = now;
      // Carried again, 10 dB below where the last fall scan found nothing: a new fall, from the start.
      if (fallFloorSet_ && avg <= fallFloor_ - kWifiRoamFallDb) {
        fallFloor_ = avg;
        fallScanMs_ = kWifiRoamFallScanMs;
        fellAt_ = now;
      }
    } else {
      fell_ = false;
      if (now - lastFallAt_ >= kWifiRoamFallResetMs) {
        fallScanMs_ = kWifiRoamFallScanMs;
        fallFloorSet_ = false;
      }
    }
  }

  // The signal is poor (smoothed or now), or has fallen from its best (a pending fall).
  bool signalBad(const JoinIn &in) const {
    return rssiAvgSet_ && (rssiAvg() < kWifiPoorRssi || fell_ || (in.rssi < 0 && in.rssi < kWifiPoorRssi));
  }

  // An urgent sign from the person's side: kept for kWifiUrgentKeepMs, never during an update.
  void noteUrgent(const JoinIn &in, uint32_t now) {
    if (in.urgent && now - in.lastInputMs < kWifiUrgentPresenceMs) {
      urgentAt_ = now;
      urgentPending_ = true;
    }
    if (in.updating || (urgentPending_ && now - urgentAt_ >= kWifiUrgentKeepMs)) {
      urgentPending_ = false;
    }
  }

  // A roam scan is due: a fall that lasted kWifiRoamFallHoldMs (the smoothing has caught up), every
  // fallScanMs_; or a poor signal, every roamPoorMs_. Sets fallScan_ for the result.
  bool roamDue(uint32_t now) {
    if (!rssiAvgSet_) {
      return false;
    }
    if (fell_ && now - fellAt_ >= kWifiRoamFallHoldMs && now - lastConnScan_ >= fallScanMs_) {
      fallScan_ = true;
      return true;
    }
    if (rssiAvg() < kWifiPoorRssi && now - lastConnScan_ >= roamPoorMs_) {
      fallScan_ = false;
      return true;
    }
    return false;
  }

  bool hasHome() const {
    for (uint8_t i = 0; i < nCreds_; i++) {
      if (wifiRoleIsHome(creds_[i].role)) {
        return true;
      }
    }
    return false;
  }

  bool backupAllowed(uint32_t now) const {
    return !hasHome() || homeDownForce_ || now - homeDownSince_ >= kWifiBackupAfterMs;
  }

  // Whether access point a goes before b for a join: not refused lately before refused, the oldest
  // refusal first among those, then the signal.
  static bool pickBefore(const ApFail *a, int8_t aRssi, const ApFail *b, int8_t bRssi) {
    const bool ar = a && a->refused;
    const bool br = b && b->refused;
    if (ar != br) {
      return br;
    }
    if (ar && a->refusedAt != b->refusedAt) {
      return static_cast<int32_t>(a->refusedAt - b->refusedAt) < 0;
    }
    return aRssi > bRssi;
  }

  // The access point to try for a credential among the scan's entries for its SSID (rotation across
  // rounds, TIN-1537 item 2).
  bool seenPick(uint8_t cred, JoinSeen *out) const {
    int best = -1;
    const ApFail *bestFail = nullptr;
    for (uint8_t i = 0; i < nSeen_; i++) {
      if (strcmp(seen_[i].ssid, creds_[cred].ssid) != 0) {
        continue;
      }
      const ApFail *e = apFind(creds_[cred].id, seen_[i].bssid);
      if (best < 0 || pickBefore(e, seen_[i].rssi, bestFail, seen_[best].rssi)) {
        best = i;
        bestFail = e;
      }
    }
    if (best < 0) {
      return false;
    }
    *out = seen_[best];
    return true;
  }

  void candFor(uint8_t cred, Cand *c, const char *reason) const {
    memset(c, 0, sizeof(*c));
    c->cred = cred;
    c->reason = reason;
    JoinSeen s;
    if (seenPick(cred, &s)) {
      c->seen = true;
      c->rssi = s.rssi;
      memcpy(c->bssid, s.bssid, 6);
      c->channel = s.channel;
    }
  }

  // Fixed order inside a tie: primary before secondary, current before next, then signal.
  bool fixedBefore(const Cand &a, const Cand &b) const {
    const JoinCred &x = creds_[a.cred];
    const JoinCred &y = creds_[b.cred];
    if (x.role != y.role) {
      return x.role < y.role;
    }
    if (x.next != y.next) {
      return !x.next;
    }
    return a.rssi > b.rssi;
  }

  // Appends pool to the plan: the strongest remaining entry and everything within kWifiTieDb of
  // it form a group in the fixed order; repeat.
  void appendRanked(Cand *pool, uint8_t n) {
    bool used[kWifiMaxCreds] = {false};
    for (uint8_t done = 0; done < n;) {
      int top = -1;
      for (uint8_t i = 0; i < n; i++) {
        if (!used[i] && (top < 0 || pool[i].rssi > pool[top].rssi)) {
          top = i;
        }
      }
      uint8_t group[kWifiMaxCreds];
      uint8_t g = 0;
      for (uint8_t i = 0; i < n; i++) {
        if (!used[i] && pool[top].rssi - pool[i].rssi <= kWifiTieDb) {
          group[g++] = i;
          used[i] = true;
        }
      }
      for (uint8_t i = 1; i < g; i++) {
        for (uint8_t j = i; j > 0 && fixedBefore(pool[group[j]], pool[group[j - 1]]); j--) {
          const uint8_t t = group[j];
          group[j] = group[j - 1];
          group[j - 1] = t;
        }
      }
      for (uint8_t i = 0; i < g && nPlan_ < kWifiMaxCreds; i++) {
        plan_[nPlan_++] = pool[group[i]];
      }
      done += g;
    }
  }

  // Home credentials for a round or for leaving the backup, in order. skipBackoff: leave out
  // SSIDs waiting for their backoff.
  void homeCands(uint32_t now, bool skipBackoff) {
    Cand pool[kWifiMaxCreds];
    uint8_t n = 0;
    // Listed, seen: by signal.
    for (uint8_t i = 0; i < nCreds_; i++) {
      const JoinCred &c = creds_[i];
      if (c.dropped || !wifiRoleIsHome(c.role) || (skipBackoff && inBackoff(c.ssid, now))) {
        continue;
      }
      Cand k;
      candFor(i, &k, "best signal");
      if (k.seen) {
        pool[n++] = k;
      }
    }
    appendRanked(pool, n);
    // Listed, not seen (hidden SSID, or out of range): tried directly, in the fixed order.
    for (uint8_t role = WIFI_PRIMARY; role <= WIFI_SECONDARY; role++) {
      for (int nx = 0; nx < 2; nx++) {
        for (uint8_t i = 0; i < nCreds_ && nPlan_ < kWifiMaxCreds; i++) {
          const JoinCred &c = creds_[i];
          if (c.dropped || c.role != role || c.next != (nx == 1) || (skipBackoff && inBackoff(c.ssid, now))) {
            continue;
          }
          Cand k;
          candFor(i, &k, "not seen, tried directly");
          if (!k.seen) {
            plan_[nPlan_++] = k;
          }
        }
      }
    }
    // Kept (dropped) home credentials: last resort, seen ones first.
    for (int pass = 0; pass < 2; pass++) {
      for (uint8_t i = 0; i < nCreds_ && nPlan_ < kWifiMaxCreds; i++) {
        const JoinCred &c = creds_[i];
        if (!c.dropped || !wifiRoleIsHome(c.role) || (skipBackoff && inBackoff(c.ssid, now))) {
          continue;
        }
        Cand k;
        candFor(i, &k, "kept, last resort");
        if (k.seen == (pass == 0)) {
          plan_[nPlan_++] = k;
        }
      }
    }
  }

  void buildPlan(bool includeBackup) {
    nPlan_ = 0;
    homeCands(0, false);
    if (!includeBackup) {
      return;
    }
    for (int pass = 0; pass < 2; pass++) {
      for (uint8_t i = 0; i < nCreds_ && nPlan_ < kWifiMaxCreds; i++) {
        const JoinCred &c = creds_[i];
        if (c.role != WIFI_BACKUP || c.dropped != (pass == 1)) {
          continue;
        }
        Cand k;
        candFor(i, &k, pass == 0 ? "backup: home down 3 min" : "kept backup, last resort");
        plan_[nPlan_++] = k;
      }
    }
  }

  bool firstLeave(uint32_t now, Cand *out) {
    const uint8_t keepN = nPlan_;
    Cand keep[kWifiMaxCreds];
    memcpy(keep, plan_, sizeof(keep));
    nPlan_ = 0;
    homeCands(now, true);
    const bool any = nPlan_ > 0;
    if (any) {
      *out = plan_[0];
      out->reason = out->seen ? "leave the backup: home network seen" : "leave the backup: not seen, tried directly";
    }
    memcpy(plan_, keep, sizeof(keep));
    nPlan_ = keepN;
    return any;
  }

  // Every seen access point of every listed home credential is a candidate (a healthy mesh node
  // behind one in its roam window qualifies), except the one the switch is on.
  bool bestRoam(int8_t rssi, const uint8_t *bssid, uint32_t now, Cand *out) const {
    bool found = false;
    for (uint8_t i = 0; i < nCreds_; i++) {
      const JoinCred &c = creds_[i];
      if (c.dropped || !wifiRoleIsHome(c.role)) {
        continue;
      }
      for (uint8_t j = 0; j < nSeen_; j++) {
        const JoinSeen &s = seen_[j];
        if (strcmp(s.ssid, c.ssid) != 0 || (bssid && memcmp(s.bssid, bssid, 6) == 0) ||
            s.rssi - rssi < kWifiRoamMarginDb || apInRoamWindow(c.id, s.bssid, now)) {
          continue;
        }
        Cand k;
        memset(&k, 0, sizeof(k));
        k.cred = i;
        k.seen = true;
        k.rssi = s.rssi;
        memcpy(k.bssid, s.bssid, 6);
        k.channel = s.channel;
        k.reason = "stronger home network (+10 dB)";
        if (!found || k.rssi - out->rssi > kWifiTieDb || (out->rssi - k.rssi <= kWifiTieDb && fixedBefore(k, *out))) {
          *out = k;
          found = true;
        }
      }
    }
    return found;
  }

  // ---- access point records

  const ApFail *apFind(const char *id, const uint8_t *bssid) const {
    for (uint8_t i = 0; i < kWifiMaxCreds; i++) {
      if (!apFail_[i].id[0] || strcmp(apFail_[i].id, id) != 0) {
        continue;
      }
      for (uint8_t k = 0; k < kWifiApFailMax; k++) {
        const ApFail &e = apFail_[i].e[k];
        if (e.used && memcmp(e.bssid, bssid, 6) == 0) {
          return &e;
        }
      }
    }
    return nullptr;
  }

  // The record for (id, bssid), made if missing: the credential's set (or a free one), then a free
  // entry or the one with the oldest failure.
  ApFail *apGet(const char *id, const uint8_t *bssid) {
    if (!id || !id[0]) {
      return nullptr;
    }
    ApFailSet *set = nullptr;
    for (uint8_t i = 0; i < kWifiMaxCreds && !set; i++) {
      if (apFail_[i].id[0] && strcmp(apFail_[i].id, id) == 0) {
        set = &apFail_[i];
      }
    }
    for (uint8_t i = 0; i < kWifiMaxCreds && !set; i++) {
      if (!apFail_[i].id[0]) {
        set = &apFail_[i];
        memset(set, 0, sizeof(*set));
        wifiCopyStr(set->id, sizeof(set->id), id);
      }
    }
    if (!set) {
      return nullptr;  // more ids than credentials: cannot happen (setCreds prunes)
    }
    ApFail *slot = nullptr;
    for (uint8_t k = 0; k < kWifiApFailMax; k++) {
      ApFail &e = set->e[k];
      if (e.used && memcmp(e.bssid, bssid, 6) == 0) {
        return &e;
      }
      if (!e.used && !slot) {
        slot = &e;
      }
    }
    if (!slot) {
      slot = &set->e[0];
      for (uint8_t k = 1; k < kWifiApFailMax; k++) {
        if (static_cast<int32_t>(set->e[k].at - slot->at) < 0) {
          slot = &set->e[k];
        }
      }
    }
    memset(slot, 0, sizeof(*slot));
    slot->used = true;
    memcpy(slot->bssid, bssid, 6);
    return slot;
  }

  // A join of the target to an access point the scan saw failed (rounds, leaving the backup).
  void apJoinFailed(uint32_t now) {
    if (!targetSeen_) {
      return;  // tried without a BSSID: nothing to rotate away from
    }
    ApFail *e = apGet(target_, targetBssid_);
    if (e) {
      e->at = now;
      e->refused = true;
      e->refusedAt = now;
      // At the limit, back to 252 (a multiple of 2 and 3): the join power keeps going round (wifi_tx.h).
      e->joinFails = e->joinFails < 255 ? e->joinFails + 1 : 252;
    }
  }

  // A move to the target's access point failed: its roam window starts (or doubles).
  void apRoamFailed(uint32_t now) {
    if (!targetSeen_) {
      return;
    }
    ApFail *e = apGet(target_, targetBssid_);
    if (e) {
      e->at = now;
      e->roamAt = now;
      e->roamFails = e->roamFails < 255 ? e->roamFails + 1 : 252;
    }
  }

  static uint32_t roamWindowMs(uint8_t fails) {
    uint32_t w = kWifiRoamBackoffMinMs;
    for (uint8_t i = 1; i < fails && w < kWifiRoamBackoffMaxMs; i++) {
      w *= 2;
    }
    return w > kWifiRoamBackoffMaxMs ? kWifiRoamBackoffMaxMs : w;
  }

  bool apInRoamWindow(const char *id, const uint8_t *bssid, uint32_t now) const {
    const ApFail *e = apFind(id, bssid);
    return e && e->roamFails && now - e->roamAt < roamWindowMs(e->roamFails);
  }

  // Joined id on bssid: its record goes (rotation and window start over there).
  void apClear(const char *id, const uint8_t *bssid) {
    if (!bssid) {
      return;
    }
    for (uint8_t i = 0; i < kWifiMaxCreds; i++) {
      if (!apFail_[i].id[0] || strcmp(apFail_[i].id, id) != 0) {
        continue;
      }
      for (uint8_t k = 0; k < kWifiApFailMax; k++) {
        ApFail &e = apFail_[i].e[k];
        if (e.used && memcmp(e.bssid, bssid, 6) == 0) {
          memset(&e, 0, sizeof(e));
        }
      }
    }
  }

  // A day without a new failure: forgotten (resets the escalation; keeps unsigned differences
  // far from their wrap). On a home network, a refusal older than kWifiApRefusedMs stops ranking
  // its access point last.
  void apPrune(uint32_t now) {
    for (uint8_t i = 0; i < kWifiMaxCreds; i++) {
      if (!apFail_[i].id[0]) {
        continue;
      }
      bool any = false;
      for (uint8_t k = 0; k < kWifiApFailMax; k++) {
        ApFail &e = apFail_[i].e[k];
        if (e.used && now - e.at > kWifiApFailForgetMs) {
          memset(&e, 0, sizeof(e));
        }
        if (e.refused && onRole_ != WIFI_BACKUP && now - e.refusedAt >= kWifiApRefusedMs) {
          e.refused = false;
        }
        any = any || e.used;
      }
      if (!any) {
        memset(&apFail_[i], 0, sizeof(apFail_[i]));
      }
    }
  }

  JoinAction startConnScan(uint8_t purpose, uint32_t now, bool urgent = false) {
    JoinAction a;
    memset(&a, 0, sizeof(a));
    urgentScan_ = urgent;
    phase_ = P_ON_SCAN;
    phaseAt_ = now;
    scanPurpose_ = purpose;
    scanReady_ = false;
    a.kind = JOIN_SCAN;
    a.whileConnected = true;
    a.reason = purpose == SCAN_ROAM ? "weak signal" : "on the backup";
    return a;
  }

  JoinAction startJoin(const Cand &c, Phase p, uint32_t now) {
    JoinAction a;
    memset(&a, 0, sizeof(a));
    phase_ = p;
    phaseAt_ = now;
    wifiCopyStr(target_, sizeof(target_), creds_[c.cred].id);
    targetSeen_ = c.seen;
    memcpy(targetBssid_, c.bssid, 6);
    a.kind = JOIN_CONNECT;
    wifiCopyStr(a.id, sizeof(a.id), creds_[c.cred].id);
    a.hasBssid = c.seen;
    memcpy(a.bssid, c.bssid, 6);
    a.channel = c.channel;
    a.rssi = c.seen ? c.rssi : 0;
    // Failed joins and failed moves to it: each raises the join's power (wifi_tx.h).
    a.apFails = c.seen ? static_cast<uint8_t>(apJoinFails(creds_[c.cred].id, c.bssid) +
                                              apRoamFails(creds_[c.cred].id, c.bssid))
                       : 0;
    a.reason = c.reason;
    return a;
  }

  // bssid: the access point it is on (nullptr: unknown, as after Improv).
  void arrived(uint32_t now, const uint8_t *bssid) {
    on_ = true;
    phase_ = P_ON;
    const int k = credIndex(target_);
    wifiCopyStr(onId_, sizeof(onId_), k >= 0 ? target_ : "");
    wifiCopyStr(heldId_, sizeof(heldId_), onId_);  // "" when the target is unknown
    if (k >= 0) {
      apClear(target_, bssid);
    }
    onRole_ = k >= 0 ? creds_[k].role : static_cast<uint8_t>(WIFI_PRIMARY);
    urgentPending_ = false;
    lastConnScan_ = now;
    const bool keep = keepSignal_ && bssid && memcmp(bssid, backBssid_, 6) == 0;
    keepSignal_ = false;
    fallScan_ = false;
    if (!keep) {
      rssiAvgSet_ = false;
      rssiBestSet_ = false;
      rising_ = false;
      fell_ = false;
      lastFallAt_ = now;
      fallFloorSet_ = false;
      fallScanMs_ = kWifiRoamFallScanMs;
      onAt_ = now;
      roamPoorMs_ = kWifiRoamScanMs;
    }
    chipRestartUsed_ = false;  // the outage is over
    if (onRole_ != WIFI_BACKUP) {
      homeDownForce_ = false;
      if (k >= 0) {
        clearBackoff(creds_[k].ssid);
      }
    }
    joinedNote_ = k >= 0;
  }

  void leaveNetwork(uint32_t now) {
    urgentScan_ = false;
    urgentPending_ = false;
    if (on_ && onRole_ != WIFI_BACKUP) {
      homeDownSince_ = now;
    }
    on_ = false;
    netDownSince_ = now;
  }

  void noteFailed() {
    failedNote_ = true;
    wifiCopyStr(failedId_, sizeof(failedId_), target_);
  }

  int backoffIndex(const char *ssid) const {
    for (uint8_t i = 0; i < nBackoff_; i++) {
      if (strcmp(backoff_[i].ssid, ssid) == 0) {
        return i;
      }
    }
    return -1;
  }

  void setBackoff(const char *ssid, uint32_t now) {
    int k = backoffIndex(ssid);
    if (k < 0) {
      if (nBackoff_ >= kWifiMaxCreds) {
        return;
      }
      k = nBackoff_++;
      wifiCopyStr(backoff_[k].ssid, sizeof(backoff_[k].ssid), ssid);
      backoff_[k].delay = kWifiLeaveBackoffMinMs;
    } else {
      const uint32_t d = backoff_[k].delay * 2;
      backoff_[k].delay = d > kWifiLeaveBackoffMaxMs ? kWifiLeaveBackoffMaxMs : d;
    }
    backoff_[k].nextAt = now + backoff_[k].delay;
  }

  void clearBackoff(const char *ssid) {
    const int k = backoffIndex(ssid);
    if (k < 0) {
      return;
    }
    backoff_[k] = backoff_[nBackoff_ - 1];
    nBackoff_--;
  }
};
