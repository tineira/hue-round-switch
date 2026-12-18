#pragma once

// USB ASCII command lines (console docs/usb-protocol.md): at most 320 bytes before the '\n' (a
// '\r' is ignored); a longer line is discarded up to its '\n' and answered `HUEERR long`. Plus
// the HUENET fields (percent-encoded like HUESTA values). Pure: no hardware calls, no logs (a
// HUENET line carries a password).

#include <stddef.h>
#include <stdint.h>
#include <string.h>

static const size_t kUsbLineMax = 320;

// A USB reply or Improv packet is written only to a host that is there (hostSeen: the core's SOF
// monitor) and only when the TX ring has room for all of it (room: Serial.availableForWrite()).
// Otherwise it is dropped and the host asks again: a plain write waits up to 20 x the TX timeout
// for a host that does not read, with the loop stopped (TIN-1797, from TIN-1798).
inline bool usbTxFits(bool hostSeen, int room, size_t n) {
  return hostSeen && room >= 0 && static_cast<size_t>(room) >= n;
}

enum UsbLineEvent : uint8_t { USB_LINE_NONE = 0, USB_LINE_READY, USB_LINE_LONG };

struct UsbLineReader {
  char buf[kUsbLineMax + 1];
  size_t len;
  bool overflow;

  void reset() {
    wipe();
    overflow = false;
  }

  // One byte of a line. READY: buf holds the line (0-terminated, no '\n'); LONG: the line was
  // over the limit. Either way the reader is ready for the next line after the caller handled it.
  UsbLineEvent feed(uint8_t b) {
    if (b == '\n') {
      const bool wasLong = overflow;
      buf[overflow ? 0 : len] = 0;
      if (wasLong) {
        reset();
        return USB_LINE_LONG;
      }
      return USB_LINE_READY;
    }
    if (b == '\r') {
      return USB_LINE_NONE;
    }
    if (overflow) {
      return USB_LINE_NONE;
    }
    if (len >= kUsbLineMax) {
      overflow = true;
      wipe();
      return USB_LINE_NONE;
    }
    buf[len++] = static_cast<char>(b);
    return USB_LINE_NONE;
  }

  // The line may hold a password: clear it once handled.
  void wipe() {
    volatile char *v = buf;
    for (size_t i = 0; i < sizeof(buf); i++) {
      v[i] = 0;
    }
    len = 0;
  }
};

inline int usbHexVal(char h) {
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

// Decodes n bytes of a percent-encoded field: printable ASCII (no space), %HH in upper or lower
// case. A decoded zero byte is refused (it cannot be carried). Writes at most cap - 1 bytes and a
// 0. *over: the decoded value did not fit (the caller maps that to its own reason).
// false: a broken % sequence or a byte outside printable ASCII.
inline bool usbPctDecode(const char *s, size_t n, char *out, size_t cap, size_t *outLen, bool *over) {
  size_t o = 0;
  *over = false;
  for (size_t i = 0; i < n; i++) {
    const uint8_t c = static_cast<uint8_t>(s[i]);
    uint8_t b = 0;
    if (c == '%') {
      if (i + 2 >= n) {
        return false;
      }
      const int hi = usbHexVal(s[i + 1]);
      const int lo = usbHexVal(s[i + 2]);
      if (hi < 0 || lo < 0) {
        return false;
      }
      b = static_cast<uint8_t>((hi << 4) | lo);
      if (!b) {
        return false;
      }
      i += 2;
    } else if (c > 0x20 && c < 0x7F) {
      b = c;
    } else {
      return false;
    }
    if (o + 1 < cap) {
      out[o++] = static_cast<char>(b);
    } else {
      *over = true;
    }
  }
  if (cap) {
    out[o] = 0;
  }
  *outLen = o + (*over ? 1 : 0);
  return true;
}

enum HueNetResult : uint8_t {
  HUENET_OK = 0,
  HUENET_ERR_ROLE,
  HUENET_ERR_ENCODING,
  HUENET_ERR_SSID,
  HUENET_ERR_PASSWORD,
};

inline const char *hueNetReply(HueNetResult r) {
  switch (r) {
    case HUENET_OK:
      return "HUEOK net";
    case HUENET_ERR_ROLE:
      return "HUEERR role";
    case HUENET_ERR_ENCODING:
      return "HUEERR encoding";
    case HUENET_ERR_SSID:
      return "HUEERR ssid";
    default:
      return "HUEERR password";
  }
}

struct HueNetArgs {
  uint8_t role;  // 1 = secondary, 2 = backup (wifi_list.h WifiRole values)
  char ssid[33];
  char pass[65];
};

// args: the text after "HUENET" (starting at its separating space, or empty). Fields are split
// on single spaces: role, ssid, password; missing trailing fields are empty; more than three is
// `encoding`. An empty SSID removes the role (then the password must be empty).
inline HueNetResult hueNetParse(const char *args, HueNetArgs *out) {
  memset(out, 0, sizeof(*out));
  const char *f[4] = {nullptr, nullptr, nullptr, nullptr};
  size_t fl[4] = {0, 0, 0, 0};
  int nf = 0;
  if (args && *args == ' ') {
    const char *p = args + 1;
    for (;;) {
      const char *sp = strchr(p, ' ');
      const size_t l = sp ? static_cast<size_t>(sp - p) : strlen(p);
      if (nf >= 3) {
        return HUENET_ERR_ENCODING;
      }
      f[nf] = p;
      fl[nf] = l;
      nf++;
      if (!sp) {
        break;
      }
      p = sp + 1;
    }
  } else if (args && *args) {
    return HUENET_ERR_ROLE;
  }
  if (nf < 1 || fl[0] == 0) {
    return HUENET_ERR_ROLE;
  }
  if (fl[0] == 9 && strncmp(f[0], "secondary", 9) == 0) {
    out->role = 1;
  } else if (fl[0] == 6 && strncmp(f[0], "backup", 6) == 0) {
    out->role = 2;
  } else {
    return HUENET_ERR_ROLE;  // missing, `primary` (Improv only) or another word
  }
  size_t sl = 0, pl = 0;
  bool sOver = false, pOver = false;
  if (nf >= 2 && !usbPctDecode(f[1], fl[1], out->ssid, sizeof(out->ssid), &sl, &sOver)) {
    return HUENET_ERR_ENCODING;
  }
  if (nf >= 3 && !usbPctDecode(f[2], fl[2], out->pass, sizeof(out->pass), &pl, &pOver)) {
    memset(out->pass, 0, sizeof(out->pass));
    return HUENET_ERR_ENCODING;
  }
  bool ctl = false;
  for (size_t i = 0; i < sl && !sOver; i++) {
    ctl = ctl || static_cast<uint8_t>(out->ssid[i]) < 0x20;  // stored as reported in wifi_list
  }
  if (sOver || sl > 32 || ctl) {
    memset(out->pass, 0, sizeof(out->pass));
    return HUENET_ERR_SSID;
  }
  if (pOver || pl > 64 || (!sl && pl)) {
    memset(out->pass, 0, sizeof(out->pass));
    return HUENET_ERR_PASSWORD;
  }
  return HUENET_OK;
}
