// Host tests for the time on each access point (wifi_ap_time.h, contract
// tineira/hue-switch-console#124). No board: see run.sh.

#include <stdio.h>
#include <string.h>

#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "wifi_ap_time.h"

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

#define CHECK_STR(got, want)                                                                  \
  do {                                                                                        \
    gChecks++;                                                                                \
    const std::string g_ = (got), w_ = (want);                                                \
    if (g_ != w_) {                                                                           \
      gFailures++;                                                                            \
      fprintf(stderr, "%s:%d: got \"%s\", want \"%s\"\n", __FILE__, __LINE__, g_.c_str(), w_.c_str()); \
    }                                                                                         \
  } while (0)

static const uint64_t S = 1000000ULL;
static const uint8_t A[6] = {0xde, 0xad, 0xbe, 0xa0, 0x0b, 0x0c};
static const uint8_t B[6] = {0xde, 0xad, 0xbe, 0xb0, 0x0b, 0x0c};
static const uint8_t kZero[6] = {};

static std::string query(WifiApTime t, uint32_t boot = 0x1a2b) {
  t.boot = boot;
  char out[kWifiApQueryMax];
  CHECK(wifiApQuery(out, sizeof(out), t));
  return out;
}

static uint64_t total(const WifiApTime &t) {
  uint64_t s = static_cast<uint64_t>(t.noWifi) + t.otherSeconds + t.waiting;
  for (int i = 0; i < t.n; i++) {
    s += t.ap[i].seconds;
  }
  return s;
}

static void join(WifiApTime &t, uint64_t us, const uint8_t *bssid, int rssi) {
  wifiApOnAssociated(t, us, bssid);
  wifiApOnGotIp(t, us);
  wifiApSample(t, us, bssid, rssi);
}

static void testJoinMoveDrop() {
  WifiApTime t;
  CHECK_STR(query(t), "&boot=00001a2b&no_wifi=0");
  // The first join is time without Wi-Fi, the wait for the IP included.
  wifiApOnAssociated(t, 3 * S, A);
  CHECK_STR(query(t), "&boot=00001a2b&no_wifi=3");
  wifiApOnGotIp(t, 5 * S);
  wifiApSample(t, 5 * S, A, -50);
  // Joined, no whole second yet: `ap` without `aps`.
  CHECK_STR(query(t), "&boot=00001a2b&ap=a00b0c&no_wifi=5");
  wifiApSample(t, 15 * S, A, -60);  // 10 s at the last known -50
  wifiApSample(t, 25 * S, A, -60);  // 10 s at -60
  CHECK_STR(query(t), "&boot=00001a2b&ap=a00b0c&aps=a00b0c.20.1100&no_wifi=5");
  // A move: leave, associate, IP.
  wifiApOnLeft(t, 25 * S, -61);
  wifiApOnAssociated(t, 26 * S, B);
  wifiApOnGotIp(t, 27 * S);
  wifiApSample(t, 27 * S, B, -40);
  wifiApCredit(t, 37 * S);
  CHECK_STR(query(t), "&boot=00001a2b&ap=b00b0c&aps=a00b0c.20.1100,b00b0c.10.400&no_wifi=7");
  // A drop: no `ap`; failed joins after it stay without Wi-Fi.
  wifiApOnLeft(t, 37 * S, -40);
  wifiApOnLeft(t, 40 * S, 0);
  wifiApOnAssociated(t, 41 * S, A);
  wifiApOnLeft(t, 47 * S, -70);
  CHECK_STR(query(t), "&boot=00001a2b&aps=a00b0c.20.1100,b00b0c.10.400&no_wifi=17");
  // Back on the first: its totals go on.
  join(t, 47 * S, A, -70);
  wifiApCredit(t, 48 * S);
  CHECK_STR(query(t), "&boot=00001a2b&ap=a00b0c&aps=a00b0c.21.1170,b00b0c.10.400&no_wifi=17");
  CHECK(total(t) == 48);
}

static void testDriverMoves() {
  // Associated elsewhere while still joined.
  WifiApTime t;
  join(t, 0, A, -80);
  wifiApOnAssociated(t, 10 * S, B);
  CHECK(t.joined);
  wifiApSample(t, 12 * S, B, -45);
  wifiApCredit(t, 20 * S);
  CHECK_STR(query(t), "&boot=00001a2b&ap=b00b0c&aps=a00b0c.10.800,b00b0c.10.450&no_wifi=0");
  // The same one again: nothing is lost and the signal stays.
  wifiApOnAssociated(t, 21 * S, B);
  wifiApCredit(t, 22 * S);
  CHECK(t.waiting == 0 && t.ap[1].seconds == 12);
  // No event at all: the loop's reading shows the new access point.
  wifiApSample(t, 30 * S, A, -80);
  wifiApCredit(t, 31 * S);
  CHECK_STR(query(t), "&boot=00001a2b&ap=a00b0c&aps=a00b0c.11.880,b00b0c.20.900&no_wifi=0");
}

static void testReadings() {
  WifiApTime t;
  join(t, 0, A, -50);
  // Not readings: time goes on at the last known signal.
  wifiApSample(t, 1 * S, A, 0);
  wifiApSample(t, 2 * S, A, -128);
  wifiApSample(t, 3 * S, kZero, -90);
  wifiApSample(t, 4 * S, nullptr, -90);
  wifiApCredit(t, 5 * S);
  CHECK(t.n == 1 && t.ap[0].seconds == 5 && t.ap[0].sum == 250);
  // A reading taken just before a drop and noted after it does not join again.
  wifiApOnLeft(t, 5 * S, 0);
  wifiApSample(t, 5 * S, A, -50);
  wifiApCredit(t, 9 * S);
  CHECK(!t.joined && t.noWifi == 4 && t.ap[0].seconds == 5);
  // Seconds before the first reading take that reading.
  wifiApOnAssociated(t, 9 * S, B);
  wifiApSample(t, 9 * S, A, -50);  // late, from the old link: still on its way to B
  wifiApOnGotIp(t, 9 * S);
  wifiApCredit(t, 12 * S);
  CHECK(t.waiting == 3 && t.n == 1 && total(t) == 12);
  CHECK_STR(query(t), "&boot=00001a2b&ap=b00b0c&aps=a00b0c.5.250&no_wifi=4");
  wifiApSample(t, 13 * S, B, -30);
  CHECK(t.waiting == 0 && t.ap[1].seconds == 4 && t.ap[1].sum == 120);
  wifiApOnLeft(t, 13 * S, 0);
  // No reading before the link ended: the disconnect's, else the average so far, else no Wi-Fi.
  static const uint8_t C[6] = {1, 2, 3, 4, 5, 6};
  wifiApOnAssociated(t, 13 * S, C);
  wifiApOnGotIp(t, 13 * S);
  wifiApOnLeft(t, 15 * S, 0);
  CHECK(t.n == 2 && t.noWifi == 6);
  wifiApOnGotIp(t, 15 * S);  // the IP back on the same association
  wifiApOnLeft(t, 17 * S, -60);
  CHECK(t.n == 3 && t.ap[2].seconds == 2 && t.ap[2].sum == 120 && t.noWifi == 6);
  wifiApOnGotIp(t, 17 * S);
  wifiApOnLeft(t, 20 * S, 0);
  CHECK(t.ap[2].seconds == 5 && t.ap[2].sum == 300);
  // Joined before the events were followed: the loop's reading names the access point.
  WifiApTime u;
  wifiApOnGotIp(u, 2 * S);
  CHECK_STR(query(u), "&boot=00001a2b&no_wifi=2");
  wifiApSample(u, 4 * S, A, -55);
  CHECK_STR(query(u), "&boot=00001a2b&ap=a00b0c&aps=a00b0c.2.110&no_wifi=2");
  // A renewed address changes nothing.
  wifiApOnGotIp(u, 5 * S);
  CHECK(u.joined && u.signal == 55 && u.ap[0].seconds == 3);
}

static void testFractions() {
  // Moves every 0.7 s: each second counted once, and an average always within the signal's range.
  WifiApTime t;
  uint64_t us = 0;
  for (int i = 0; i < 10000; i++, us += 700000) {
    if (i % 5 == 4) {
      wifiApOnLeft(t, us, -90);
    } else {
      join(t, us, i % 2 ? A : B, i % 2 ? -127 : -1);
    }
  }
  wifiApCredit(t, us);
  CHECK(total(t) == us / S);
  CHECK(t.n == 2);
  for (int i = 0; i < t.n; i++) {
    CHECK(t.ap[i].sum >= t.ap[i].seconds && t.ap[i].sum <= 127ULL * t.ap[i].seconds);
  }
  // Never backwards.
  const uint32_t before = t.noWifi;
  wifiApCredit(t, us - 5 * S);
  CHECK(t.noWifi == before && t.creditedTo == us / S);
  CHECK(total(t) == us / S);
}

static void testClock() {
  // Past 2^32 ms (49.7 days), where millis() wraps, and 2^32 us.
  WifiApTime t;
  join(t, 0, A, -50);
  const uint64_t wrap = 4294967296ULL * 1000ULL;
  wifiApSample(t, wrap - S / 2, A, -50);
  wifiApSample(t, wrap + S, A, -50);
  CHECK(t.ap[0].seconds == 4294968 && t.ap[0].sum == 4294968ULL * 50);
  // One long sleep: an hour in one step, at the signal known before it.
  wifiApSample(t, wrap + 3601 * S, A, -90);
  CHECK(t.ap[0].seconds == 4294968 + 3600);
  CHECK(t.ap[0].sum == (4294968ULL + 3600) * 50);
  // Ten years on.
  wifiApCredit(t, 315360000ULL * S);
  CHECK(total(t) == 315360000ULL);
}

static void apN(uint8_t out[6], uint8_t n) {
  const uint8_t b[6] = {0x02, 0x11, 0x22, 0, 0, n};
  memcpy(out, b, 6);
}

static void testMoreThanSix() {
  WifiApTime t;
  uint64_t now = 0;
  uint8_t b[6];
  // Seconds 60, 50, 10, 40, 30, 20 on 1 to 6.
  const int secs[6] = {60, 50, 10, 40, 30, 20};
  for (uint8_t i = 0; i < 6; i++) {
    apN(b, i + 1);
    join(t, now, b, -50);
    now += secs[i] * S;
  }
  wifiApCredit(t, now);
  CHECK(t.n == 6 && t.otherSeconds == 0);
  // A seventh takes no place until it has a second.
  apN(b, 7);
  join(t, now, b, -70);
  CHECK(t.otherSeconds == 0);
  CHECK(query(t).find("&ap=000007&aps=000001.60.3000,") != std::string::npos);
  now += S;
  wifiApCredit(t, now);
  CHECK_STR(query(t),
            "&boot=00001a2b&ap=000007&aps=000001.60.3000,000002.50.2500,000007.1.70,000004.40.2000,"
            "000005.30.1500,000006.20.1000,other.10.500&no_wifi=0");
  // An eighth lets go the one with the least time (the seventh, no longer in use).
  apN(b, 8);
  join(t, now, b, -70);
  now += 5 * S;
  wifiApCredit(t, now);
  CHECK(t.otherSeconds == 11 && t.otherSum == 570);
  // The current one is kept even with the least time.
  now += S;
  wifiApCredit(t, now);
  CHECK(t.ap[2].id[2] == 8 && t.ap[2].seconds == 6 && t.otherSeconds == 11);
  // Back on one that was let go: from zero, and `other` keeps its old time.
  apN(b, 3);
  join(t, now, b, -40);
  now += 2 * S;
  wifiApCredit(t, now);
  CHECK(t.ap[2].id[2] == 3 && t.ap[2].seconds == 2 && t.ap[2].sum == 80 && t.otherSeconds == 17);
  CHECK(total(t) == now / S);
}

static void testReset() {
  // Seven access points (so `other` too), joined, with seconds waiting for a first reading.
  WifiApTime t;
  uint64_t now = 0;
  uint8_t b[6];
  for (uint8_t i = 1; i <= 7; i++, now += 10 * S) {
    apN(b, i);
    join(t, now, b, -50);
  }
  wifiApOnLeft(t, now, -50);
  now += 5 * S;
  wifiApOnAssociated(t, now, A);
  wifiApOnGotIp(t, now);
  now += 3 * S;
  wifiApCredit(t, now);
  CHECK(t.n == 6 && t.otherSeconds == 10 && t.noWifi == 5 && t.waiting == 3);
  t.boot = 0x11111111;
  wifiApReset(t, now, 0x22222222);
  char out[kWifiApQueryMax];
  CHECK(wifiApQuery(out, sizeof(out), t));
  CHECK_STR(out, "&boot=22222222&no_wifi=0");
  // The old link's late reading and its disconnect bring nothing back.
  wifiApSample(t, now + 1 * S, A, -50);
  wifiApOnLeft(t, now + 2 * S, -50);
  CHECK(wifiApQuery(out, sizeof(out), t));
  CHECK_STR(out, "&boot=22222222&no_wifi=2");
  // The new home, an access point of the old one included, counts from zero.
  join(t, now + 4 * S, B, -60);
  apN(b, 1);
  join(t, now + 9 * S, b, -40);
  wifiApCredit(t, now + 10 * S);
  CHECK(wifiApQuery(out, sizeof(out), t));
  CHECK_STR(out, "&boot=22222222&ap=000001&aps=b00b0c.5.300,000001.1.40&no_wifi=4");
  CHECK(total(t) == 10);
}

static void testFormat() {
  // Nothing of the BSSID's first three bytes, and lowercase.
  WifiApTime t;
  static const uint8_t U[6] = {0xF1, 0xF2, 0xF3, 0xAB, 0xCD, 0xEF};
  join(t, 0, U, -50);
  wifiApCredit(t, S);
  CHECK_STR(query(t, 0xDEADBEEF), "&boot=deadbeef&ap=abcdef&aps=abcdef.1.50&no_wifi=0");
  CHECK_STR(query(t, 0), "&boot=00000000&ap=abcdef&aps=abcdef.1.50&no_wifi=0");
  // The largest values fill the buffer to its last byte.
  WifiApTime m;
  m.joined = m.curKnown = true;
  memset(m.cur, 0xff, 3);
  m.n = kWifiApMax;
  for (int i = 0; i < kWifiApMax; i++) {
    m.ap[i] = {{0xff, 0xff, static_cast<uint8_t>(0xf0 + i)}, UINT32_MAX, 127ULL * UINT32_MAX};
  }
  m.otherSeconds = UINT32_MAX;
  m.otherSum = UINT64_MAX;
  m.noWifi = UINT32_MAX;
  m.boot = UINT32_MAX;
  const std::string full = query(m, UINT32_MAX);
  CHECK(full.size() == kWifiApQueryMax - 1);
  // Every smaller buffer: false and empty, nothing past its end (heap, so ASan sees it).
  for (size_t size = 1; size < kWifiApQueryMax; size++) {
    std::unique_ptr<char[]> small(new char[size]);
    memset(small.get(), 'x', size);
    if (wifiApQuery(small.get(), size, m) || small[0] != '\0') {
      CHECK(!"a small buffer must give false and an empty string");
      break;
    }
  }
  CHECK(!wifiApQuery(nullptr, 10, m));
  char one[1];
  CHECK(!wifiApQuery(one, 0, m));
}

// As wifi_net.h uses it: one task moves, another samples, a third takes copies, each under one lock.
// Every copy adds up to its own clock.
static void testCopies() {
  WifiApTime t;
  std::mutex mx;
  uint64_t us = 0;
  auto step = [&] { return us += 300000; };
  std::thread events([&] {
    for (int i = 0; i < 20000; i++) {
      std::lock_guard<std::mutex> l(mx);
      if (i % 3 == 0) {
        wifiApOnLeft(t, step(), -60);
      } else if (i % 3 == 1) {
        uint8_t b[6];
        apN(b, static_cast<uint8_t>(i % 9));
        wifiApOnAssociated(t, step(), b);
      } else {
        wifiApOnGotIp(t, step());
      }
    }
  });
  std::thread loop([&] {
    for (int i = 0; i < 20000; i++) {
      uint8_t b[6];
      apN(b, static_cast<uint8_t>(i % 7));
      std::lock_guard<std::mutex> l(mx);
      wifiApSample(t, step(), b, -40 - i % 50);
    }
  });
  int bad = 0;
  uint32_t last = 0;
  for (int i = 0; i < 20000; i++) {
    WifiApTime c;
    uint64_t at;
    {
      std::lock_guard<std::mutex> l(mx);
      at = step();
      wifiApCredit(t, at);
      c = t;
    }
    bad += total(c) != at / S || c.noWifi < last;
    last = c.noWifi;
  }
  events.join();
  loop.join();
  CHECK(bad == 0);
}

int main() {
  testJoinMoveDrop();
  testDriverMoves();
  testReadings();
  testFractions();
  testClock();
  testMoreThanSix();
  testReset();
  testFormat();
  testCopies();
  printf("test_wifi_ap_time: %d checks, %d failures\n", gChecks, gFailures);
  return gFailures ? 1 : 0;
}
