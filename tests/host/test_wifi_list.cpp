// Host tests for the home Wi-Fi list (wifi_list.h) and the sealed format (wifi_seal.h): ids, USB
// writes, the `networks` parser, the apply rules and order (with power cuts), the erase rules,
// and opening blobs sealed by the console's WebCrypto code (wifi_seal_vectors.h). The crypto
// primitives here are OpenSSL's; the board's are mbedTLS (wifi_net.h). Plain C++, see run.sh.

#include <Preferences.h>

#include <openssl/evp.h>
#include <openssl/hmac.h>

#include <stdio.h>
#include <set>
#include <string>
#include <vector>

#include "wifi_list.h"
#include "wifi_seal.h"
#include "wifi_seal_doc_vector.h"
#include "wifi_seal_vectors.h"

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

// ---------------------------------------------------------------- OpenSSL primitives

static bool hostX25519(uint8_t out[32], const uint8_t sk[32], const uint8_t pk[32]) {
  EVP_PKEY *a = EVP_PKEY_new_raw_private_key(EVP_PKEY_X25519, nullptr, sk, 32);
  EVP_PKEY *b = EVP_PKEY_new_raw_public_key(EVP_PKEY_X25519, nullptr, pk, 32);
  EVP_PKEY_CTX *c = a ? EVP_PKEY_CTX_new(a, nullptr) : nullptr;
  size_t n = 32;
  const bool ok = a && b && c && EVP_PKEY_derive_init(c) == 1 && EVP_PKEY_derive_set_peer(c, b) == 1 &&
                  EVP_PKEY_derive(c, out, &n) == 1 && n == 32;
  EVP_PKEY_CTX_free(c);
  EVP_PKEY_free(b);
  EVP_PKEY_free(a);
  return ok;
}

// HKDF (RFC 5869) with one block of output, from HMAC-SHA256.
static bool hostHkdf(uint8_t out[32], const uint8_t *salt, size_t saltLen, const uint8_t *ikm, size_t ikmLen,
                     const uint8_t *info, size_t infoLen) {
  uint8_t prk[32];
  unsigned int n = 0;
  if (!HMAC(EVP_sha256(), salt, static_cast<int>(saltLen), ikm, ikmLen, prk, &n) || n != 32) {
    return false;
  }
  std::vector<uint8_t> t(info, info + infoLen);
  t.push_back(1);
  return HMAC(EVP_sha256(), prk, 32, t.data(), t.size(), out, &n) && n == 32;
}

static bool hostGcmOpen(uint8_t *pt, const uint8_t key[32], const uint8_t iv[12], const uint8_t *aad, size_t aadLen,
                        const uint8_t *ct, size_t ctLen, const uint8_t tag[16]) {
  EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
  int len = 0;
  bool ok = c && EVP_DecryptInit_ex(c, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) == 1 &&
            EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_SET_IVLEN, 12, nullptr) == 1 &&
            EVP_DecryptInit_ex(c, nullptr, nullptr, key, iv) == 1 &&
            EVP_DecryptUpdate(c, nullptr, &len, aad, static_cast<int>(aadLen)) == 1 &&
            EVP_DecryptUpdate(c, pt, &len, ct, static_cast<int>(ctLen)) == 1 &&
            EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_SET_TAG, 16, const_cast<uint8_t *>(tag)) == 1;
  int fin = 0;
  ok = ok && EVP_DecryptFinal_ex(c, pt + len, &fin) == 1;
  EVP_CIPHER_CTX_free(c);
  return ok;
}

static void hostWipe(void *p, size_t n) { memset(p, 0, n); }

static const SealCrypto kHostCrypto = {hostX25519, hostHkdf, hostGcmOpen, hostWipe};

// A fake X25519 that always answers all zero: the firmware's own check must catch it.
static bool zeroX25519(uint8_t out[32], const uint8_t *, const uint8_t *) {
  memset(out, 0, 32);
  return true;
}
static const SealCrypto kZeroCrypto = {zeroX25519, hostHkdf, hostGcmOpen, hostWipe};

static void testPk(uint8_t pk[32]) {
  size_t n = 0;
  CHECK(sealB64Decode(kSealTestPk, strlen(kSealTestPk), pk, 32, &n));
  CHECK_EQ(n, 32);
}

// ---------------------------------------------------------------- helpers

static void resetNvs() {
  Preferences::store().clear();
  Preferences::writeLog().clear();
  Preferences::powerCutAfter(-1);
}

static WifiList loadList() {
  WifiList l;
  Preferences p;
  p.begin("wifi", true);
  wifiStoreLoad(p, &l);
  p.end();
  return l;
}

static WifiCred cred(const char *id, uint8_t role, bool next, const char *ssid, const char *pass, bool dropped = false) {
  WifiCred c;
  memset(&c, 0, sizeof(c));
  wifiCopyStr(c.id, sizeof(c.id), id);
  c.role = role;
  c.next = next;
  c.dropped = dropped;
  wifiCopyStr(c.ssid, sizeof(c.ssid), ssid);
  wifiCopyStr(c.pass, sizeof(c.pass), pass);
  return c;
}

// Stores a list as if it had been applied before (every blob, the index, nrev, last).
static void seed(const WifiList &l) {
  WifiList empty;
  wifiListClear(&empty);
  Preferences p;
  p.begin("wifi", false);
  CHECK(wifiStoreCommit(p, empty, l));
  p.putUInt("nrev", l.nrev);
  p.putUInt("last", l.last);
  p.end();
  Preferences::writeLog().clear();
}

static WifiList list(std::initializer_list<WifiCred> cs, uint32_t nrev, uint32_t last) {
  WifiList l;
  wifiListClear(&l);
  for (const WifiCred &c : cs) {
    l.c[l.n++] = c;
  }
  l.nrev = nrev;
  l.last = last;
  return l;
}

static NetItem item(const char *id, uint8_t role, bool next, const char *ssid, const char *sealed = nullptr) {
  NetItem it;
  memset(&it, 0, sizeof(it));
  wifiCopyStr(it.id, sizeof(it.id), id);
  it.role = role;
  it.next = next;
  wifiCopyStr(it.ssid, sizeof(it.ssid), ssid);
  if (sealed) {
    it.hasSealed = true;
    wifiCopyStr(it.sealed, sizeof(it.sealed), sealed);
  }
  return it;
}

static NetList netList(uint32_t rev, std::initializer_list<NetItem> items) {
  NetList nl;
  memset(&nl, 0, sizeof(nl));
  nl.rev = rev;
  for (const NetItem &it : items) {
    nl.items[nl.n++] = it;
  }
  return nl;
}

static std::string ids(const WifiList &l) {
  std::string s;
  for (uint8_t i = 0; i < l.n; i++) {
    if (!s.empty()) {
      s += ",";
    }
    s += l.c[i].id;
    if (l.c[i].next) {
      s += "+next";
    }
    if (l.c[i].dropped) {
      s += "+kept";
    }
  }
  return s;
}

static const WifiCred *byId(const WifiList &l, const char *id) {
  const int k = wifiFind(l, id);
  return k >= 0 ? &l.c[k] : nullptr;
}

// ---------------------------------------------------------------- ids and USB writes

static void testIds() {
  CHECK(wifiIdValid("u1"));
  CHECK(wifiIdValid("c4"));
  CHECK(wifiIdValid("abcdefgh"));
  CHECK(!wifiIdValid("abcdefghi"));  // 9 characters
  CHECK(!wifiIdValid(""));
  CHECK(!wifiIdValid("C4"));
  CHECK(!wifiIdValid("c-4"));
  char id[9];
  CHECK(wifiUsbId(1, id, sizeof(id)));
  CHECK_STR(id, "u1");
  CHECK(wifiUsbId(9999999, id, sizeof(id)));
  CHECK_STR(id, "u9999999");
  CHECK(!wifiUsbId(10000000, id, sizeof(id)));  // past u9999999: HUEERR nvs
}

static void testUsbWrites() {
  resetNvs();
  WifiList held = loadList();
  CHECK_EQ(held.n, 0);
  WifiList next;
  char id[9];

  // Improv writes the primary: u1.
  CHECK_EQ(wifiPlanUsbWrite(held, WIFI_PRIMARY, "Casa", "pw1", &next, id, sizeof(id)), WIFI_USB_OK);
  CHECK_STR(id, "u1");
  {
    Preferences p;
    p.begin("wifi", false);
    CHECK(wifiStoreUsbCommit(p, held, next));
    p.end();
  }
  // Order: the counter first, then nrev = 0, then the credential.
  CHECK(Preferences::writeLog().size() >= 3);
  CHECK_STR(Preferences::writeLog()[0], "put:last");
  CHECK_STR(Preferences::writeLog()[1], "put:nrev");
  held = loadList();
  CHECK_EQ(held.last, 1);
  CHECK_EQ(held.nrev, 0);
  CHECK_STR(ids(held), "u1");
  CHECK_STR(held.c[0].pass, "pw1");

  // A console list applied later sets nrev; a USB write sets it back to 0 and replaces the
  // role's current and its next.
  held = list({cred("u1", WIFI_PRIMARY, false, "Casa", "pw1"), cred("c4", WIFI_PRIMARY, true, "Casa", "pw2"),
               cred("u2", WIFI_BACKUP, false, "Phone", "pwb")},
              7, 2);
  resetNvs();
  seed(held);
  CHECK_EQ(wifiPlanUsbWrite(held, WIFI_PRIMARY, "Nueva", "pw3", &next, id, sizeof(id)), WIFI_USB_OK);
  CHECK_STR(id, "u3");
  CHECK_STR(ids(next), "u2,u3");
  CHECK_EQ(next.nrev, 0);
  {
    Preferences p;
    p.begin("wifi", false);
    CHECK(wifiStoreUsbCommit(p, held, next));
    p.end();
  }
  WifiList after = loadList();
  CHECK_STR(ids(after), "u2,u3");
  CHECK_EQ(after.nrev, 0);
  CHECK_EQ(after.last, 3);
  {
    Preferences p;
    p.begin("wifi", true);
    CHECK(!p.isKey("n_u1"));
    CHECK(!p.isKey("n_c4"));
    p.end();
  }

  // Removing a role (HUENET backup with no SSID): no new id, the counter is not used.
  CHECK_EQ(wifiPlanUsbWrite(after, WIFI_BACKUP, "", "", &next, id, sizeof(id)), WIFI_USB_OK);
  CHECK_STR(id, "");
  CHECK_STR(ids(next), "u3");
  CHECK_EQ(next.last, 3);
  // Then a new backup gets u4: an id is never reused, even after its credential is gone.
  WifiList next2;
  CHECK_EQ(wifiPlanUsbWrite(next, WIFI_BACKUP, "Phone", "x", &next2, id, sizeof(id)), WIFI_USB_OK);
  CHECK_STR(id, "u4");
  // A password with no SSID is refused.
  CHECK_EQ(wifiPlanUsbWrite(next, WIFI_BACKUP, "", "x", &next2, id, sizeof(id)), WIFI_USB_BAD);
  // The counter is full: HUEERR nvs, nothing changes.
  WifiList full = list({cred("u9999999", WIFI_PRIMARY, false, "Casa", "a")}, 0, 9999999);
  CHECK_EQ(wifiPlanUsbWrite(full, WIFI_BACKUP, "Phone", "x", &next2, id, sizeof(id)), WIFI_USB_COUNTER);
  CHECK_STR(ids(next2), "u9999999");

  // HUECLR erases the namespace, counter included: the next board starts at u1.
  resetNvs();
  seed(after);
  {
    Preferences p;
    p.begin("wifi", false);
    p.clear();
    p.end();
  }
  CHECK_EQ(loadList().last, 0);
}

static void testMigration() {
  WifiList held;
  wifiListClear(&held);
  WifiList next;
  char id[9];
  WifiUsbResult r;
  // First boot of this firmware: the driver's network becomes the primary, u1, nrev 0.
  CHECK(wifiPlanMigrate(held, "Casa", "hunter22", &next, id, sizeof(id), &r));
  CHECK_STR(id, "u1");
  CHECK_EQ(next.nrev, 0);
  CHECK(wifiCurrentPrimary(next) && strcmp(wifiCurrentPrimary(next)->ssid, "Casa") == 0);
  // The same network again (boot while an update waits for confirmation): no new id.
  CHECK(!wifiPlanMigrate(next, "Casa", "hunter22", &held, id, sizeof(id), &r));
  CHECK_EQ(r, WIFI_USB_OK);
  // A different one (a rollback, then Improv on the old firmware, then the update again):
  // overwrites the primary with a new id.
  WifiList again;
  CHECK(wifiPlanMigrate(next, "Otra", "pw", &again, id, sizeof(id), &r));
  CHECK_STR(id, "u2");
  CHECK_STR(ids(again), "u2");
  // An empty driver network migrates nothing.
  CHECK(!wifiPlanMigrate(next, "", "", &again, id, sizeof(id), &r));
}

// ---------------------------------------------------------------- register JSON

static void testListJson() {
  WifiList l = list({cred("u1", WIFI_PRIMARY, false, "Casa", "pw"), cred("c4", WIFI_PRIMARY, true, "Casa", "pw2"),
                     cred("u2", WIFI_BACKUP, false, "Tomas\xE2\x80\x99s \"iPhone\"", "pwb"),
                     cred("u0", WIFI_SECONDARY, false, "Old", "x", true)},
                    7, 2);
  String out;
  wifiListJson(l, out);
  CHECK_STR(out.c_str(),
            "[{\"id\":\"u1\",\"role\":\"primary\",\"next\":false,\"ssid\":\"Casa\"},"
            "{\"id\":\"c4\",\"role\":\"primary\",\"next\":true,\"ssid\":\"Casa\"},"
            "{\"id\":\"u2\",\"role\":\"backup\",\"next\":false,\"ssid\":\"Tomas\xE2\x80\x99s \\\"iPhone\\\"\"}]");
  // No password anywhere, and the kept credential is not reported.
  CHECK(strstr(out.c_str(), "pw") == nullptr);
  CHECK(strstr(out.c_str(), "u0") == nullptr);
}

// ---------------------------------------------------------------- poll parser

static void testParse() {
  NetList nl;
  CHECK_EQ(wifiParseNetworks("{\"rev\":3,\"pages\":[]}", &nl), NET_ABSENT);
  CHECK_EQ(wifiParseNetworks("{\"rev\":3,\"networks\":null}", &nl), NET_ABSENT);

  const char *body =
      "{\"rev\":12,\"pages\":[{\"name\":\"networks\"}],\"networks\": {\"rev\": 7, \"items\": ["
      "{\"id\":\"u1\",\"role\":\"primary\",\"next\":false,\"ssid\":\"Casa\"},"
      "{\"id\":\"c4\",\"role\":\"primary\",\"next\":true,\"ssid\":\"Casa\",\"sealed\":\"AQ\",\"extra\":{\"a\":[1,2]}},"
      "{\"id\":\"u2\",\"role\":\"backup\",\"next\":false,\"ssid\":\"Tomas\\u2019s iPhone\"},"
      "{\"id\":\"c9\",\"role\":\"secondary\",\"next\":false,\"ssid\":\"Tomas\xE2\x80\x99s \\ud83d\\ude00\\/x\"}"
      "]},\"ota\":null}";
  CHECK_EQ(wifiParseNetworks(body, &nl), NET_OK);
  CHECK_EQ(nl.rev, 7);
  CHECK_EQ(nl.n, 4);
  CHECK_STR(nl.items[0].id, "u1");
  CHECK(!nl.items[0].hasSealed);
  CHECK(nl.items[1].next);
  CHECK(nl.items[1].hasSealed);
  CHECK_STR(nl.items[1].sealed, "AQ");
  // \u2019 (curly apostrophe) decodes to the same UTF-8 bytes the console sends raw.
  CHECK_STR(nl.items[2].ssid, "Tomas\xE2\x80\x99s iPhone");
  CHECK_EQ(nl.items[2].role, WIFI_BACKUP);
  // Raw UTF-8, a surrogate pair (U+1F600) and \/ in one SSID.
  CHECK_STR(nl.items[3].ssid, "Tomas\xE2\x80\x99s \xF0\x9F\x98\x80/x");

  // Malformed: a lone surrogate, a missing field, a wrong type, too many items, rev 0, a
  // control character, an SSID over 32 bytes, broken JSON.
  CHECK_EQ(wifiParseNetworks("{\"networks\":{\"rev\":1,\"items\":[{\"id\":\"a\",\"role\":\"primary\",\"next\":false,"
                             "\"ssid\":\"\\ud83d\"}]}}",
                             &nl),
           NET_MALFORMED);
  CHECK_EQ(wifiParseNetworks("{\"networks\":{\"rev\":1,\"items\":[{\"id\":\"a\",\"role\":\"primary\",\"ssid\":\"C\"}]}}",
                             &nl),
           NET_MALFORMED);
  CHECK_EQ(wifiParseNetworks(
               "{\"networks\":{\"rev\":1,\"items\":[{\"id\":\"a\",\"role\":\"primary\",\"next\":0,\"ssid\":\"C\"}]}}", &nl),
           NET_MALFORMED);
  std::string many = "{\"networks\":{\"rev\":1,\"items\":[";
  for (int i = 0; i < 9; i++) {
    many += std::string(i ? "," : "") + "{\"id\":\"a" + std::to_string(i) +
            "\",\"role\":\"primary\",\"next\":false,\"ssid\":\"C\"}";
  }
  many += "]}}";
  CHECK_EQ(wifiParseNetworks(many.c_str(), &nl), NET_MALFORMED);
  CHECK_EQ(wifiParseNetworks("{\"networks\":{\"rev\":0,\"items\":[]}}", &nl), NET_MALFORMED);
  CHECK_EQ(wifiParseNetworks("{\"networks\":{\"rev\":1,\"items\":[{\"id\":\"a\",\"role\":\"primary\",\"next\":false,"
                             "\"ssid\":\"a\tb\"}]}}",
                             &nl),
           NET_MALFORMED);
  CHECK_EQ(wifiParseNetworks("{\"networks\":{\"rev\":1,\"items\":[{\"id\":\"a\",\"role\":\"primary\",\"next\":false,"
                             "\"ssid\":\"123456789012345678901234567890123\"}]}}",
                             &nl),
           NET_MALFORMED);
  CHECK_EQ(wifiParseNetworks("{\"networks\":{\"rev\":1,\"items\":[}", &nl), NET_MALFORMED);
}

// ---------------------------------------------------------------- check (step 1)

static void testCheck() {
  const WifiList held = list({cred("u1", WIFI_PRIMARY, false, "Casa", "pw"), cred("u2", WIFI_BACKUP, false, "Phone", "b")},
                             0, 2);
  char err[17];
  // A held id may change only `next`; new ids carry `sealed`.
  CHECK(wifiCheckNetworks(held, netList(5, {item("u1", WIFI_PRIMARY, false, "Casa"), item("u2", WIFI_BACKUP, false, "Phone"),
                                            item("c4", WIFI_PRIMARY, true, "Casa", kSealCasa)}),
                          err, sizeof(err)));
  CHECK(wifiCheckNetworks(held, netList(5, {item("u1", WIFI_PRIMARY, true, "Casa"), item("c4", WIFI_PRIMARY, false, "Casa", "x")}),
                          err, sizeof(err)));
  // A held id with another SSID or role: the whole list, `list`.
  CHECK(!wifiCheckNetworks(held, netList(5, {item("u1", WIFI_PRIMARY, false, "Other")}), err, sizeof(err)));
  CHECK_STR(err, "list");
  CHECK(!wifiCheckNetworks(held, netList(5, {item("c4", WIFI_PRIMARY, false, "Casa", "x"), item("u2", WIFI_SECONDARY, false, "Phone")}),
                           err, sizeof(err)));
  CHECK_STR(err, "list");
  // Repeated id, two currents of a role, a `next` backup, no current primary, a bad id.
  CHECK(!wifiCheckNetworks(held, netList(5, {item("u1", WIFI_PRIMARY, false, "Casa"), item("u1", WIFI_PRIMARY, true, "Casa")}), err,
                           sizeof(err)));
  CHECK_STR(err, "list");
  CHECK(!wifiCheckNetworks(held, netList(5, {item("u1", WIFI_PRIMARY, false, "Casa"), item("c5", WIFI_PRIMARY, false, "X", "s")}), err,
                           sizeof(err)));
  CHECK_STR(err, "list");
  CHECK(!wifiCheckNetworks(held, netList(5, {item("u1", WIFI_PRIMARY, false, "Casa"), item("c5", WIFI_BACKUP, true, "X", "s")}), err,
                           sizeof(err)));
  CHECK_STR(err, "list");
  CHECK(!wifiCheckNetworks(held, netList(5, {item("u2", WIFI_BACKUP, false, "Phone")}), err, sizeof(err)));
  CHECK_STR(err, "list");
  CHECK(!wifiCheckNetworks(held, netList(5, {item("u1", WIFI_PRIMARY, false, "Casa"), item("C5", WIFI_BACKUP, false, "X", "s")}), err,
                           sizeof(err)));
  CHECK_STR(err, "list");
  // An id the switch does not hold, without `sealed`: `missing:<id>` (the first one).
  CHECK(!wifiCheckNetworks(held, netList(5, {item("u1", WIFI_PRIMARY, false, "Casa"), item("c7", WIFI_SECONDARY, false, "Of"),
                                             item("c8", WIFI_SECONDARY, true, "Of")}),
                           err, sizeof(err)));
  CHECK_STR(err, "missing:c7");
  // A `u` id the switch no longer has (erased by a USB write) is missing too.
  CHECK(!wifiCheckNetworks(held, netList(5, {item("u0", WIFI_PRIMARY, false, "Casa")}), err, sizeof(err)));
  CHECK_STR(err, "list");
}

// ---------------------------------------------------------------- sealed format (step 2)

static void testSeal() {
  uint8_t pk[32];
  testPk(pk);
  // The board's public key is X25519(sk, 9), the same as the console's WebCrypto export.
  uint8_t mine[32];
  static const uint8_t kBase[32] = {9};
  CHECK(hostX25519(mine, kSealTestSk, kBase));
  CHECK(memcmp(mine, pk, 32) == 0);
  char b64[44];
  CHECK_EQ(sealB64Encode(pk, 32, b64, sizeof(b64)), 43);
  CHECK_STR(b64, kSealTestPk);

  char pass[65];
  CHECK_EQ(sealOpen(kHostCrypto, kSealTestSk, pk, kSealTestMac, "primary", "Casa", kSealCasa, pass, sizeof(pass)), SEAL_OK);
  CHECK_STR(pass, "hunter22");
  CHECK_EQ(sealOpen(kHostCrypto, kSealTestSk, pk, kSealTestMac, "backup", "Tomas\xE2\x80\x99s iPhone", kSealIphone, pass,
                    sizeof(pass)),
           SEAL_OK);
  CHECK_STR(pass, kSealIphonePass);  // 64 bytes: the longest
  CHECK_EQ(sealOpen(kHostCrypto, kSealTestSk, pk, kSealTestMac, "secondary", "Oficina", kSealOpen, pass, sizeof(pass)), SEAL_OK);
  CHECK_STR(pass, "");  // an open network

  // The AAD binds MAC, role and SSID: a blob moved anywhere else does not open.
  CHECK_EQ(sealOpen(kHostCrypto, kSealTestSk, pk, "aabbccddeef0", "primary", "Casa", kSealCasa, pass, sizeof(pass)), SEAL_TAG);
  CHECK_EQ(sealOpen(kHostCrypto, kSealTestSk, pk, kSealTestMac, "secondary", "Casa", kSealCasa, pass, sizeof(pass)), SEAL_TAG);
  CHECK_EQ(sealOpen(kHostCrypto, kSealTestSk, pk, kSealTestMac, "primary", "casa", kSealCasa, pass, sizeof(pass)), SEAL_TAG);
  CHECK_STR(pass, "");  // nothing left behind on a failure
  CHECK_EQ(sealOpen(kHostCrypto, kSealTestSk, pk, kSealTestMac, "backup", "Tomas's iPhone", kSealIphone, pass, sizeof(pass)),
           SEAL_TAG);
  // Another board's key: the salt (and the shared secret) differ.
  uint8_t sk2[32];
  memcpy(sk2, kSealTestSk, 32);
  sk2[5] ^= 1;
  CHECK_EQ(sealOpen(kHostCrypto, sk2, pk, kSealTestMac, "primary", "Casa", kSealCasa, pass, sizeof(pass)), SEAL_TAG);
  // One changed character of the ciphertext.
  std::string t = kSealCasa;
  t[100] = t[100] == 'A' ? 'B' : 'A';
  CHECK_EQ(sealOpen(kHostCrypto, kSealTestSk, pk, kSealTestMac, "primary", "Casa", t.c_str(), pass, sizeof(pass)), SEAL_TAG);

  // Version byte, length, base64url.
  CHECK_EQ(sealOpen(kHostCrypto, kSealTestSk, pk, kSealTestMac, "primary", "Casa", kSealVersion2, pass, sizeof(pass)),
           SEAL_BAD_VERSION);
  CHECK_EQ(sealOpen(kHostCrypto, kSealTestSk, pk, kSealTestMac, "primary", "Casa", std::string(kSealCasa).substr(0, 167).c_str(),
                    pass, sizeof(pass)),
           SEAL_BAD_LENGTH);
  std::string bad = kSealCasa;
  bad[10] = '=';
  CHECK_EQ(sealOpen(kHostCrypto, kSealTestSk, pk, kSealTestMac, "primary", "Casa", bad.c_str(), pass, sizeof(pass)), SEAL_BAD_B64);
  bad = kSealCasa;
  bad[10] = '+';  // standard base64, not base64url
  CHECK_EQ(sealOpen(kHostCrypto, kSealTestSk, pk, kSealTestMac, "primary", "Casa", bad.c_str(), pass, sizeof(pass)), SEAL_BAD_B64);

  // Padding: a length byte over 64, a pad byte that is not zero (both sealed correctly).
  CHECK_EQ(sealOpen(kHostCrypto, kSealTestSk, pk, kSealTestMac, "primary", "Casa", kSealBadLen, pass, sizeof(pass)), SEAL_BAD_PAD);
  CHECK_EQ(sealOpen(kHostCrypto, kSealTestSk, pk, kSealTestMac, "primary", "Casa", kSealBadPad, pass, sizeof(pass)), SEAL_BAD_PAD);

  // An all-zero X25519 result is refused by the firmware itself, whatever the library does.
  CHECK_EQ(sealOpen(kZeroCrypto, kSealTestSk, pk, kSealTestMac, "primary", "Casa", kSealCasa, pass, sizeof(pass)),
           SEAL_ZERO_SHARED);

  // AAD and HKDF info bytes, as the docs' worked example: 25 and 23 bytes.
  uint8_t aad[kSealAadMax];
  const size_t al = sealBuildAad(aad, sizeof(aad), "aabbccddeeff", "primary", "Casa");
  CHECK_EQ(al, 25);
  CHECK(memcmp(aad, "aabbccddeeff\0primary\0Casa", 25) == 0);
  uint8_t info[32];
  CHECK_EQ(sealBuildInfo(info, sizeof(info), "aabbccddeeff"), 23);
  CHECK(memcmp(info, "hue-wifi-v1aabbccddeeff", 23) == 0);

  // Unpad on its own.
  uint8_t plain[65] = {0};
  memcpy(plain, "abc", 3);
  plain[64] = 3;
  size_t n = 0;
  CHECK(sealUnpad(plain, pass, sizeof(pass), &n));
  CHECK_EQ(n, 3);
  plain[40] = 1;
  CHECK(!sealUnpad(plain, pass, sizeof(pass), &n));
  plain[40] = 0;
  plain[64] = 65;
  CHECK(!sealUnpad(plain, pass, sizeof(pass), &n));
}

// The console docs' own test vector (device-api.md "Test vector"): the bytes the browser and
// both firmwares test. Its sk is not clamped: X25519 clamps it, as mbedTLS does on the board.
static void testDocVector() {
  uint8_t pk[32];
  size_t n = 0;
  CHECK(sealB64Decode(kDocPk, strlen(kDocPk), pk, sizeof(pk), &n));
  CHECK_EQ(n, 32);
  uint8_t mine[32];
  static const uint8_t kBase[32] = {9};
  CHECK(hostX25519(mine, kDocSk, kBase));
  CHECK(memcmp(mine, pk, 32) == 0);
  char pass[65];
  CHECK_EQ(sealOpen(kHostCrypto, kDocSk, pk, kDocMac, kDocRole, kDocSsid, kDocSealed, pass, sizeof(pass)), SEAL_OK);
  CHECK_STR(pass, kDocPassword);
  CHECK_EQ(sealOpen(kHostCrypto, kDocSk, pk, kDocMac, "primary", kDocSsid, kDocSealed, pass, sizeof(pass)), SEAL_TAG);
  CHECK_EQ(sealOpen(kHostCrypto, kDocSk, pk, kDocMac, kDocRole, "Tomas's iPhone", kDocSealed, pass, sizeof(pass)), SEAL_TAG);
}

// ---------------------------------------------------------------- apply (steps 2-5)

static const WifiList kHeld0 = list({cred("u1", WIFI_PRIMARY, false, "Casa", "old"), cred("u2", WIFI_BACKUP, false, "Phone", "b")},
                                    0, 2);

// Opens, plans and commits nl over what NVS holds, like wifi_net.h does. onId: the credential in use.
static bool apply(const NetList &nl, const char *onId, char *err, size_t cap) {
  WifiList held = loadList();
  if (!wifiCheckNetworks(held, nl, err, cap)) {
    return false;
  }
  uint8_t pk[32];
  testPk(pk);
  char pass[kWifiMaxItems][kWifiPassMax + 1];
  if (wifiOpenNetworks(kHostCrypto, kSealTestSk, pk, kSealTestMac, held, nl, pass, err, cap) != WIFI_OPEN_OK) {
    return false;
  }
  WifiList next;
  wifiPlanApply(held, nl, pass, onId, &next);
  Preferences p;
  p.begin("wifi", false);
  const bool ok = wifiStoreApplyCommit(p, held, next);
  p.end();
  return ok;
}

static void testApplyOpen() {
  resetNvs();
  seed(kHeld0);
  char err[17];
  // A prepared change of the primary: c4 (next) arrives sealed.
  NetList nl = netList(7, {item("u1", WIFI_PRIMARY, false, "Casa"), item("c4", WIFI_PRIMARY, true, "Casa", kSealCasa),
                           item("u2", WIFI_BACKUP, false, "Phone")});
  CHECK(apply(nl, "u1", err, sizeof(err)));
  WifiList l = loadList();
  CHECK_EQ(l.nrev, 7);
  CHECK_STR(ids(l), "u1,c4+next,u2");
  CHECK_STR(byId(l, "c4")->pass, "hunter22");
  CHECK_STR(byId(l, "u1")->pass, "old");  // a held id keeps its password
  // nrev is the last write.
  CHECK_STR(Preferences::writeLog().back(), "put:nrev");

  // A blob sealed for another role does not open: `open:<id>`, nothing changes.
  resetNvs();
  seed(kHeld0);
  nl = netList(8, {item("u1", WIFI_PRIMARY, false, "Casa"), item("c5", WIFI_SECONDARY, false, "Casa", kSealCasa)});
  CHECK(!apply(nl, "u1", err, sizeof(err)));
  CHECK_STR(err, "open:c5");
  CHECK(Preferences::writeLog().empty());
  CHECK_STR(ids(loadList()), "u1,u2");
  // The first failing item is named when several fail.
  nl = netList(8, {item("u1", WIFI_PRIMARY, false, "Casa"), item("c6", WIFI_PRIMARY, true, "Casa", kSealVersion2),
                   item("c5", WIFI_SECONDARY, false, "Casa", kSealCasa)});
  CHECK(!apply(nl, "u1", err, sizeof(err)));
  CHECK_STR(err, "open:c6");
  // A held id ignores `sealed` (even one that would not open).
  resetNvs();
  seed(kHeld0);
  nl = netList(9, {item("u1", WIFI_PRIMARY, false, "Casa", kSealVersion2), item("u2", WIFI_BACKUP, false, "Phone")});
  CHECK(apply(nl, "u1", err, sizeof(err)));
  CHECK_EQ(loadList().nrev, 9);
}

// Every prefix of an apply's writes, then a "reboot": the list loads, every listed id has its
// blob, no blob is outside the index, and the old nrev stays unless the apply finished. Sending
// the same list again then finishes it (held ids are kept).
static void testPowerCut() {
  const NetList nl = netList(7, {item("u1", WIFI_PRIMARY, true, "Casa"), item("c4", WIFI_PRIMARY, false, "Nueva", kSealCasa),
                                 item("c5", WIFI_SECONDARY, false, "Oficina", kSealOpen)});
  // How many writes does a full apply take?
  resetNvs();
  seed(kHeld0);
  char err[17];
  NetList fixed = nl;
  // kSealCasa is sealed for "Casa", so c4 must keep SSID "Casa" to open.
  wifiCopyStr(fixed.items[1].ssid, sizeof(fixed.items[1].ssid), "Casa");
  CHECK(apply(fixed, "u1", err, sizeof(err)));
  const size_t total = Preferences::writeLog().size();
  CHECK(total >= 4);
  const std::string finalIds = ids(loadList());
  // u2 (the backup) is dropped while the switch is on u1: kept, or erased at once (P2-2).
  CHECK_STR(finalIds, kEraseDroppedWithoutSameRole ? "u1+next,c4,c5" : "u1+next,c4,c5,u2+kept");

  for (size_t cut = 0; cut < total; cut++) {
    resetNvs();
    seed(kHeld0);
    Preferences::powerCutAfter(static_cast<long>(cut));
    CHECK(!apply(fixed, "u1", err, sizeof(err)));
    Preferences::powerCutAfter(-1);
    const WifiList l = loadList();
    CHECK_EQ(l.nrev, 0);  // nrev is written last
    // Everything the index lists has a blob, and no blob hides outside the index.
    Preferences p;
    p.begin("wifi", true);
    const std::string idx = p.getString("ids", "").c_str();
    for (const auto &kv : Preferences::store()["wifi"]) {
      if (kv.first.rfind("n_", 0) == 0) {
        CHECK(("," + idx + ",").find("," + kv.first.substr(2) + ",") != std::string::npos);
      }
    }
    p.end();
    // The primary is never lost: u1 or c4 (both "Casa") is there.
    CHECK(byId(l, "u1") != nullptr || byId(l, "c4") != nullptr);
    // The next poll brings the same list: it applies on top of whatever survived.
    CHECK(apply(fixed, "u1", err, sizeof(err)));
    CHECK_STR(ids(loadList()), finalIds);
    CHECK_EQ(loadList().nrev, 7);
  }
}

// ---------------------------------------------------------------- erase rules (invariant 5)

static void testEraseRules() {
  WifiList held = list({cred("u1", WIFI_PRIMARY, false, "Casa", "old"), cred("c4", WIFI_PRIMARY, true, "Casa", "new"),
                        cred("u2", WIFI_BACKUP, false, "Phone", "b"), cred("u3", WIFI_SECONDARY, false, "Of", "s")},
                       7, 3);
  char pass[kWifiMaxItems][kWifiPassMax + 1] = {};
  // Promotion: c4 becomes the current primary and u1 is dropped.
  const NetList promoted = netList(8, {item("c4", WIFI_PRIMARY, false, "Casa"), item("u2", WIFI_BACKUP, false, "Phone"),
                                       item("u3", WIFI_SECONDARY, false, "Of")});
  WifiList next;
  // Still on u1: kept (marked), until the switch joins c4.
  wifiPlanApply(held, promoted, pass, "u1", &next);
  CHECK_STR(ids(next), "c4,u2,u3,u1+kept");
  // On the backup: joining the backup never counts.
  wifiPlanApply(held, promoted, pass, "u2", &next);
  CHECK_STR(ids(next), "c4,u2,u3,u1+kept");
  WifiList after;
  wifiPlanJoined(next, "u2", &after);
  CHECK_STR(ids(after), "c4,u2,u3,u1+kept");
  wifiPlanJoined(next, "u3", &after);  // another home role does not count either
  CHECK_STR(ids(after), "c4,u2,u3,u1+kept");
  // Joining c4 (listed, same role) lets u1 go, and marks c4 "joined once".
  CHECK(wifiPlanJoined(next, "c4", &after));
  CHECK_STR(ids(after), "c4,u2,u3");
  CHECK(byId(after, "c4")->joined);
  CHECK(!byId(next, "c4")->joined);
  // Already on c4 when the list arrives: u1 goes at once.
  wifiPlanApply(held, promoted, pass, "c4", &next);
  CHECK_STR(ids(next), "c4,u2,u3");
  // Joining the kept credential itself (last resort) does not erase it.
  wifiPlanApply(held, promoted, pass, "u1", &next);
  wifiPlanJoined(next, "u1", &after);
  CHECK_STR(ids(after), "c4,u2,u3,u1+kept");

  // P2-2 (decided by Tomas: erase; the tests run with both values). A dropped backup and a
  // removed role (secondary gone from the list): never touched by the same-role rule.
  const NetList noBackup = netList(9, {item("u1", WIFI_PRIMARY, false, "Casa")});
  WifiList h2 = list({cred("u1", WIFI_PRIMARY, false, "Casa", "a"), cred("u2", WIFI_BACKUP, false, "Phone", "b"),
                      cred("u3", WIFI_SECONDARY, false, "Of", "s")},
                     8, 3);
  wifiPlanApply(h2, noBackup, pass, "u1", &next);
  if (kEraseDroppedWithoutSameRole) {
    CHECK_STR(ids(next), "u1");  // not on them: erased at once
  } else {
    CHECK_STR(ids(next), "u1,u2+kept,u3+kept");
    wifiPlanJoined(next, "u1", &after);
    CHECK_STR(ids(after), "u1,u2+kept,u3+kept");
    // Kept ones are not reported to the console.
    String js;
    wifiListJson(next, js);
    CHECK(strstr(js.c_str(), "u2") == nullptr);
  }
  // On the backup when it is dropped: kept while on it (never erased on leaving), erased at the
  // next successful join of another credential; rejoining it keeps it.
  wifiPlanApply(h2, noBackup, pass, "u2", &next);
  CHECK(byId(next, "u2") && byId(next, "u2")->dropped);
  wifiPlanJoined(next, "u2", &after);
  CHECK(byId(after, "u2") != nullptr);
  wifiPlanJoined(next, "u1", &after);
  CHECK_EQ(byId(after, "u2") == nullptr, kEraseDroppedWithoutSameRole);
  // After a reboot (no credential in use, nothing joined yet): nothing erased until a join.
  WifiList rebooted = next;
  WifiList none;
  wifiPlanApply(rebooted, noBackup, pass, "u2", &none);
  CHECK(byId(none, "u2") != nullptr);
  wifiPlanJoined(rebooted, "u1", &after);
  CHECK_EQ(byId(after, "u2") == nullptr, kEraseDroppedWithoutSameRole);
  // TIN-1537 item 9: after a reboot the switch is on nothing yet (null held id): "unknown", so
  // nothing goes at once; the next join of another credential erases it.
  wifiPlanApply(rebooted, noBackup, pass, nullptr, &none);
  CHECK(byId(none, "u2") != nullptr);
  wifiPlanApply(rebooted, noBackup, pass, "", &none);
  CHECK(byId(none, "u2") != nullptr);
  wifiPlanJoined(none, "u1", &after);
  CHECK_EQ(byId(after, "u2") == nullptr, kEraseDroppedWithoutSameRole);
  // The same-role rule is untouched by the constant: a dropped primary waits for a primary join.
  const NetList promoted2 = netList(10, {item("c4", WIFI_PRIMARY, false, "Casa")});
  WifiList h7 = list({cred("u1", WIFI_PRIMARY, false, "Casa", "old"), cred("c4", WIFI_PRIMARY, true, "Casa", "new")}, 9, 1);
  wifiPlanApply(h7, promoted2, pass, nullptr, &next);
  CHECK_STR(ids(next), "c4,u1+kept");

  // Kept: at most one per role and two in all.
  WifiList h3 = list({cred("c6", WIFI_PRIMARY, false, "Casa", "a"), cred("u7", WIFI_BACKUP, false, "P3", "b"),
                      cred("u2", WIFI_BACKUP, false, "P1", "b", true), cred("u5", WIFI_BACKUP, false, "P2", "b", true)},
                     9, 7);
  const NetList newBackup = netList(10, {item("c6", WIFI_PRIMARY, false, "Casa"), item("c8", WIFI_BACKUP, false, "P4", "x")});
  char pw[kWifiMaxItems][kWifiPassMax + 1] = {};
  wifiPlanApply(h3, newBackup, pw, "c6", &next);
  CHECK_STR(ids(next), kEraseDroppedWithoutSameRole ? "c6,c8" : "c6,c8,u7+kept");
  wifiPlanApply(h3, newBackup, pw, "u2", &next);  // on the oldest kept one: it stays
  CHECK_STR(ids(next), "c6,c8,u2+kept");
  // One per role: one the switch has joined wins over newer ones it never joined.
  WifiList h6 = h3;
  for (uint8_t i = 0; i < h6.n; i++) {
    h6.c[i].joined = strcmp(h6.c[i].id, "u5") == 0;
  }
  wifiPlanApply(h6, newBackup, pw, "c6", &next);
  CHECK_STR(ids(next), kEraseDroppedWithoutSameRole ? "c6,c8" : "c6,c8,u5+kept");
  // Two in all: home roles win over the backup; then joined over never joined.
  WifiList h5 = list({cred("c9", WIFI_PRIMARY, false, "Casa", "a"), cred("u1", WIFI_PRIMARY, false, "Old", "a", true),
                      cred("u3", WIFI_SECONDARY, false, "Of", "s"), cred("u2", WIFI_BACKUP, false, "P1", "b")},
                     9, 7);
  const NetList onlyPrimary = netList(12, {item("c9", WIFI_PRIMARY, false, "Casa")});
  wifiPlanApply(h5, onlyPrimary, pw, "u2", &next);  // on the backup: it stays
  CHECK_STR(ids(next), kEraseDroppedWithoutSameRole ? "c9,u1+kept,u2+kept" : "c9,u3+kept,u2+kept");
  wifiPlanApply(h5, onlyPrimary, pw, "x0", &next);  // on none of them ("x0": not held): the backup goes first
  CHECK_STR(ids(next), kEraseDroppedWithoutSameRole ? "c9,u1+kept" : "c9,u1+kept,u3+kept");
  if (!kEraseDroppedWithoutSameRole) {
    // Same roles: the one never joined goes before the one joined, even if it is newer.
    WifiList h8 = list({cred("c9", WIFI_PRIMARY, false, "Casa", "a"), cred("u1", WIFI_PRIMARY, false, "Old", "a", true),
                        cred("u3", WIFI_SECONDARY, false, "Of", "s"), cred("u4", WIFI_BACKUP, false, "P1", "b", true),
                        cred("u2", WIFI_BACKUP, false, "P2", "b")},
                       9, 7);
    for (uint8_t i = 0; i < h8.n; i++) {
      h8.c[i].joined = strcmp(h8.c[i].id, "u3") == 0;
    }
    // Kept candidates: u1 (primary), u3 (secondary, joined) and the newest backup: the backup goes.
    wifiPlanApply(h8, onlyPrimary, pw, "x0", &next);
    CHECK_STR(ids(next), "c9,u1+kept,u3+kept");
  }
  // A listed id that had been dropped comes back unmarked.
  WifiList h4 = list({cred("c6", WIFI_PRIMARY, false, "Casa", "a"), cred("u2", WIFI_BACKUP, false, "P1", "b", true)}, 9, 7);
  const NetList back = netList(11, {item("c6", WIFI_PRIMARY, false, "Casa"), item("u2", WIFI_BACKUP, false, "P1")});
  wifiPlanApply(h4, back, pw, "c6", &next);
  CHECK_STR(ids(next), "c6,u2");
  CHECK_EQ(wifiKeptCount(next), 0);
}

// The fixes from the review: local faults, cut bodies, control bytes, `u` ids.
static bool failX25519(uint8_t *, const uint8_t *, const uint8_t *) { return false; }
static const SealCrypto kFailCrypto = {failX25519, hostHkdf, hostGcmOpen, hostWipe};

static void testReviewFixes() {
  uint8_t pk[32];
  testPk(pk);
  char pass[kWifiMaxItems][kWifiPassMax + 1];
  char err[17] = "unset";
  const NetList nl = netList(5, {item("u1", WIFI_PRIMARY, false, "Casa"), item("c4", WIFI_PRIMARY, true, "Casa", kSealCasa)});
  // A crypto call that fails locally is a fault: no net_error, the next poll tries again.
  CHECK_EQ(wifiOpenNetworks(kFailCrypto, kSealTestSk, pk, kSealTestMac, kHeld0, nl, pass, err, sizeof(err)), WIFI_OPEN_FAULT);
  CHECK_STR(err, "unset");
  CHECK(sealIsLocalFault(SEAL_CRYPTO));
  CHECK(sealIsLocalFault(SEAL_BAD_INPUT));
  CHECK(!sealIsLocalFault(SEAL_TAG));
  CHECK(!sealIsLocalFault(SEAL_ZERO_SHARED));
  CHECK(!sealIsLocalFault(SEAL_BAD_VERSION));
  // A blob that does not open is still `open:<id>`.
  const NetList bad = netList(5, {item("u1", WIFI_PRIMARY, false, "Casa"), item("c4", WIFI_PRIMARY, true, "Casa", kSealVersion2)});
  CHECK_EQ(wifiOpenNetworks(kHostCrypto, kSealTestSk, pk, kSealTestMac, kHeld0, bad, pass, err, sizeof(err)), WIFI_OPEN_REJECT);
  CHECK_STR(err, "open:c4");
  CHECK_EQ(wifiOpenNetworks(kZeroCrypto, kSealTestSk, pk, kSealTestMac, kHeld0, nl, pass, err, sizeof(err)), WIFI_OPEN_REJECT);

  // A cut poll body is no body.
  CHECK(wifiJsonComplete("{\"rev\":1,\"networks\":{\"rev\":2,\"items\":[]}}"));
  CHECK(wifiJsonComplete("  {\"a\":\"}{][\\\"\"}\r\n"));
  CHECK(!wifiJsonComplete("{\"rev\":1,\"networks\":{\"rev\":2,\"items\":["));
  CHECK(!wifiJsonComplete("{\"rev\":1,\"ssid\":\"Ca"));
  CHECK(!wifiJsonComplete("{\"a\":1}}"));
  CHECK(!wifiJsonComplete("{\"a\":1} x"));
  CHECK(!wifiJsonComplete(""));
  CHECK(!wifiJsonComplete(nullptr));

  // Control bytes in an SSID: refused at the USB write and in a list.
  WifiList next;
  char id[9];
  CHECK_EQ(wifiPlanUsbWrite(kHeld0, WIFI_BACKUP, "Ph\x01one", "x", &next, id, sizeof(id)), WIFI_USB_BAD);
  CHECK_EQ(wifiPlanUsbWrite(kHeld0, WIFI_BACKUP, "Phone", "x", &next, id, sizeof(id)), WIFI_USB_OK);
  NetList parsed;
  CHECK_EQ(wifiParseNetworks("{\"networks\":{\"rev\":3,\"items\":[{\"id\":\"c1\",\"role\":\"primary\","
                             "\"next\":false,\"ssid\":\"Ca\\u0001sa\",\"sealed\":\"x\"}]}}",
                             &parsed),
           NET_OK);
  CHECK(!wifiCheckNetworks(kHeld0, parsed, err, sizeof(err)));
  CHECK_STR(err, "list");
  // A `u` id the switch does not hold is never sent back by the console: `list`.
  CHECK(!wifiCheckNetworks(kHeld0, netList(5, {item("u1", WIFI_PRIMARY, false, "Casa"), item("u9", WIFI_BACKUP, false, "X", "s")}),
                           err, sizeof(err)));
  CHECK_STR(err, "list");

  // The "joined once" bit survives NVS.
  resetNvs();
  WifiList j = kHeld0;
  j.c[0].joined = true;
  seed(j);
  CHECK(byId(loadList(), "u1")->joined);
  CHECK(!byId(loadList(), "u2")->joined);
}

static void testStoreRoundTrip() {
  resetNvs();
  WifiList l = list({cred("u1", WIFI_PRIMARY, false, "Tomas\xE2\x80\x99s", std::string(64, 'p').c_str()),
                     cred("c4", WIFI_PRIMARY, true, std::string(32, 's').c_str(), ""),
                     cred("u2", WIFI_BACKUP, false, "Phone", "b", true)},
                    4, 2);
  seed(l);
  const WifiList r = loadList();
  CHECK_STR(ids(r), "u1,c4+next,u2+kept");
  CHECK_EQ(strlen(byId(r, "u1")->pass), 64);
  CHECK_STR(byId(r, "u1")->ssid, "Tomas\xE2\x80\x99s");
  CHECK_EQ(strlen(byId(r, "c4")->ssid), 32);
  CHECK_EQ(r.nrev, 4);
  // A broken blob is skipped, the rest loads.
  {
    Preferences p;
    p.begin("wifi", false);
    const uint8_t junk[3] = {9, 9, 9};
    p.putBytes("n_c4", junk, 3);
    p.end();
  }
  CHECK_STR(ids(loadList()), "u1,u2+kept");
}

// ---------------------------------------------------------------- TIN-1537

// The console's validList (lib/wifi.ts) over what wifi_list reports.
static bool consoleValid(const WifiList &l) {
  std::set<std::string> idsSeen, slots;
  for (uint8_t i = 0; i < l.n; i++) {
    const WifiCred &c = l.c[i];
    if (c.dropped) {
      continue;
    }
    if (!idsSeen.insert(c.id).second || (c.role == WIFI_BACKUP && c.next)) {
      return false;
    }
    if (!slots.insert(std::to_string(c.role) + (c.next ? ":n" : ":c")).second) {
      return false;
    }
  }
  return true;
}

// Item 1: a 0.10.0 driver's SSID with control bytes migrates (and only migration takes it).
static void testMigrationCtl() {
  WifiList empty;
  wifiListClear(&empty);
  WifiList next;
  char id[9];
  WifiUsbResult r;
  CHECK(wifiPlanMigrate(empty, "Ca\x01sa", "pw", &next, id, sizeof(id), &r));
  CHECK_STR(id, "u1");
  CHECK_STR(next.c[0].ssid, "Ca\x01sa");
  // Improv and HUENET keep refusing it.
  CHECK_EQ(wifiPlanUsbWrite(empty, WIFI_PRIMARY, "Ca\x01sa", "pw", &next, id, sizeof(id)), WIFI_USB_BAD);
  CHECK_EQ(wifiPlanUsbWrite(empty, WIFI_SECONDARY, "Ca\x01sa", "pw", &next, id, sizeof(id)), WIFI_USB_BAD);
  // wifi_list reports it as \u0001, and that reads back as the same bytes.
  WifiList held;
  CHECK(wifiPlanMigrate(empty, "Ca\x01sa", "pw", &held, id, sizeof(id), &r));
  String js;
  wifiListJson(held, js);
  CHECK_STR(js.c_str(), "[{\"id\":\"u1\",\"role\":\"primary\",\"next\":false,\"ssid\":\"Ca\\u0001sa\"}]");
  // The console echoes it back in a list: accepted (same id, role and bytes).
  std::string body = std::string("{\"networks\":{\"rev\":4,\"items\":") + js.c_str() + "}}";
  NetList parsed;
  CHECK_EQ(wifiParseNetworks(body.c_str(), &parsed), NET_OK);
  CHECK_STR(parsed.items[0].ssid, "Ca\x01sa");
  char err[17] = "";
  CHECK(wifiCheckNetworks(held, parsed, err, sizeof(err)));
  // A new id with the same bytes: `list` (a typed SSID never holds control bytes).
  NetList fresh = netList(5, {item("u1", WIFI_PRIMARY, false, "Ca\x01sa"), item("c2", WIFI_SECONDARY, false, "Ca\x01sa", "s")});
  CHECK(!wifiCheckNetworks(held, fresh, err, sizeof(err)));
  CHECK_STR(err, "list");
  // The echo with another role is still `list`.
  NetList moved = netList(5, {item("c3", WIFI_PRIMARY, false, "Casa", "s"), item("u1", WIFI_SECONDARY, false, "Ca\x01sa")});
  CHECK(!wifiCheckNetworks(held, moved, err, sizeof(err)));
  // Other control bytes, quote and backslash in the JSON.
  WifiList odd = list({cred("u1", WIFI_PRIMARY, false, "a\x1f\"\\\tb", "p")}, 0, 1);
  String js2;
  wifiListJson(odd, js2);
  CHECK_STR(js2.c_str(), "[{\"id\":\"u1\",\"role\":\"primary\",\"next\":false,\"ssid\":\"a\\u001f\\\"\\\\\\u0009b\"}]");
}

// Item 5: the boot repair. A normal board: nothing changes. A USB write cut at every step on a
// full board: what loads is a valid wifi_list with the new `u` id current, nothing is written at
// load, and the next ordinary commit stores the repair.
static void testRepair() {
  resetNvs();
  seed(kHeld0);
  WifiList l = loadList();
  CHECK(!wifiRepairLoaded(&l));
  for (uint8_t i = 0; i < l.n; i++) {
    CHECK(!l.c[i].stale);
  }
  CHECK_STR(ids(l), ids(kHeld0));

  const WifiList full = list({cred("u1", WIFI_PRIMARY, false, "Casa", "a"), cred("c4", WIFI_PRIMARY, true, "Casa", "b"),
                              cred("c5", WIFI_SECONDARY, false, "Of", "c"), cred("c6", WIFI_SECONDARY, true, "Of", "d"),
                              cred("u2", WIFI_BACKUP, false, "Phone", "e"), cred("c3", WIFI_PRIMARY, false, "Old", "f", true),
                              cred("c2", WIFI_SECONDARY, false, "Of0", "g", true)},
                             9, 2);
  WifiList next;
  char id[9];
  CHECK_EQ(wifiPlanUsbWrite(full, WIFI_BACKUP, "Phone2", "h", &next, id, sizeof(id)), WIFI_USB_OK);
  CHECK_STR(id, "u3");
  // Writes of a whole USB commit.
  resetNvs();
  seed(full);
  {
    Preferences p;
    p.begin("wifi", false);
    CHECK(wifiStoreUsbCommit(p, full, next));
    p.end();
  }
  const size_t total = Preferences::writeLog().size();
  CHECK(total >= 4);
  for (size_t cut = 0; cut <= total; cut++) {
    resetNvs();
    seed(full);
    Preferences::powerCutAfter(static_cast<long>(cut));
    {
      Preferences p;
      p.begin("wifi", false);
      CHECK_EQ(wifiStoreUsbCommit(p, full, next), cut >= total);
      p.end();
    }
    Preferences::powerCutAfter(-1);
    Preferences::writeLog().clear();
    WifiList got = loadList();
    CHECK(Preferences::writeLog().empty());  // the repair writes nothing
    CHECK(consoleValid(got));
    CHECK(got.n <= kWifiMaxCreds);
    CHECK(wifiCurrentPrimary(got) != nullptr);
    const WifiCred *u3 = byId(got, "u3");
    if (u3) {
      CHECK(!u3->dropped);  // the last USB write's id is the current one of its role
      CHECK_EQ(got.last, 3);
    }
    // The next ordinary commit (a join) stores the repair; then a load has nothing to repair.
    WifiList joined;
    wifiPlanJoined(got, "u1", &joined);
    {
      Preferences p;
      p.begin("wifi", false);
      CHECK(wifiStoreCommit(p, got, joined));
      p.end();
    }
    wifiClearStale(&joined);
    WifiList again = loadList();
    CHECK(consoleValid(again));
    CHECK_STR(ids(again), ids(joined));
    CHECK(!wifiRepairLoaded(&again));
  }
  // Two currents of one role in NVS (the cut between adding the new blob and erasing the old):
  // the id the last USB write gave out wins; the other is kept, stale, at the end.
  resetNvs();
  WifiList dup = list({cred("u2", WIFI_BACKUP, false, "Phone", "e"), cred("u1", WIFI_PRIMARY, false, "Casa", "a"),
                       cred("u3", WIFI_BACKUP, false, "Phone2", "h")},
                      0, 3);
  seed(dup);
  WifiList r = loadList();
  CHECK_STR(ids(r), "u1,u3,u2+kept");
  CHECK(byId(r, "u2")->stale);
  CHECK(!byId(r, "u3")->stale);
  // Without the last id among them: the newest console id, then the highest `u` id.
  WifiList a = list({cred("c9", WIFI_PRIMARY, false, "A", "a"), cred("ca", WIFI_PRIMARY, false, "B", "b"),
                     cred("u4", WIFI_PRIMARY, false, "C", "c")},
                    0, 7);
  CHECK(wifiRepairLoaded(&a));
  CHECK_STR(ids(a), "ca,c9+kept,u4+kept");
  WifiList b = list({cred("u4", WIFI_SECONDARY, true, "A", "a"), cred("u5", WIFI_SECONDARY, true, "B", "b")}, 0, 9);
  CHECK(wifiRepairLoaded(&b));
  CHECK_STR(ids(b), "u5+next,u4+next+kept");
  // Console ids of 8 characters pass 2^31 (review P3): compared in 64 bits.
  CHECK(wifiConsoleSeq("czzzzzzz") > wifiConsoleSeq("c1000000"));
  CHECK(wifiConsoleSeq("c1000000") > 0x7FFFFFFFLL);
  CHECK(wifiConsoleSeq("u1") == -1);
  WifiList big8 = list({cred("czzzzzzz", WIFI_PRIMARY, false, "A", "a"), cred("c1000000", WIFI_PRIMARY, false, "B", "b")},
                       0, 0);
  CHECK(wifiRepairLoaded(&big8));
  CHECK_STR(ids(big8), "czzzzzzz,c1000000+kept");
  // A stored `next` backup cannot come from any list: its blob is refused (design §6).
  {
    WifiCred nb = cred("u9", WIFI_BACKUP, true, "P", "p");
    uint8_t blob[kWifiBlobMax];
    const size_t bl = wifiCredEncode(nb, blob, sizeof(blob));
    WifiCred back;
    CHECK(bl > 0);
    CHECK(!wifiCredDecode("u9", blob, bl, &back));
    nb.next = false;
    const size_t bl2 = wifiCredEncode(nb, blob, sizeof(blob));
    CHECK(wifiCredDecode("u9", blob, bl2, &back));
  }
  // A stale credential always differs from its NVS copy: the commit rewrites its blob.
  WifiCred x = cred("u1", WIFI_PRIMARY, false, "Casa", "a");
  WifiCred y = x;
  CHECK(wifiCredSame(x, y));
  y.stale = true;
  CHECK(!wifiCredSame(x, y));
  // u<last> past slot 7 of the index is read (more blobs than fit after a cut write).
  resetNvs();
  {
    Preferences p;
    p.begin("wifi", false);
    WifiList big = list({cred("c1", WIFI_PRIMARY, false, "A", "a"), cred("c2", WIFI_PRIMARY, true, "A", "a"),
                         cred("c3", WIFI_SECONDARY, false, "B", "b"), cred("c4", WIFI_SECONDARY, true, "B", "b"),
                         cred("c5", WIFI_BACKUP, false, "P", "p"), cred("c6", WIFI_PRIMARY, false, "O", "o", true),
                         cred("c7", WIFI_SECONDARY, false, "O", "o", true)},
                        0, 7);
    WifiList empty2;
    wifiListClear(&empty2);
    CHECK(wifiStoreCommit(p, empty2, big));
    // A cut USB write: index superset with u8 last, its blob, `last` = 8.
    WifiCred u8 = cred("u8", WIFI_BACKUP, false, "P2", "q");
    CHECK(wifiStoreWriteCred(p, u8));
    p.putString("ids", "c1,c2,c3,c4,c5,c6,c7,u8");
    p.putUInt("last", 8);
    p.end();
  }
  WifiList big2 = loadList();
  CHECK(byId(big2, "u8") != nullptr && !byId(big2, "u8")->dropped);
  CHECK(byId(big2, "c5") != nullptr && byId(big2, "c5")->dropped);  // the old backup, repaired to kept
  CHECK(consoleValid(big2));
  CHECK_EQ(big2.n, kWifiMaxCreds);
  // Kept ones stay after the listed ones.
  bool seenKept = false, order = true;
  for (uint8_t i = 0; i < big2.n; i++) {
    order = order && !(seenKept && !big2.c[i].dropped);
    seenKept = seenKept || big2.c[i].dropped;
  }
  CHECK(order);
}

// Item 7: making room for a USB write never evicts the held credential.
static void testHeldEviction() {
  WifiList h = list({cred("u1", WIFI_PRIMARY, false, "Casa", "a"), cred("c4", WIFI_PRIMARY, true, "Casa", "b"),
                     cred("c5", WIFI_SECONDARY, false, "Of", "c"), cred("c6", WIFI_SECONDARY, true, "Of", "d"),
                     cred("c1", WIFI_PRIMARY, false, "Old", "e", true), cred("c2", WIFI_PRIMARY, false, "Old2", "f", true),
                     cred("c3", WIFI_SECONDARY, false, "Of0", "g", true)},
                    0, 1);
  WifiList next;
  char id[9];
  CHECK_EQ(wifiPlanUsbWrite(h, WIFI_BACKUP, "Phone", "p", &next, id, sizeof(id), false, "c1"), WIFI_USB_OK);
  CHECK(byId(next, "c1") != nullptr);
  CHECK(byId(next, "c2") == nullptr);
  CHECK_EQ(wifiPlanUsbWrite(h, WIFI_BACKUP, "Phone", "p", &next, id, sizeof(id), false, nullptr), WIFI_USB_OK);
  CHECK(byId(next, "c1") == nullptr);
  // While leaving the backup (on nothing, held u2), an apply that drops it keeps it.
  WifiList hb = list({cred("c1", WIFI_PRIMARY, false, "Casa", "a"), cred("u2", WIFI_BACKUP, false, "Phone", "b")}, 3, 2);
  char pass[kWifiMaxItems][kWifiPassMax + 1] = {};
  WifiList after;
  wifiPlanApply(hb, netList(4, {item("c1", WIFI_PRIMARY, false, "Casa")}), pass, "u2", &after);
  CHECK(byId(after, "u2") != nullptr);
  WifiList joined;
  wifiPlanJoined(after, "c1", &joined);
  CHECK_EQ(byId(joined, "u2") == nullptr, kEraseDroppedWithoutSameRole);
}

int main() {
  testIds();
  testUsbWrites();
  testMigration();
  testListJson();
  testParse();
  testCheck();
  testSeal();
  testDocVector();
  testApplyOpen();
  testPowerCut();
  testEraseRules();
  testStoreRoundTrip();
  testReviewFixes();
  testMigrationCtl();
  testRepair();
  testHeldEviction();
  if (gFailures) {
    fprintf(stderr, "test_wifi_list (erase dropped %d): %d of %d checks failed\n", kEraseDroppedWithoutSameRole,
            gFailures, gChecks);
    return 1;
  }
  printf("test_wifi_list (erase dropped %d): %d checks ok\n", kEraseDroppedWithoutSameRole, gChecks);
  return 0;
}
