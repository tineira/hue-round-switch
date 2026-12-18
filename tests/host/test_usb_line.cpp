// Host tests for the USB command line reader (320 bytes, HUEERR long) and the HUENET fields
// (usb_line.h). Plain C++, see run.sh.

#include <stdio.h>
#include <string>

#include "usb_line.h"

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

// Feeds a whole line plus '\n'; returns the last event.
static UsbLineEvent feedLine(UsbLineReader &r, const std::string &s) {
  UsbLineEvent ev = USB_LINE_NONE;
  for (char c : s) {
    ev = r.feed(static_cast<uint8_t>(c));
    CHECK_EQ(ev, USB_LINE_NONE);
  }
  return r.feed('\n');
}

static std::string pct(const std::string &raw) {
  static const char kHex[] = "0123456789ABCDEF";
  std::string o;
  for (unsigned char c : raw) {
    o += '%';
    o += kHex[c >> 4];
    o += kHex[c & 15];
  }
  return o;
}

static void testLineLength() {
  UsbLineReader r;
  r.reset();
  // 320 bytes before the '\n': accepted.
  const std::string max(320, 'A');
  CHECK_EQ(feedLine(r, max), USB_LINE_READY);
  CHECK_EQ(strlen(r.buf), 320);
  r.reset();
  // 321: discarded up to its '\n', answered HUEERR long, and the next line works.
  CHECK_EQ(feedLine(r, std::string(321, 'A')), USB_LINE_LONG);
  CHECK_EQ(feedLine(r, "HUEGET"), USB_LINE_READY);
  CHECK_STR(r.buf, "HUEGET");
  r.reset();
  // A '\r' is ignored, not counted.
  for (char c : std::string("HUEPUB\r")) {
    r.feed(static_cast<uint8_t>(c));
  }
  CHECK_EQ(r.feed('\n'), USB_LINE_READY);
  CHECK_STR(r.buf, "HUEPUB");
  r.reset();
  // The longest valid HUENET (32-byte SSID, 64-byte password, every byte as %HH) is 306 bytes.
  const std::string longest = "HUENET secondary " + pct(std::string(32, 's')) + " " + pct(std::string(64, 'p'));
  CHECK_EQ(longest.size(), 306);
  CHECK_EQ(feedLine(r, longest), USB_LINE_READY);
  // Handled lines are wiped (a HUENET line holds a password).
  r.reset();
  bool clean = true;
  for (size_t i = 0; i < sizeof(r.buf); i++) {
    clean = clean && r.buf[i] == 0;
  }
  CHECK(clean);
}

static void testPctDecode() {
  char out[40];
  size_t n = 0;
  bool over = false;
  // Upper- and lowercase hex; UTF-8 bytes (Tomas’s: the curly apostrophe U+2019).
  const char *s = "Tomas%E2%80%99s%20iPhone";
  CHECK(usbPctDecode(s, strlen(s), out, sizeof(out), &n, &over));
  CHECK_STR(out, "Tomas\xE2\x80\x99s iPhone");
  s = "a%e2%80%99b";
  CHECK(usbPctDecode(s, strlen(s), out, sizeof(out), &n, &over));
  CHECK_STR(out, "a\xE2\x80\x99" "b");
  CHECK_EQ(n, 5);
  // Broken sequences and bytes outside printable ASCII.
  CHECK(!usbPctDecode("a%2", 3, out, sizeof(out), &n, &over));
  CHECK(!usbPctDecode("a%", 2, out, sizeof(out), &n, &over));
  CHECK(!usbPctDecode("%G1", 3, out, sizeof(out), &n, &over));
  CHECK(!usbPctDecode("a\x01", 2, out, sizeof(out), &n, &over));
  CHECK(!usbPctDecode("a\xC3\xB1", 3, out, sizeof(out), &n, &over));  // raw UTF-8 must be encoded
  CHECK(!usbPctDecode("%00", 3, out, sizeof(out), &n, &over));        // a zero byte cannot be carried
}

static void testHueNet() {
  HueNetArgs a;
  CHECK_EQ(hueNetParse(" backup Tomas%E2%80%99s%20iPhone s3cret%21pw", &a), HUENET_OK);
  CHECK_EQ(a.role, 2);
  CHECK_STR(a.ssid, "Tomas\xE2\x80\x99s iPhone");
  CHECK_STR(a.pass, "s3cret!pw");
  CHECK_EQ(hueNetParse(" secondary Oficina", &a), HUENET_OK);  // missing trailing field: open network
  CHECK_EQ(a.role, 1);
  CHECK_STR(a.pass, "");
  // An empty SSID removes the role.
  CHECK_EQ(hueNetParse(" backup", &a), HUENET_OK);
  CHECK_STR(a.ssid, "");
  // Role: missing, primary (Improv only), another word.
  CHECK_EQ(hueNetParse("", &a), HUENET_ERR_ROLE);
  CHECK_EQ(hueNetParse(" ", &a), HUENET_ERR_ROLE);
  CHECK_EQ(hueNetParse(" primary Casa pw", &a), HUENET_ERR_ROLE);
  CHECK_EQ(hueNetParse(" Backup Casa pw", &a), HUENET_ERR_ROLE);
  // More than three fields, broken encoding.
  CHECK_EQ(hueNetParse(" backup Casa pw extra", &a), HUENET_ERR_ENCODING);
  CHECK_EQ(hueNetParse(" backup Ca%2 pw", &a), HUENET_ERR_ENCODING);
  CHECK_EQ(hueNetParse(" backup Casa p%Z1", &a), HUENET_ERR_ENCODING);
  // Lengths after decoding.
  CHECK_EQ(hueNetParse((" backup " + pct(std::string(32, 's')) + " " + pct(std::string(64, 'p'))).c_str(), &a), HUENET_OK);
  CHECK_EQ(strlen(a.ssid), 32);
  CHECK_EQ(strlen(a.pass), 64);
  CHECK_EQ(hueNetParse((" backup " + std::string(33, 's')).c_str(), &a), HUENET_ERR_SSID);
  CHECK_EQ(hueNetParse((" backup Casa " + pct(std::string(65, 'p'))).c_str(), &a), HUENET_ERR_PASSWORD);
  CHECK_STR(a.pass, "");  // nothing kept from a refused line
  // A control byte in the SSID (it would differ from what wifi_list reports).
  CHECK_EQ(hueNetParse(" backup Ph%01one pw", &a), HUENET_ERR_SSID);
  CHECK_EQ(hueNetParse(" backup Ph%0Aone pw", &a), HUENET_ERR_SSID);
  // A password with an empty SSID.
  CHECK_EQ(hueNetParse(" backup  pw", &a), HUENET_ERR_PASSWORD);
  CHECK_STR(hueNetReply(HUENET_ERR_SSID), "HUEERR ssid");
  CHECK_STR(hueNetReply(HUENET_OK), "HUEOK net");
}

// TIN-1797: replies are written whole to a host that is there, or not at all.
static void testTxFits() {
  CHECK(usbTxFits(true, 100, 100));
  CHECK(usbTxFits(true, 101, 100));
  CHECK(!usbTxFits(true, 99, 100));  // never part of a reply
  CHECK(!usbTxFits(false, 2048, 1));  // no host: dropped, whatever the ring says
  CHECK(!usbTxFits(true, -1, 0));     // no ring reading
  CHECK(usbTxFits(true, 0, 0));
  CHECK(!usbTxFits(true, 320, kUsbLineMax + 2));  // a full line plus '\n' and margin
}

int main() {
  testTxFits();
  testLineLength();
  testPctDecode();
  testHueNet();
  if (gFailures) {
    fprintf(stderr, "test_usb_line: %d of %d checks failed\n", gFailures, gChecks);
    return 1;
  }
  printf("test_usb_line: %d checks ok\n", gChecks);
  return 0;
}
