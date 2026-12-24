// Host tests for restart_offer.h: the console's Restart (contract #125) and when an offered update
// may start next to it. Same rules as in hue-simple-switch.

#include "log.h"
#include "restart_offer.h"

#include <string>

static int gChecks = 0;
static int gFailures = 0;
#define CHECK(c)                                                          \
  do {                                                                    \
    gChecks++;                                                            \
    if (!(c)) {                                                           \
      gFailures++;                                                        \
      fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); \
    }                                                                     \
  } while (0)

static void testRestartParse() {
  const uint32_t boot = 0x9f2c01abu;
  CHECK(restartParse("{\"rev\":3,\"restart\":{\"boot\":\"9f2c01ab\"},\"recipes\":[]}", boot));
  CHECK(restartParse("{\"rev\":3,\"restart\": {\n \"boot\":\"9f2c01ab\" }}", boot));
  CHECK(restartParse("{\"restart\":{\"boot\":\"0000000a\"}}", 10));
  // Another start's number, or none.
  CHECK(!restartParse("{\"restart\":{\"boot\":\"9f2c01ac\"}}", boot));
  CHECK(!restartParse("{\"restart\":{\"boot\":\"9f2c01ab\"}}", 0x11111111u));
  CHECK(!restartParse("{\"rev\":3,\"recipes\":[]}", boot));
  CHECK(!restartParse(nullptr, boot));
  CHECK(!restartParse("", boot));
  // Malformed.
  for (const char *b : {"null", "true", "\"9f2c01ab\"", "{}", "[]", "{\"boot\":null}", "{\"boot\":2670461355}", "{\"boot\":\"\"}",
                        "{\"boot\":\"9F2C01AB\"}", "{\"boot\":\"9f2c01ab0\"}", "{\"boot\":\"09f2c01ab\"}",
                        "{\"boot\":\"9f2c01a\"}", "{\"boot\":\"9f2c01ab"}) {
    CHECK(!restartParse((std::string("{\"restart\":") + b + "}").c_str(), boot));
  }
  const std::string pad(200, 'x');
  CHECK(!restartParse(("{\"restart\":{\"pad\":\"" + pad + "\",\"boot\":\"9f2c01ab\"}}").c_str(), boot));
  // Next to an offer, in either order.
  const std::string ota = "\"ota\":" + std::string("{\"version\":\"0.13.0\",\"url\":\"/f\",\"size\":5}");
  CHECK(restartParse(("{" + ota + ",\"restart\":{\"boot\":\"9f2c01ab\"}}").c_str(), boot));
  CHECK(restartParse(("{\"restart\":{\"boot\":\"9f2c01ab\"}," + ota + "}").c_str(), boot));
}

static void testRestartOnce() {
  const std::string answer = "{\"restart\":{\"boot\":\"00000007\"}}";
  const RestartAsk ask = restartAfterPoll(restartParse(answer.c_str(), 7), 7, false);
  CHECK(!restartDue(ask, 7, false));  // busy: later
  CHECK(restartDue(ask, 7, true));
  // It restarted (or HUECLR ran): another number. The old ask and a repeated answer do nothing.
  CHECK(!restartDue(ask, 8, true));
  CHECK(!restartDue(restartAfterPoll(restartParse(answer.c_str(), 8), 8, false), 8, true));
  // Cancelled: the next answer has none.
  CHECK(!restartDue(restartAfterPoll(false, 7, false), 7, true));
}

static void testRestartWithOta() {
  const uint32_t hour = 3600000;
  struct Case {
    const char *blocked;
    const char *failed;
    uint32_t since;
    OtaGo go;
  };
  for (const Case &c : {Case{"", "", 0, OTA_GO}, Case{"", "0.13.0", hour, OTA_GO}, Case{"0.12.9", "0.12.9", 5, OTA_GO},
                        Case{"", "0.13.0", hour - 1, OTA_GO_WAIT}, Case{"0.13.0", "0.13.0", 5, OTA_GO_BLOCKED},
                        Case{"0.13.0", "0.13.0", 9 * hour, OTA_GO_BLOCKED}}) {
    const OtaGo go = otaGo("0.13.0", "0.12.0", c.blocked, c.failed, c.since, hour);
    CHECK(go == c.go);
    // The update that starts wins; one held back does not keep the switch from restarting.
    CHECK(restartDue(restartAfterPoll(true, 7, go == OTA_GO), 7, true) == (go != OTA_GO));
  }
  CHECK(otaGo("0.12.0", "0.12.0", "", "", 0, hour) == OTA_GO_SAME);
}

int main() {
  testRestartParse();
  testRestartOnce();
  testRestartWithOta();
  printf("test_restart_offer: %d checks, %d failures\n", gChecks, gFailures);
  return gFailures ? 1 : 0;
}
