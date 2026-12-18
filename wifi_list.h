#pragma once

// Home Wi-Fi list: the credentials a switch holds, their NVS layout, and the rules that change
// them (console docs/device-api.md, "Home Wi-Fi networks"; design TIN-1526 rev 2, invariants
// 5-9). Pure: no hardware calls. The NVS calls go through a Preferences-like object `P` (the
// real one on the board, the in-memory stub in the host tests); the crypto through SealCrypto.
//
// NVS namespace `wifi` (the firmware's own):
//   sk      blob 32   X25519 private key (wifi_net.h)
//   nrev    u32       `networks` revision applied; 0 = none, and after any USB write
//   last    u32       the `u` id counter: last value used, never decremented
//   ids     string    the ids that may have a blob, comma separated (Preferences cannot list keys)
//   n_<id>  blob      one credential: version, role, flags (next, dropped), SSID, password
//
// Crash safety: `ids` is written as a superset (old and new ids) before any blob is added, and
// shrunk only after blobs are erased, so a power cut leaves at worst an id without a blob (skipped
// on load), never a blob nobody can find. `nrev` is written last.
//
// Never logs. Passwords live only in WifiCred.pass and the NVS blob.

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "json_util.h"
#include "wifi_seal.h"

enum WifiRole : uint8_t { WIFI_PRIMARY = 0, WIFI_SECONDARY = 1, WIFI_BACKUP = 2, WIFI_ROLE_NONE = 0xFF };

static const uint8_t kWifiMaxListed = 5;    // primary and secondary current + next, one backup
static const uint8_t kWifiMaxKept = 2;      // dropped credentials kept until they may be erased
static const uint8_t kWifiMaxCreds = kWifiMaxListed + kWifiMaxKept;  // 7
static const uint8_t kWifiMaxItems = 8;     // items a `networks` list may carry before `list`
static const uint32_t kWifiIdCounterMax = 9999999;  // u9999999: 8 characters
static const size_t kWifiIdMax = 8;
static const size_t kWifiSsidMax = 32;
static const size_t kWifiPassMax = 64;
static const size_t kWifiErrMax = 16;  // "missing:" + 8

// Docs-fix P2-2, decided by Tomas (2026-12-08): erase. Applies only to a kept `backup` or a kept
// credential whose role has no listed credential at all, never to a home credential kept by the
// same-role rule. It goes at once if the switch is not on it, otherwise after the switch's next
// successful join of another credential (never on leaving it: the switch can always go back).
// After a reboot, the same: it goes at the next join of another credential. The host tests build
// with both values (WIFI_ERASE_DROPPED_WITHOUT_SAME_ROLE=0 and 1).
#ifndef WIFI_ERASE_DROPPED_WITHOUT_SAME_ROLE
#define WIFI_ERASE_DROPPED_WITHOUT_SAME_ROLE 1
#endif
static const bool kEraseDroppedWithoutSameRole = WIFI_ERASE_DROPPED_WITHOUT_SAME_ROLE != 0;

struct WifiCred {
  char id[kWifiIdMax + 1];
  uint8_t role;
  bool next;
  bool dropped;  // left out of the list by the console, kept until it may be erased
  bool joined;   // the switch has joined it at least once (ranks kept credentials)
  bool stale;    // RAM only: its NVS blob is out of date (the boot repair changed it); rewrite it
  char ssid[kWifiSsidMax + 1];
  char pass[kWifiPassMax + 1];
};

struct WifiList {
  WifiCred c[kWifiMaxCreds];
  uint8_t n;
  uint32_t nrev;
  uint32_t last;
};

// ---------------------------------------------------------------- names and ids

inline const char *wifiRoleName(uint8_t r) {
  switch (r) {
    case WIFI_PRIMARY:
      return "primary";
    case WIFI_SECONDARY:
      return "secondary";
    case WIFI_BACKUP:
      return "backup";
    default:
      return "";
  }
}

inline uint8_t wifiRoleParse(const char *s) {
  if (!s) {
    return WIFI_ROLE_NONE;
  }
  if (strcmp(s, "primary") == 0) {
    return WIFI_PRIMARY;
  }
  if (strcmp(s, "secondary") == 0) {
    return WIFI_SECONDARY;
  }
  if (strcmp(s, "backup") == 0) {
    return WIFI_BACKUP;
  }
  return WIFI_ROLE_NONE;
}

inline bool wifiRoleIsHome(uint8_t r) { return r == WIFI_PRIMARY || r == WIFI_SECONDARY; }

// 1-8 characters [a-z0-9].
inline bool wifiIdValid(const char *s) {
  if (!s) {
    return false;
  }
  const size_t n = strlen(s);
  if (!n || n > kWifiIdMax) {
    return false;
  }
  for (size_t i = 0; i < n; i++) {
    const char c = s[i];
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))) {
      return false;
    }
  }
  return true;
}

// 1-32 bytes, control bytes (below 0x20) allowed: only a network a 0.10.0 driver stored can hold
// one (TIN-1537 item 1). It can never get a new password; it is replaced over USB.
inline bool wifiSsidValidCtl(const char *s) {
  if (!s) {
    return false;
  }
  const size_t n = strlen(s);
  return n >= 1 && n <= kWifiSsidMax;
}

// 1-32 bytes of raw UTF-8, no control byte (below 0x20), so wifi_list reports what is stored.
inline bool wifiSsidValid(const char *s) {
  if (!s) {
    return false;
  }
  const size_t n = strlen(s);
  for (size_t i = 0; i < n; i++) {
    if (static_cast<uint8_t>(s[i]) < 0x20) {
      return false;
    }
  }
  return n >= 1 && n <= kWifiSsidMax;
}

inline void wifiCopyStr(char *dst, size_t cap, const char *src) {
  if (!cap) {
    return;
  }
  size_t n = src ? strlen(src) : 0;
  if (n >= cap) {
    n = cap - 1;
  }
  if (n) {
    memcpy(dst, src, n);
  }
  dst[n] = 0;
}

// "u" + counter in decimal. false past u9999999.
inline bool wifiUsbId(uint32_t counter, char *out, size_t cap) {
  if (counter == 0 || counter > kWifiIdCounterMax || cap < kWifiIdMax + 1) {
    return false;
  }
  snprintf(out, cap, "u%lu", static_cast<unsigned long>(counter));
  return true;
}

inline int wifiFind(const WifiList &l, const char *id) {
  for (uint8_t i = 0; i < l.n; i++) {
    if (strcmp(l.c[i].id, id) == 0) {
      return i;
    }
  }
  return -1;
}

inline void wifiWipe(void *p, size_t n) {
  volatile uint8_t *v = static_cast<volatile uint8_t *>(p);
  while (n--) {
    *v++ = 0;
  }
}

inline void wifiListClear(WifiList *l) {
  wifiWipe(l, sizeof(*l));
}

// The current `primary` (listed, not `next`), or nullptr.
inline const WifiCred *wifiCurrentPrimary(const WifiList &l) {
  for (uint8_t i = 0; i < l.n; i++) {
    const WifiCred &c = l.c[i];
    if (c.role == WIFI_PRIMARY && !c.next && !c.dropped) {
      return &c;
    }
  }
  return nullptr;
}

// ---------------------------------------------------------------- credential blob

static const uint8_t kWifiBlobVersion = 1;
static const size_t kWifiBlobMax = 4 + kWifiSsidMax + 1 + kWifiPassMax;

inline size_t wifiCredEncode(const WifiCred &c, uint8_t *out, size_t cap) {
  const size_t s = strlen(c.ssid);
  const size_t p = strlen(c.pass);
  const size_t n = 4 + s + 1 + p;
  if (n > cap) {
    return 0;
  }
  out[0] = kWifiBlobVersion;
  out[1] = c.role;
  out[2] = static_cast<uint8_t>((c.next ? 1 : 0) | (c.dropped ? 2 : 0) | (c.joined ? 4 : 0));
  out[3] = static_cast<uint8_t>(s);
  memcpy(out + 4, c.ssid, s);
  out[4 + s] = static_cast<uint8_t>(p);
  memcpy(out + 5 + s, c.pass, p);
  return n;
}

inline bool wifiCredDecode(const char *id, const uint8_t *b, size_t n, WifiCred *c) {
  if (n < 5 || b[0] != kWifiBlobVersion || b[1] > WIFI_BACKUP || (b[2] & ~7u) ||
      (b[1] == WIFI_BACKUP && (b[2] & 1))) {
    return false;  // also a `next` backup, which no list can hold (TIN-1537 design §6)
  }
  const size_t s = b[3];
  if (!s || s > kWifiSsidMax || 4 + s + 1 > n) {
    return false;
  }
  const size_t p = b[4 + s];
  if (p > kWifiPassMax || 4 + s + 1 + p != n) {
    return false;
  }
  if (memchr(b + 4, 0, s) || memchr(b + 5 + s, 0, p)) {
    return false;
  }
  memset(c, 0, sizeof(*c));
  wifiCopyStr(c->id, sizeof(c->id), id);
  c->role = b[1];
  c->next = (b[2] & 1) != 0;
  c->dropped = (b[2] & 2) != 0;
  c->joined = (b[2] & 4) != 0;
  memcpy(c->ssid, b + 4, s);
  memcpy(c->pass, b + 5 + s, p);
  return true;
}

inline void wifiCredKey(const char *id, char *key, size_t cap) { snprintf(key, cap, "n_%.8s", id); }

// ---------------------------------------------------------------- NVS (P: Preferences or the stub)

// Splits `ids` into up to `max` valid ids.
inline uint8_t wifiParseIds(const char *s, char (*ids)[kWifiIdMax + 1], uint8_t max) {
  uint8_t n = 0;
  while (s && *s && n < max) {
    const char *comma = strchr(s, ',');
    const size_t len = comma ? static_cast<size_t>(comma - s) : strlen(s);
    if (len && len <= kWifiIdMax) {
      memcpy(ids[n], s, len);
      ids[n][len] = 0;
      if (wifiIdValid(ids[n])) {
        bool dup = false;
        for (uint8_t i = 0; i < n; i++) {
          dup = dup || strcmp(ids[i], ids[n]) == 0;
        }
        if (!dup) {
          n++;
        }
      }
    }
    s = comma ? comma + 1 : nullptr;
  }
  return n;
}

// Room for every id of two lists (old and new) at once.
static const uint8_t kWifiIndexMax = 2 * kWifiMaxCreds;

template <class P>
bool wifiStoreWriteIndex(P &p, char (*ids)[kWifiIdMax + 1], uint8_t n) {
  char buf[kWifiIndexMax * (kWifiIdMax + 1) + 1];
  size_t o = 0;
  buf[0] = 0;
  for (uint8_t i = 0; i < n; i++) {
    const size_t l = strlen(ids[i]);
    if (o + l + 2 > sizeof(buf)) {
      return false;
    }
    if (o) {
      buf[o++] = ',';
    }
    memcpy(buf + o, ids[i], l);
    o += l;
    buf[o] = 0;
  }
  if (!o) {
    return !p.isKey("ids") || p.remove("ids");
  }
  return p.putString("ids", buf) == o;
}

// "c" + base 36 of the console's sequence: its value, or -1 for any other id. 64-bit: seven base-36
// digits pass 2^31.
inline int64_t wifiConsoleSeq(const char *id) {
  if (!id || id[0] != 'c' || !id[1]) {
    return -1;
  }
  int64_t v = 0;
  for (const char *p = id + 1; *p; p++) {
    const char c = *p;
    const int d = (c >= '0' && c <= '9') ? c - '0' : (c >= 'a' && c <= 'z') ? c - 'a' + 10 : -1;
    if (d < 0) {
      return -1;
    }
    v = v * 36 + d;
  }
  return v;
}

// "u" + decimal: its value, or -1.
inline int64_t wifiUsbSeq(const char *id) {
  if (!id || id[0] != 'u' || !id[1]) {
    return -1;
  }
  int64_t v = 0;
  for (const char *p = id + 1; *p; p++) {
    if (*p < '0' || *p > '9') {
      return -1;
    }
    v = v * 10 + (*p - '0');
  }
  return v;
}

// Which of two credentials of one (role, next) slot a boot keeps (TIN-1537 item 5): the id the
// last USB write gave out, then the newest console id, then the highest `u` id. true: a wins.
inline bool wifiSlotWins(const WifiCred &a, const WifiCred &b, uint32_t last) {
  char lastId[kWifiIdMax + 1] = "";
  if (last) {
    snprintf(lastId, sizeof(lastId), "u%lu", static_cast<unsigned long>(last));
  }
  const bool aLast = lastId[0] && strcmp(a.id, lastId) == 0;
  const bool bLast = lastId[0] && strcmp(b.id, lastId) == 0;
  if (aLast != bLast) {
    return aLast;
  }
  const int64_t ac = wifiConsoleSeq(a.id), bc = wifiConsoleSeq(b.id);
  if (ac != bc) {
    return ac > bc;
  }
  return wifiUsbSeq(a.id) > wifiUsbSeq(b.id);
}

// The boot repair (TIN-1537 item 5), RAM only: a power cut during a USB write can leave two
// current (or two next) credentials of one role. One stays listed (wifiSlotWins); the others are
// marked kept and stale and move to the end, as the newest kept ones. Nothing is erased or
// written here; the next ordinary commit rewrites their blobs (stale), and a boot before that
// repairs again. true: something changed.
inline bool wifiRepairLoaded(WifiList *l) {
  bool changed = false;
  for (uint8_t role = WIFI_PRIMARY; role <= WIFI_BACKUP; role++) {
    for (int nx = 0; nx < 2; nx++) {
      int win = -1;
      int count = 0;
      for (uint8_t i = 0; i < l->n; i++) {
        const WifiCred &c = l->c[i];
        if (c.dropped || c.role != role || c.next != (nx == 1)) {
          continue;
        }
        count++;
        if (win < 0 || wifiSlotWins(c, l->c[win], l->last)) {
          win = i;
        }
      }
      if (count <= 1) {
        continue;
      }
      char keep[kWifiIdMax + 1];
      wifiCopyStr(keep, sizeof(keep), l->c[win].id);
      // Losers to the end, in their order, marked kept and stale. Static: callers hold gWifiMx,
      // and one of them is the console task, whose stack is small.
      static WifiCred moved[kWifiMaxCreds];
      uint8_t m = 0;
      for (uint8_t i = 0; i < l->n;) {
        WifiCred &c = l->c[i];
        if (!c.dropped && c.role == role && c.next == (nx == 1) && strcmp(c.id, keep) != 0) {
          moved[m] = c;
          moved[m].dropped = true;
          moved[m].stale = true;
          m++;
          for (uint8_t j = i; j + 1 < l->n; j++) {
            l->c[j] = l->c[j + 1];
          }
          l->n--;
        } else {
          i++;
        }
      }
      for (uint8_t k = 0; k < m; k++) {
        l->c[l->n++] = moved[k];
      }
      wifiWipe(moved, sizeof(moved));
      changed = true;
    }
  }
  return changed;
}

// After a commit that succeeded: every blob is what RAM holds.
inline void wifiClearStale(WifiList *l) {
  for (uint8_t i = 0; i < l->n; i++) {
    l->c[i].stale = false;
  }
}

// Loads the list. A missing or broken blob is skipped. Every indexed blob is read (a power cut
// during a write can leave up to kWifiIndexMax); when more than kWifiMaxCreds decode, the ones
// kept are chosen in this order (TIN-1537 item 5): the id the last USB write gave out, then the
// listed ones, then the kept ones, each in index order; they stay in index order, listed before
// kept (kept ones oldest first, as wifiEvictOldestKept and wifiTrimKept expect). Then the RAM
// repair (wifiRepairLoaded).
template <class P>
void wifiStoreLoad(P &p, WifiList *l) {
  wifiListClear(l);
  l->nrev = p.getUInt("nrev", 0);
  l->last = p.getUInt("last", 0);
  char ids[kWifiIndexMax][kWifiIdMax + 1];
  const String s = p.getString("ids", "");
  const uint8_t n = wifiParseIds(s.c_str(), ids, kWifiIndexMax);
  static WifiCred all[kWifiIndexMax];  // one caller at a time (gWifiMx), off the loop's stack
  uint8_t got = 0;
  for (uint8_t i = 0; i < n; i++) {
    char key[16];
    wifiCredKey(ids[i], key, sizeof(key));
    if (!p.isKey(key)) {
      continue;
    }
    uint8_t b[kWifiBlobMax];
    const size_t len = p.getBytesLength(key);
    if (!len || len > sizeof(b) || p.getBytes(key, b, sizeof(b)) != len) {
      continue;
    }
    if (wifiCredDecode(ids[i], b, len, &all[got])) {
      got++;
    }
    wifiWipe(b, sizeof(b));
  }
  bool take[kWifiIndexMax] = {false};
  if (got <= kWifiMaxCreds) {
    // The usual case: everything, in index order, as before.
    for (uint8_t i = 0; i < got; i++) {
      l->c[l->n++] = all[i];
    }
  } else {
    char lastId[kWifiIdMax + 1] = "";
    if (l->last) {
      snprintf(lastId, sizeof(lastId), "u%lu", static_cast<unsigned long>(l->last));
    }
    uint8_t picked = 0;
    for (int pass = 0; pass < 3; pass++) {
      for (uint8_t i = 0; i < got && picked < kWifiMaxCreds; i++) {
        if (take[i]) {
          continue;
        }
        const bool isLast = lastId[0] && strcmp(all[i].id, lastId) == 0;
        const bool want = pass == 0 ? isLast : pass == 1 ? !all[i].dropped : all[i].dropped;
        if (want) {
          take[i] = true;
          picked++;
        }
      }
    }
    // Listed first, then kept, each in index order.
    for (int pass2 = 0; pass2 < 2; pass2++) {
      for (uint8_t i = 0; i < got; i++) {
        if (take[i] && all[i].dropped == (pass2 == 1) && l->n < kWifiMaxCreds) {
          l->c[l->n++] = all[i];
        }
      }
    }
  }
  wifiWipe(all, sizeof(all));
  wifiRepairLoaded(l);
}

template <class P>
bool wifiStoreWriteCred(P &p, const WifiCred &c) {
  uint8_t b[kWifiBlobMax];
  const size_t n = wifiCredEncode(c, b, sizeof(b));
  char key[16];
  wifiCredKey(c.id, key, sizeof(key));
  const bool ok = n && p.putBytes(key, b, n) == n;
  wifiWipe(b, sizeof(b));
  return ok;
}

template <class P>
bool wifiStoreEraseCred(P &p, const char *id) {
  char key[16];
  wifiCredKey(id, key, sizeof(key));
  return !p.isKey(key) || p.remove(key);
}

inline bool wifiCredSame(const WifiCred &a, const WifiCred &b) {
  return !a.stale && !b.stale && a.role == b.role && a.next == b.next && a.dropped == b.dropped && a.joined == b.joined &&
         strcmp(a.ssid, b.ssid) == 0 &&
         strcmp(a.pass, b.pass) == 0;
}

// Writes `to` over `from`: index superset, new and changed blobs, erased blobs, final index.
// nrev and last are the caller's (their order matters). false: a write failed; reload from NVS.
template <class P>
bool wifiStoreCommit(P &p, const WifiList &from, const WifiList &to) {
  char ids[kWifiIndexMax][kWifiIdMax + 1];
  uint8_t n = 0;
  for (uint8_t i = 0; i < from.n; i++) {
    wifiCopyStr(ids[n++], sizeof(ids[0]), from.c[i].id);
  }
  bool grows = false;
  for (uint8_t i = 0; i < to.n; i++) {
    if (wifiFind(from, to.c[i].id) < 0) {
      wifiCopyStr(ids[n++], sizeof(ids[0]), to.c[i].id);
      grows = true;
    }
  }
  if (grows && !wifiStoreWriteIndex(p, ids, n)) {
    return false;
  }
  for (uint8_t i = 0; i < to.n; i++) {
    const int k = wifiFind(from, to.c[i].id);
    if ((k < 0 || !wifiCredSame(from.c[k], to.c[i])) && !wifiStoreWriteCred(p, to.c[i])) {
      return false;
    }
  }
  bool shrinks = false;
  for (uint8_t i = 0; i < from.n; i++) {
    if (wifiFind(to, from.c[i].id) < 0) {
      shrinks = true;
      if (!wifiStoreEraseCred(p, from.c[i].id)) {
        return false;
      }
    }
  }
  // The final index: also when only the order changed, or when a power cut left a superset
  // behind (the order is meaningful: kept credentials are oldest first).
  (void)shrinks;
  n = 0;
  String want;
  for (uint8_t i = 0; i < to.n; i++) {
    wifiCopyStr(ids[n++], sizeof(ids[0]), to.c[i].id);
    if (i) {
      want += ",";
    }
    want += to.c[i].id;
  }
  const String have = p.getString("ids", "");
  if (strcmp(have.c_str(), want.c_str()) != 0 && !wifiStoreWriteIndex(p, ids, n)) {
    return false;
  }
  return true;
}

// A USB write: `last` first (an id is never reused), then `nrev` = 0 (the console sends its list
// again), then the credentials. false: a write failed; reload from NVS.
template <class P>
bool wifiStoreUsbCommit(P &p, const WifiList &from, const WifiList &to) {
  return p.putUInt("last", to.last) == 4 && p.putUInt("nrev", 0) == 4 && wifiStoreCommit(p, from, to);
}

// A `networks` apply: the credentials (new, updated, erased), then `nrev` last.
template <class P>
bool wifiStoreApplyCommit(P &p, const WifiList &from, const WifiList &to) {
  return wifiStoreCommit(p, from, to) && p.putUInt("nrev", to.nrev) == 4;
}

// ---------------------------------------------------------------- erase rules (invariant 5)

inline void wifiRemoveAt(WifiList *l, uint8_t i) {
  wifiWipe(&l->c[i], sizeof(WifiCred));
  for (uint8_t j = i; j + 1 < l->n; j++) {
    l->c[j] = l->c[j + 1];
  }
  l->n--;
  wifiWipe(&l->c[l->n], sizeof(WifiCred));
}

// Kept credentials sit after the listed ones, oldest first. Removes the oldest one that is not
// the one in use (or last joined: the sticky held id). false: none.
inline bool wifiEvictOldestKept(WifiList *l, const char *onId) {
  for (uint8_t i = 0; i < l->n; i++) {
    if (l->c[i].dropped && !(onId && onId[0] && strcmp(l->c[i].id, onId) == 0)) {
      wifiRemoveAt(l, i);
      return true;
    }
  }
  return false;
}

inline uint8_t wifiKeptCount(const WifiList &l) {
  uint8_t kept = 0;
  for (uint8_t i = 0; i < l.n; i++) {
    kept += l.c[i].dropped ? 1 : 0;
  }
  return kept;
}

// Kept credentials: at most one per role (the one in use wins, then one the switch has joined,
// then the newest drop) and kWifiMaxKept in all (the one in use wins, then home roles over the
// backup, then joined over never joined, then the newest).
inline void wifiTrimKept(WifiList *l, const char *onId) {
  auto inUse = [&](uint8_t i) { return onId && strcmp(l->c[i].id, onId) == 0; };
  for (uint8_t role = WIFI_PRIMARY; role <= WIFI_BACKUP; role++) {
    for (;;) {
      int count = 0, keep = -1;
      for (uint8_t i = 0; i < l->n; i++) {
        if (l->c[i].dropped && l->c[i].role == role) {
          count++;
          const bool keepFixed = keep >= 0 && (inUse(static_cast<uint8_t>(keep)) ||
                                               (l->c[keep].joined && !l->c[i].joined && !inUse(i)));
          if (!keepFixed) {
            keep = i;  // the newest, unless an earlier one is in use or joined (and this not)
          }
        }
      }
      if (count <= 1) {
        break;
      }
      for (uint8_t i = 0; i < l->n; i++) {
        if (l->c[i].dropped && l->c[i].role == role && static_cast<int>(i) != keep) {
          wifiRemoveAt(l, i);
          break;
        }
      }
    }
  }
  while (wifiKeptCount(*l) > kWifiMaxKept || l->n > kWifiMaxCreds) {
    int victim = -1;
    for (uint8_t i = 0; i < l->n; i++) {
      if (!l->c[i].dropped || inUse(i)) {
        continue;
      }
      if (victim < 0) {
        victim = i;
        continue;
      }
      const WifiCred &v = l->c[victim];
      const WifiCred &c = l->c[i];
      const bool cBackup = c.role == WIFI_BACKUP, vBackup = v.role == WIFI_BACKUP;
      if (cBackup != vBackup) {
        if (cBackup) {
          victim = i;  // a backup goes before a home credential
        }
      } else if (c.joined != v.joined && !c.joined) {
        victim = i;  // then one never joined
      }  // else the oldest (earlier index) stays the victim
    }
    if (victim < 0) {
      break;
    }
    wifiRemoveAt(l, static_cast<uint8_t>(victim));
  }
}

inline bool wifiHasListedRole(const WifiList &l, uint8_t role) {
  for (uint8_t i = 0; i < l.n; i++) {
    if (!l.c[i].dropped && l.c[i].role == role) {
      return true;
    }
  }
  return false;
}

// Whether a dropped credential may go now. onId: the credential the switch is on, or last joined
// (the sticky held id). nullptr or "": unknown (after a reboot, before any join), so nothing goes
// "at once" (TIN-1537 items 7 and 9); it goes at the next join of another credential.
inline bool wifiMayErase(const WifiList &l, const WifiCred &d, const char *onId) {
  const bool known = onId && onId[0];
  const bool onIt = known && strcmp(onId, d.id) == 0;
  if (wifiRoleIsHome(d.role) && wifiHasListedRole(l, d.role)) {
    // Only once the switch has joined a listed credential of the same role (never `backup`).
    const int k = onId ? wifiFind(l, onId) : -1;
    return k >= 0 && !onIt && !l.c[k].dropped && l.c[k].role == d.role;
  }
  // A dropped `backup`, or a role the list no longer has (P2-2): at once if the switch is not on
  // it; if it is, at its next join of another credential (wifiPlanJoined with that id).
  return kEraseDroppedWithoutSameRole && known && !onIt;
}

// Erases every dropped credential that may go now. true: the list changed.
inline bool wifiEraseAllowed(WifiList *l, const char *onId) {
  bool changed = false;
  for (uint8_t i = 0; i < l->n;) {
    if (l->c[i].dropped && wifiMayErase(*l, l->c[i], onId)) {
      wifiRemoveAt(l, i);
      changed = true;
    } else {
      i++;
    }
  }
  return changed;
}

// ---------------------------------------------------------------- USB writes (invariant 7)

enum WifiUsbResult : uint8_t { WIFI_USB_OK = 0, WIFI_USB_COUNTER, WIFI_USB_BAD };

// Improv (primary) or HUENET (secondary, backup): the role's credentials (current, next and kept)
// are replaced by one current with the next `u` id. An empty ssid removes the role. The caller
// writes `last` first, then `nrev` = 0, then commits. newId: "" on a removal. allowCtl: only the
// migration of a driver's network (control bytes in the SSID). heldId: the credential the switch
// is on or last joined; making room never evicts it.
inline WifiUsbResult wifiPlanUsbWrite(const WifiList &held, uint8_t role, const char *ssid, const char *pass,
                                      WifiList *next, char *newId, size_t newIdCap, bool allowCtl = false,
                                      const char *heldId = nullptr) {
  if (role > WIFI_BACKUP || !ssid || !pass || strlen(ssid) > kWifiSsidMax || strlen(pass) > kWifiPassMax ||
      (!ssid[0] && pass[0]) || (ssid[0] && !(allowCtl ? wifiSsidValidCtl(ssid) : wifiSsidValid(ssid)))) {
    return WIFI_USB_BAD;  // a control byte in the SSID is refused too (but at migration)
  }
  *next = held;
  if (newIdCap) {
    newId[0] = 0;
  }
  for (uint8_t i = 0; i < next->n;) {
    if (next->c[i].role == role) {
      wifiRemoveAt(next, i);
    } else {
      i++;
    }
  }
  next->nrev = 0;
  if (!ssid[0]) {
    return WIFI_USB_OK;
  }
  WifiCred c;
  memset(&c, 0, sizeof(c));
  if (!wifiUsbId(held.last + 1, c.id, sizeof(c.id))) {
    *next = held;
    return WIFI_USB_COUNTER;
  }
  c.role = role;
  wifiCopyStr(c.ssid, sizeof(c.ssid), ssid);
  wifiCopyStr(c.pass, sizeof(c.pass), pass);
  next->last = held.last + 1;
  // Other roles hold at most 4 listed plus 2 kept, so there is room; if not, the oldest kept goes.
  while (next->n >= kWifiMaxCreds && wifiEvictOldestKept(next, heldId)) {
  }
  if (next->n >= kWifiMaxCreds) {
    *next = held;
    return WIFI_USB_BAD;
  }
  next->c[next->n++] = c;
  wifiCopyStr(newId, newIdCap, c.id);
  wifiWipe(&c, sizeof(c));
  return WIFI_USB_OK;
}

// The driver's stored network on the first boot of this firmware: a USB write of the `primary`,
// unless the current primary already holds exactly this SSID and password (no new id then).
// A 0.10.0 driver refused only a zero byte, so its SSID may hold control bytes: accepted here and
// only here (TIN-1537 item 1). false: nothing to write.
inline bool wifiPlanMigrate(const WifiList &held, const char *ssid, const char *pass, WifiList *next, char *newId,
                            size_t newIdCap, WifiUsbResult *res, const char *heldId = nullptr) {
  *res = WIFI_USB_OK;
  if (!wifiSsidValidCtl(ssid) || !pass || strlen(pass) > kWifiPassMax) {
    return false;
  }
  const WifiCred *p = wifiCurrentPrimary(held);
  if (p && strcmp(p->ssid, ssid) == 0 && strcmp(p->pass, pass) == 0) {
    return false;
  }
  *res = wifiPlanUsbWrite(held, WIFI_PRIMARY, ssid, pass, next, newId, newIdCap, true, heldId);
  return *res == WIFI_USB_OK;
}

// ---------------------------------------------------------------- register: wifi_list

// A JSON string of raw bytes: quote, backslash and every control byte escaped (\u00XX), the rest
// as is. The console reads \u00XX back as the same byte (TIN-1537 item 1: a migrated SSID).
inline void wifiJsonStr(String &out, const char *s) {
  static const char kHex[] = "0123456789abcdef";
  out += '"';
  for (const uint8_t *p = reinterpret_cast<const uint8_t *>(s ? s : ""); *p; p++) {
    const uint8_t c = *p;
    if (c == '"' || c == '\\') {
      out += '\\';
      out += static_cast<char>(c);
    } else if (c < 0x20) {
      char e[7] = {'\\', 'u', '0', '0', kHex[c >> 4], kHex[c & 15], 0};
      out += e;
    } else {
      out += static_cast<char>(c);
    }
  }
  out += '"';
}

// [{"id","role","next","ssid"}] of the listed credentials (kept ones are not reported).
inline void wifiListJson(const WifiList &l, String &out) {
  out += '[';
  bool first = true;
  for (uint8_t i = 0; i < l.n; i++) {
    const WifiCred &c = l.c[i];
    if (c.dropped) {
      continue;
    }
    if (!first) {
      out += ',';
    }
    first = false;
    out += "{\"id\":";
    wifiJsonStr(out, c.id);
    out += ",\"role\":\"";
    out += wifiRoleName(c.role);
    out += "\",\"next\":";
    out += c.next ? "true" : "false";
    out += ",\"ssid\":";
    wifiJsonStr(out, c.ssid);
    out += '}';
  }
  out += ']';
}

// ---------------------------------------------------------------- poll: `networks`

struct NetItem {
  char id[kWifiIdMax + 1];
  uint8_t role;
  bool next;
  char ssid[kWifiSsidMax + 1];
  bool hasSealed;
  char sealed[kSealB64Len + 1];  // "" when too long: then it cannot open
};

struct NetList {
  uint32_t rev;
  uint8_t n;
  NetItem items[kWifiMaxItems];
};

enum NetParse : uint8_t { NET_ABSENT = 0, NET_OK, NET_MALFORMED };

struct WifiJsonCur {
  const char *p;
};

inline void wjWs(WifiJsonCur &c) {
  while (*c.p == ' ' || *c.p == '\n' || *c.p == '\r' || *c.p == '\t') {
    c.p++;
  }
}

inline int wjHex(char h) {
  if (h >= '0' && h <= '9') {
    return h - '0';
  }
  if (h >= 'a' && h <= 'f') {
    return h - 'a' + 10;
  }
  if (h >= 'A' && h <= 'F') {
    return h - 'A' + 10;
  }
  return -1;
}

inline bool wjHex4(const char *p, uint32_t *v) {
  uint32_t x = 0;
  for (int i = 0; i < 4; i++) {
    const int h = wjHex(p[i]);
    if (h < 0) {
      return false;
    }
    x = (x << 4) | static_cast<uint32_t>(h);
  }
  *v = x;
  return true;
}

// A JSON string at c.p, escapes decoded (\uXXXX with surrogate pairs to UTF-8). out may be
// nullptr (skip). *tooLong: it did not fit in cap - 1 bytes (the rest is consumed, not stored).
// A zero code point, a lone surrogate or a raw control character is malformed.
inline bool wjString(WifiJsonCur &c, char *out, size_t cap, bool *tooLong) {
  if (*c.p != '"') {
    return false;
  }
  c.p++;
  size_t o = 0;
  bool longer = false;
  auto put = [&](uint8_t b) {
    if (out && o + 1 < cap) {
      out[o++] = static_cast<char>(b);
    } else {
      longer = true;
    }
  };
  for (;;) {
    const uint8_t ch = static_cast<uint8_t>(*c.p);
    if (!ch || ch < 0x20) {
      return false;
    }
    c.p++;
    if (ch == '"') {
      break;
    }
    if (ch != '\\') {
      put(ch);
      continue;
    }
    const char e = *c.p++;
    switch (e) {
      case '"':
      case '\\':
      case '/':
        put(static_cast<uint8_t>(e));
        break;
      case 'b':
        put('\b');
        break;
      case 'f':
        put('\f');
        break;
      case 'n':
        put('\n');
        break;
      case 'r':
        put('\r');
        break;
      case 't':
        put('\t');
        break;
      case 'u': {
        uint32_t cp = 0;
        if (!wjHex4(c.p, &cp)) {
          return false;
        }
        c.p += 4;
        if (cp >= 0xDC00 && cp <= 0xDFFF) {
          return false;
        }
        if (cp >= 0xD800 && cp <= 0xDBFF) {
          uint32_t lo = 0;
          if (c.p[0] != '\\' || c.p[1] != 'u' || !wjHex4(c.p + 2, &lo) || lo < 0xDC00 || lo > 0xDFFF) {
            return false;
          }
          c.p += 6;
          cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
        }
        if (cp == 0) {
          return false;
        }
        if (cp < 0x80) {
          put(static_cast<uint8_t>(cp));
        } else if (cp < 0x800) {
          put(static_cast<uint8_t>(0xC0 | (cp >> 6)));
          put(static_cast<uint8_t>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
          put(static_cast<uint8_t>(0xE0 | (cp >> 12)));
          put(static_cast<uint8_t>(0x80 | ((cp >> 6) & 0x3F)));
          put(static_cast<uint8_t>(0x80 | (cp & 0x3F)));
        } else {
          put(static_cast<uint8_t>(0xF0 | (cp >> 18)));
          put(static_cast<uint8_t>(0x80 | ((cp >> 12) & 0x3F)));
          put(static_cast<uint8_t>(0x80 | ((cp >> 6) & 0x3F)));
          put(static_cast<uint8_t>(0x80 | (cp & 0x3F)));
        }
        break;
      }
      default:
        return false;
    }
  }
  if (out && cap) {
    out[o < cap ? o : cap - 1] = 0;
  }
  if (tooLong) {
    *tooLong = longer && out;
  }
  return true;
}

inline bool wjLiteral(WifiJsonCur &c, const char *lit) {
  const size_t n = strlen(lit);
  if (strncmp(c.p, lit, n) != 0) {
    return false;
  }
  c.p += n;
  return true;
}

inline bool wjNumber(WifiJsonCur &c, bool *isUint, uint64_t *v) {
  const char *s = c.p;
  bool neg = false;
  if (*c.p == '-') {
    neg = true;
    c.p++;
  }
  if (*c.p < '0' || *c.p > '9') {
    return false;
  }
  uint64_t x = 0;
  bool big = false;
  while (*c.p >= '0' && *c.p <= '9') {
    x = x * 10 + static_cast<uint64_t>(*c.p - '0');
    big = big || x > 0xFFFFFFFFull;
    c.p++;
  }
  bool frac = false;
  if (*c.p == '.') {
    frac = true;
    c.p++;
    if (*c.p < '0' || *c.p > '9') {
      return false;
    }
    while (*c.p >= '0' && *c.p <= '9') {
      c.p++;
    }
  }
  if (*c.p == 'e' || *c.p == 'E') {
    frac = true;
    c.p++;
    if (*c.p == '+' || *c.p == '-') {
      c.p++;
    }
    if (*c.p < '0' || *c.p > '9') {
      return false;
    }
    while (*c.p >= '0' && *c.p <= '9') {
      c.p++;
    }
  }
  // "01" is not JSON.
  if (s[neg ? 1 : 0] == '0' && c.p - s > (neg ? 2 : 1) && s[neg ? 2 : 1] >= '0' && s[neg ? 2 : 1] <= '9') {
    return false;
  }
  *isUint = !neg && !frac && !big;
  *v = x;
  return true;
}

inline bool wjSkip(WifiJsonCur &c, int depth) {
  wjWs(c);
  if (depth > 8) {
    return false;
  }
  if (*c.p == '"') {
    return wjString(c, nullptr, 0, nullptr);
  }
  if (*c.p == '{' || *c.p == '[') {
    const char close = *c.p == '{' ? '}' : ']';
    const bool obj = *c.p == '{';
    c.p++;
    wjWs(c);
    if (*c.p == close) {
      c.p++;
      return true;
    }
    for (;;) {
      if (obj) {
        wjWs(c);
        if (!wjString(c, nullptr, 0, nullptr)) {
          return false;
        }
        wjWs(c);
        if (*c.p++ != ':') {
          return false;
        }
      }
      if (!wjSkip(c, depth + 1)) {
        return false;
      }
      wjWs(c);
      if (*c.p == ',') {
        c.p++;
        continue;
      }
      if (*c.p == close) {
        c.p++;
        return true;
      }
      return false;
    }
  }
  if (wjLiteral(c, "true") || wjLiteral(c, "false") || wjLiteral(c, "null")) {
    return true;
  }
  bool u = false;
  uint64_t v = 0;
  return wjNumber(c, &u, &v);
}

// One item object. false: malformed (`list`).
inline bool wjItem(WifiJsonCur &c, NetItem *it) {
  memset(it, 0, sizeof(*it));
  it->role = WIFI_ROLE_NONE;
  bool haveId = false, haveRole = false, haveNext = false, haveSsid = false;
  wjWs(c);
  if (*c.p++ != '{') {
    return false;
  }
  wjWs(c);
  if (*c.p == '}') {
    c.p++;
    return false;
  }
  for (;;) {
    char key[12];
    bool longKey = false;
    wjWs(c);
    if (!wjString(c, key, sizeof(key), &longKey)) {
      return false;
    }
    wjWs(c);
    if (*c.p++ != ':') {
      return false;
    }
    wjWs(c);
    if (longKey) {
      if (!wjSkip(c, 1)) {
        return false;
      }
    } else if (strcmp(key, "id") == 0) {
      bool tl = false;
      if (!wjString(c, it->id, sizeof(it->id), &tl) || tl) {
        return false;
      }
      haveId = true;
    } else if (strcmp(key, "role") == 0) {
      char r[12];
      bool tl = false;
      if (!wjString(c, r, sizeof(r), &tl) || tl) {
        return false;
      }
      it->role = wifiRoleParse(r);
      haveRole = true;
    } else if (strcmp(key, "next") == 0) {
      if (wjLiteral(c, "true")) {
        it->next = true;
      } else if (wjLiteral(c, "false")) {
        it->next = false;
      } else {
        return false;
      }
      haveNext = true;
    } else if (strcmp(key, "ssid") == 0) {
      bool tl = false;
      if (!wjString(c, it->ssid, sizeof(it->ssid), &tl) || tl) {
        return false;
      }
      haveSsid = true;
    } else if (strcmp(key, "sealed") == 0) {
      if (wjLiteral(c, "null")) {
        it->hasSealed = false;
      } else {
        bool tl = false;
        if (!wjString(c, it->sealed, sizeof(it->sealed), &tl)) {
          return false;
        }
        if (tl) {
          it->sealed[0] = 0;  // present but cannot open: `open:<id>`
        }
        it->hasSealed = true;
      }
    } else if (!wjSkip(c, 1)) {
      return false;
    }
    wjWs(c);
    if (*c.p == ',') {
      c.p++;
      continue;
    }
    if (*c.p == '}') {
      c.p++;
      break;
    }
    return false;
  }
  return haveId && haveRole && haveNext && haveSsid;
}

// Finds the top-level "networks" key of a poll body and reads it. NET_ABSENT: no key or null.
inline NetParse wifiParseNetworks(const char *body, NetList *out) {
  memset(out, 0, sizeof(*out));
  const char *p = body;
  const char *val = nullptr;
  while (p && (p = strstr(p, "\"networks\"")) != nullptr) {
    WifiJsonCur c{p + 10};
    wjWs(c);
    if (*c.p == ':') {
      c.p++;
      wjWs(c);
      val = c.p;
      break;
    }
    p += 10;
  }
  if (!val) {
    return NET_ABSENT;
  }
  WifiJsonCur c{val};
  if (wjLiteral(c, "null")) {
    return NET_ABSENT;
  }
  if (*c.p++ != '{') {
    return NET_MALFORMED;
  }
  bool haveRev = false, haveItems = false;
  wjWs(c);
  if (*c.p == '}') {
    return NET_MALFORMED;
  }
  for (;;) {
    char key[12];
    bool longKey = false;
    wjWs(c);
    if (!wjString(c, key, sizeof(key), &longKey)) {
      return NET_MALFORMED;
    }
    wjWs(c);
    if (*c.p++ != ':') {
      return NET_MALFORMED;
    }
    wjWs(c);
    if (!longKey && strcmp(key, "rev") == 0) {
      bool u = false;
      uint64_t v = 0;
      if (!wjNumber(c, &u, &v) || !u || v == 0) {
        return NET_MALFORMED;
      }
      out->rev = static_cast<uint32_t>(v);
      haveRev = true;
    } else if (!longKey && strcmp(key, "items") == 0) {
      if (*c.p++ != '[') {
        return NET_MALFORMED;
      }
      wjWs(c);
      if (*c.p == ']') {
        c.p++;
      } else {
        for (;;) {
          if (out->n >= kWifiMaxItems) {
            return NET_MALFORMED;
          }
          if (!wjItem(c, &out->items[out->n])) {
            return NET_MALFORMED;
          }
          out->n++;
          wjWs(c);
          if (*c.p == ',') {
            c.p++;
            continue;
          }
          if (*c.p == ']') {
            c.p++;
            break;
          }
          return NET_MALFORMED;
        }
      }
      haveItems = true;
    } else if (!wjSkip(c, 1)) {
      return NET_MALFORMED;
    }
    wjWs(c);
    if (*c.p == ',') {
      c.p++;
      continue;
    }
    if (*c.p == '}') {
      break;
    }
    return NET_MALFORMED;
  }
  return haveRev && haveItems ? NET_OK : NET_MALFORMED;
}

// ---------------------------------------------------------------- applying `networks`

inline void wifiErrSet(char *err, size_t cap, const char *kind, const char *id) {
  if (id) {
    snprintf(err, cap, "%s:%s", kind, id);
  } else {
    snprintf(err, cap, "%s", kind);
  }
}

// Step 1: the whole list, before anything is opened or written. false: err holds `list` or
// `missing:<id>`.
inline bool wifiCheckNetworks(const WifiList &held, const NetList &nl, char *err, size_t cap) {
  bool cur[3] = {false, false, false};
  bool nxt[3] = {false, false, false};
  for (uint8_t i = 0; i < nl.n; i++) {
    const NetItem &it = nl.items[i];
    // A control byte in the SSID: only as the echo of a held id with that exact SSID (a migrated
    // 0.10.0 network); never on a new id (TIN-1537 item 1).
    const int h = wifiIdValid(it.id) ? wifiFind(held, it.id) : -1;
    const bool echo = h >= 0 && held.c[h].role == it.role && strcmp(held.c[h].ssid, it.ssid) == 0;
    if (!wifiIdValid(it.id) || it.role > WIFI_BACKUP || !(wifiSsidValid(it.ssid) || (echo && wifiSsidValidCtl(it.ssid)))) {
      wifiErrSet(err, cap, "list", nullptr);
      return false;
    }
    for (uint8_t j = 0; j < i; j++) {
      if (strcmp(nl.items[j].id, it.id) == 0) {
        wifiErrSet(err, cap, "list", nullptr);
        return false;
      }
    }
    bool *slot = it.next ? &nxt[it.role] : &cur[it.role];
    if (*slot || (it.role == WIFI_BACKUP && it.next)) {
      wifiErrSet(err, cap, "list", nullptr);
      return false;
    }
    *slot = true;
    // A held id accepts only a change of `next`.
    const int k = wifiFind(held, it.id);
    // `u` ids are the board's: one it does not hold (erased by a USB write) is never sent back.
    if (k < 0 && it.id[0] == 'u') {
      wifiErrSet(err, cap, "list", nullptr);
      return false;
    }
    if (k >= 0 && (held.c[k].role != it.role || strcmp(held.c[k].ssid, it.ssid) != 0)) {
      wifiErrSet(err, cap, "list", nullptr);
      return false;
    }
  }
  if (!cur[WIFI_PRIMARY]) {
    wifiErrSet(err, cap, "list", nullptr);
    return false;
  }
  for (uint8_t i = 0; i < nl.n; i++) {
    const NetItem &it = nl.items[i];
    if (wifiFind(held, it.id) < 0 && !it.hasSealed) {
      wifiErrSet(err, cap, "missing", it.id);
      return false;
    }
  }
  return true;
}

enum WifiOpenResult : uint8_t { WIFI_OPEN_OK = 0, WIFI_OPEN_REJECT, WIFI_OPEN_FAULT };

// A local fault (a crypto call failed, bad local input): not the blob's fault, so no net_error;
// the next poll tries again. Everything else that fails to open is `open:<id>`.
inline bool sealIsLocalFault(SealResult r) { return r == SEAL_CRYPTO || r == SEAL_BAD_INPUT; }

// Step 2: opens every item the switch does not hold. pass[i] gets item i's password ("" for held
// ids). REJECT: err holds `open:<id>` (the first that fails). FAULT: a local fault, err untouched.
// Either way every pass is wiped.
inline WifiOpenResult wifiOpenNetworks(const SealCrypto &crypto, const uint8_t sk[32], const uint8_t pk[32], const char *mac,
                             const WifiList &held, const NetList &nl, char (*pass)[kWifiPassMax + 1], char *err,
                             size_t cap) {
  for (uint8_t i = 0; i < nl.n; i++) {
    pass[i][0] = 0;
  }
  for (uint8_t i = 0; i < nl.n; i++) {
    const NetItem &it = nl.items[i];
    if (wifiFind(held, it.id) >= 0) {
      continue;
    }
    const SealResult r =
        sealOpen(crypto, sk, pk, mac, wifiRoleName(it.role), it.ssid, it.sealed, pass[i], kWifiPassMax + 1);
    if (r != SEAL_OK) {
      for (uint8_t j = 0; j < nl.n; j++) {
        wifiWipe(pass[j], kWifiPassMax + 1);
      }
      if (sealIsLocalFault(r)) {
        return WIFI_OPEN_FAULT;
      }
      wifiErrSet(err, cap, "open", it.id);
      return WIFI_OPEN_REJECT;
    }
  }
  return WIFI_OPEN_OK;
}

// Steps 3-4 in RAM: the list as `nl` says, plus the dropped credentials that must be kept.
// onId: the credential the switch is on now (or nullptr). The caller commits it (wifiStoreCommit)
// and then writes nrev = nl.rev, last.
inline void wifiPlanApply(const WifiList &held, const NetList &nl, char (*pass)[kWifiPassMax + 1], const char *onId,
                          WifiList *next) {
  wifiListClear(next);
  next->nrev = nl.rev;
  next->last = held.last;
  for (uint8_t i = 0; i < nl.n && next->n < kWifiMaxCreds; i++) {
    const NetItem &it = nl.items[i];
    WifiCred &c = next->c[next->n++];
    const int k = wifiFind(held, it.id);
    if (k >= 0) {
      c = held.c[k];
    } else {
      wifiCopyStr(c.id, sizeof(c.id), it.id);
      c.role = it.role;
      wifiCopyStr(c.ssid, sizeof(c.ssid), it.ssid);
      wifiCopyStr(c.pass, sizeof(c.pass), pass[i]);
    }
    c.next = it.next;
    c.dropped = false;
  }
  // Held ids the list dropped: kept and marked, after the listed ones, oldest first (those
  // already kept, then those this list drops).
  for (int pass2 = 0; pass2 < 2; pass2++) {
    for (uint8_t i = 0; i < held.n; i++) {
      const WifiCred &h = held.c[i];
      if (h.dropped != (pass2 == 0) || wifiFind(*next, h.id) >= 0) {
        continue;
      }
      while (next->n >= kWifiMaxCreds && wifiEvictOldestKept(next, onId)) {
      }
      if (next->n >= kWifiMaxCreds) {
        continue;  // unreachable: at most 5 listed and 1 kept in use
      }
      WifiCred &c = next->c[next->n++];
      c = h;
      c.dropped = true;
    }
  }
  wifiEraseAllowed(next, onId);
  wifiTrimKept(next, onId);
}

// The switch joined `id`: it is marked "joined once", and dropped credentials that waited for it
// may go. true: changed.
inline bool wifiPlanJoined(const WifiList &held, const char *id, WifiList *next) {
  *next = held;
  bool changed = false;
  const int k = wifiFind(*next, id);
  if (k >= 0 && !next->c[k].joined) {
    next->c[k].joined = true;
    changed = true;
  }
  return wifiEraseAllowed(next, id) || changed;
}

// A poll body that arrived whole: one JSON object whose braces and brackets balance (outside
// strings) and close at the end. A cut body is treated as no body (nothing applied or reported).
inline bool wifiJsonComplete(const char *s) {
  if (!s) {
    return false;
  }
  while (*s == ' ' || *s == '\n' || *s == '\r' || *s == '\t') {
    s++;
  }
  if (*s != '{') {
    return false;
  }
  int depth = 0;
  bool inStr = false;
  const char *end = nullptr;
  for (const char *p = s; *p; p++) {
    const char c = *p;
    if (inStr) {
      if (c == '\\' && p[1]) {
        p++;
      } else if (c == '"') {
        inStr = false;
      }
      continue;
    }
    if (c == '"') {
      inStr = true;
    } else if (c == '{' || c == '[') {
      depth++;
    } else if (c == '}' || c == ']') {
      if (--depth < 0) {
        return false;
      }
      if (depth == 0) {
        end = p;
        break;
      }
    }
  }
  if (!end) {
    return false;
  }
  for (const char *p = end + 1; *p; p++) {
    if (*p != ' ' && *p != '\n' && *p != '\r' && *p != '\t') {
      return false;
    }
  }
  return true;
}
