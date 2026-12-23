// Host tests for the join state machine (wifi_join.h), driven by a stub clock and a simulated
// radio: ranking, hidden SSIDs, the backup delay, leaving the backup with backoff, idle-only
// scans, roaming, the driver and chip restarts. Plain C++, see run.sh.

#include <stdio.h>
#include <functional>
#include <random>
#include <set>
#include <string>
#include <vector>

#include "wifi_join.h"

static int gFailures = 0;
static int gChecks = 0;

#define CHECK(cond)                                                            \
  do {                                                                         \
    gChecks++;                                                                 \
    if (!(cond)) {                                                             \
      gFailures++;                                                             \
      fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
    }                                                                          \
  } while (0)

#define CHECK_EQ(got, want)                                                                         \
  do {                                                                                              \
    gChecks++;                                                                                      \
    const long g_ = (long)(got);                                                                    \
    const long w_ = (long)(want);                                                                   \
    if (g_ != w_) {                                                                                 \
      gFailures++;                                                                                  \
      fprintf(stderr, "%s:%d: %s\n  got:  %ld\n  want: %ld\n", __FILE__, __LINE__, #got, g_, w_); \
    }                                                                                               \
  } while (0)

#define CHECK_STR(got, want)                                                                    \
  do {                                                                                          \
    gChecks++;                                                                                  \
    const std::string g_ = (got);                                                               \
    const std::string w_ = (want);                                                              \
    if (g_ != w_) {                                                                             \
      gFailures++;                                                                              \
      fprintf(stderr, "%s:%d: %s\n  got:  \"%s\"\n  want: \"%s\"\n", __FILE__, __LINE__, #got, \
              g_.c_str(), w_.c_str());                                                          \
    }                                                                                           \
  } while (0)

static const uint32_t kSec = 1000;
static const uint32_t kMin = 60 * kSec;

static JoinCred jc(const char *id, uint8_t role, bool next, const char *ssid, bool dropped = false) {
  JoinCred c;
  memset(&c, 0, sizeof(c));
  wifiCopyStr(c.id, sizeof(c.id), id);
  c.role = role;
  c.next = next;
  c.dropped = dropped;
  wifiCopyStr(c.ssid, sizeof(c.ssid), ssid);
  return c;
}

static JoinSeen js(const char *ssid, int8_t rssi, uint8_t ap = 1) {
  JoinSeen s;
  memset(&s, 0, sizeof(s));
  wifiCopyStr(s.ssid, sizeof(s.ssid), ssid);
  s.rssi = rssi;
  s.bssid[5] = ap;
  s.channel = 6;
  return s;
}

// A simulated radio. A join to an id in `avail` connects 2 s later; any other join never does
// (the state machine's own timeout ends it). A scan reports `visible` on the next tick.
struct Sim {
  WifiJoin j;
  uint32_t now = 0;
  std::vector<JoinCred> creds;
  uint32_t nrev = 1;
  std::set<std::string> avail;
  std::set<int> refuseAp;  // access points (bssid[5]) that refuse every join (TIN-1537)
  bool refuseFast = false;  // a refusal is an answer after 1 s, not a timeout
  int joinAp = 0;          // the access point the join in flight asked for (0: any)
  uint32_t joinDelay = 2 * kSec;  // how long an available network takes to connect
  std::vector<JoinSeen> visible;
  bool connected = false;
  std::string on;
  int8_t rssi = -60;
  uint8_t ap = 1;
  std::string joining;
  uint32_t joinAt = 0;
  bool scanPending = false;
  uint32_t lastInput = 0;
  bool edge = false;
  bool busy = false;
  bool urgent = false;  // a command failed (taken at the next step)
  bool updating = false;
  bool otaPending = false;
  std::vector<std::pair<uint32_t, std::string>> joins;
  std::vector<JoinAction> joinActs;
  std::vector<uint32_t> driverRestarts;
  std::vector<uint32_t> chipRestarts;
  int scans = 0;
  int connScans = 0;
  int scanStops = 0;

  void begin(bool restartedInOutage = false) {
    j.begin(now, restartedInOutage);
    j.setCreds(creds.data(), static_cast<uint8_t>(creds.size()), nrev);
  }
  void setCreds(uint32_t rev) {
    nrev = rev;
    j.setCreds(creds.data(), static_cast<uint8_t>(creds.size()), nrev);
  }
  void drop() {
    connected = false;
    on.clear();
  }

  JoinAction step(uint32_t dt = 500) {
    now += dt;
    if (scanPending) {
      j.onScan(visible.data(), static_cast<uint8_t>(visible.size()));
      scanPending = false;
    }
    if (!joining.empty() && !connected && avail.count(joining) && !refuseAp.count(joinAp) &&
        now - joinAt >= joinDelay) {
      connected = true;
      on = joining;
      ap = joinAp ? joinAp : 1;
    }
    JoinIn in;
    memset(&in, 0, sizeof(in));
    in.now = now;
    in.connected = connected;
    in.rssi = rssi;
    in.bssid[5] = ap;
    in.channel = 6;
    in.lastInputMs = lastInput;
    in.inputEdge = edge;
    edge = false;
    in.busy = busy;
    in.urgent = urgent;
    urgent = false;
    in.updating = updating;
    in.otaPending = otaPending;
    if (refuseFast && !joining.empty() && !connected && refuseAp.count(joinAp) && now - joinAt >= kSec) {
      in.joinFailed = true;
      joining.clear();
    }
    const JoinAction a = j.tick(in);
    switch (a.kind) {
      case JOIN_SCAN:
        scans++;
        connScans += a.whileConnected ? 1 : 0;
        scanPending = true;
        break;
      case JOIN_SCAN_STOP:
        scanStops++;
        scanPending = false;
        break;
      case JOIN_CONNECT:
        drop();
        joining = a.id;
        joinAp = a.hasBssid ? a.bssid[5] : 0;
        joinAt = now;
        joins.push_back({now, a.id});
        joinActs.push_back(a);
        break;
      case JOIN_RESTART_DRIVER:
        driverRestarts.push_back(now);
        drop();
        joining.clear();
        break;
      case JOIN_RESTART_CHIP:
        chipRestarts.push_back(now);
        break;
      default:
        break;
    }
    return a;
  }

  // Steps until `id` is connected or `limit` ms pass. true: connected.
  bool runUntilOn(const char *id, uint32_t limit) {
    const uint32_t end = now + limit;
    while (now < end) {
      step();
      if (connected && on == id && j.connected()) {
        return true;
      }
    }
    return false;
  }
  void runFor(uint32_t ms) {
    const uint32_t end = now + ms;
    while (now < end) {
      step();
    }
  }
  std::string plan() {
    const char *ids[8];
    const uint8_t n = j.planIds(ids, 8);
    std::string s;
    for (uint8_t i = 0; i < n; i++) {
      s += (i ? "," : "");
      s += ids[i];
    }
    return s;
  }
  // Starts a round: the scan, its results, the plan.
  std::string firstPlan() {
    step();  // scan
    step();  // results -> plan
    return plan();
  }
  int joinsTo(const char *id, uint32_t from = 0) const {
    int n = 0;
    for (const auto &p : joins) {
      n += (p.second == id && p.first >= from) ? 1 : 0;
    }
    return n;
  }
  uint32_t firstJoinTo(const char *id, uint32_t from = 0) const {
    for (const auto &p : joins) {
      if (p.second == id && p.first >= from) {
        return p.first;
      }
    }
    return 0;
  }
};

static void testRanking() {
  {
    // Ties within 5 dB keep primary before secondary; current before next.
    Sim s;
    s.creds = {jc("s1", WIFI_SECONDARY, false, "Ofi"), jc("c4", WIFI_PRIMARY, true, "Casa"), jc("u1", WIFI_PRIMARY, false, "Casa")};
    s.visible = {js("Casa", -70), js("Ofi", -66)};
    s.begin();
    CHECK_STR(s.firstPlan(), "u1,c4,s1");
  }
  {
    // More than 5 dB: the stronger network first, whatever its role.
    Sim s;
    s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa"), jc("c4", WIFI_PRIMARY, true, "Casa"), jc("s1", WIFI_SECONDARY, false, "Ofi")};
    s.visible = {js("Casa", -70), js("Ofi", -64)};
    s.begin();
    CHECK_STR(s.firstPlan(), "s1,u1,c4");
    // The join goes to the access point the scan saw.
    const JoinAction a = s.step();
    CHECK_EQ(a.kind, JOIN_CONNECT);
    CHECK_STR(a.id, "s1");
    CHECK(a.hasBssid);
    CHECK_EQ(a.rssi, -64);
  }
  {
    // A mesh: the strongest access point of the SSID.
    Sim s;
    s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa")};
    s.visible = {js("Casa", -80, 1), js("Casa", -55, 2), js("Casa", -70, 3)};
    s.begin();
    s.firstPlan();
    const JoinAction a = s.step();
    CHECK_EQ(a.bssid[5], 2);
    CHECK_EQ(a.rssi, -55);
  }
  {
    // Scan only ranks: a home network the scan does not see (hidden) is tried directly, after
    // the visible ones; kept (dropped) credentials come after every listed one.
    Sim s;
    s.creds = {jc("u0", WIFI_PRIMARY, false, "Casa", true), jc("c4", WIFI_PRIMARY, false, "Hidden"),
               jc("s1", WIFI_SECONDARY, false, "Ofi")};
    s.visible = {js("Ofi", -80), js("Casa", -40)};
    s.begin();
    CHECK_STR(s.firstPlan(), "s1,c4,u0");
    s.step();  // s1
    s.runFor(16 * kSec);
    const JoinAction &hidden = s.joinActs[1];
    CHECK_STR(hidden.id, "c4");
    CHECK(!hidden.hasBssid);
  }
  {
    // A power cut mid-apply can leave a role with only its `next`: it is still joined.
    Sim s;
    s.creds = {jc("c4", WIFI_PRIMARY, true, "Casa")};
    s.avail = {"c4"};
    s.visible = {js("Casa", -60)};
    s.begin();
    CHECK(s.runUntilOn("c4", 30 * kSec));
    char id[9];
    CHECK(s.j.takeJoined(id, sizeof(id)));
    CHECK_STR(id, "c4");
  }
}

static void testBackupDelay() {
  {
    // Router off, hotspot on: the backup only after every home network failed for 3 minutes.
    Sim s;
    s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa"), jc("u2", WIFI_BACKUP, false, "Phone")};
    s.avail = {"u2"};
    s.visible = {js("Phone", -50)};
    s.begin();
    CHECK(s.runUntilOn("u2", 5 * kMin));
    const uint32_t t = s.firstJoinTo("u2");
    CHECK(t >= kWifiBackupAfterMs);
    CHECK(t <= kWifiBackupAfterMs + 40 * kSec);
    CHECK(s.j.onBackup());
  }
  {
    // A router restart under 3 minutes with the hotspot on: the switch never joins it.
    Sim s;
    s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa"), jc("u2", WIFI_BACKUP, false, "Phone")};
    s.avail = {"u2"};
    s.visible = {js("Phone", -50)};
    s.begin();
    s.runFor(100 * kSec);
    s.avail.insert("u1");
    s.visible.push_back(js("Casa", -60));
    CHECK(s.runUntilOn("u1", 80 * kSec));
    CHECK_EQ(s.joinsTo("u2"), 0);
  }
  {
    // Hotspot on while the home network works: never joined.
    Sim s;
    s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa"), jc("u2", WIFI_BACKUP, false, "Phone")};
    s.avail = {"u1", "u2"};
    s.visible = {js("Casa", -60), js("Phone", -30)};
    s.begin();
    CHECK(s.runUntilOn("u1", 30 * kSec));
    s.runFor(30 * kMin);
    CHECK_EQ(s.joinsTo("u2"), 0);
  }
  {
    // Only a backup stored: no home network to wait for.
    Sim s;
    s.creds = {jc("u2", WIFI_BACKUP, false, "Phone")};
    s.avail = {"u2"};
    s.visible = {js("Phone", -50)};
    s.begin();
    CHECK(s.runUntilOn("u2", 30 * kSec));
  }
}

static void testLeaveBackup() {
  {
    // On the backup: a scan every 60 s; a home network shows up and works: join it.
    Sim s;
    s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa"), jc("u2", WIFI_BACKUP, false, "Phone")};
    s.avail = {"u2"};
    s.visible = {js("Phone", -50)};
    s.begin(true);  // the chip restarted in an outage: the backup is allowed at once
    CHECK(s.runUntilOn("u2", 60 * kSec));
    s.avail.insert("u1");
    s.visible.push_back(js("Casa", -70));
    const uint32_t t0 = s.now;
    CHECK(s.runUntilOn("u1", 2 * kMin));
    CHECK(s.now - t0 <= kWifiBackupScanMs + 10 * kSec);  // "within about a minute"
    CHECK(s.connScans >= 1);
  }
  {
    // The home network is visible but its join fails: back to the backup at once, then retry
    // that SSID with backoff 10, 20, 40, 60 min, until the list revision changes.
    Sim s;
    s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa"), jc("u2", WIFI_BACKUP, false, "Phone")};
    s.avail = {"u2"};
    s.visible = {js("Phone", -50), js("Casa", -60)};
    s.begin(true);
    CHECK(s.runUntilOn("u2", 60 * kSec));
    const uint32_t onBackupAt = s.now;  // (the round before it tried u1 once, as a round does)
    s.runFor(3 * kMin);
    const uint32_t t1 = s.firstJoinTo("u1", onBackupAt);
    CHECK(t1 > 0);
    // Rejoined the backup right after the failed attempt.
    bool back = false;
    for (const auto &p : s.joins) {
      back = back || (p.second == "u2" && p.first > t1 && p.first <= t1 + kWifiJoinTimeoutMs + kSec);
    }
    CHECK(back);
    CHECK(s.j.inBackoff("Casa", s.now));
    s.runFor(150 * kMin);
    std::vector<uint32_t> tries;
    for (const auto &p : s.joins) {
      if (p.second == "u1" && p.first > onBackupAt) {
        tries.push_back(p.first);
      }
    }
    CHECK(tries.size() >= 4);
    if (tries.size() >= 4) {
      // Gaps: 10, 20, 40 min after each failure (15 s), plus up to one scan period.
      const uint32_t want[3] = {10 * kMin, 20 * kMin, 40 * kMin};
      for (int i = 0; i < 3; i++) {
        const uint32_t gap = tries[i + 1] - tries[i];
        CHECK(gap >= want[i] + kWifiJoinTimeoutMs);
        CHECK(gap <= want[i] + kWifiJoinTimeoutMs + kWifiBackupScanMs + 5 * kSec);
      }
    }
    // A new list revision: the SSID is retried at the next scan.
    s.setCreds(2);
    CHECK(!s.j.inBackoff("Casa", s.now));
    const uint32_t t2 = s.now;
    s.runFor(kWifiBackupScanMs + 5 * kSec);
    CHECK(s.firstJoinTo("u1", t2) > 0);
  }
  {
    // A home network the scan cannot see (hidden SSID) is tried directly when leaving too.
    Sim s;
    s.creds = {jc("u1", WIFI_PRIMARY, false, "Hidden"), jc("u2", WIFI_BACKUP, false, "Phone")};
    s.avail = {"u2"};
    s.visible = {js("Phone", -50)};
    s.begin(true);
    CHECK(s.runUntilOn("u2", 60 * kSec));
    s.avail.insert("u1");  // the hidden network comes back; the scan still cannot see it
    CHECK(s.runUntilOn("u1", 2 * kMin));
    CHECK(!s.joinActs.back().hasBssid);
  }
}

static void testIdleScans() {
  // Connected to a weak home network: the 15-minute scan waits for 30 s without input.
  Sim s;
  s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa")};
  s.avail = {"u1"};
  s.visible = {js("Casa", -80)};
  s.begin();
  CHECK(s.runUntilOn("u1", 30 * kSec));
  s.rssi = -80;
  // Someone uses the switch for 20 minutes: no scan while connected.
  for (uint32_t end = s.now + 20 * kMin; s.now < end;) {
    s.lastInput = s.now;
    s.edge = true;
    s.step(2 * kSec);
  }
  CHECK_EQ(s.connScans, 0);
  // Then 30 s without input: the scan starts, not before.
  const uint32_t quietFrom = s.lastInput;
  while (s.connScans == 0 && s.now < quietFrom + kMin) {
    s.step();
  }
  CHECK_EQ(s.connScans, 1);
  CHECK(s.now - quietFrom >= kWifiScanIdleMs);
  // An input edge while it runs stops it (its results never arrive).
  s.scanPending = false;
  s.lastInput = s.now;
  s.edge = true;
  const JoinAction a = s.step();
  CHECK_EQ(a.kind, JOIN_SCAN_STOP);
  // It is tried again once the switch is idle again.
  s.runFor(kWifiScanIdleMs + 2 * kSec);
  CHECK_EQ(s.connScans, 2);
  // Busy (an update, a console or Hue call) blocks a scan too.
  s.busy = true;
  s.runFor(40 * kMin);
  CHECK_EQ(s.connScans, 2);
  CHECK(s.connected && s.on == "u1");
}

static void testRoaming() {
  {
    // Below -70 dBm: a scan after 3 min, then 6 (nothing better doubles it); 10 dB stronger: move.
    Sim s;
    s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa"), jc("s1", WIFI_SECONDARY, false, "Ofi")};
    s.avail = {"u1", "s1"};
    s.visible = {js("Casa", -80)};
    s.begin();
    CHECK(s.runUntilOn("u1", 30 * kSec));
    s.rssi = -80;
    s.visible = {js("Casa", -80), js("Ofi", -72, 2)};  // 8 dB: not enough
    s.runFor(kWifiRoamScanMs + 5 * kSec);
    CHECK_EQ(s.connScans, 1);
    CHECK_EQ(s.joinsTo("s1"), 0);
    s.visible = {js("Casa", -80), js("Ofi", -70, 2)};  // 10 dB
    s.runFor(2 * kWifiRoamScanMs + 5 * kSec);
    CHECK_EQ(s.connScans, 2);
    CHECK(s.connected && s.on == "s1");
  }
  {
    // Good signal: no scan at all.
    Sim s;
    s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa"), jc("s1", WIFI_SECONDARY, false, "Ofi")};
    s.avail = {"u1"};
    s.visible = {js("Casa", -70)};
    s.begin();
    CHECK(s.runUntilOn("u1", 30 * kSec));
    s.rssi = -70;
    s.runFor(45 * kMin);
    CHECK_EQ(s.connScans, 0);
  }
  {
    // A mesh: another access point of the same SSID, 10 dB stronger.
    Sim s;
    s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa")};
    s.avail = {"u1"};
    s.visible = {js("Casa", -80, 1)};
    s.begin();
    CHECK(s.runUntilOn("u1", 30 * kSec));
    s.rssi = -80;
    s.visible = {js("Casa", -80, 1), js("Casa", -62, 4)};
    s.runFor(kWifiRoamScanMs + 5 * kSec);
    CHECK_EQ(s.joinActs.back().bssid[5], 4);
    CHECK_EQ(s.ap, 4);
  }
}

static void testRestarts() {
  {
    // No network at all: driver restart at 30 min, one chip restart at 60 min.
    Sim s;
    s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa")};
    s.begin();
    s.runFor(150 * kMin);
    CHECK(!s.driverRestarts.empty());
    CHECK(s.driverRestarts[0] >= kWifiDriverRestartMs && s.driverRestarts[0] < kWifiDriverRestartMs + kMin);
    CHECK_EQ(s.chipRestarts.size(), 1);
    CHECK(s.chipRestarts[0] >= kWifiChipRestartMs && s.chipRestarts[0] < kWifiChipRestartMs + kMin);
    // After it, the driver restarts keep their 30-minute rhythm (never give up).
    CHECK(s.driverRestarts.size() >= 3);
    // A round keeps going between them.
    CHECK(s.joinsTo("u1", 100 * kMin) > 10);
  }
  {
    // Not while an update waits for its confirmation.
    Sim s;
    s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa")};
    s.otaPending = true;
    s.begin();
    s.runFor(150 * kMin);
    CHECK_EQ(s.chipRestarts.size(), 0);
    CHECK(s.driverRestarts.size() >= 4);
  }
  {
    // The boot after the chip restart: no second one in the same outage.
    Sim s;
    s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa")};
    s.begin(true);
    s.runFor(150 * kMin);
    CHECK_EQ(s.chipRestarts.size(), 0);
  }
  {
    // A new outage after a network was joined may restart the chip again.
    Sim s;
    s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa")};
    s.begin(true);
    s.runFor(10 * kMin);
    s.avail = {"u1"};
    s.visible = {js("Casa", -60)};
    CHECK(s.runUntilOn("u1", 60 * kSec));
    s.avail.clear();
    s.visible.clear();
    s.drop();
    s.runFor(70 * kMin);
    CHECK_EQ(s.chipRestarts.size(), 1);
  }
  {
    // Never give up: two hours without a network, then only the hotspot: joined within a minute.
    Sim s;
    s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa"), jc("u2", WIFI_BACKUP, false, "Phone")};
    s.otaPending = true;  // (no chip restart in this run, to keep the clock simple)
    s.begin();
    s.runFor(120 * kMin);
    s.avail = {"u2"};
    s.visible = {js("Phone", -50)};
    const uint32_t t0 = s.now;
    CHECK(s.runUntilOn("u2", 2 * kMin));
    CHECK(s.now - t0 <= kMin);
  }
}

// The contract's starting values (hue-switch-console#101), pinned as literals.
static void testContractValues() {
  // The Round tunes #101's roam values for a portable switch (TIN-1972): -70 dBm, 3 min doubling to
  // 15, and a scan when the signal falls 10 dB.
  CHECK_EQ(kWifiPoorRssi, -70);
  CHECK_EQ(kWifiRoamMarginDb, 10);
  CHECK_EQ(kWifiTieDb, 5);
  CHECK_EQ(kWifiRoamScanMs, 3UL * 60 * 1000);
  CHECK_EQ(kWifiRoamScanMaxMs, 15UL * 60 * 1000);
  CHECK_EQ(kWifiRoamFallDb, 10);
  CHECK_EQ(kWifiRoamFallScanMs, 60UL * 1000);
  CHECK_EQ(kWifiBackupAfterMs, 3UL * 60 * 1000);
  CHECK_EQ(kWifiBackupScanMs, 60UL * 1000);
  CHECK_EQ(kWifiScanIdleMs, 30UL * 1000);
  CHECK_EQ(kWifiDriverRestartMs, 30UL * 60 * 1000);
  CHECK_EQ(kWifiChipRestartMs, 60UL * 60 * 1000);
  CHECK_EQ(kWifiLeaveBackoffMinMs, 10UL * 60 * 1000);
  CHECK_EQ(kWifiLeaveBackoffMaxMs, 60UL * 60 * 1000);
}

// A join that connects after the 15 s give-up, before the next attempt starts, is kept.
static void testLateJoin() {
  Sim s;
  s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa")};
  s.avail = {"u1"};
  s.joinDelay = kWifiJoinTimeoutMs + kSec;  // 16 s: after the give-up, inside the 2 s gap
  s.visible = {js("Casa", -60)};
  s.begin();
  CHECK(s.runUntilOn("u1", 30 * kSec));
  CHECK_EQ(s.joinsTo("u1"), 1);  // adopted, not killed by a second attempt
  char id[9];
  CHECK(s.j.takeJoined(id, sizeof(id)));
  CHECK_STR(id, "u1");
}

static uint8_t *apb(uint8_t n) {
  static uint8_t b[6];
  memset(b, 0, 6);
  b[5] = n;
  return b;
}

// TIN-1537 item 2: a refused access point is passed over in the next round (rotation), whatever
// the reason; every round still tries the credential once.
static void testRotation() {
  {
    Sim s;
    s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa")};
    s.avail = {"u1"};
    s.refuseAp = {1, 2};
    s.visible = {js("Casa", -60, 1), js("Casa", -65, 2), js("Casa", -70, 3)};
    s.begin();
    CHECK(s.runUntilOn("u1", 3 * kMin));
    CHECK_EQ(s.joinActs.size(), 3);
    if (s.joinActs.size() == 3) {
      CHECK_EQ(s.joinActs[0].bssid[5], 1);
      CHECK_EQ(s.joinActs[1].bssid[5], 2);
      CHECK_EQ(s.joinActs[2].bssid[5], 3);
    }
    CHECK_EQ(s.ap, 3);
    CHECK_EQ(s.j.apJoinFails("u1", apb(1)), 1);
    CHECK_EQ(s.j.apJoinFails("u1", apb(2)), 1);
    CHECK_EQ(s.j.apJoinFails("u1", apb(3)), 0);
    // Rotation failures never feed the roam window (F1).
    CHECK_EQ(s.j.apRoamFails("u1", apb(1)), 0);
  }
  {
    // Joining an access point clears its record.
    Sim s;
    s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa")};
    s.avail = {"u1"};
    s.refuseAp = {1};
    s.visible = {js("Casa", -60, 1)};
    s.begin();
    s.runFor(18 * kSec);  // one failed round (the join times out after 15 s)
    CHECK_EQ(s.j.apJoinFails("u1", apb(1)), 1);
    s.refuseAp.clear();
    CHECK(s.runUntilOn("u1", 2 * kMin));
    CHECK_EQ(s.j.apJoinFails("u1", apb(1)), 0);
  }
  {
    // Four refusing access points: three records per credential, the oldest goes.
    Sim s;
    s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa")};
    s.avail = {"u1"};
    s.refuseAp = {1, 2, 3, 4};
    s.visible = {js("Casa", -60, 1), js("Casa", -61, 2), js("Casa", -62, 3), js("Casa", -63, 4)};
    s.begin();
    while (s.joinActs.size() < 4 && s.now < 10 * kMin) {
      s.step();
    }
    s.runFor(kWifiJoinTimeoutMs + kSec);  // the fourth join fails too
    CHECK_EQ(s.joinActs.size(), 4);
    CHECK_EQ(s.j.apJoinFails("u1", apb(1)), 0);  // evicted
    CHECK_EQ(s.j.apJoinFails("u1", apb(2)), 1);
    CHECK_EQ(s.j.apJoinFails("u1", apb(4)), 1);
  }
}

// 0.19.1: a refusal ranks an access point last for kWifiApRefusedMs, not for a day.
struct FlakyDay {
  double onA = 0;   // share of the day on A, in %
  int offline = 0;  // seconds without a network
  int drops = 0;
  int refusals = 0;  // joins A refused
};

// A day next to A (1, -60 dBm), which refuses for the first `refuseS` seconds, and B (2, levelB),
// whose link drops every 60 to 240 s (or never).
static FlakyDay flakyDay(int8_t levelB, uint32_t refuseS, bool fast, bool drops = true) {
  std::mt19937 rng(7);
  std::uniform_int_distribution<uint32_t> life(60, 240);
  FlakyDay r;
  Sim s;
  s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa")};
  s.avail = {"u1"};
  s.visible = {js("Casa", -60, 1), js("Casa", levelB, 2)};
  s.refuseAp = {1};
  s.refuseFast = fast;
  s.begin();
  uint32_t dropAt = 0;
  int halvesOnA = 0;
  int halvesOff = 0;
  const uint32_t day = 24 * 60 * kMin;
  while (s.now < day) {
    if (s.now >= refuseS * kSec && !s.refuseAp.empty()) {
      s.refuseAp.clear();
      if (!s.connected && s.joinAp == 1) {
        s.joining.clear();  // a join it already refused does not come through later
      }
    }
    const bool refusing = !s.refuseAp.empty();
    const bool onB = s.connected && s.ap == 2;
    if (!onB) {
      dropAt = 0;
    } else if (!dropAt) {
      dropAt = s.now + life(rng) * kSec;
    } else if (drops && s.now >= dropAt) {
      s.drop();
      s.joining.clear();
      dropAt = 0;
      r.drops++;
    }
    s.rssi = s.ap == 1 ? -60 : levelB;
    const JoinAction a = s.step(500);
    r.refusals += a.kind == JOIN_CONNECT && a.bssid[5] == 1 && refusing;
    halvesOff += !s.j.connected();
    halvesOnA += s.j.connected() && s.ap == 1;
  }
  r.onA = 100.0 * halvesOnA / (day / 500);
  r.offline = halvesOff / 2;
  return r;
}

static void testRefusalDays() {
  // A was only starting: some minutes later the switch is back on it, with B very weak and with B
  // good enough that no scan ever looks for a stronger one.
  for (const int8_t b : {-86, -65}) {
    for (const bool fast : {true, false}) {
      const FlakyDay r = flakyDay(b, 20, fast);
      printf("  A refuses 20 s, B at %d, %s: %.1f%% on A, %d drops, %d s offline\n", b,
             fast ? "answers" : "timeouts", r.onA, r.drops, r.offline);
      CHECK(r.onA > 98);
      CHECK(r.drops <= 8);
      CHECK(r.offline < 120);
    }
  }
  // A refuses for ever: B carries the switch, and A costs at most one try per window (a round: the
  // join, 2 s of pause and the scan), beside the failed moves (at most 20 a day).
  for (const int8_t b : {-86, -65}) {
    for (const bool fast : {true, false}) {
      const FlakyDay r = flakyDay(b, 2 * 86400, fast);
      printf("  A always refuses, B at %d, %s: %d drops, %d refusals, %d s offline\n", b,
             fast ? "answers" : "timeouts", r.drops, r.refusals, r.offline);
      CHECK_EQ(r.onA, 0);
      CHECK(r.refusals <= 86400 / 300 + 20);
      CHECK(r.offline <= r.drops * 5 + r.refusals * (fast ? 5 : 19));
    }
    // A steady B: no outage, so only failed moves cost time.
    const FlakyDay q = flakyDay(b, 2 * 86400, false, false);
    printf("  A always refuses, steady B at %d, timeouts: %d refusals, %d s offline\n", b, q.refusals, q.offline);
    CHECK(q.offline <= 20 + q.refusals * 19);
    CHECK(q.refusals <= 20);
  }
}

// Steps until cond() or `limit` ms pass; safe across the clock's wrap.
static bool stepUntil(Sim &s, uint32_t limit, const std::function<bool()> &cond) {
  const uint32_t from = s.now;
  while (s.now - from < limit) {
    s.step();
    if (cond()) {
      return true;
    }
  }
  return false;
}

// Drops the link; the access point it is on afterwards (0: none in 5 minutes).
static int dropAndRejoin(Sim &s) {
  s.drop();
  s.joining.clear();
  s.step();
  return stepUntil(s, 5 * kMin, [&] { return s.j.connected(); }) ? s.ap : 0;
}

// The window, from the latest refusal, at start times around the clock's wrap.
static void testRefusalWindow(uint32_t start) {
  Sim s;
  s.now = start;
  s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa")};
  s.avail = {"u1"};
  s.refuseAp = {1, 2};
  s.visible = {js("Casa", -60, 1), js("Casa", -65, 2)};
  s.begin();
  // Both refuse for 100 s: they take turns.
  stepUntil(s, 100 * kSec, [] { return false; });
  CHECK(s.joinActs.size() >= 4);
  uint32_t last1 = start;
  for (size_t i = 0; i < s.joinActs.size(); i++) {
    CHECK_EQ(s.joinActs[i].bssid[5], i % 2 ? 2 : 1);
    if (s.joinActs[i].bssid[5] == 1) {
      last1 = s.joins[i].first + kWifiJoinTimeoutMs;  // when that refusal ends
    }
  }
  s.refuseAp = {1};
  CHECK(stepUntil(s, kMin, [&] { return s.j.connected(); }));
  CHECK_EQ(s.ap, 2);
  s.refuseAp.clear();
  s.rssi = -65;
  for (size_t i = 0; i < s.joinActs.size(); i++) {
    if (s.joinActs[i].bssid[5] == 1) {
      last1 = s.joins[i].first + kWifiJoinTimeoutMs;
    }
  }
  const uint8_t fails = s.j.apJoinFails("u1", apb(1));
  CHECK(fails >= 2);
  // An outage inside the window, more than 5 minutes after the first refusal: still last.
  CHECK(last1 - start > kMin);
  while (s.now - last1 < 270 * kSec) {
    s.step();
  }
  CHECK_EQ(dropAndRejoin(s), 2);
  while (s.now - last1 < 300 * kSec + kSec) {
    s.step();
  }
  // The window is over. The count for the transmit power is not: the next join uses it.
  CHECK_EQ(s.j.apJoinFails("u1", apb(1)), fails);
  CHECK_EQ(dropAndRejoin(s), 1);
  CHECK_EQ(s.joinActs.back().apFails, fails);
  CHECK_EQ(s.j.apJoinFails("u1", apb(1)), 0);  // joined: the record goes
}

static void testRefusalRank() {
  testRefusalWindow(0);
  testRefusalWindow(UINT32_MAX - 30 * kSec);   // wraps between refusals
  testRefusalWindow(UINT32_MAX - 200 * kSec);  // wraps inside the window
  testRefusalWindow(UINT32_MAX - 385 * kSec);  // wraps about when it ends
  {
    // The first tick after the window already finds the link gone (light sleep): signal decides.
    Sim s;
    s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa")};
    s.avail = {"u1"};
    s.refuseAp = {1};
    s.visible = {js("Casa", -60, 1), js("Casa", -65, 2)};
    s.begin();
    CHECK(s.runUntilOn("u1", kMin));
    CHECK_EQ(s.ap, 2);
    s.refuseAp.clear();
    s.drop();
    s.joining.clear();
    s.step(6 * kMin);
    CHECK(stepUntil(s, kMin, [&] { return s.j.connected(); }));
    CHECK_EQ(s.ap, 1);
  }
  {
    // Rounds longer than a third of the window (five more networks that never answer) and three
    // access points that refuse: the fourth still gets its turn.
    Sim s;
    s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa"),       jc("u2", WIFI_PRIMARY, true, "B"),
               jc("u3", WIFI_SECONDARY, false, "C"),        jc("u4", WIFI_SECONDARY, true, "D"),
               jc("u5", WIFI_PRIMARY, false, "E", true),    jc("u6", WIFI_SECONDARY, false, "F", true),
               jc("u7", WIFI_SECONDARY, false, "G", true)};
    s.avail = {"u1"};
    s.refuseAp = {1, 2, 3};
    s.visible = {js("Casa", -50, 1), js("Casa", -55, 2), js("Casa", -60, 3), js("Casa", -65, 4)};
    s.begin();
    CHECK(s.runUntilOn("u1", 8 * kMin));
    CHECK_EQ(s.ap, 4);
  }
  {
    // On the backup, tries for home are 10 minutes or more apart: the second one takes the other
    // access point, not the one that refused.
    Sim s;
    s.creds = {jc("c1", WIFI_PRIMARY, false, "Casa"), jc("u2", WIFI_BACKUP, false, "Phone")};
    s.avail = {"u2"};
    s.visible = {js("Phone", -50, 9)};
    s.begin(true);
    CHECK(s.runUntilOn("u2", kMin));
    s.avail.insert("c1");
    s.refuseAp = {1};
    s.visible = {js("Phone", -50, 9), js("Casa", -60, 1), js("Casa", -65, 2)};
    CHECK(s.runUntilOn("c1", 15 * kMin));
    CHECK_EQ(s.ap, 2);
  }
  {
    // A failed move after a refusal does not make the rank last longer: it ends 5 minutes after the
    // refusal, not after the move.
    Sim s;
    s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa")};
    s.avail = {"u1"};
    s.refuseAp = {2};
    s.visible = {js("Casa", -80, 1), js("Casa", -62, 2)};
    s.rssi = -80;
    s.begin();
    CHECK(stepUntil(s, kMin, [&] { return s.j.apJoinFails("u1", apb(2)) == 1; }));
    const uint32_t refusedAt = s.now;
    CHECK(stepUntil(s, 5 * kMin, [&] { return s.j.apRoamFails("u1", apb(2)) == 1; }));
    CHECK(s.now - refusedAt > 2 * kMin);  // the move failed well after the refusal, inside its window
    CHECK(s.now - refusedAt < kWifiApRefusedMs - 30 * kSec);
    CHECK(stepUntil(s, 30 * kSec, [&] { return s.j.connected(); }));
    CHECK_EQ(s.ap, 1);
    s.refuseAp.clear();
    while (s.now - refusedAt < kWifiApRefusedMs + kSec) {
      s.step();
    }
    CHECK_EQ(s.j.apJoinFails("u1", apb(2)), 1);  // no other refusal meanwhile
    CHECK_EQ(dropAndRejoin(s), 2);
  }
  {
    // A failed move keeps its own wait (15 minutes, then 30) when a refusal's window ends.
    Sim s;
    s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa")};
    s.avail = {"u1"};
    s.refuseAp = {2};
    s.visible = {js("Casa", -80, 1)};
    s.begin();
    CHECK(s.runUntilOn("u1", 30 * kSec));
    s.rssi = -80;
    s.visible = {js("Casa", -80, 1), js("Casa", -62, 2)};
    CHECK(stepUntil(s, 5 * kMin, [&] { return s.j.apRoamFails("u1", apb(2)) == 1; }));
    const uint32_t moveAt = s.now;
    CHECK(stepUntil(s, 30 * kSec, [&] { return s.j.connected(); }));
    CHECK_EQ(dropAndRejoin(s), 1);  // refused by 2 in the first round, then back on 1
    CHECK_EQ(s.j.apJoinFails("u1", apb(2)), 1);
    const size_t n = s.joinActs.size();
    while (s.now - moveAt < 15 * kMin) {
      s.step();
    }
    CHECK_EQ(s.joinActs.size(), n);  // no move inside the wait
    CHECK_EQ(s.j.apRoamFails("u1", apb(2)), 1);
    CHECK(stepUntil(s, 20 * kMin, [&] { return s.j.apRoamFails("u1", apb(2)) == 2; }));
    CHECK_EQ(s.joinActs[n].apFails, 2);  // both failures still raise the join's power
    const uint32_t again = s.now;
    const size_t m = s.joinActs.size() + 1;  // and the way back
    while (s.now - again < 30 * kMin) {
      s.step();
    }
    CHECK(s.joinActs.size() <= m);
  }
}

// TIN-1972: the Round is carried between rooms. A signal that stays 10 dB below the best it held
// looks around within about a minute, even above -70 dBm; a short dip or swing does not; with
// nothing better the fall scans back off (1, 2, 4, 8, 15 min) and the level becomes the new normal;
// a stopped scan or a refused move keeps the fall; a poor signal scans less and less often.
static Sim portableSim(int8_t rssi) {
  Sim s;
  s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa")};
  s.avail = {"u1"};
  s.rssi = rssi;
  s.visible = {js("Casa", rssi, 1)};
  s.begin();
  CHECK(s.runUntilOn("u1", 30 * kSec));
  return s;
}

static void testPortableRoam() {
  {
    Sim s = portableSim(-45);
    s.runFor(5 * kMin);
    CHECK_EQ(s.connScans, 0);  // strong and steady: no scan
    // A few seconds at -70 (a hand over the antenna): no scan.
    s.rssi = -70;
    s.runFor(5 * kSec);
    s.rssi = -45;
    s.runFor(2 * kMin);
    CHECK_EQ(s.connScans, 0);
    // Carried to another room: -60, above -70, but 15 dB below its best. A node there is at -48.
    s.rssi = -60;
    s.visible = {js("Casa", -60, 1), js("Casa", -48, 2)};
    s.runFor(2 * kMin);
    CHECK_EQ(s.connScans, 1);
    CHECK(s.connected && s.ap == 2);
  }
  {
    // Fallen with nothing better: scans 1, 2, 4, 8, 15 min apart, then the level is the new
    // normal (no more fall scans); a further 10 dB fall scans again.
    Sim s = portableSim(-45);
    s.runFor(1 * kMin);
    s.rssi = -58;
    s.visible = {js("Casa", -58, 1)};
    s.runFor(40 * kMin);
    CHECK_EQ(s.connScans, 5);
    s.runFor(30 * kMin);
    CHECK_EQ(s.connScans, 5);
    s.rssi = -69;
    s.visible = {js("Casa", -69, 1)};
    s.runFor(2 * kMin);
    CHECK_EQ(s.connScans, 6);
  }
  {
    // Carried twice: -60 with nothing better for 15 min (the gap has grown), then to a room at -80
    // with a node at -45. The second fall starts the gaps over: the move within 2 min.
    Sim s = portableSim(-45);
    s.runFor(1 * kMin);
    s.rssi = -60;
    s.visible = {js("Casa", -60, 1)};
    s.runFor(15 * kMin);
    s.rssi = -80;
    s.visible = {js("Casa", -80, 1), js("Casa", -45, 2)};
    s.runFor(2 * kMin);
    CHECK(s.connected && s.ap == 2);
  }
  {
    // A signal that swings 12 dB (a door, people) without moving: the fall scans back off as with a
    // steady fall, so it never scans every minute.
    Sim s = portableSim(-45);
    s.runFor(1 * kMin);
    for (int i = 0; i < 40; i++) {
      s.rssi = -57;
      s.runFor(60 * kSec);
      s.rssi = -45;
      s.runFor(30 * kSec);
    }
    CHECK(s.connScans <= 8);
  }
  {
    // Busy (a console or Hue call) during the fall scan: stopped, tried again, then the move.
    Sim s = portableSim(-45);
    s.runFor(1 * kMin);
    s.rssi = -60;
    s.visible = {js("Casa", -60, 1), js("Casa", -48, 2)};
    while (s.connScans == 0 && s.now < 10 * kMin) {
      s.step();
    }
    CHECK_EQ(s.connScans, 1);
    s.busy = true;  // a call starts while the scan runs
    s.runFor(10 * kSec);
    CHECK(s.scanStops >= 1);
    CHECK(s.connected && s.ap == 1);
    s.busy = false;
    s.runFor(3 * kMin);
    CHECK(s.connected && s.ap == 2);
  }
  {
    // A refused move: back to the same access point, the fall still pending, the next fall scan
    // takes the other node once the window for the refusing one is over or another qualifies.
    Sim s = portableSim(-45);
    s.refuseAp = {2};
    s.runFor(1 * kMin);
    s.rssi = -60;
    s.visible = {js("Casa", -60, 1), js("Casa", -48, 2), js("Casa", -49, 3)};
    s.runFor(5 * kMin);
    CHECK_EQ(s.j.apRoamFails("u1", apb(2)), 1);
    CHECK(s.connected && s.ap == 3);
  }
  {
    // Poor with nothing better: scans after 3, then 6, 12, 15, 15 min.
    Sim s = portableSim(-78);
    s.runFor(51 * kMin + 30 * kSec);
    CHECK_EQ(s.connScans, 5);
  }
}

// 0.18.2: a failed command while the signal is poor scans at once, even while the person keeps
// touching and a request is in flight, and the move follows; with a good signal it does nothing.
static void testUrgentRoam() {
  {
    Sim s = portableSim(-45);
    s.runFor(2 * kMin);
    // Carried to a far room: -76, a node at -48 is close. The person keeps tapping (every 5 s) and a
    // request is always in flight: the normal rules would never scan.
    s.rssi = -76;
    s.visible = {js("Casa", -76, 1), js("Casa", -48, 2)};
    s.busy = true;
    for (int i = 0; i < 4 && !(s.connected && s.ap == 2); i++) {
      s.lastInput = s.now;
      s.edge = true;
      s.urgent = true;  // that tap failed
      s.runFor(5 * kSec);
    }
    s.runFor(10 * kSec);
    CHECK(s.connected && s.ap == 2);
  }
  {
    // One failed tap right after being carried: the move within about 10 s, judged on the current
    // signal (the smoothed one still lags at about -55).
    Sim s = portableSim(-45);
    s.runFor(2 * kMin);
    s.rssi = -76;
    s.visible = {js("Casa", -76, 1), js("Casa", -48, 2)};
    s.lastInput = s.now;
    s.urgent = true;
    s.runFor(10 * kSec);
    CHECK(s.connected && s.ap == 2);
  }
  {
    // No touch for a minute (nobody there): a failed background request scans nothing urgent.
    Sim s = portableSim(-45);
    s.runFor(2 * kMin);
    s.rssi = -76;
    s.visible = {js("Casa", -76, 1), js("Casa", -48, 2)};
    s.lastInput = s.now - 2 * kMin;
    s.busy = true;
    s.urgent = true;
    s.runFor(5 * kSec);
    CHECK_EQ(s.connScans, 0);
  }
  {
    // An update over Wi-Fi: no urgent scan, no move.
    Sim s = portableSim(-45);
    s.runFor(2 * kMin);
    s.rssi = -76;
    s.visible = {js("Casa", -76, 1), js("Casa", -48, 2)};
    s.updating = true;
    s.busy = true;
    s.lastInput = s.now;
    s.urgent = true;
    s.runFor(30 * kSec);
    CHECK_EQ(s.connScans, 0);
    CHECK(s.ap == 1);
  }
  {
    // An update starts while an urgent is pending, or while the urgent scan runs: no move.
    Sim s = portableSim(-45);
    s.runFor(2 * kMin);
    s.rssi = -76;
    s.visible = {js("Casa", -76, 1), js("Casa", -48, 2)};
    s.busy = true;        // a request in flight: no ordinary scan in the meantime
    s.runFor(25 * kSec);
    s.lastInput = s.now;
    s.urgent = true;
    s.step();             // the urgent scan starts
    s.updating = true;    // the download starts before the result
    s.runFor(20 * kSec);
    CHECK(s.ap == 1);
    CHECK(s.scanStops >= 1);
  }
  {
    // An urgent scan cut by a drop: after the rejoin, an ordinary scan still stops on a touch.
    Sim s = portableSim(-45);
    s.runFor(2 * kMin);
    s.rssi = -76;
    s.visible = {js("Casa", -76, 1)};
    s.lastInput = s.now;
    s.urgent = true;
    while (s.connScans == 0 && s.now < 10 * kMin) {
      s.step();
    }
    s.drop();
    s.runFor(1 * kMin);  // the rejoin
    CHECK(s.connected);
    s.rssi = -78;
    const int stops = s.scanStops;
    const int scans = s.connScans;
    while (s.connScans == scans && s.now < 30 * kMin) {
      s.step();
    }
    s.edge = true;
    s.lastInput = s.now;
    s.step();
    CHECK(s.scanStops > stops);
  }
  {
    // Urgent scans with nothing better do not use up the normal schedule: after six of them, left
    // alone, the switch still finds a node on the normal fall schedule.
    Sim s = portableSim(-45);
    s.runFor(2 * kMin);
    s.rssi = -60;
    s.visible = {js("Casa", -60, 1)};
    for (int i = 0; i < 6; i++) {
      s.lastInput = s.now;
      s.urgent = true;
      s.runFor(25 * kSec);
    }
    s.visible = {js("Casa", -60, 1), js("Casa", -45, 2)};
    s.runFor(4 * kMin);
    CHECK(s.connected && s.ap == 2);
  }
  {
    // A good signal: a failed command scans nothing (the problem is not the access point).
    Sim s = portableSim(-45);
    s.runFor(2 * kMin);
    s.lastInput = s.now;
    s.urgent = true;
    s.runFor(10 * kSec);
    CHECK_EQ(s.connScans, 0);
  }
  {
    // At most one urgent scan per 20 s, however many taps fail.
    Sim s = portableSim(-78);
    s.runFor(30 * kSec);
    const int before = s.connScans;
    for (int i = 0; i < 20; i++) {  // a failed tap every second for 20 s
      s.lastInput = s.now;
      s.edge = true;
      s.urgent = true;
      s.runFor(1 * kSec);
    }
    CHECK(s.connScans - before <= 2);
    CHECK(s.connScans - before >= 1);
  }
}

// TIN-1537 item 3: a refused move waits 15, 30, 60, 120, 120 min before that access point is a
// roam target again; the switch goes back to the exact access point it left, without a scan.
static void testRoamBackoff() {
  {
    Sim s;
    s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa")};
    s.avail = {"u1"};
    s.refuseAp = {2};
    s.visible = {js("Casa", -80, 1)};
    s.begin();
    CHECK(s.runUntilOn("u1", 30 * kSec));
    s.rssi = -80;
    s.visible = {js("Casa", -80, 1), js("Casa", -62, 2)};
    const uint32_t t0 = s.now;
    s.runFor(7 * 60 * kMin);
    std::vector<uint32_t> tries;
    bool backDirect = true;
    for (size_t i = 0; i < s.joinActs.size(); i++) {
      const JoinAction &a = s.joinActs[i];
      if (a.bssid[5] == 2) {
        tries.push_back(s.joins[i].first);
        // The next join is back to access point 1 of u1, with its BSSID.
        backDirect = backDirect && i + 1 < s.joinActs.size() && s.joinActs[i + 1].hasBssid &&
                     s.joinActs[i + 1].bssid[5] == 1 && strcmp(s.joinActs[i + 1].id, "u1") == 0;
      }
    }
    CHECK(backDirect);
    CHECK(tries.size() >= 6);
    if (tries.size() >= 6) {
      CHECK(tries[0] > t0);
      const uint32_t want[5] = {15 * kMin, 30 * kMin, 60 * kMin, 120 * kMin, 120 * kMin};
      for (int i = 0; i < 5; i++) {
        const uint32_t gap = tries[i + 1] - tries[i];
        // The retry is the first roam scan after the window: poor-signal scans run every 3 min
        // after the rejoin, doubling up to 15 while the target waits in its window.
        if (gap < want[i] || gap > want[i] + kWifiRoamScanMaxMs + 2 * kMin) {
          fprintf(stderr, "  roam retry %d after %lu s, want about %lu s\n", i + 1, (unsigned long)(gap / kSec),
                  (unsigned long)(want[i] / kSec));
        }
        CHECK(gap >= want[i]);
        CHECK(gap <= want[i] + kWifiRoamScanMaxMs + 2 * kMin);
      }
    }
    CHECK(s.j.apRoamFails("u1", apb(2)) >= 6);
    CHECK_EQ(s.j.apJoinFails("u1", apb(2)), 0);  // F1: apart from rotation
    // The access point works again: the next try moves there and the record goes.
    s.refuseAp.clear();
    s.runFor(125 * kMin);
    CHECK_EQ(s.ap, 2);
    CHECK_EQ(s.j.apRoamFails("u1", apb(2)), 0);
  }
  {
    // A mesh: the best access point is in its window; the next one that qualifies is taken.
    Sim s;
    s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa")};
    s.avail = {"u1"};
    s.refuseAp = {2};
    s.visible = {js("Casa", -80, 1)};
    s.begin();
    CHECK(s.runUntilOn("u1", 30 * kSec));
    s.rssi = -80;
    s.visible = {js("Casa", -80, 1), js("Casa", -55, 2), js("Casa", -66, 3)};
    // A failed move to 2, then the next roam scan (3 min after the rejoin) takes 3.
    while (s.j.apRoamFails("u1", apb(2)) < 1 && s.now < 3 * 60 * kMin) {
      s.step();
    }
    CHECK_EQ(s.j.apRoamFails("u1", apb(2)), 1);
    const size_t n = s.joinActs.size();
    s.runFor(kWifiRoamScanMs + 1 * kMin);
    CHECK(s.joinActs.size() > n);
    if (s.joinActs.size() > n) {
      // After the rejoin to 1, the move goes to 3.
      CHECK_EQ(s.joinActs.back().bssid[5], 3);
      CHECK_EQ(s.ap, 3);
    }
  }
  {
    // A day without a new failure: the record is forgotten (escalation starts over).
    Sim s;
    s.creds = {jc("u1", WIFI_PRIMARY, false, "Casa")};
    s.avail = {"u1"};
    s.refuseAp = {2};
    s.visible = {js("Casa", -80, 1)};
    s.begin();
    CHECK(s.runUntilOn("u1", 30 * kSec));
    s.rssi = -80;
    s.visible = {js("Casa", -80, 1), js("Casa", -62, 2)};
    s.runFor(16 * kMin);
    CHECK_EQ(s.j.apRoamFails("u1", apb(2)), 1);
    s.rssi = -60;  // good signal: no roam scans
    s.runFor(25 * 60 * kMin);
    CHECK_EQ(s.j.apRoamFails("u1", apb(2)), 0);
  }
}

// TIN-1537 item 7: the held id stays while the switch leaves it.
static void testHeldId() {
  Sim s;
  s.creds = {jc("c1", WIFI_PRIMARY, false, "Casa"), jc("u2", WIFI_BACKUP, false, "Phone")};
  s.avail = {"u2"};
  s.visible = {js("Phone", -50)};
  s.begin(true);
  CHECK_STR(s.j.heldId(), "");
  CHECK(s.runUntilOn("u2", 60 * kSec));
  CHECK_STR(s.j.heldId(), "u2");
  s.visible.push_back(js("Casa", -60, 3));
  bool sawLeave = false;
  for (int i = 0; i < 400 && !sawLeave; i++) {
    s.step();
    if (s.j.phase() == WifiJoin::P_LEAVE) {
      sawLeave = true;
      CHECK_STR(s.j.connectedId(), "");
      CHECK_STR(s.j.heldId(), "u2");
    }
  }
  CHECK(sawLeave);
  s.runFor(30 * kSec);  // the leave fails: back on the backup
  CHECK_STR(s.j.heldId(), "u2");
  s.avail.insert("c1");
  s.setCreds(2);  // a new revision: no backoff
  CHECK(s.runUntilOn("c1", 3 * kMin));
  CHECK_STR(s.j.heldId(), "c1");
  // Its id goes from the list: no held id.
  s.creds = {jc("u2", WIFI_BACKUP, false, "Phone")};
  s.setCreds(3);
  CHECK_STR(s.j.heldId(), "");
}

int main() {
  testContractValues();
  testLateJoin();
  testRanking();
  testBackupDelay();
  testLeaveBackup();
  testIdleScans();
  testRoaming();
  testPortableRoam();
  testUrgentRoam();
  testRestarts();
  testRotation();
  testRefusalRank();
  testRefusalDays();
  testRoamBackoff();
  testHeldId();
  if (gFailures) {
    fprintf(stderr, "test_wifi_join: %d of %d checks failed\n", gFailures, gChecks);
    return 1;
  }
  printf("test_wifi_join: %d checks ok\n", gChecks);
  return 0;
}
