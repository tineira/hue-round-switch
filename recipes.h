#pragma once

#include <Preferences.h>
#include <atomic>
#include <string.h>
#include "json_util.h"
#include "pages.h"

// Recipes in NVS (a different key from pages). The finger only reads this, never Vercel.

static const uint8_t kMaxRecipes = 18;  // 6 pages x 3 (left, right, double tap)
static const uint8_t kMaxScenes = 8;
static const size_t kNvsStrMax = 3900;

struct RecipeScene {
  char rid[40];
  char name[49];  // UTF-8, up to 24 characters (circle set: 2 bytes each)
};

struct HueRecipe {
  char pageId[16];
  char event[16];
  char action[16];
  char rtype[16];
  char rid[40];
  char rid2[40];  // double tap on both lights of a page with sides: the second light
  uint8_t sceneCount;
  RecipeScene scenes[kMaxScenes];
};

inline HueRecipe gRecipes[kMaxRecipes];
inline uint8_t gRecipeCount = 0;
inline uint32_t gRecipeRev = 0;
inline String gRecipeBridgeId;
inline bool gNeedConsoleSync = false;
// Console 401, sticky in RAM (console task writes, loop reads). Not stored in NVS.
// It does not stop local control: recipes in NVS keep running on the LAN.
inline std::atomic<bool> gConsoleAuthRejected{false};
inline bool gRecipesBidReset = false;

// A tap on one side of a page with two lights (issue #120).
inline bool recipeEventIsSide(const char *e) {
  return e && (strcmp(e, "left") == 0 || strcmp(e, "right") == 0);
}

inline bool recipeEventOk(const char *e) {
  return e && (strcmp(e, "short") == 0 || strcmp(e, "double_click") == 0 || recipeEventIsSide(e));
}

inline bool recipeActionOk(const char *a) {
  return a && (strcmp(a, "on") == 0 || strcmp(a, "off") == 0 || strcmp(a, "recall_scene") == 0 ||
               strcmp(a, "toggle") == 0);
}

inline bool recipeRtypeOk(const char *r) {
  return r && (strcmp(r, "light") == 0 || strcmp(r, "grouped_light") == 0 || strcmp(r, "scene") == 0);
}

inline void recipeCopyField(char *dst, size_t n, const char *src) {
  if (!dst || n == 0) {
    return;
  }
  if (!src) {
    dst[0] = 0;
    return;
  }
  strncpy(dst, src, n - 1);
  dst[n - 1] = 0;
}

inline void recipeAppendOneJson(String &s, const HueRecipe &r) {
  s += "{\"pageId\":";
  jsonAppendEscaped(s, r.pageId);
  s += ",\"event\":";
  jsonAppendEscaped(s, r.event);
  s += ",\"action\":";
  jsonAppendEscaped(s, r.action);
  if (strcmp(r.action, "recall_scene") == 0 && r.sceneCount > 0) {
    s += ",\"targets\":[";
    for (uint8_t t = 0; t < r.sceneCount; t++) {
      if (t) {
        s += ',';
      }
      s += "{\"rtype\":\"scene\",\"rid\":";
      jsonAppendEscaped(s, r.scenes[t].rid);
      s += ",\"name\":";
      jsonAppendEscaped(s, r.scenes[t].name);
      s += '}';
    }
    s += ']';
  } else if (r.rid2[0]) {
    s += ",\"targets\":[{\"rtype\":\"light\",\"rid\":";
    jsonAppendEscaped(s, r.rid);
    s += "},{\"rtype\":\"light\",\"rid\":";
    jsonAppendEscaped(s, r.rid2);
    s += "}]";
  } else {
    s += ",\"target\":{\"rtype\":";
    jsonAppendEscaped(s, r.rtype);
    s += ",\"rid\":";
    jsonAppendEscaped(s, r.rid);
    s += '}';
  }
  s += '}';
}

inline String recipesToJsonRange(uint8_t from, uint8_t to) {
  String s = "[";
  bool first = true;
  for (uint8_t i = from; i < to && i < gRecipeCount; i++) {
    if (!first) {
      s += ',';
    }
    first = false;
    recipeAppendOneJson(s, gRecipes[i]);
  }
  s += "]";
  return s;
}

inline String recipesToJson() { return recipesToJsonRange(0, gRecipeCount); }

inline void recipeParseSceneTarget(const char *obj, void *ctx) {
  HueRecipe *r = static_cast<HueRecipe *>(ctx);
  if (!r || r->sceneCount >= kMaxScenes) {
    return;
  }
  char rtype[16];
  char rid[40];
  char name[128];
  rtype[0] = 0;
  rid[0] = 0;
  name[0] = 0;
  jsonGetString(obj, "rtype", rtype, sizeof(rtype));
  jsonGetString(obj, "rid", rid, sizeof(rid));
  jsonGetString(obj, "name", name, sizeof(name));
  if (!rid[0]) {
    return;
  }
  if (rtype[0] && strcmp(rtype, "scene") != 0) {
    return;
  }
  RecipeScene &sc = r->scenes[r->sceneCount];
  memset(&sc, 0, sizeof(sc));
  recipeCopyField(sc.rid, sizeof(sc.rid), rid);
  circleFoldClip(sc.name, sizeof(sc.name), name, kSceneNameMax);
  r->sceneCount++;
}

// The two lights of a double tap on a page with sides: exactly two different `light` targets.
struct RecipeTwoLights {
  uint8_t n;
  bool bad;
  char rid[2][40];
};

inline void recipeParseLightTarget(const char *obj, void *ctx) {
  RecipeTwoLights *t = static_cast<RecipeTwoLights *>(ctx);
  char rtype[16];
  char rid[40];
  if (t->n >= 2 || !jsonGetString(obj, "rtype", rtype, sizeof(rtype)) || strcmp(rtype, "light") != 0 ||
      !jsonGetString(obj, "rid", rid, sizeof(rid)) || !rid[0]) {
    t->bad = true;
    return;
  }
  recipeCopyField(t->rid[t->n], sizeof(t->rid[0]), rid);
  t->n++;
}

inline bool recipeFromObject(const char *obj, HueRecipe *out) {
  if (!obj || !out) {
    return false;
  }
  char pageId[16];
  char event[16];
  char action[16];
  if (!jsonGetString(obj, "pageId", pageId, sizeof(pageId)) || !pageId[0]) {
    return false;
  }
  if (!jsonGetString(obj, "event", event, sizeof(event)) || !recipeEventOk(event)) {
    return false;
  }
  if (!jsonGetString(obj, "action", action, sizeof(action)) || !recipeActionOk(action)) {
    return false;
  }
  memset(out, 0, sizeof(*out));
  recipeCopyField(out->pageId, sizeof(out->pageId), pageId);
  recipeCopyField(out->event, sizeof(out->event), event);
  recipeCopyField(out->action, sizeof(out->action), action);

  if (strcmp(action, "recall_scene") == 0) {
    jsonEachArrayObject(obj, "targets", recipeParseSceneTarget, out);
    if (out->sceneCount < 1) {
      return false;
    }
    recipeCopyField(out->rtype, sizeof(out->rtype), "scene");
    recipeCopyField(out->rid, sizeof(out->rid), out->scenes[0].rid);
    return true;
  }

  if (strcmp(event, "double_click") == 0 && jsonHasKey(obj, "targets") && !jsonHasKey(obj, "target")) {
    RecipeTwoLights two{};
    jsonEachArrayObject(obj, "targets", recipeParseLightTarget, &two);
    if (two.bad || two.n != 2 || strcmp(two.rid[0], two.rid[1]) == 0) {
      return false;
    }
    recipeCopyField(out->rtype, sizeof(out->rtype), "light");
    recipeCopyField(out->rid, sizeof(out->rid), two.rid[0]);
    recipeCopyField(out->rid2, sizeof(out->rid2), two.rid[1]);
    return true;
  }

  char rtype[16];
  char rid[40];
  if (!jsonGetObjectString(obj, "target", "rtype", rtype, sizeof(rtype)) || !recipeRtypeOk(rtype)) {
    return false;
  }
  if (!jsonGetObjectString(obj, "target", "rid", rid, sizeof(rid)) || !rid[0]) {
    return false;
  }
  if (strcmp(rtype, "scene") == 0) {
    return false;
  }
  // A side is always a toggle of one light.
  if (recipeEventIsSide(event) && (strcmp(rtype, "light") != 0 || strcmp(action, "toggle") != 0)) {
    return false;
  }
  recipeCopyField(out->rtype, sizeof(out->rtype), rtype);
  recipeCopyField(out->rid, sizeof(out->rid), rid);
  return true;
}

inline void recipesParseOne(const char *obj, void *ctx) {
  uint8_t *n = static_cast<uint8_t *>(ctx);
  if (!n || *n >= kMaxRecipes) {
    return;
  }
  HueRecipe rec;
  if (!recipeFromObject(obj, &rec)) {
    return;
  }
  gRecipes[*n] = rec;
  (*n)++;
}

inline bool recipesParseArray(const char *json, uint8_t *countOut) {
  uint8_t n = countOut ? *countOut : 0;
  if (!json) {
    if (countOut) {
      *countOut = n;
    }
    return false;
  }
  if (!strchr(json, '[')) {
    return false;
  }
  jsonEachArrayObject(json, "recipes", recipesParseOne, &n);
  jsonEachTopLevelObject(json, recipesParseOne, &n);
  if (countOut) {
    *countOut = n;
  }
  return true;
}

static const char *kRecipeJsonKeys[] = {"json", "j1", "j2", "j3"};
static const uint8_t kRecipeJsonParts = 4;

// false if any chunk was not stored whole.
inline bool recipesSaveJson(Preferences &prefs) {
  bool ok = true;
  uint8_t idx = 0;
  for (uint8_t part = 0; part < kRecipeJsonParts; part++) {
    if (idx >= gRecipeCount) {
      prefs.putString(kRecipeJsonKeys[part], "");
      continue;
    }
    uint8_t take = 0;
    String chunk = "[]";
    while (idx + take < gRecipeCount) {
      const String next = recipesToJsonRange(idx, static_cast<uint8_t>(idx + take + 1));
      if (take > 0 && next.length() >= kNvsStrMax) {
        break;
      }
      chunk = next;
      take++;
      if (chunk.length() >= kNvsStrMax) {
        break;
      }
    }
    ok = prefs.putString(kRecipeJsonKeys[part], chunk) == chunk.length() && ok;
    idx = static_cast<uint8_t>(idx + take);
  }
  return ok && idx >= gRecipeCount;
}

// The recipes and their bridge id, without the rev. false if NVS did not take them.
inline bool recipesSaveData() {
  Preferences prefs;
  if (!prefs.begin("recipes", false)) {
    return false;
  }
  bool ok = prefs.putString("bid", gRecipeBridgeId) == gRecipeBridgeId.length();
  ok = recipesSaveJson(prefs) && ok;
  prefs.end();
  return ok;
}

// The rev goes last, only once everything it describes is stored: a failed write or a reset
// in between leaves the old rev, so the console sends the config again instead of answering
// "up to date" to recipes or pages we never stored.
inline bool recipesSaveRev() {
  Preferences prefs;
  if (!prefs.begin("recipes", false)) {
    return false;
  }
  const bool ok = prefs.putUInt("rev", gRecipeRev) > 0;
  prefs.end();
  return ok;
}

inline bool recipesSave() {
  return recipesSaveData() && recipesSaveRev();
}

// A new config: recipes and pages first, the rev only after both (recipesSaveRev).
// NVS writes a new value before it frees the old one, so a big config can need twice its own room
// (the partition is 20 KB). If the write fails, the old recipes and pages go first and it is
// written again. Their rev goes before them: after a power cut in between, the switch has no pages
// until the next poll, and that poll brings the whole config.
// False: the config works from RAM with its new rev, so the console takes it as applied and does not
// send it again. NVS has the old rev or none, so the first poll after the next boot brings it back.
inline bool recipesSaveConfig() {
  bool ok = recipesSaveData() && pagesSave();
  if (!ok) {
    LOGLN("NVS: no room beside the old config, replacing it");
    Preferences prefs;
    if (prefs.begin("recipes", false)) {
      prefs.remove("rev");
      for (uint8_t part = 0; part < kRecipeJsonParts; part++) {
        prefs.remove(kRecipeJsonKeys[part]);
      }
      prefs.end();
    }
    pagesDropSaved();
    ok = recipesSaveData() && pagesSave();
  }
  return ok && recipesSaveRev();
}

inline void recipesClear() {
  gRecipeCount = 0;
  gRecipeRev = 0;
  recipesSave();
}

inline void recipesForgetSaved() {
  Preferences prefs;
  if (prefs.begin("recipes", false)) {
    prefs.clear();
    prefs.end();
  }
  gRecipeCount = 0;
  gRecipeRev = 0;
  gRecipeBridgeId = "";
  gRecipesBidReset = false;
  gNeedConsoleSync = false;
}

inline void recipesLoad() {
  Preferences prefs;
  prefs.begin("recipes", true);
  gRecipeRev = prefs.getUInt("rev", 0);
  gRecipeBridgeId = prefs.getString("bid", "");
  gRecipeCount = 0;
  for (uint8_t part = 0; part < kRecipeJsonParts; part++) {
    const String json = prefs.getString(kRecipeJsonKeys[part], part == 0 ? "[]" : "");
    if (!json.length() || json == "[]") {
      continue;
    }
    uint8_t n = gRecipeCount;
    recipesParseArray(json.c_str(), &n);
    gRecipeCount = n;
  }
  prefs.end();
  LOG("NVS recipes rev=%u count=%u\n", gRecipeRev, gRecipeCount);
}

inline void recipesBindBridge(const String &bid) {
  if (!bid.length()) {
    return;
  }
  const bool mismatch = (gRecipeBridgeId.length() && !gRecipeBridgeId.equalsIgnoreCase(bid)) ||
                        (!gRecipeBridgeId.length() && (gRecipeCount > 0 || gRecipeRev > 0));
  if (mismatch) {
    LOGLN("Bridge id changed — dropping recipes");
    gRecipeBridgeId = bid;
    recipesClear();
    gRecipesBidReset = true;
    return;
  }
  if (gRecipeBridgeId != bid) {
    gRecipeBridgeId = bid;
    recipesSave();
  }
}

inline const HueRecipe *recipesFind(const char *pageId, const char *event) {
  if (!pageId || !event) {
    return nullptr;
  }
  for (uint8_t i = 0; i < gRecipeCount; i++) {
    if (strcmp(gRecipes[i].pageId, pageId) == 0 && strcmp(gRecipes[i].event, event) == 0) {
      return &gRecipes[i];
    }
  }
  return nullptr;
}

inline bool recipeIsChildLight(const HueRecipe *r) {
  return r && r->rid[0] && strcmp(r->rtype, "light") == 0 &&
         (strcmp(r->action, "toggle") == 0 || strcmp(r->action, "on") == 0 ||
          strcmp(r->action, "off") == 0);
}

// A page with sides (issue #120): `left` and `right` on two different lights, and no `short`.
// Anything else is not one: one side alone, or a side next to `short`, does nothing.
inline bool recipesSides(const char *pageId, const HueRecipe **left, const HueRecipe **right) {
  const HueRecipe *l = recipesFind(pageId, "left");
  const HueRecipe *r = recipesFind(pageId, "right");
  if (!recipeIsChildLight(l) || !recipeIsChildLight(r) || strcmp(l->rid, r->rid) == 0 ||
      recipesFind(pageId, "short")) {
    return false;
  }
  if (left) {
    *left = l;
  }
  if (right) {
    *right = r;
  }
  return true;
}

// The double tap the page can run, or nullptr (then a tap does not wait for a second one). With
// sides: scenes, or on / off / toggle of exactly the page's two lights. Without: one target.
inline const HueRecipe *recipesDouble(const char *pageId) {
  const HueRecipe *d = recipesFind(pageId, "double_click");
  if (!d) {
    return nullptr;
  }
  const HueRecipe *l = nullptr;
  const HueRecipe *r = nullptr;
  if (!recipesSides(pageId, &l, &r)) {
    return d->rid2[0] ? nullptr : d;
  }
  if (strcmp(d->action, "recall_scene") == 0) {
    return d;
  }
  const bool both = (strcmp(d->rid, l->rid) == 0 && strcmp(d->rid2, r->rid) == 0) ||
                    (strcmp(d->rid, r->rid) == 0 && strcmp(d->rid2, l->rid) == 0);
  return both ? d : nullptr;
}

// The page's two child lights: split disc or two waves, state per rid. tap is drawn on the left and dbl on the
// right: the sides of a page with sides, or the tap and the double tap of the old pair (a console
// or a stored config from before 0.17.0).
inline bool recipesTwoChildLights(const char *pageId, const HueRecipe **tap, const HueRecipe **dbl) {
  if (recipesSides(pageId, tap, dbl)) {
    return true;
  }
  const HueRecipe *a = recipesFind(pageId, "short");
  const HueRecipe *b = recipesFind(pageId, "double_click");
  if (!recipeIsChildLight(a) || !recipeIsChildLight(b) || b->rid2[0] || strcmp(a->rid, b->rid) == 0) {
    return false;
  }
  if (tap) {
    *tap = a;
  }
  if (dbl) {
    *dbl = b;
  }
  return true;
}

// The face the active page DRAWS (console round-pages rule 24): a Fill page with sides draws Fill,
// with a wave per light (sea.h). One with the old pair (short and double_click on two lights) draws
// the classic split face while its recipes say so, and Fill again once they change. Drawing and
// gestures follow this (uiFillFace). The STORED face (pagesActiveIsFill, pagesAnyFill, hence the swipe
// axis) stays what the console sent.
inline bool recipesActiveDrawsFill() {
  return pagesActiveIsFill() && (recipesSides(pagesActiveId(), nullptr, nullptr) ||
                                 !recipesTwoChildLights(pagesActiveId(), nullptr, nullptr));
}

inline const HueRecipe *recipesFindScene(const char *pageId) {
  const HueRecipe *r = recipesFind(pageId, "short");
  if (r && strcmp(r->action, "recall_scene") == 0 && r->sceneCount > 0) {
    return r;
  }
  r = recipesFind(pageId, "double_click");
  if (r && strcmp(r->action, "recall_scene") == 0 && r->sceneCount > 0) {
    return r;
  }
  return nullptr;
}

inline bool recipesParseConfig(const char *body, uint32_t *revOut) {
  if (!body || !revOut) {
    return false;
  }
  if (!jsonHasKey(body, "rev") || !strstr(body, "\"recipes\"") || !strstr(body, "\"pages\"")) {
    return false;
  }
  const int rev = jsonGetInt(body, "rev", -1);
  if (rev < 0) {
    return false;
  }
  char keepId[16];
  keepId[0] = 0;
  if (pagesActive()) {
    recipeCopyField(keepId, sizeof(keepId), pagesActive()->id);
  }
  if (!pagesParseConfig(body)) {
    return false;
  }
  gRecipeCount = 0;
  uint8_t n = 0;
  jsonEachArrayObject(body, "recipes", recipesParseOne, &n);
  gRecipeCount = n;
  if (keepId[0]) {
    bool found = false;
    for (uint8_t i = 0; i < gPageCount; i++) {
      if (strcmp(gPages[i].id, keepId) == 0) {
        gPageIndex = i;
        found = true;
        break;
      }
    }
    if (!found) {
      gPageIndex = 0;
    }
  }
  pagesClampIndex();
  *revOut = static_cast<uint32_t>(rev);
  return true;
}
