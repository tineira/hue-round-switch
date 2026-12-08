#pragma once

// Sealed format v1 (console docs/device-api.md, "Home Wi-Fi networks", "Sealed format v1").
// Pure: no hardware calls. The three primitives (X25519, HKDF-SHA256, AES-256-GCM) come in
// through SealCrypto, so the host tests run this same code with another implementation; the
// board's is mbedTLS (wifi_net.h).
//
//   blob     = 0x01 || epk (32) || nonce (12) || ciphertext (65) || tag (16)   (126 bytes)
//   sealed   = base64url(blob), no padding                                    (168 chars)
//   shared   = X25519(sk, epk); all zero -> rejected
//   key      = HKDF-SHA256(ikm shared, salt epk || wifi_pk, info "hue-wifi-v1" || mac), 32 bytes
//   AAD      = mac || 0x00 || role || 0x00 || ssid
//   plain    = password || 0x00 x (64 - len) || len
//
// Nothing here logs. The password only ever lands in the caller's buffer.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

static const uint8_t kSealVersion = 1;
static const size_t kSealKeyLen = 32;
static const size_t kSealNonceLen = 12;
static const size_t kSealTagLen = 16;
static const size_t kSealPlainLen = 65;
static const size_t kSealPassMax = 64;
static const size_t kSealBlobLen = 1 + kSealKeyLen + kSealNonceLen + kSealPlainLen + kSealTagLen;  // 126
static const size_t kSealB64Len = 168;
static const size_t kSealPkB64Len = 43;
static const size_t kSealMacLen = 12;
// mac (12) + 0 + "secondary" (9) + 0 + ssid (32)
static const size_t kSealAadMax = kSealMacLen + 1 + 9 + 1 + 32;
static const char kSealInfoLabel[] = "hue-wifi-v1";

enum SealResult : uint8_t {
  SEAL_OK = 0,
  SEAL_BAD_LENGTH,   // not 168 characters
  SEAL_BAD_B64,      // not base64url
  SEAL_BAD_VERSION,  // first byte is not 0x01
  SEAL_BAD_INPUT,    // mac, role or ssid out of range
  SEAL_CRYPTO,       // a primitive failed
  SEAL_ZERO_SHARED,  // X25519 result all zero
  SEAL_TAG,          // GCM tag (wrong key, MAC, role, SSID or a changed byte)
  SEAL_BAD_PAD,      // length byte over 64, a pad byte not zero, or a zero byte in the password
};

struct SealCrypto {
  bool (*x25519)(uint8_t out[32], const uint8_t sk[32], const uint8_t pk[32]);
  bool (*hkdfSha256)(uint8_t out[32], const uint8_t *salt, size_t saltLen, const uint8_t *ikm, size_t ikmLen,
                     const uint8_t *info, size_t infoLen);
  // Decrypts ctLen bytes into pt and checks the tag. false: tag mismatch or error.
  bool (*gcmOpen)(uint8_t *pt, const uint8_t key[32], const uint8_t iv[12], const uint8_t *aad, size_t aadLen,
                  const uint8_t *ct, size_t ctLen, const uint8_t tag[16]);
  void (*wipe)(void *p, size_t n);
};

// ---------------------------------------------------------------- base64url (RFC 4648 §5)

inline int sealB64Value(char c) {
  if (c >= 'A' && c <= 'Z') {
    return c - 'A';
  }
  if (c >= 'a' && c <= 'z') {
    return c - 'a' + 26;
  }
  if (c >= '0' && c <= '9') {
    return c - '0' + 52;
  }
  if (c == '-') {
    return 62;
  }
  if (c == '_') {
    return 63;
  }
  return -1;
}

// No padding, no other characters. Unused low bits of the last character must be zero.
inline bool sealB64Decode(const char *s, size_t n, uint8_t *out, size_t cap, size_t *outLen) {
  if (n % 4 == 1) {
    return false;
  }
  const size_t need = n / 4 * 3 + (n % 4 ? n % 4 - 1 : 0);
  if (need > cap) {
    return false;
  }
  uint32_t acc = 0;
  int bits = 0;
  size_t o = 0;
  for (size_t i = 0; i < n; i++) {
    const int v = sealB64Value(s[i]);
    if (v < 0) {
      return false;
    }
    acc = (acc << 6) | static_cast<uint32_t>(v);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out[o++] = static_cast<uint8_t>((acc >> bits) & 0xFF);
    }
  }
  if (bits && (acc & ((1u << bits) - 1u))) {
    return false;
  }
  *outLen = o;
  return true;
}

// Writes base64url without padding and a terminating 0. Returns the length, 0 if cap is short.
inline size_t sealB64Encode(const uint8_t *in, size_t n, char *out, size_t cap) {
  static const char kAlpha[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
  const size_t len = n / 3 * 4 + (n % 3 ? n % 3 + 1 : 0);
  if (len + 1 > cap) {
    return 0;
  }
  size_t o = 0;
  uint32_t acc = 0;
  int bits = 0;
  for (size_t i = 0; i < n; i++) {
    acc = (acc << 8) | in[i];
    bits += 8;
    while (bits >= 6) {
      bits -= 6;
      out[o++] = kAlpha[(acc >> bits) & 0x3F];
    }
  }
  if (bits) {
    out[o++] = kAlpha[(acc << (6 - bits)) & 0x3F];
  }
  out[o] = 0;
  return o;
}

// ---------------------------------------------------------------- context bytes

// mac || 0x00 || role || 0x00 || ssid. Returns the length, 0 on bad input.
inline size_t sealBuildAad(uint8_t *out, size_t cap, const char *mac, const char *role, const char *ssid) {
  if (!mac || !role || !ssid) {
    return 0;
  }
  const size_t m = strlen(mac);
  const size_t r = strlen(role);
  const size_t s = strlen(ssid);
  if (m != kSealMacLen || !r || r > 9 || !s || s > 32 || m + 1 + r + 1 + s > cap) {
    return 0;
  }
  size_t o = 0;
  memcpy(out + o, mac, m);
  o += m;
  out[o++] = 0;
  memcpy(out + o, role, r);
  o += r;
  out[o++] = 0;
  memcpy(out + o, ssid, s);
  o += s;
  return o;
}

// "hue-wifi-v1" || mac: 23 bytes. Returns the length, 0 on bad input.
inline size_t sealBuildInfo(uint8_t *out, size_t cap, const char *mac) {
  const size_t l = sizeof(kSealInfoLabel) - 1;
  if (!mac || strlen(mac) != kSealMacLen || l + kSealMacLen > cap) {
    return 0;
  }
  memcpy(out, kSealInfoLabel, l);
  memcpy(out + l, mac, kSealMacLen);
  return l + kSealMacLen;
}

// Constant time: true when every byte is zero.
inline bool sealSharedIsZero(const uint8_t s[32]) {
  uint8_t acc = 0;
  for (int i = 0; i < 32; i++) {
    acc |= s[i];
  }
  return acc == 0;
}

// plain: 65 bytes. Writes the password and a terminating 0 into pass (cap >= 65).
inline bool sealUnpad(const uint8_t *plain, char *pass, size_t cap, size_t *passLen) {
  const uint8_t len = plain[kSealPlainLen - 1];
  if (len > kSealPassMax || cap < static_cast<size_t>(len) + 1) {
    return false;
  }
  uint8_t pad = 0;
  for (size_t i = len; i < kSealPlainLen - 1; i++) {
    pad |= plain[i];
  }
  if (pad) {
    return false;
  }
  for (size_t i = 0; i < len; i++) {
    if (!plain[i]) {
      return false;  // a C string cannot carry it, and no Wi-Fi passphrase has one
    }
  }
  memcpy(pass, plain, len);
  pass[len] = 0;
  if (passLen) {
    *passLen = len;
  }
  return true;
}

// Opens one `sealed` value for this switch. sk: the board's private key; pk: its public key
// (wifi_pk, the salt's second half). mac: 12 lowercase hex; role: "primary" | "secondary" |
// "backup"; ssid: raw UTF-8. pass: cap >= 65.
inline SealResult sealOpen(const SealCrypto &c, const uint8_t sk[32], const uint8_t pk[32], const char *mac,
                           const char *role, const char *ssid, const char *sealed, char *pass, size_t cap) {
  if (pass && cap) {
    pass[0] = 0;
  }
  if (!sealed || strlen(sealed) != kSealB64Len) {
    return SEAL_BAD_LENGTH;
  }
  uint8_t blob[kSealBlobLen];
  size_t blobLen = 0;
  if (!sealB64Decode(sealed, kSealB64Len, blob, sizeof(blob), &blobLen) || blobLen != kSealBlobLen) {
    return SEAL_BAD_B64;
  }
  if (blob[0] != kSealVersion) {
    return SEAL_BAD_VERSION;
  }
  const uint8_t *epk = blob + 1;
  const uint8_t *nonce = epk + kSealKeyLen;
  const uint8_t *ct = nonce + kSealNonceLen;
  const uint8_t *tag = ct + kSealPlainLen;

  uint8_t aad[kSealAadMax];
  const size_t aadLen = sealBuildAad(aad, sizeof(aad), mac, role, ssid);
  uint8_t info[sizeof(kSealInfoLabel) - 1 + kSealMacLen];
  const size_t infoLen = sealBuildInfo(info, sizeof(info), mac);
  if (!aadLen || !infoLen || !pass || cap < kSealPassMax + 1) {
    return SEAL_BAD_INPUT;
  }

  uint8_t shared[32];
  uint8_t key[32];
  uint8_t plain[kSealPlainLen];
  SealResult res = SEAL_OK;
  if (!c.x25519(shared, sk, epk)) {
    res = SEAL_CRYPTO;
  } else if (sealSharedIsZero(shared)) {
    res = SEAL_ZERO_SHARED;
  } else {
    uint8_t salt[2 * kSealKeyLen];
    memcpy(salt, epk, kSealKeyLen);
    memcpy(salt + kSealKeyLen, pk, kSealKeyLen);
    if (!c.hkdfSha256(key, salt, sizeof(salt), shared, sizeof(shared), info, infoLen)) {
      res = SEAL_CRYPTO;
    } else if (!c.gcmOpen(plain, key, nonce, aad, aadLen, ct, kSealPlainLen, tag)) {
      res = SEAL_TAG;
    } else if (!sealUnpad(plain, pass, cap, nullptr)) {
      res = SEAL_BAD_PAD;
    }
  }
  c.wipe(shared, sizeof(shared));
  c.wipe(key, sizeof(key));
  c.wipe(plain, sizeof(plain));
  if (res != SEAL_OK) {
    c.wipe(pass, cap);
  }
  return res;
}
