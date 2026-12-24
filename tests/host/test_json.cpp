// Host tests for the firmware's JSON helpers and config-poll parsers.
// Plain C++ on a PC, no board: see run.sh. Arduino types come from stubs/.

#include "log.h"
#include "json_util.h"
#include "pages.h"
#include "recipes.h"
#include "page_target.h"

#include <string>
#include <vector>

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
    const std::string g_ = (got);                                                             \
    const std::string w_ = (want);                                                            \
    if (g_ != w_) {                                                                           \
      gFailures++;                                                                            \
      fprintf(stderr, "%s:%d: %s\n  got:  \"%s\"\n  want: \"%s\"\n", __FILE__, __LINE__, #got, \
              g_.c_str(), w_.c_str());                                                        \
    }                                                                                         \
  } while (0)

// ---------------------------------------------------------------------------
// json_util.h: field extractors

static void testGetString() {
  char out[32];
  CHECK(jsonGetString("{\"id\":\"abc\",\"x\":1}", "id", out, sizeof(out)));
  CHECK_STR(out, "abc");
  CHECK(jsonGetString("{\"n\":\"a\\\"b\\\\c\\nd\"}", "n", out, sizeof(out)));
  CHECK_STR(out, "a\"b\\c\nd");
  CHECK(!jsonGetString("{\"id\":1}", "id", out, sizeof(out)));
  CHECK(!jsonGetString("{}", "id", out, sizeof(out)));
  // Truncates to the buffer, always terminated.
  char small[4];
  CHECK(jsonGetString("{\"id\":\"abcdef\"}", "id", small, sizeof(small)));
  CHECK_STR(small, "abc");
}

static void testObjectString() {
  const char *j =
      "{\"id\":\"s1\",\"group\":{\"rid\":\"g1\",\"rtype\":\"room\"},\"metadata\":{\"name\":\"Relax\"}}";
  char out[32];
  CHECK(jsonGetObjectString(j, "group", "rtype", out, sizeof(out)));
  CHECK_STR(out, "room");
  CHECK(jsonGetObjectString(j, "metadata", "name", out, sizeof(out)));
  CHECK_STR(out, "Relax");
  CHECK(!jsonGetObjectString("{\"group\":null}", "group", "rid", out, sizeof(out)));
  CHECK(jsonObjectPtr(j, "group") != nullptr);
  CHECK(jsonObjectPtr("{\"dim\":null}", "dim") == nullptr);
  CHECK(jsonHasKey(j, "metadata"));
  CHECK(!jsonHasKey(j, "dim"));
}

static void testGetInt() {
  CHECK(jsonGetInt("{\"rev\":42}", "rev", -1) == 42);
  CHECK(jsonGetInt("{\"rev\": -3}", "rev", 0) == -3);
  CHECK(jsonGetInt("{\"rev\":\"7\"}", "rev", -1) == -1);
  CHECK(jsonGetInt("{}", "rev", 9) == 9);
}

static void testHueState() {
  bool on = false;
  CHECK(jsonHueOn("{\"id\":\"x\",\"on\":{\"on\":true},\"dimming\":{\"brightness\":55.4}}", &on));
  CHECK(on);
  CHECK(jsonHueOn("{\"on\":{\"on\":false}}", &on));
  CHECK(!on);
  CHECK(!jsonHueOn("{\"id\":\"x\"}", &on));

  int pct = -1;
  CHECK(jsonHueBrightness("{\"dimming\":{\"brightness\":55.6}}", &pct));
  CHECK(pct == 56);
  CHECK(jsonHueBrightness("{\"dimming\":{\"brightness\":140}}", &pct));
  CHECK(pct == 100);
  CHECK(!jsonHueBrightness("{\"on\":{\"on\":true}}", &pct));

  // Dim PUT: a group that is off gets on + brightness, one that is on only the brightness.
  char dim[80];
  hueDimPayload(dim, sizeof(dim), 40, hueDimGroupTurnsOn(true, false));
  CHECK_STR(dim, "{\"on\":{\"on\":true},\"dimming\":{\"brightness\":40}}");
  hueDimPayload(dim, sizeof(dim), 40, hueDimGroupTurnsOn(true, true));
  CHECK_STR(dim, "{\"dimming\":{\"brightness\":40}}");
  hueDimPayload(dim, sizeof(dim), 40, hueDimGroupTurnsOn(false, false));  // state not read
  CHECK_STR(dim, "{\"dimming\":{\"brightness\":40}}");
  CHECK(!hueDimGroupTurnsOn(false, true));  // not read: the read value is ignored
  CHECK(hueDimGroupTurnsOn(true, false, true, true));  // read wins over the face
  CHECK(!hueDimGroupTurnsOn(true, true, true, false));
  // Not read (TIN-1521): the face decides. Showed off: on + brightness; showed on, or unknown:
  // brightness only.
  hueDimPayload(dim, sizeof(dim), 40, hueDimGroupTurnsOn(false, false, true, false));
  CHECK_STR(dim, "{\"on\":{\"on\":true},\"dimming\":{\"brightness\":40}}");
  hueDimPayload(dim, sizeof(dim), 40, hueDimGroupTurnsOn(false, false, true, true));
  CHECK_STR(dim, "{\"dimming\":{\"brightness\":40}}");
  hueDimPayload(dim, sizeof(dim), 40, hueDimGroupTurnsOn(false, true, false, false));
  CHECK_STR(dim, "{\"dimming\":{\"brightness\":40}}");
  // Same level on release (TIN-1521): skipped only when on and recent.
  CHECK(hueDimSkipRepeat(40, 40, true, true, 1000));
  CHECK(!hueDimSkipRepeat(40, 40, true, true, kDimSameFreshMs));      // stale: send again
  CHECK(!hueDimSkipRepeat(40, 40, true, true, ~0UL));                // never read
  CHECK(!hueDimSkipRepeat(40, 40, true, false, 1000));               // off: the PUT turns it on
  CHECK(!hueDimSkipRepeat(40, 40, false, true, 1000));               // unknown
  CHECK(!hueDimSkipRepeat(41, 40, true, true, 1000));                // another level
  CHECK(!hueDimSkipRepeat(40, -1, true, true, 1000));                // nothing sent yet
  hueDimPayload(dim, sizeof(dim), 0, false);
  CHECK_STR(dim, "{\"dimming\":{\"brightness\":1}}");
  hueDimPayload(dim, sizeof(dim), 250, true);
  CHECK_STR(dim, "{\"on\":{\"on\":true},\"dimming\":{\"brightness\":100}}");

  bool active = false;
  CHECK(jsonHueSceneActive("{\"status\":{\"active\":\"static\"}}", &active));
  CHECK(active);
  CHECK(jsonHueSceneActive("{\"status\":{\"active\":\"inactive\"}}", &active));
  CHECK(!active);
  CHECK(!jsonHueSceneActive("{\"id\":\"s\"}", &active));
}

static void testFindRidByRtype() {
  char out[40];
  const char *room =
      "{\"id\":\"r1\",\"services\":[{\"rid\":\"gl-1\",\"rtype\":\"grouped_light\"}],"
      "\"children\":[{\"rid\":\"d1\",\"rtype\":\"device\"}]}";
  CHECK(jsonFindRidByRtype(room, "grouped_light", out, sizeof(out)));
  CHECK_STR(out, "gl-1");
  CHECK(jsonFindRidByRtype(room, "device", out, sizeof(out)));
  CHECK_STR(out, "d1");
  CHECK(!jsonFindRidByRtype(room, "light", out, sizeof(out)));
}

// The circle set, as the console spells it (ROUND_CIRCLE_CHARS) and its CP437 codes
// (console docs/archive/specs/round-accented-names.md §2), in the same order.
static const char *kCircleChars = "ÇüéâäàåçêëèïîìÄÅÉæÆôöòûùÿÖÜáíóúñÑ¿¡ß";
static const uint8_t kCircleCodes[] = {
    0x80, 0x81, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8A, 0x8B,
    0x8C, 0x8D, 0x8E, 0x8F, 0x90, 0x91, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97,
    0x98, 0x99, 0x9A, 0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA8, 0xAD, 0xE1};

static void testCircleFold() {
  char out[96];  // kCircleChars alone is 72 bytes
  // ASCII and the circle set stay as UTF-8.
  circleFold(out, sizeof(out), "Niños");
  CHECK_STR(out, "Niños");
  circleFold(out, sizeof(out), "Canción");
  CHECK_STR(out, "Canción");
  circleFold(out, sizeof(out), "¿Qué?");
  CHECK_STR(out, "¿Qué?");
  circleFold(out, sizeof(out), "Ñandú");
  CHECK_STR(out, "Ñandú");
  circleFold(out, sizeof(out), "¡Hola! Größe Ærø");
  CHECK_STR(out, "¡Hola! Größe Æro");
  circleFold(out, sizeof(out), kCircleChars);
  CHECK_STR(out, kCircleChars);
  // Other Latin-1 / Latin Extended-A letters fold to the base letter. Capital Á, Í, Ó, Ú
  // have no glyph and become the plain capital.
  circleFold(out, sizeof(out), "Ángel Íñigo Óscar Úrsula");
  CHECK_STR(out, "Angel Iñigo Oscar Ursula");
  circleFold(out, sizeof(out), "Łazienka");
  CHECK_STR(out, "Lazienka");
  circleFold(out, sizeof(out), "Øre");
  CHECK_STR(out, "Ore");
  circleFold(out, sizeof(out), "Kuchyně");
  CHECK_STR(out, "Kuchyne");
  circleFold(out, sizeof(out), "Işık");
  CHECK_STR(out, "Isik");
  circleFold(out, sizeof(out), "Āčőžſ");  // both ends of Latin Extended-A
  CHECK_STR(out, "Acozs");
  circleFold(out, sizeof(out), "Đurđa Œuvre");
  CHECK_STR(out, "Durda Ouvre");
  circleFold(out, sizeof(out), "Ãõ Ðþ");
  CHECK_STR(out, "Ao Dt");
  // Dropped: other scripts, emoji, symbols, combining marks, × and ÷ (as the console does).
  circleFold(out, sizeof(out), "aαb");
  CHECK_STR(out, "ab");
  circleFold(out, sizeof(out), "Sala \xF0\x9F\x92\xA1!");  // emoji
  CHECK_STR(out, "Sala !");
  circleFold(out, sizeof(out), "2×2÷1 °C €");
  CHECK_STR(out, "221 C ");
  circleFold(out, sizeof(out), "n\xCC\x83");  // n + combining tilde (not NFC)
  CHECK_STR(out, "n");
  circleFold(out, sizeof(out), "a\tb\x7F" "c");
  CHECK_STR(out, "abc");
  // Broken UTF-8: stray bytes are skipped, the rest survives.
  circleFold(out, sizeof(out), "a\xC3(b\xA4" "c\xC3");
  CHECK_STR(out, "a(bc");
  // A full buffer never ends in half a character.
  char tiny[4];
  circleFold(tiny, sizeof(tiny), "Niño");
  CHECK_STR(tiny, "Ni");
  circleFold(tiny, sizeof(tiny), "ñañ");
  CHECK_STR(tiny, "ña");
}

static void testCircleFoldClip() {
  char page[25];  // Page.name
  circleFoldClip(page, sizeof(page), "Living room lamps", kPageNameMax);
  CHECK_STR(page, "Living room.");
  circleFoldClip(page, sizeof(page), "Short", kPageNameMax);
  CHECK_STR(page, "Short");
  // 12 characters, not bytes: twelve ñ (24 bytes) fit whole.
  circleFoldClip(page, sizeof(page), "ññññññññññññ", kPageNameMax);
  CHECK_STR(page, "ññññññññññññ");
  CHECK(utf8Chars(page) == 12);
  circleFoldClip(page, sizeof(page), "ñññññññññññññ", kPageNameMax);
  CHECK_STR(page, "ñññññññññññ.");
  CHECK(utf8Chars(page) == 12);
  circleFoldClip(page, sizeof(page), "Habitación niños", kPageNameMax);
  CHECK_STR(page, "Habitación .");
  CHECK(utf8Chars(page) == 12);
  // A buffer too small for the characters clips by bytes, never inside ñ.
  char small[13];
  circleFoldClip(small, sizeof(small), "ññññññññññññ", kPageNameMax);
  CHECK_STR(small, "ñññññ.");
  circleFoldClip(small, sizeof(small), "aññññññññññ", kPageNameMax);
  CHECK_STR(small, "añññññ.");
  char scene[49];  // RecipeScene.name
  circleFoldClip(scene, sizeof(scene), "Canción de cuna para niños pequeños", kSceneNameMax);
  CHECK_STR(scene, "Canción de cuna para ni.");
  CHECK(utf8Chars(scene) == 24);
  circleFoldClip(scene, sizeof(scene), "ÇüéâäàåçêëèïîìÄÅÉæÆôöòûù", kSceneNameMax);
  CHECK_STR(scene, "ÇüéâäàåçêëèïîìÄÅÉæÆôöòûù");  // 24 two-byte characters: 48 bytes
}

static void testCircleToCp437() {
  // Every circle-set entry maps to its CP437 code, one byte each.
  char out[64];
  circleToCp437(out, sizeof(out), kCircleChars);
  CHECK(strlen(out) == sizeof(kCircleCodes));
  for (size_t i = 0; i < sizeof(kCircleCodes) && out[i]; i++) {
    if (static_cast<uint8_t>(out[i]) != kCircleCodes[i]) {
      CHECK(static_cast<uint8_t>(out[i]) == kCircleCodes[i]);
      fprintf(stderr, "  circle set entry %zu\n", i);
    }
  }
  CHECK(sizeof(kCircleSet) / sizeof(kCircleSet[0]) == sizeof(kCircleCodes));
  CHECK(utf8Chars(kCircleChars) == sizeof(kCircleCodes));
  circleToCp437(out, sizeof(out), "Niños");
  CHECK_STR(out, "Ni\xA4os");
  circleToCp437(out, sizeof(out), "¿Qué?");
  CHECK_STR(out, "\xA8Qu\x82?");
  circleToCp437(out, sizeof(out), "Round 0.6.5");
  CHECK_STR(out, "Round 0.6.5");
  // Not in the circle set (not folded first): left out rather than drawn as garbage.
  circleToCp437(out, sizeof(out), "Ángel \xF0\x9F\x92\xA1");
  CHECK_STR(out, "ngel ");
  char tiny[3];
  circleToCp437(tiny, sizeof(tiny), "ñañ");
  CHECK_STR(tiny, "\xA4" "a");
}

static void testAppendEscaped() {
  String s;
  jsonAppendEscaped(s, "a\"b\\c\nd\x01");
  CHECK_STR(s.c_str(), "\"a\\\"b\\\\c\\nd\"");
  String n;
  jsonAppendEscaped(n, nullptr);
  CHECK_STR(n.c_str(), "\"\"");
  String u;
  jsonAppendEscaped(u, "Niños ¿sí?");  // UTF-8 bytes pass through unchanged
  CHECK_STR(u.c_str(), "\"Niños ¿sí?\"");
}

static void collect(const char *s, void *ctx) { static_cast<std::vector<std::string> *>(ctx)->push_back(s); }

static void testEachArray() {
  std::vector<std::string> v;
  jsonEachArrayString("{\"rids\":[\"a\",\"b\\\"c\"],\"x\":[\"no\"]}", "rids", collect, &v);
  CHECK(v.size() == 2);
  if (v.size() == 2) {
    CHECK_STR(v[0], "a");
    CHECK_STR(v[1], "b\"c");
  }

  v.clear();
  jsonEachArrayObject(
      "{\"pages\":[{\"id\":\"p1\",\"n\":\"}{\"},{\"id\":\"p2\",\"sub\":{\"a\":1}}],\"after\":[{}]}", "pages",
      collect, &v);
  CHECK(v.size() == 2);
  if (v.size() == 2) {
    CHECK_STR(v[0], "{\"id\":\"p1\",\"n\":\"}{\"}");
    CHECK_STR(v[1], "{\"id\":\"p2\",\"sub\":{\"a\":1}}");
  }
}

static void testEachTopLevel() {
  std::vector<std::string> v;
  // Nested objects, "}" and "{" inside strings, and escaped quotes stay inside one object.
  jsonEachTopLevelObject(
      "[{\"id\":\"p1\",\"n\":\"}{\"},{\"id\":\"p2\",\"sub\":{\"a\":{\"b\":1}}},{\"q\":\"x\\\"}\"}]", collect, &v);
  CHECK(v.size() == 3);
  if (v.size() == 3) {
    CHECK_STR(v[0], "{\"id\":\"p1\",\"n\":\"}{\"}");
    CHECK_STR(v[1], "{\"id\":\"p2\",\"sub\":{\"a\":{\"b\":1}}}");
    CHECK_STR(v[2], "{\"q\":\"x\\\"}\"}");
  }

  // Empty array.
  v.clear();
  jsonEachTopLevelObject("[]", collect, &v);
  CHECK(v.empty());

  // Stops at the closing ']': a later array is not walked.
  v.clear();
  jsonEachTopLevelObject("[ {\"a\":1} , {\"b\":[1,2]} ] [{\"c\":3}]", collect, &v);
  CHECK(v.size() == 2);
  if (v.size() == 2) {
    CHECK_STR(v[0], "{\"a\":1}");
    CHECK_STR(v[1], "{\"b\":[1,2]}");
  }

  // Not a top-level array: nothing, even if an array appears later.
  v.clear();
  jsonEachTopLevelObject("{\"pages\":[{\"a\":1}]}", collect, &v);
  jsonEachTopLevelObject(" [{\"a\":1}]", collect, &v);
  jsonEachTopLevelObject("", collect, &v);
  jsonEachTopLevelObject(nullptr, collect, &v);
  CHECK(v.empty());

  // Unterminated: complete objects are handed over, the cut one is not.
  v.clear();
  jsonEachTopLevelObject("[{\"a\":1},{\"b\":", collect, &v);
  CHECK(v.size() == 1);
}

// ---------------------------------------------------------------------------
// json_util.h: JsonDataSink (streamed Clip v2 body)

struct SinkResult {
  std::vector<std::string> objs;
  int objects = 0;
  bool overflow = false;
};

// Feeds the body in chunks of `chunk` bytes (1 = byte by byte, like HTTPClient can).
static SinkResult runSink(const std::string &body, size_t chunk) {
  SinkResult r;
  JsonDataSink sink;
  sink.onObject = collect;
  sink.ctx = &r.objs;
  for (size_t i = 0; i < body.size(); i += chunk) {
    const size_t n = body.size() - i < chunk ? body.size() - i : chunk;
    if (n == 1) {
      sink.write(static_cast<uint8_t>(body[i]));
    } else {
      sink.write(reinterpret_cast<const uint8_t *>(body.data() + i), n);
    }
  }
  r.objects = sink.objects;
  r.overflow = sink.overflow;
  return r;
}

static void testSinkBasic() {
  const std::string body =
      "{\"errors\":[],\"data\" : [ {\"id\":\"a\",\"s\":\"{[\\\"]}\"} ,\n"
      "{\"id\":\"b\",\"nested\":{\"data\":[1,2]}} ]}";
  for (size_t chunk : {size_t(1), size_t(3), size_t(64), body.size()}) {
    SinkResult r = runSink(body, chunk);
    CHECK(r.objects == 2);
    CHECK(r.objs.size() == 2);
    if (r.objs.size() == 2) {
      CHECK_STR(r.objs[0], "{\"id\":\"a\",\"s\":\"{[\\\"]}\"}");
      CHECK_STR(r.objs[1], "{\"id\":\"b\",\"nested\":{\"data\":[1,2]}}");
    }
  }
  // "data" inside errors[] text is not mistaken for the key.
  CHECK(runSink("{\"errors\":[{\"description\":\"no data\"}],\"data\":[{\"id\":\"z\"}]}", 1).objs.size() == 1);
  // Empty and missing data[].
  CHECK(runSink("{\"errors\":[],\"data\":[]}", 1).objs.empty());
  CHECK(runSink("{\"errors\":[{\"description\":\"unauthorized user\"}]}", 1).objs.empty());
}

static void sinkFeed(const std::string &body, size_t step, JsonDataSink *sink) {
  std::vector<std::string> got;  // the sink counts only what it hands over
  sink->onObject = collect;
  sink->ctx = &got;
  for (size_t i = 0; i < body.size(); i += step) {
    const std::string part = body.substr(i, step);
    sink->write(reinterpret_cast<const uint8_t *>(part.data()), part.size());
  }
}

// A body cut short hands over whole objects, so only the end of data[] says the list is complete
// (snapshot.h refuses it otherwise: the console would lose the lights that did not arrive).
static void testSinkCutBody() {
  const std::string body =
      "{\"errors\":[],\"data\":[{\"id\":\"a\",\"metadata\":{\"name\":\"One ] }\"}},{\"id\":\"b\",\"n\":[1,[2]]}]}";
  const size_t end = body.size() - 1;  // up to and with the ']' that ends data[]
  for (size_t cut = 0; cut <= body.size(); cut++) {
    for (size_t step : {size_t(1), size_t(16)}) {
      JsonDataSink sink;
      sinkFeed(body.substr(0, cut), step, &sink);
      CHECK(sink.complete() == (cut >= end));
      CHECK(!sink.complete() || sink.objects == 2);
    }
  }
  // Many lights, with and without the last one.
  std::string many = "{\"data\":[";
  for (int i = 0; i < 300; i++) many += (i ? ",{\"id\":\"l" : "{\"id\":\"l") + std::to_string(i) + "\"}";
  JsonDataSink all;
  sinkFeed(many + "]}", 512, &all);
  CHECK(all.complete() && all.objects == 300);
  JsonDataSink part;
  sinkFeed(many, 512, &part);
  CHECK(!part.complete() && part.objects == 300);
  // An empty list is complete; an answer without one, or nothing at all, is not. Neither is one whose
  // actions are cut inside.
  for (const auto &c : std::vector<std::pair<std::string, bool>>{{"{\"errors\":[],\"data\":[]}", true},
                                                                  {"{\"errors\":[{\"description\":\"x\"}]}", false},
                                                                  {"", false},
                                                                  {"{\"data\":[{\"id\":\"s\",\"actions\":[{\"a\":[1]}", false}}) {
    JsonDataSink s;
    sinkFeed(c.first, 1, &s);
    CHECK(s.complete() == c.second);
  }
}

// An object bigger than the buffer is dropped; the ones after it still arrive.
static void testSinkOversizedObjectDropped() {
  std::string big = "{\"id\":\"big\",\"pad\":\"";
  big.append(JsonDataSink::kMaxObj + 100, 'x');
  big += "\"}";
  SinkResult r = runSink("{\"data\":[{\"id\":\"a\"}," + big + ",{\"id\":\"c\"}]}", 512);
  CHECK(r.objects == 2);
  CHECK(r.objs.size() == 2);
  if (r.objs.size() == 2) {
    CHECK_STR(r.objs[0], "{\"id\":\"a\"}");
    CHECK_STR(r.objs[1], "{\"id\":\"c\"}");
  }
}

// A Clip v2 scene whose actions[] alone is bigger than the buffer (issue #14).
static std::string bigScene(const char *id, const char *actionsSep) {
  std::string s = "{\"id\":\"";
  s += id;
  s += "\",\"type\":\"scene\",\"actions\"";
  s += actionsSep;
  s += "[";
  for (int i = 0; i < 200; i++) {
    if (i) {
      s += ",";
    }
    s += "{\"target\":{\"rid\":\"00000000-0000-0000-0000-" + std::to_string(100000000000LL + i) +
         "\",\"rtype\":\"light\"},\"action\":{\"on\":{\"on\":true},\"dimming\":{\"brightness\":80.0},"
         "\"color\":{\"xy\":{\"x\":0.4573,\"y\":0.41}},\"note\":\"}]{[\\\"\"}}";
  }
  s += "],\"metadata\":{\"name\":\"Big party\"},\"group\":{\"rid\":\"room-1\",\"rtype\":\"room\"},"
       "\"status\":{\"active\":\"inactive\"}}";
  return s;
}

static void testSinkSkipsSceneActions() {
  const std::string big = bigScene("s-big", ":");
  CHECK(big.size() > JsonDataSink::kMaxObj);
  const std::string spaced = bigScene("s-spaced", " : ");
  const std::string body = "{\"errors\":[],\"data\":[{\"id\":\"s-small\",\"actions\":[{\"x\":1}]}," + big + "," +
                           spaced + ",{\"id\":\"s-after\",\"actions\":null,\"n\":1}]}";
  for (size_t chunk : {size_t(1), size_t(7), size_t(1024)}) {
    SinkResult r = runSink(body, chunk);
    CHECK(r.objects == 4);
    CHECK(!r.overflow);
    CHECK(r.objs.size() == 4);
    if (r.objs.size() != 4) {
      continue;
    }
    CHECK_STR(r.objs[0], "{\"id\":\"s-small\",\"actions\":[]}");
    const std::string tail =
        "[],\"metadata\":{\"name\":\"Big party\"},\"group\":{\"rid\":\"room-1\",\"rtype\":\"room\"},"
        "\"status\":{\"active\":\"inactive\"}}";
    CHECK_STR(r.objs[1], "{\"id\":\"s-big\",\"type\":\"scene\",\"actions\":" + tail);
    // Whitespace after the colon goes with the skipped value.
    CHECK_STR(r.objs[2], "{\"id\":\"s-spaced\",\"type\":\"scene\",\"actions\" :" + tail);
    CHECK_STR(r.objs[3], "{\"id\":\"s-after\",\"actions\":[],\"n\":1}");

    // What snapshotOnScene reads is still there.
    char out[40];
    CHECK(jsonGetString(r.objs[1].c_str(), "id", out, sizeof(out)));
    CHECK_STR(out, "s-big");
    CHECK(jsonGetObjectString(r.objs[1].c_str(), "metadata", "name", out, sizeof(out)));
    CHECK_STR(out, "Big party");
    CHECK(jsonGetObjectString(r.objs[1].c_str(), "group", "rid", out, sizeof(out)));
    CHECK_STR(out, "room-1");
  }
}

// Only a top-level "actions" key is skipped: nested ones, and the word in a value, stay.
static void testSinkKeepsOtherActions() {
  const std::string obj =
      "{\"id\":\"b1\",\"configuration\":{\"actions\":[1,2]},\"name\":\"\\\"actions\\\":\",\"x\":\"actions\"}";
  SinkResult r = runSink("{\"data\":[" + obj + "]}", 1);
  CHECK(r.objs.size() == 1);
  if (r.objs.size() == 1) {
    CHECK_STR(r.objs[0], obj);
  }
}

// ---------------------------------------------------------------------------
// pages.h / recipes.h: the config poll (console docs/device-api.md)

static const char *kPoll =
    "{\"rev\":7,\"bridgeId\":\"ecb5fa\",\"pageSwipeAxis\":\"vertical\",\"screenTimeoutSec\":5,"
    "\"pages\":["
    "{\"id\":\"p1\",\"name\":\"Cocina \xC3\xB1" "and\xC3\xBA grande\",\"theme\":\"ocean\","
    "\"group\":{\"rtype\":\"room\",\"rid\":\"room-1\",\"groupedLightRid\":\"gl-1\"},"
    "\"dim\":{\"mode\":\"group\",\"rid\":\"gl-1\"}},"
    "{\"id\":\"p2\",\"name\":\"Desk\",\"dim\":{\"mode\":\"lights\",\"rids\":[\"l1\",\"l2\",\"l1\",\"l3\"]}},"
    "{\"id\":\"p3\",\"dim\":null}"
    "],"
    "\"recipes\":["
    "{\"pageId\":\"p1\",\"event\":\"short\",\"action\":\"recall_scene\",\"targets\":["
    "{\"rtype\":\"scene\",\"rid\":\"s1\",\"name\":\"Relajación\"},{\"rid\":\"s2\",\"name\":\"Read\"},"
    "{\"rtype\":\"light\",\"rid\":\"bad\"}]},"
    "{\"pageId\":\"p1\",\"event\":\"double_click\",\"action\":\"toggle\","
    "\"target\":{\"rtype\":\"grouped_light\",\"rid\":\"gl-1\"}},"
    "{\"pageId\":\"p2\",\"event\":\"hold\",\"action\":\"toggle\",\"target\":{\"rtype\":\"light\",\"rid\":\"l1\"}},"
    "{\"pageId\":\"p2\",\"event\":\"short\",\"action\":\"toggle\",\"target\":{\"rtype\":\"scene\",\"rid\":\"s1\"}},"
    "{\"pageId\":\"p2\",\"event\":\"short\",\"action\":\"on\",\"target\":{\"rtype\":\"light\",\"rid\":\"l1\"}}"
    "]}";

static void testConfigPoll() {
  gPageCount = 0;
  gPageIndex = 0;
  gScreenTimeoutSec = kScreenTimeoutDefault;
  uint32_t rev = 0;
  CHECK(recipesParseConfig(kPoll, &rev));
  CHECK(rev == 7);

  CHECK(gPageCount == 3);
  CHECK(gPageSwipeAxis == PAGE_SWIPE_VERTICAL);
  CHECK(gScreenTimeoutSec == kScreenTimeoutMin);  // 5 is clamped up
  CHECK_STR(gPages[0].id, "p1");
  CHECK_STR(gPages[0].name, "Cocina ñand.");  // keeps ñ, clipped to 12 characters
  CHECK_STR(gPages[0].theme, "ocean");
  CHECK_STR(gPages[0].group.rtype, "room");
  CHECK_STR(gPages[0].group.groupedLightRid, "gl-1");
  CHECK(gPages[0].dimMode == PAGE_DIM_GROUP);
  CHECK_STR(gPages[0].dimGroupRid, "gl-1");
  CHECK(gPages[1].dimMode == PAGE_DIM_LIGHTS);
  CHECK(gPages[1].dimLightCount == kMaxDimLights);  // duplicate skipped, capped
  CHECK_STR(gPages[1].dimLights[0], "l1");
  CHECK_STR(gPages[1].dimLights[1], "l2");
  CHECK_STR(gPages[1].theme, "ember");  // default theme
  CHECK_STR(gPages[2].name, "p3");      // no name: the id
  CHECK(gPages[2].dimMode == PAGE_DIM_NONE);

  // Invalid recipes (unknown event, scene target on toggle) are skipped.
  CHECK(gRecipeCount == 3);
  const HueRecipe *tap = recipesFind("p1", "short");
  CHECK(tap != nullptr);
  if (tap) {
    CHECK_STR(tap->action, "recall_scene");
    CHECK(tap->sceneCount == 2);  // the light target is dropped
    CHECK_STR(tap->rid, "s1");
    CHECK_STR(tap->scenes[0].name, "Relajación");
    CHECK_STR(tap->scenes[1].name, "Read");
  }
  const HueRecipe *dbl = recipesFind("p1", "double_click");
  CHECK(dbl != nullptr);
  if (dbl) {
    CHECK_STR(dbl->rtype, "grouped_light");
    CHECK_STR(dbl->rid, "gl-1");
  }
  const HueRecipe *p2 = recipesFind("p2", "short");
  CHECK(p2 != nullptr);
  if (p2) {
    CHECK_STR(p2->action, "on");
  }
  CHECK(recipesFind("p2", "hold") == nullptr);
  CHECK(recipesFindScene("p1") == tap);
}

static void testConfigPollKeepsActivePage() {
  gPageIndex = 1;  // on p2
  uint32_t rev = 0;
  CHECK(recipesParseConfig("{\"rev\":8,\"pages\":[{\"id\":\"p0\"},{\"id\":\"p1\"},{\"id\":\"p2\"}],\"recipes\":[]}",
                           &rev));
  CHECK(rev == 8);
  CHECK(gPageIndex == 2);                          // still p2
  CHECK(gPageSwipeAxis == PAGE_SWIPE_HORIZONTAL);  // no axis: horizontal
  CHECK(gRecipeCount == 0);
  CHECK(gScreenTimeoutSec == kScreenTimeoutMin);  // no timeout: last value kept

  CHECK(recipesParseConfig("{\"rev\":9,\"screenTimeoutSec\":0,\"pages\":[],\"recipes\":[]}", &rev));
  CHECK(gPageCount == 1);  // no pages: the default page
  CHECK_STR(gPages[0].id, "p1");
  CHECK(gPageIndex == 0);
  CHECK(gScreenTimeoutSec == 0);  // 0 = always on

  CHECK(recipesParseConfig("{\"rev\":9,\"screenTimeoutSec\":9000,\"pages\":[],\"recipes\":[]}", &rev));
  CHECK(gScreenTimeoutSec == kScreenTimeoutMax);
}

static void testConfigPollRejects() {
  uint32_t rev = 123;
  CHECK(!recipesParseConfig("{\"upToDate\":true,\"rev\":7}", &rev));
  CHECK(!recipesParseConfig("{\"rev\":-1,\"pages\":[],\"recipes\":[]}", &rev));
  CHECK(!recipesParseConfig("{\"pages\":[],\"recipes\":[]}", &rev));
  CHECK(rev == 123);
}

// What pagesSave / recipesSave write to NVS parses back to the same config.
// The loop's order after a config lands (ui.h, uiTargetConfigTick): new targets move the generation,
// so a read queued before it is dropped (TIN-2004).
struct TargetSim {
  PageTargetWatch watch;
  uint32_t gen = 1;
  bool known = false;  // the state a tap would trust
  void config(const std::string &pages, const std::string &recipes, int rev) {
    uint32_t got = 0;
    CHECK(recipesParseConfig(("{\"rev\":" + std::to_string(rev) + ",\"pages\":[" + pages + "],\"recipes\":[" + recipes + "]}").c_str(), &got));
    if (watch.changed(pageTargetSig(pagesActive()))) {
      gen++;
      known = false;
    }
  }
  bool read(const char *page, uint32_t g) {
    if (!pageReadCurrent(page, g, pagesActiveId(), gen)) return false;
    known = true;
    return true;
  }
};

static std::string tapOn(const char *page, const char *event, const char *rid, const char *action = "toggle") {
  return std::string("{\"pageId\":\"") + page + "\",\"event\":\"" + event + "\",\"action\":\"" + action +
         "\",\"target\":{\"rtype\":\"light\",\"rid\":\"" + rid + "\"}}";
}

static void testReadAfterTargetsChange() {
  const std::string pages = "{\"id\":\"p1\",\"name\":\"A\"},{\"id\":\"p2\"}";
  // Each change of the active page: a one-light tap, its double tap, each side, the ring.
  struct Case {
    std::string pagesA, a, pagesB, b;
  };
  const std::string ringA = "{\"id\":\"p1\",\"dim\":{\"mode\":\"lights\",\"rids\":[\"l1\"]}}";
  const std::string ringB = "{\"id\":\"p1\",\"dim\":{\"mode\":\"lights\",\"rids\":[\"l2\"]}}";
  const std::string sides = tapOn("p1", "left", "l1") + "," + tapOn("p1", "right", "l2");
  for (const Case &c : {Case{pages, tapOn("p1", "short", "l1"), pages, tapOn("p1", "short", "l2")},
                        Case{pages, tapOn("p1", "short", "l1"), pages, tapOn("p1", "short", "l1", "on")},
                        Case{pages, tapOn("p1", "double_click", "l1"), pages, tapOn("p1", "double_click", "l2")},
                        Case{pages, tapOn("p1", "short", "l1"), pages, ""},
                        Case{pages, tapOn("p1", "short", "l1"), pages, sides},
                        Case{pages, sides, pages, tapOn("p1", "left", "l3") + "," + tapOn("p1", "right", "l2")},
                        Case{pages, sides, pages, tapOn("p1", "left", "l1") + "," + tapOn("p1", "right", "l3")},
                        Case{pages, sides, pages, tapOn("p1", "left", "l2") + "," + tapOn("p1", "right", "l1")},
                        Case{ringA, tapOn("p1", "short", "l1"), ringB, tapOn("p1", "short", "l1")},
                        Case{pages, tapOn("p1", "short", "l1"), "{\"id\":\"p2\"}", tapOn("p2", "short", "l1")}}) {
    gPageCount = 0;
    gPageIndex = 0;
    TargetSim s;
    s.config(c.pagesA, c.a, 1);
    CHECK(s.gen == 1);  // the first config is not a change
    CHECK(s.read("p1", s.gen) && s.known);
    const uint32_t before = s.gen;
    s.config(c.pagesB, c.b, 2);
    CHECK(!s.known);                // the first tap asks the Bridge
    CHECK(!s.read("p1", before));   // the old light's answer arrives now
    CHECK(!s.known);
    CHECK(s.read(pagesActiveId(), s.gen) && s.known);  // the read for the new light counts
  }
  // Another page, a name or a theme changed: what is known and the read on its way still hold.
  gPageCount = 0;
  gPageIndex = 0;
  TargetSim s;
  s.config(pages, tapOn("p1", "short", "l1") + "," + tapOn("p2", "short", "l5"), 1);
  s.known = true;
  s.config("{\"id\":\"p1\",\"name\":\"B\",\"theme\":\"ocean\"},{\"id\":\"p2\"}",
           tapOn("p1", "short", "l1") + "," + tapOn("p2", "short", "l6"), 2);
  CHECK(s.gen == 1 && s.known && s.read("p1", 1));
  CHECK(!s.read("p2", 1));
}

static void testNvsRoundTrip() {
  uint32_t rev = 0;
  gPageCount = 0;
  gPageIndex = 0;
  CHECK(recipesParseConfig(kPoll, &rev));
  const String pages = pagesToJson();
  const String recipes = recipesToJson();
  const uint8_t pageCount = gPageCount;
  const uint8_t recipeCount = gRecipeCount;

  gPageCount = 0;
  uint8_t n = 0;
  CHECK(pagesParseArray(pages.c_str(), &n));
  CHECK(n == pageCount);
  gPageCount = n;
  CHECK_STR(pagesToJson().c_str(), pages.c_str());

  gRecipeCount = 0;
  n = 0;
  CHECK(recipesParseArray(recipes.c_str(), &n));
  CHECK(n == recipeCount);
  gRecipeCount = n;
  CHECK_STR(recipesToJson().c_str(), recipes.c_str());

  // Through the in-memory NVS stub.
  gRecipeRev = 7;
  CHECK(recipesSave());
  CHECK(pagesSave());
  gRecipeCount = 0;
  gRecipeRev = 0;
  gPageCount = 0;
  recipesLoad();
  pagesLoad();
  CHECK(gRecipeRev == 7);
  CHECK(gRecipeCount == recipeCount);
  CHECK(gPageCount == pageCount);
  CHECK_STR(recipesToJson().c_str(), recipes.c_str());
  CHECK_STR(pagesToJson().c_str(), pages.c_str());
}

// Longest names (two bytes per character) and longest ids still fit NVS: the pages blob in
// one putString, the recipes in their chunks, each under the 4000-byte limit.
static void testNvsLongestNames() {
  static const char *kRid = "0123abcd-4567-89ef-0123-456789abcdef";  // a Hue rid: 36 characters
  gPageCount = kMaxPages;
  gPageIndex = 0;
  for (uint8_t i = 0; i < kMaxPages; i++) {
    Page &p = gPages[i];
    memset(&p, 0, sizeof(p));
    snprintf(p.id, sizeof(p.id), "page-%u-abcdefgh", i);
    circleFoldClip(p.name, sizeof(p.name), "ÑÑÑÑÑÑÑÑÑÑÑÑ", kPageNameMax);
    pageCopyField(p.theme, sizeof(p.theme), "ember");
    p.face = PAGE_FACE_FILL;  // the longest page entry
    pageCopyField(p.group.rtype, sizeof(p.group.rtype), "room");
    pageCopyField(p.group.rid, sizeof(p.group.rid), kRid);
    pageCopyField(p.group.groupedLightRid, sizeof(p.group.groupedLightRid), kRid);
    p.dimMode = PAGE_DIM_LIGHTS;
    p.dimLightCount = kMaxDimLights;
    for (uint8_t j = 0; j < kMaxDimLights; j++) {
      // Distinct rids: loading drops a repeated dim light.
      snprintf(p.dimLights[j], sizeof(p.dimLights[0]), "0123abcd-4567-89ef-0123-456789abcde%u", j);
    }
  }
  CHECK(utf8Chars(gPages[0].name) == 12);
  const String pages = pagesToJson();
  CHECK(pages.length() < 4000);
  CHECK(pagesSave());
  gPageCount = 0;
  pagesLoad();
  CHECK(gPageCount == kMaxPages);
  CHECK_STR(gPages[5].name, "ÑÑÑÑÑÑÑÑÑÑÑÑ");
  CHECK_STR(pagesToJson().c_str(), pages.c_str());

  // Every page with a tap and a double tap, each cycling the most scenes.
  static const char *kEvents[] = {"short", "double_click"};
  gRecipeCount = 0;
  for (uint8_t i = 0; i < kMaxPages; i++) {
    for (const char *ev : kEvents) {
      HueRecipe &r = gRecipes[gRecipeCount++];
      memset(&r, 0, sizeof(r));
      recipeCopyField(r.pageId, sizeof(r.pageId), gPages[i].id);
      recipeCopyField(r.event, sizeof(r.event), ev);
      recipeCopyField(r.action, sizeof(r.action), "recall_scene");
      recipeCopyField(r.rtype, sizeof(r.rtype), "scene");
      recipeCopyField(r.rid, sizeof(r.rid), kRid);
      r.sceneCount = kMaxScenes;
      for (uint8_t s = 0; s < kMaxScenes; s++) {
        recipeCopyField(r.scenes[s].rid, sizeof(r.scenes[0].rid), kRid);
        circleFoldClip(r.scenes[s].name, sizeof(r.scenes[0].name), "üüüüüüüüüüüüüüüüüüüüüüüü",
                       kSceneNameMax);
      }
    }
  }
  CHECK(utf8Chars(gRecipes[0].scenes[0].name) == 24);
  const String recipes = recipesToJson();
  gRecipeRev = 11;
  CHECK(recipesSave());
  for (const auto &kv : Preferences::store()["recipes"]) {
    CHECK(kv.second.size() < 4000);
  }
  gRecipeCount = 0;
  recipesLoad();
  CHECK(gRecipeCount == 2 * kMaxPages);
  CHECK_STR(recipesToJson().c_str(), recipes.c_str());
}

// pages[].face (console issue #99): "fill" or classic (missing, null or unknown). A switch
// with any Fill page swipes horizontally, whatever pageSwipeAxis says.
static void testPageFace() {
  uint32_t rev = 0;
  gPageCount = 0;
  gPageIndex = 0;
  CHECK(recipesParseConfig("{\"rev\":10,\"pageSwipeAxis\":\"vertical\",\"pages\":["
                           "{\"id\":\"p1\",\"face\":\"fill\"},{\"id\":\"p2\",\"face\":\"classic\"},"
                           "{\"id\":\"p3\",\"face\":\"round\"},{\"id\":\"p4\"},{\"id\":\"p5\",\"face\":null},"
                           "{\"id\":\"p6\",\"face\":\"FILL\"}],\"recipes\":[]}",
                           &rev));
  CHECK(gPageCount == 6);
  CHECK(gPages[0].face == PAGE_FACE_FILL);
  CHECK(gPages[1].face == PAGE_FACE_CLASSIC);
  CHECK(gPages[2].face == PAGE_FACE_CLASSIC);  // unknown value
  CHECK(gPages[3].face == PAGE_FACE_CLASSIC);  // missing
  CHECK(gPages[4].face == PAGE_FACE_CLASSIC);  // null
  CHECK(gPages[5].face == PAGE_FACE_CLASSIC);  // values are lower case
  CHECK(gPageSwipeAxis == PAGE_SWIPE_VERTICAL);  // kept as sent
  CHECK(pagesAnyFill());
  CHECK(pagesSwipeAxis() == PAGE_SWIPE_HORIZONTAL);  // the Fill rule wins
  gPageIndex = 0;
  CHECK(pagesActiveIsFill());
  gPageIndex = 1;
  CHECK(!pagesActiveIsFill());

  // NVS keeps the face; only Fill is written, so classic pages store what they stored before.
  const String pages = pagesToJson();
  CHECK(strstr(pages.c_str(), "\"face\":\"fill\"") != nullptr);
  CHECK(strstr(pages.c_str(), "classic") == nullptr);
  CHECK(pagesSave());
  gPageCount = 0;
  pagesLoad();
  CHECK(gPageCount == 6);
  CHECK(gPages[0].face == PAGE_FACE_FILL);
  CHECK(gPages[3].face == PAGE_FACE_CLASSIC);
  CHECK(gPageSwipeAxis == PAGE_SWIPE_VERTICAL);
  CHECK(pagesSwipeAxis() == PAGE_SWIPE_HORIZONTAL);
  CHECK_STR(pagesToJson().c_str(), pages.c_str());

  // NVS written by 0.7.0 (no face): classic, and the stored axis applies.
  static const char *kOld = "[{\"id\":\"p1\",\"name\":\"Old\",\"theme\":\"ember\"}]";
  {
    Preferences prefs;
    prefs.begin("pages", false);
    prefs.putString("json", kOld);
    prefs.putString("axis", "vertical");
    prefs.end();
  }
  pagesLoad();
  CHECK(gPageCount == 1);
  CHECK(gPages[0].face == PAGE_FACE_CLASSIC);
  CHECK(!pagesAnyFill());
  CHECK(pagesSwipeAxis() == PAGE_SWIPE_VERTICAL);
  CHECK_STR(pagesToJson().c_str(), kOld);
}

// Round pages rule 24 (TIN-1510): a Fill page whose tap and double tap are two different child
// lights draws the classic split face; any other layout draws Fill. The stored face, and so the
// swipe axis, never change.
static bool faceConfig(const char *pageFace, const char *dblRecipe) {
  uint32_t rev = 0;
  std::string body = "{\"rev\":20,\"pageSwipeAxis\":\"vertical\",\"pages\":[{\"id\":\"p1\"";
  body += pageFace;
  body += "}],\"recipes\":[{\"pageId\":\"p1\",\"event\":\"short\",\"action\":\"toggle\","
          "\"target\":{\"rtype\":\"light\",\"rid\":\"la\"}}";
  if (dblRecipe[0]) {
    body += ",";
    body += dblRecipe;
  }
  body += "]}";
  gPageCount = 0;
  gPageIndex = 0;
  return recipesParseConfig(body.c_str(), &rev);
}

static void testFaceDrawn() {
  static const char *kFill = ",\"face\":\"fill\"";
  static const char *kDblB = "{\"pageId\":\"p1\",\"event\":\"double_click\",\"action\":\"toggle\","
                             "\"target\":{\"rtype\":\"light\",\"rid\":\"lb\"}}";
  // Two lights on a Fill page: the split face, the stored face and the swipe rule unchanged.
  CHECK(faceConfig(kFill, kDblB));
  CHECK(pagesActiveIsFill());
  CHECK(recipesTwoChildLights("p1", nullptr, nullptr));
  CHECK(!recipesActiveDrawsFill());
  CHECK(pagesAnyFill());
  CHECK(pagesSwipeAxis() == PAGE_SWIPE_HORIZONTAL);
  CHECK(strstr(pagesToJson().c_str(), "\"face\":\"fill\"") != nullptr);  // nothing rewritten

  // Double tap changed to anything else: Fill again.
  CHECK(faceConfig(kFill, ""));  // no double tap
  CHECK(recipesActiveDrawsFill());
  CHECK(faceConfig(kFill, "{\"pageId\":\"p1\",\"event\":\"double_click\",\"action\":\"toggle\","
                          "\"target\":{\"rtype\":\"light\",\"rid\":\"la\"}}"));  // the same light
  CHECK(recipesActiveDrawsFill());
  CHECK(faceConfig(kFill, "{\"pageId\":\"p1\",\"event\":\"double_click\",\"action\":\"recall_scene\","
                          "\"targets\":[{\"rtype\":\"scene\",\"rid\":\"s1\",\"name\":\"Read\"}]}"));  // a scene
  CHECK(recipesActiveDrawsFill());
  CHECK(faceConfig(kFill, "{\"pageId\":\"p1\",\"event\":\"double_click\",\"action\":\"toggle\","
                          "\"target\":{\"rtype\":\"grouped_light\",\"rid\":\"gl\"}}"));  // a group
  CHECK(recipesActiveDrawsFill());

  // Classic pages draw classic whatever the recipes.
  CHECK(faceConfig("", kDblB));
  CHECK(!pagesActiveIsFill());
  CHECK(!recipesActiveDrawsFill());
  CHECK(pagesSwipeAxis() == PAGE_SWIPE_VERTICAL);
  CHECK(faceConfig("", ""));
  CHECK(!recipesActiveDrawsFill());
}

// The pages schema marker: missing on NVS from older firmware (setup then fetches the whole
// config once), written after a config is applied, kept by later saves, gone after HUECLR.
static void testPagesSchema() {
  Preferences::store()["pages"].clear();
  pagesLoad();
  CHECK(pagesSchemaOld());
  pagesSaveSchema();
  CHECK(!pagesSchemaOld());
  CHECK(Preferences::store()["pages"].count("fv") == 1);
  pagesLoad();
  CHECK(!pagesSchemaOld());
  CHECK(pagesSave());
  pagesLoad();
  CHECK(!pagesSchemaOld());  // a normal save keeps it
  pagesForgetSaved();
  CHECK(pagesSchemaOld());
  pagesLoad();
  CHECK(pagesSchemaOld());
}

// ---------------------------------------------------------------------------
// pages.h: the back wave's colour on a Fill page (TIN-1964)

// The colour before TIN-1964, written out: the accent mixed into the front colour, then the background.
static uint16_t oldWaveBackCol(const PageTheme *t, uint16_t front) {
  return colorMix565(colorMix565(t->accent, front, 40), t->bg, 55);
}

// A step per RGB565 channel between two colours (the largest of the three).
static int channelStep(uint16_t a, uint16_t b) {
  const int dr = abs(((a >> 11) & 0x1F) - ((b >> 11) & 0x1F));
  const int dg = abs(((a >> 5) & 0x3F) - ((b >> 5) & 0x3F));
  const int db = abs((a & 0x1F) - (b & 0x1F));
  return dr > dg ? (dr > db ? dr : db) : (dg > db ? dg : db);
}

static void testWaveBackCol() {
  struct Want {
    const char *id;
    uint32_t moving;  // the approved colour (sRGB) when the front wave is the theme's fillOn
    bool light;
  };
  static const Want kWant[] = {
      {"ember", 0x6c3506, false},    {"night", 0x7b4e0c, false},   {"coal", 0x3d200f, false},
      {"graphite", 0x493f2f, false}, {"ink", 0x0d3435, false},     {"ocean", 0x09344b, false},
      {"nord", 0x41495a, false},     {"plum", 0x492334, false},    {"violet", 0x35264f, false},
      {"dracula", 0x43325a, false},  {"matrix", 0x044d16, false}, {"forest", 0x293514, false},
      {"copper", 0x5e2e18, false},   {"snow", 0xb2c8f1, true},     {"paper", 0xe8d2ba, true},
      {"sand", 0xe4c6ac, true},      {"linen", 0xd7d3ba, true},    {"meadow", 0xc2d8b8, true},
      {"sky", 0xbad6ec, true},       {"porcelain", 0xecced2, true},
  };
  const size_t n = sizeof(kWant) / sizeof(kWant[0]);
  CHECK(n == kPageThemeCount);  // every theme is covered, and the table has no stranger
  for (size_t i = 0; i < n; i++) {
    const PageTheme *t = themeFind(kWant[i].id);
    CHECK(t != nullptr);
    if (!t) {
      continue;
    }
    CHECK(pageThemeIsLight(t) == kWant[i].light);
    const uint16_t got = pageWaveBackCol(t, t->fillOn);
    const int step = channelStep(got, hx(kWant[i].moving));
    if (step > 1) {
      fprintf(stderr, "%s: back wave %04x, approved %04x (step %d)\n", kWant[i].id, got,
              hx(kWant[i].moving), step);
    }
    CHECK(step <= 1);
    // The muted blank state (nothing remembered) follows the same rule, from its own front colour.
    const uint16_t muted = colorMix565(t->mute, t->fillOff, 45);
    const bool keeps = strcmp(kWant[i].id, "snow") == 0 || strcmp(kWant[i].id, "matrix") == 0;
    CHECK(pageWaveBackCol(t, muted) ==
          (keeps ? oldWaveBackCol(t, muted)
                 : colorMix565(muted, t->bg, kWant[i].light ? 50 : 62)));
    if (keeps) {
      // Snow and Matrix are exactly what they were.
      CHECK(got == oldWaveBackCol(t, t->fillOn));
    }
  }
}

// ---------------------------------------------------------------------------
// A page with two lights: left, right and a double tap for both (console issue #120)

#define LIGHT(rid) "{\"rtype\":\"light\",\"rid\":\"" rid "\"}"
#define SIDE(page, ev, rid) \
  "{\"pageId\":\"" page "\",\"event\":\"" ev "\",\"action\":\"toggle\",\"target\":" LIGHT(rid) "}"
#define DOUBLE(page, action, targets) \
  "{\"pageId\":\"" page "\",\"event\":\"double_click\",\"action\":\"" action "\",\"targets\":" targets "}"
#define BOTH "[" LIGHT("light-a") "," LIGHT("light-b") "]"

// Parses the recipes of one Fill page p1. The number that were accepted.
static uint8_t sidesParse(const std::string &recipes) {
  uint32_t rev = 0;
  gPageCount = 0;
  gPageIndex = 0;
  const std::string body = "{\"rev\":14,\"pages\":[{\"id\":\"p1\",\"face\":\"fill\",\"dim\":{\"mode\":\"lights\","
                           "\"rids\":[\"light-a\",\"light-b\"]}}],\"recipes\":[" + recipes + "]}";
  CHECK(recipesParseConfig(body.c_str(), &rev));
  return gRecipeCount;
}

static const std::string kSides = SIDE("p1", "left", "light-a") "," SIDE("p1", "right", "light-b");

static void testSidesParse() {
  CHECK(sidesParse(kSides + "," DOUBLE("p1", "off", BOTH)) == 3);
  const HueRecipe *l = nullptr;
  const HueRecipe *r = nullptr;
  CHECK(recipesSides("p1", &l, &r));
  CHECK_STR(l->rid, "light-a");
  CHECK_STR(r->rid, "light-b");
  const HueRecipe *d = recipesDouble("p1");
  CHECK(d != nullptr);
  CHECK_STR(d->action, "off");
  CHECK_STR(d->rid, "light-a");
  CHECK_STR(d->rid2, "light-b");
  // Two lights to draw, whatever the double tap is: a wave each on Fill (this page), a half each on
  // Classic.
  CHECK(recipesTwoChildLights("p1", &l, &r));
  CHECK_STR(l->rid, "light-a");
  CHECK_STR(r->rid, "light-b");
  CHECK(recipesActiveDrawsFill());

  // Stored and loaded the same.
  const String before = recipesToJson();
  gRecipeRev = 14;
  CHECK(recipesSaveConfig());
  gRecipeCount = 0;
  recipesLoad();
  CHECK(gRecipeCount == 3);
  CHECK_STR(recipesToJson().c_str(), before.c_str());
  CHECK(recipesSides("p1", nullptr, nullptr));
  CHECK(recipesDouble("p1") != nullptr);

  // The order of the two targets has no meaning.
  CHECK(sidesParse(kSides + "," DOUBLE("p1", "toggle", "[" LIGHT("light-b") "," LIGHT("light-a") "]")) == 3);
  CHECK(recipesDouble("p1") != nullptr);
  // No double tap: a side tap does not wait.
  CHECK(sidesParse(kSides) == 2);
  CHECK(recipesDouble("p1") == nullptr);
  // Scenes on the double tap.
  CHECK(sidesParse(kSides + "," DOUBLE("p1", "recall_scene", "[{\"rtype\":\"scene\",\"rid\":\"s1\",\"name\":\"Relax\"}]")) == 3);
  CHECK(recipesDouble("p1") != nullptr);
  CHECK(recipesFindScene("p1") == recipesDouble("p1"));
  CHECK(recipesTwoChildLights("p1", nullptr, nullptr));
}

static void testSidesMalformed() {
  static const char *kBad[] = {
      "[]",
      "[" LIGHT("light-a") "]",
      "[" LIGHT("light-a") "," LIGHT("light-a") "]",
      "[" LIGHT("light-a") "," LIGHT("light-b") "," LIGHT("light-c") "]",
      "[" LIGHT("light-a") ",{\"rtype\":\"light\"}]",
      "[" LIGHT("light-a") "," LIGHT("") "]",
      "[" LIGHT("light-a") ",{\"rtype\":\"grouped_light\",\"rid\":\"light-b\"}]",
      "[" LIGHT("light-a") ",{\"rid\":\"light-b\"}]",
      "null",
      "\"light-a\"",
  };
  for (const char *t : kBad) {
    CHECK(sidesParse(kSides + ",{\"pageId\":\"p1\",\"event\":\"double_click\",\"action\":\"on\",\"targets\":" + t + "}") == 2);
    CHECK(recipesSides("p1", nullptr, nullptr));  // the sides still work
    CHECK(recipesDouble("p1") == nullptr);
  }
  // Two lights that are not the page's two: stored, never run.
  CHECK(sidesParse(kSides + "," DOUBLE("p1", "on", "[" LIGHT("light-a") "," LIGHT("light-c") "]")) == 3);
  CHECK(recipesDouble("p1") == nullptr);
  // One target on a page with sides is not a double tap for both.
  CHECK(sidesParse(kSides + "," SIDE("p1", "double_click", "light-a")) == 3);
  CHECK(recipesDouble("p1") == nullptr);

  // A side is a toggle of one light.
  CHECK(sidesParse("{\"pageId\":\"p1\",\"event\":\"left\",\"action\":\"on\",\"target\":" LIGHT("light-a") "}") == 0);
  CHECK(sidesParse("{\"pageId\":\"p1\",\"event\":\"left\",\"action\":\"toggle\",\"target\":{\"rtype\":\"grouped_light\",\"rid\":\"g\"}}") == 0);
  CHECK(sidesParse("{\"pageId\":\"p1\",\"event\":\"left\",\"action\":\"toggle\",\"targets\":" BOTH "}") == 0);
  // Not a page with sides: one side alone, the same light twice, or a side next to short.
  CHECK(sidesParse(SIDE("p1", "left", "light-a")) == 1);
  CHECK(!recipesSides("p1", nullptr, nullptr));
  CHECK(sidesParse(SIDE("p1", "left", "light-a") "," SIDE("p1", "right", "light-a")) == 2);
  CHECK(!recipesSides("p1", nullptr, nullptr));
  CHECK(sidesParse(kSides + "," SIDE("p1", "short", "light-c")) == 3);
  CHECK(!recipesSides("p1", nullptr, nullptr));
}

// The pair of firmware below 0.17.0: an older console, or the time between an update and its first poll.
static void testOldPair() {
  CHECK(sidesParse(SIDE("p1", "short", "light-a") "," SIDE("p1", "double_click", "light-b")) == 2);
  gRecipeRev = 12;
  const String before = recipesToJson();
  CHECK(recipesSaveConfig());
  gRecipeCount = 0;
  recipesLoad();
  CHECK_STR(recipesToJson().c_str(), before.c_str());
  CHECK(!recipesSides("p1", nullptr, nullptr));
  const HueRecipe *tap = nullptr;
  const HueRecipe *dbl = nullptr;
  CHECK(recipesTwoChildLights("p1", &tap, &dbl));
  CHECK_STR(tap->rid, "light-a");
  CHECK_STR(dbl->rid, "light-b");
  CHECK(recipesDouble("p1") == dbl);  // the second light's own tap
  CHECK(!recipesActiveDrawsFill());
  // short with a double tap on two lights is neither shape: the page draws and taps as one target.
  CHECK(sidesParse(SIDE("p1", "short", "light-c") "," DOUBLE("p1", "off", BOTH)) == 2);
  CHECK(!recipesTwoChildLights("p1", nullptr, nullptr));
  CHECK(recipesDouble("p1") == nullptr);
}

// Fills gRecipes for the pages testNvsLongestNames left in gPages: bit i of `sided` makes page i one
// with sides and scenes on the double tap, else it has scenes on the tap and the double tap.
static void fillLargest(unsigned sided) {
  static const char *kRid = "0123abcd-4567-89ef-0123-456789abcdef";
  gRecipeCount = 0;
  for (uint8_t i = 0; i < kMaxPages; i++) {
    static const char *kSided[] = {"left", "right", "double_click"};
    static const char *kPlain[] = {"short", "double_click"};
    const bool s = (sided >> i) & 1;
    for (uint8_t e = 0; e < (s ? 3 : 2); e++) {
      HueRecipe &r = gRecipes[gRecipeCount++];
      memset(&r, 0, sizeof(r));
      recipeCopyField(r.pageId, sizeof(r.pageId), gPages[i].id);
      recipeCopyField(r.event, sizeof(r.event), s ? kSided[e] : kPlain[e]);
      if (s && e < 2) {
        recipeCopyField(r.action, sizeof(r.action), "toggle");
        recipeCopyField(r.rtype, sizeof(r.rtype), "light");
        recipeCopyField(r.rid, sizeof(r.rid), gPages[i].dimLights[e]);
        continue;
      }
      recipeCopyField(r.action, sizeof(r.action), "recall_scene");
      recipeCopyField(r.rtype, sizeof(r.rtype), "scene");
      recipeCopyField(r.rid, sizeof(r.rid), kRid);
      r.sceneCount = kMaxScenes;
      for (uint8_t n = 0; n < kMaxScenes; n++) {
        recipeCopyField(r.scenes[n].rid, sizeof(r.scenes[0].rid), kRid);
        circleFoldClip(r.scenes[n].name, sizeof(r.scenes[0].name), "üüüüüüüüüüüüüüüüüüüüüüüü", kSceneNameMax);
      }
    }
  }
}

static size_t recipeBytes() {
  size_t n = 0;
  for (const auto &kv : Preferences::store()["recipes"]) {
    CHECK(kv.second.size() < 4000);  // the NVS limit of one string
    n += kv.second.size();
  }
  return n;
}

// Six full pages with sides, and every mix with pages of one target, fit the recipe keys.
static void testNvsEighteen() {
  testNvsLongestNames();  // six pages with the longest names
  for (unsigned sided = 0; sided < 64; sided++) {
    fillLargest(sided);
    const uint8_t count = gRecipeCount;
    const String before = recipesToJson();
    CHECK(recipesSave());
    recipeBytes();
    gRecipeCount = 0;
    recipesLoad();
    CHECK(gRecipeCount == count);
    CHECK_STR(recipesToJson().c_str(), before.c_str());
  }
  CHECK(gRecipeCount == 18);
  CHECK(kMaxRecipes >= 18);
  for (uint8_t i = 0; i < kMaxPages; i++) {
    CHECK(recipesSides(gPages[i].id, nullptr, nullptr));
    CHECK(recipesDouble(gPages[i].id) && recipesDouble(gPages[i].id)->sceneCount == kMaxScenes);
  }
  printf("  NVS, six pages with sides and 8 scenes, longest names: recipes %u bytes, pages %u bytes\n",
         static_cast<unsigned>(recipeBytes()), static_cast<unsigned>(pagesToJson().length()));
}

// NVS without room for the old and the new config at once: the old one goes first.
static void testNvsNoRoomForBoth() {
  testNvsLongestNames();
  fillLargest(63);
  gRecipeRev = 20;
  CHECK(recipesSaveConfig());
  size_t used = 0;
  for (const auto &ns : Preferences::store()) {
    for (const auto &kv : ns.second) {
      used += kv.second.size();
    }
  }
  Preferences::roomFor(used + 200);
  recipeCopyField(gRecipes[0].rid, sizeof(gRecipes[0].rid), "changed");
  const String want = recipesToJson();
  gRecipeRev = 21;
  CHECK(!recipesSaveData());  // the plain write cannot
  CHECK(recipesSaveConfig());
  gRecipeCount = 0;
  gPageCount = 0;
  recipesLoad();
  pagesLoad();
  CHECK(gRecipeRev == 21);
  CHECK(gPageCount == kMaxPages);
  CHECK_STR(recipesToJson().c_str(), want.c_str());

  // Cut anywhere in it: never the new rev, and a config that is not whole has no rev at all once
  // the old one is gone.
  for (long cut = 0; cut < 40; cut++) {
    Preferences::roomFor(0);
    Preferences::powerCutAfter(-1);
    gRecipeRev = 21;
    CHECK(recipesSaveConfig());
    Preferences::roomFor(used + 200);
    gRecipeRev = 22;
    Preferences::powerCutAfter(cut);
    const bool ok = recipesSaveConfig();
    Preferences::powerCutAfter(-1);
    gRecipeCount = 0;
    recipesLoad();
    CHECK(ok == (gRecipeRev == 22));
    if (!ok && gRecipeRev != 0) {
      CHECK(gRecipeRev == 21);
      CHECK(Preferences::store()["recipes"].count("json") == 1);
      CHECK(Preferences::store()["pages"].count("json") == 1);
    }
    gRecipeCount = 0;
    fillLargest(63);
    recipeCopyField(gRecipes[0].rid, sizeof(gRecipes[0].rid), "changed");
  }
  Preferences::roomFor(0);
}

int main() {
  testGetString();
  testObjectString();
  testGetInt();
  testHueState();
  testFindRidByRtype();
  testCircleFold();
  testCircleFoldClip();
  testCircleToCp437();
  testAppendEscaped();
  testEachArray();
  testEachTopLevel();
  testSinkBasic();
  testSinkCutBody();
  testSinkOversizedObjectDropped();
  testSinkSkipsSceneActions();
  testSinkKeepsOtherActions();
  testConfigPoll();
  testConfigPollKeepsActivePage();
  testConfigPollRejects();
  testReadAfterTargetsChange();
  testNvsRoundTrip();
  testNvsLongestNames();
  testPageFace();
  testFaceDrawn();
  testPagesSchema();
  testWaveBackCol();
  testSidesParse();
  testSidesMalformed();
  testOldPair();
  testNvsEighteen();
  testNvsNoRoomForBoth();
  if (gFailures) {
    fprintf(stderr, "%d of %d checks failed\n", gFailures, gChecks);
    return 1;
  }
  printf("host tests: %d checks passed\n", gChecks);
  return 0;
}
