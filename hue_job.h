#pragma once

#include <Arduino.h>
#include <WiFi.h>
#include <atomic>
#include "cmd_queue.h"
#include "hue.h"
#include "pm_lock.h"
#include "log.h"
#include "pages.h"
#include "recipes.h"
#include "hue_discover.h"
#include "snapshot.h"
#include "two_lights.h"

// The hueJob task owns the Bridge: the kept-alive connection, the link state machine
// (HueLink) and every Clip v2 request. Nothing else talks to the Bridge.
//
// User commands (recipe / dimmer) wait in a small queue, in order; cmd_queue.h says which newer one
// replaces which waiting one, and what happens when it is full. Background work (refresh) has one
// slot, last-wins. User work runs first and preempts background work between requests. The register
// snapshot is background work too. Results go back to the loop through a queue; the loop owns the
// UI and decides what to paint.
//
// How long a command can wait: for the ones before it. With a Bridge that does not answer, each
// request ends at its timeout (hue.h: 4 s to read a light, 8 s to set it, plus the connection), and
// every waiting command still gets its own try, until it is kCmdMaxAgeMs old: then it fails without
// one. Wi-Fi down or pairing: all fail at once (hueFailUser).

enum HueJobKind : uint8_t {
  HUE_JOB_NONE = 0,
  HUE_JOB_RECIPE,
  HUE_JOB_DIM,
  HUE_JOB_REFRESH,
};

enum HueArmResult : uint8_t { HUE_ARM_NONE = 0, HUE_ARM_OK, HUE_ARM_ERR };

struct HueJob {
  HueJobKind kind;
  uint32_t gen;
  uint32_t postedMs;  // millis() at the gesture (user commands): too old, it is not run (cmdExpired)
  char pageId[16];
  char event[16];
  char action[16];
  char rtype[16];
  char rid[40];      // Recipe target. recall_scene: the scene this tap chose.
  char rid2[40];     // Refresh: the double-tap child light (split fill).
  char prevRid[40];  // recall_scene: the page's scene cursor before this tap.
  uint8_t sceneCount;
  RecipeScene scenes[kMaxScenes];
  bool haveTargetOn;
  bool targetOn;
  bool resolveToggle;  // Toggle with stale or unknown state: GET then PUT here.
  bool scanScenes;     // Refresh: find the active scene (cached rid first).
  char cachedSceneRid[40];
  int dimPct;
  bool dimOff;  // turn the page's dimmer set off instead (the Fill off zone, TIN-1518)
  PageDimMode dimMode;
  char dimGroupRid[40];
  uint8_t dimLightCount;
  char dimLights[kMaxDimLights][40];
  bool dimFaceKnown;  // what the face showed when the drag began: the fallback when the
  bool dimFaceOn;     // group's state cannot be read (TIN-1521)
  // A page with sides (issue #120): one answer per light goes back. The command is for these
  // lights: one for a side tap or a side's level, two for a double tap, the dimmer set for the
  // ring. A refresh has both.
  bool sided;
  uint8_t lightCount;
  char lights[2][40];
};
static_assert(kMaxDimLights == 2 && kCmdLights == 2, "a page has at most two lights");

struct HueJobResult {
  uint32_t gen;
  HueJobKind kind;
  char pageId[16];
  char event[16];
  bool ok;
  bool haveOn;
  bool on;
  bool haveTapOn;
  bool tapOn;
  bool haveDblOn;
  bool dblOn;
  bool haveBri;
  int pct;
  bool haveScene;
  bool sceneHave;
  char sceneName[49];
  char sceneRid[40];
  bool isScene;
  char chosenRid[40];
  char prevRid[40];
  bool sided;  // lightOut[i] tells what lights[i] did, or what the read found; also when ok is false
  uint8_t lightCount;
  char lights[2][40];
  LightOut lightOut[2];
};

// What the loop may paint at the gesture, before the PUT.
struct HueArmInfo {
  bool haveOn;
  bool on;
  bool isScene;
  char sceneRid[40];
  bool resolving;
};

inline portMUX_TYPE gHueJobMux = portMUX_INITIALIZER_UNLOCKED;
// The waiting user commands, under gHueJobMux: the loop puts, the hueJob task takes. Entry `slot`
// of the queue keeps its job in gHueUserJobs[slot].
inline constexpr uint8_t kHueUserMax = 6;
inline CmdQueue<kHueUserMax> gHueUserQ;
inline HueJob gHueUserJobs[kHueUserMax];
inline HueJob gHueBg;
inline bool gHueBgSet = false;
// Bumped by the loop on every user command and page change. A result whose gen is not the
// current one is not painted, except on a page with sides: there each light waits for its own
// newest command (CmdTrack, ui.h).
inline std::atomic<uint32_t> gHueUserGen{1};
inline QueueHandle_t gHueResultQ = nullptr;
// A user command is running in the hueJob task. With one queued, it keeps an update from
// starting (ota.h).
inline std::atomic<bool> gHueUserRunning{false};
inline TaskHandle_t gHueTask = nullptr;

// Link → loop: READY was reached through setup or pairing. The loop binds the bridge id
// (pages / recipes) and syncs the console. Paired = a new key.
inline std::atomic<bool> gHueBindPending{false};
inline std::atomic<bool> gHueBindPaired{false};
// Loop → link: Wi-Fi came up again.
inline std::atomic<uint32_t> gHueWifiEpoch{0};

// Register snapshot, built here for the console task.
inline SemaphoreHandle_t gHueSnapDone = nullptr;
inline std::atomic<uint32_t> gHueSnapReqSeq{0};
inline std::atomic<uint32_t> gHueSnapDoneSeq{0};
inline bool gHueSnapOk = false;
inline String gHueSnapLights;
inline String gHueSnapRooms;
inline String gHueSnapScenes;

inline void hueJobNotify() {
  if (gHueTask) {
    xTaskNotifyGive(gHueTask);
  }
}

inline uint32_t hueJobGen() { return gHueUserGen; }

// ---------------------------------------------------------------- loop side

// Page change: drop what the old page queued; older results stop painting. A command for the
// lights of a page with sides is only replaced by a newer one for them, so it still runs.
inline void hueJobClearPending() {
  portENTER_CRITICAL(&gHueJobMux);
  gHueUserQ.dropPage();
  gHueBgSet = false;
  portEXIT_CRITICAL(&gHueJobMux);
  gHueUserGen++;
}

// The job being filled at a gesture or a refresh: ~1 KB kept off the loop stack. Loop only; each
// hueJobArm... starts it from empty and posts a copy.
inline HueJob gHueArmJob;

// Results in flight stop painting (the page's lights changed under them); commands still run.
inline void hueJobForgetReads() { gHueUserGen++; }

// false: the queue is full. Nothing changed and nothing will be sent; the caller must not paint it.
inline bool hueJobPostUser(HueJob &job, const CmdKey &key) {
  portENTER_CRITICAL(&gHueJobMux);
  const int slot = gHueUserQ.put(key);
  if (slot >= 0) {
    job.gen = ++gHueUserGen;
    job.postedMs = millis();
    gHueUserJobs[slot] = job;
  }
  portEXIT_CRITICAL(&gHueJobMux);
  if (slot < 0) {
    LOGLN("job queue full: command refused");
    return false;
  }
  hueJobNotify();
  return true;
}

inline void hueJobPostBg(HueJob &job) {
  job.gen = gHueUserGen;
  portENTER_CRITICAL(&gHueJobMux);
  gHueBg = job;
  gHueBgSet = true;
  portEXIT_CRITICAL(&gHueJobMux);
  hueJobNotify();
}

// Any task: no user command queued or running.
inline bool hueJobUserIdle() {
  portENTER_CRITICAL(&gHueJobMux);
  const bool queued = gHueUserQ.count() > 0;
  portEXIT_CRITICAL(&gHueJobMux);
  return !queued && !gHueUserRunning;
}

inline bool hueJobTakeResult(HueJobResult *out) {
  if (!gHueResultQ || !out) {
    return false;
  }
  return xQueueReceive(gHueResultQ, out, 0) == pdTRUE;
}

inline bool hueJobPickNextScene(const HueRecipe *r, uint8_t *outIdx) {
  if (!r || r->sceneCount == 0 || !outIdx) {
    return false;
  }
  const char *last = pagesLastSceneRid();
  int cur = -1;
  if (last && last[0]) {
    for (uint8_t i = 0; i < r->sceneCount; i++) {
      if (strcmp(r->scenes[i].rid, last) == 0) {
        cur = static_cast<int>(i);
        break;
      }
    }
  }
  const uint8_t next = (cur >= 0) ? static_cast<uint8_t>((cur + 1) % r->sceneCount) : 0;
  for (uint8_t n = 0; n < r->sceneCount; n++) {
    const uint8_t i = static_cast<uint8_t>((next + n) % r->sceneCount);
    if (r->scenes[i].rid[0]) {
      *outIdx = i;
      return true;
    }
  }
  return false;
}

inline void hueJobFillPage(HueJob *job, const char *pageId) {
  recipeCopyField(job->pageId, sizeof(job->pageId), pageId);
  const Page *p = pagesActive();
  if (!p) {
    return;
  }
  job->dimMode = p->dimMode;
  recipeCopyField(job->dimGroupRid, sizeof(job->dimGroupRid), p->dimGroupRid);
  job->dimLightCount = p->dimLightCount;
  for (uint8_t i = 0; i < kMaxDimLights; i++) {
    recipeCopyField(job->dimLights[i], sizeof(job->dimLights[0]), p->dimLights[i]);
  }
}

// The scene this tap recalls. The page's cursor moves here, at the gesture.
inline bool hueJobAimScene(HueJob *job, const HueRecipe *r, HueArmInfo *info) {
  uint8_t idx = 0;
  if (!hueJobPickNextScene(r, &idx)) {
    return false;
  }
  job->sceneCount = r->sceneCount;
  memcpy(job->scenes, r->scenes, sizeof(job->scenes));
  recipeCopyField(job->prevRid, sizeof(job->prevRid), pagesLastSceneRid());
  recipeCopyField(job->rid, sizeof(job->rid), r->scenes[idx].rid);
  pagesSetLastSceneRid(r->scenes[idx].rid);
  info->haveOn = true;
  info->on = true;
  info->isScene = true;
  recipeCopyField(info->sceneRid, sizeof(info->sceneRid), r->scenes[idx].rid);
  return true;
}

// fresh/curOn: what the loop knows about the target's on state, and whether it is recent
// enough to guess a toggle from. The scene cursor moves here, at the gesture.
inline HueArmResult hueJobArmRecipe(const char *pageId, const char *event, bool fresh, bool curOn,
                                    HueArmInfo *info) {
  HueArmInfo local{};
  if (!info) {
    info = &local;
  }
  *info = HueArmInfo{};
  const HueRecipe *r = recipesFind(pageId, event);
  if (!r) {
    LOG("%s %s: no recipe\n", pageId ? pageId : "?", event ? event : "?");
    return HUE_ARM_NONE;
  }
  if (WiFi.status() != WL_CONNECTED || !hueLinkUsable()) {
    LOG("%s %s skipped: no Bridge link\n", pageId, event);
    return HUE_ARM_ERR;
  }

  HueJob &job = gHueArmJob;
  job = HueJob{};
  job.kind = HUE_JOB_RECIPE;
  hueJobFillPage(&job, pageId);
  recipeCopyField(job.event, sizeof(job.event), event);
  recipeCopyField(job.action, sizeof(job.action), r->action);
  recipeCopyField(job.rtype, sizeof(job.rtype), r->rtype);
  recipeCopyField(job.rid, sizeof(job.rid), r->rid);
  char cursor[40];  // back here if the queue is full
  recipeCopyField(cursor, sizeof(cursor), pagesLastSceneRid());
  const bool split = recipesTwoChildLights(pageId, nullptr, nullptr);

  if (strcmp(r->action, "recall_scene") == 0) {
    if (!hueJobAimScene(&job, r, info)) {
      return HUE_ARM_ERR;
    }
  } else if (strcmp(r->action, "off") == 0) {
    job.haveTargetOn = true;
    job.targetOn = false;
    if (!split) {
      pagesSetLastSceneRid("");
    }
    info->haveOn = true;
    info->on = false;
  } else if (strcmp(r->action, "on") == 0) {
    job.haveTargetOn = true;
    job.targetOn = true;
    info->haveOn = true;
    info->on = true;
  } else if (strcmp(r->action, "toggle") == 0) {
    if (fresh) {
      job.haveTargetOn = true;
      job.targetOn = !curOn;
      info->haveOn = true;
      info->on = !curOn;
      if (!job.targetOn && !split) {
        pagesSetLastSceneRid("");
      }
    } else {
      job.resolveToggle = true;
      info->resolving = true;
    }
  } else {
    return HUE_ARM_ERR;
  }

  if (!hueJobPostUser(job, cmdKeyPage())) {
    if (strcmp(pagesLastSceneRid(), cursor) != 0) {
      pagesSetLastSceneRid(cursor);
    }
    return HUE_ARM_ERR;
  }
  return HUE_ARM_OK;
}

// A tap on a page with sides (issue #120). r: the side's recipe, or the double tap's
// (recipesDouble). lights / now: the lights it acts on and what the loop knows of each; for a scene,
// the page's two. info->haveOn false: a state is missing, the task reads the lights first and the
// face waits for the answer. A side tap never moves the scene cursor.
inline HueArmResult hueJobArmLights(const char *pageId, const HueRecipe *r, const char *const *lights,
                                    const LightNow *now, uint8_t n, HueArmInfo *info) {
  *info = HueArmInfo{};
  if (!r) {
    return HUE_ARM_NONE;
  }
  if (WiFi.status() != WL_CONNECTED || !hueLinkUsable()) {
    LOG("%s %s skipped: no Bridge link\n", pageId, r->event);
    return HUE_ARM_ERR;
  }
  HueJob &job = gHueArmJob;
  job = HueJob{};
  job.kind = HUE_JOB_RECIPE;
  job.sided = true;
  hueJobFillPage(&job, pageId);
  recipeCopyField(job.event, sizeof(job.event), r->event);
  recipeCopyField(job.action, sizeof(job.action), r->action);
  recipeCopyField(job.rtype, sizeof(job.rtype), r->rtype);
  const bool scene = strcmp(r->action, "recall_scene") == 0;
  if (scene) {
    if (!hueJobAimScene(&job, r, info)) {
      return HUE_ARM_ERR;
    }
  } else {
    const LightsAct act = strcmp(r->action, "toggle") == 0 ? LIGHTS_TOGGLE
                          : strcmp(r->action, "on") == 0   ? LIGHTS_ON
                                                           : LIGHTS_OFF;
    const LightsPlan plan = lightsPlan(act, now, n);
    job.resolveToggle = plan.resolve;
    job.haveTargetOn = !plan.resolve;
    job.targetOn = plan.on;
    info->resolving = plan.resolve;
    info->haveOn = !plan.resolve;
    info->on = plan.on;
  }
  CmdKey key = cmdKeyLights(scene ? CMD_SCENE : CMD_ONOFF, job.resolveToggle);
  for (uint8_t i = 0; i < n && i < kCmdLights; i++) {
    cmdKeyAdd(&key, lights[i]);
    recipeCopyField(job.lights[i], sizeof(job.lights[0]), lights[i]);
    job.lightCount++;
  }
  if (!hueJobPostUser(job, key)) {
    if (scene) {
      pagesSetLastSceneRid(job.prevRid);
    }
    return HUE_ARM_ERR;
  }
  return HUE_ARM_OK;
}

// off: a Fill dim released in the off zone (TIN-1518). Only on: false goes to the dimmer set; no
// level, so the light comes back at the level it had.
// Not for a page with sides (hueJobArmLevel).
inline bool hueJobArmDim(const char *pageId, int pct, bool off = false, bool faceKnown = false,
                         bool faceOn = false) {
  if (WiFi.status() != WL_CONNECTED || !hueLinkUsable()) {
    return false;
  }
  HueJob &job = gHueArmJob;
  job = HueJob{};
  job.kind = HUE_JOB_DIM;
  job.dimPct = pct;
  job.dimOff = off;
  job.dimFaceKnown = faceKnown;
  job.dimFaceOn = faceOn;
  if (off) {
    recipeCopyField(job.event, sizeof(job.event), "off");  // for the job log line
  }
  hueJobFillPage(&job, pageId);
  return hueJobPostUser(job, cmdKeyPage());
}

// A level for lights of a page with sides: one (a side's drag) or both (the ring). Nothing is sent to
// a light that is not in the list. off: a drag let go in the off zone, only on: false.
inline bool hueJobArmLevel(const char *pageId, const char *const *lights, uint8_t n, int pct, bool off) {
  if (WiFi.status() != WL_CONNECTED || !hueLinkUsable()) {
    return false;
  }
  HueJob &job = gHueArmJob;
  job = HueJob{};
  job.kind = HUE_JOB_DIM;
  job.sided = true;
  job.dimPct = pct;
  job.dimOff = off;
  recipeCopyField(job.event, sizeof(job.event), off ? "off" : "level");  // for the job log line
  recipeCopyField(job.pageId, sizeof(job.pageId), pageId);
  // For two lights the task reads them first: only the ones that are on take the level.
  CmdKey key = cmdKeyLights(off ? CMD_ONOFF : CMD_LEVEL, !off && n > 1);
  for (uint8_t i = 0; i < n && i < kCmdLights; i++) {
    cmdKeyAdd(&key, lights[i]);
    recipeCopyField(job.lights[i], sizeof(job.lights[0]), lights[i]);
    job.lightCount++;
  }
  return hueJobPostUser(job, key);
}

inline bool hueJobArmRefresh(const char *pageId, bool scanScenes) {
  if (!pageId || !pageId[0] || !hueLinkUsable()) {
    return false;
  }
  HueJob &job = gHueArmJob;
  job = HueJob{};
  job.kind = HUE_JOB_REFRESH;
  job.scanScenes = scanScenes;
  hueJobFillPage(&job, pageId);
  recipeCopyField(job.cachedSceneRid, sizeof(job.cachedSceneRid), pagesLastSceneRid());
  const HueRecipe *sc = recipesFindScene(pageId);
  if (sc) {
    job.sceneCount = sc->sceneCount;
    memcpy(job.scenes, sc->scenes, sizeof(job.scenes));
  }
  const HueRecipe *tap = nullptr;
  const HueRecipe *dbl = nullptr;
  if (recipesTwoChildLights(pageId, &tap, &dbl)) {
    job.sided = recipesSides(pageId, nullptr, nullptr);
    recipeCopyField(job.rtype, sizeof(job.rtype), "light");
    recipeCopyField(job.rid, sizeof(job.rid), tap->rid);
    recipeCopyField(job.rid2, sizeof(job.rid2), dbl->rid);
    if (job.sided) {
      memcpy(job.lights[0], job.rid, sizeof(job.lights[0]));
      memcpy(job.lights[1], job.rid2, sizeof(job.lights[1]));
      job.lightCount = 2;
    }
  } else {
    const HueRecipe *sh = recipesFind(pageId, "short");
    if (sh && sh->rid[0] && (strcmp(sh->rtype, "light") == 0 || strcmp(sh->rtype, "grouped_light") == 0)) {
      recipeCopyField(job.rtype, sizeof(job.rtype), sh->rtype);
      recipeCopyField(job.rid, sizeof(job.rid), sh->rid);
    }
  }
  hueJobPostBg(job);
  return true;
}

// Console task: ask the hueJob task for the register snapshot and wait for it.
inline bool hueJobSnapshot(String *lights, String *rooms, String *scenes, unsigned long timeoutMs) {
  if (!gHueTask || !gHueSnapDone || !lights || !rooms || !scenes) {
    return false;
  }
  xSemaphoreTake(gHueSnapDone, 0);
  const uint32_t seq = ++gHueSnapReqSeq;
  hueJobNotify();
  const unsigned long start = millis();
  while (millis() - start < timeoutMs) {
    if (xSemaphoreTake(gHueSnapDone, pdMS_TO_TICKS(1000)) != pdTRUE) {
      continue;
    }
    if (gHueSnapDoneSeq != seq) {
      continue;
    }
    if (!gHueSnapOk) {
      return false;
    }
    *lights = gHueSnapLights;
    *rooms = gHueSnapRooms;
    *scenes = gHueSnapScenes;
    return true;
  }
  return false;
}

// ---------------------------------------------------------------- hueJob task side

inline void huePostResult(const HueJobResult &r) {
  if (!gHueResultQ) {
    return;
  }
  if (xQueueSend(gHueResultQ, &r, 0) != pdTRUE) {
    HueJobResult drop;
    xQueueReceive(gHueResultQ, &drop, 0);
    xQueueSend(gHueResultQ, &r, 0);
  }
}

// Taken from the queue and marked running in one step, so hueJobUserIdle never sees neither.
// hueServeUser clears the mark once it ran.
inline bool hueTakeUser(HueJob *out) {
  portENTER_CRITICAL(&gHueJobMux);
  const int slot = gHueUserQ.take();
  if (slot >= 0) {
    *out = gHueUserJobs[slot];
    gHueUserRunning = true;
  }
  portEXIT_CRITICAL(&gHueJobMux);
  return slot >= 0;
}

inline bool hueTakeBg(HueJob *out) {
  portENTER_CRITICAL(&gHueJobMux);
  const bool have = gHueBgSet;
  if (have) {
    *out = gHueBg;
    gHueBgSet = false;
  }
  portEXIT_CRITICAL(&gHueJobMux);
  return have;
}

inline int hueJobClampPct(int pct) {
  if (pct < 1) {
    return 1;
  }
  if (pct > 100) {
    return 100;
  }
  return pct;
}

inline LightIo hueLightIo(int code) {
  return code == HTTP_CODE_OK ? LIGHT_OK : (code == HTTP_CODE_NOT_FOUND ? LIGHT_GONE : LIGHT_FAIL);
}

// out: what each light of the job did (a page with sides only).
inline bool hueJobRunDim(const HueJob &job, LightOut *out) {
  if (job.sided) {
    const auto get = [&job](uint8_t i, bool *on) { return hueLightIo(hueGetOnHttp("light", job.lights[i], on)); };
    if (job.dimOff) {
      return lightsRun(
          job.lightCount, false, false, get,
          [&job](uint8_t i, bool on) { return hueLightIo(hueSetOnHttp("light", job.lights[i], on)); }, out);
    }
    const int level = hueJobClampPct(job.dimPct);
    return lightsLevelRun(
        job.lightCount, level, get,
        [&job, level](uint8_t i, bool turnOn) {
          return hueLightIo(huePutDimming("light", job.lights[i], level, turnOn));
        },
        out);
  }
  if (job.dimOff) {
    // Only on: false, to the group or to every light of the set: no GET, no brightness.
    if (job.dimMode == PAGE_DIM_GROUP && job.dimGroupRid[0]) {
      return hueSetOn("grouped_light", job.dimGroupRid, false);
    }
    if (job.dimMode != PAGE_DIM_LIGHTS || job.dimLightCount == 0) {
      return false;
    }
    bool ok = false;
    for (uint8_t i = 0; i < job.dimLightCount && i < kMaxDimLights; i++) {
      if (job.dimLights[i][0] && hueSetOn("light", job.dimLights[i], false)) {
        ok = true;
      }
    }
    return ok;
  }
  const int pct = hueJobClampPct(job.dimPct);
  if (job.dimMode == PAGE_DIM_GROUP && job.dimGroupRid[0]) {
    // A brightness alone does not turn an off group on: read its state first, as the light
    // set below does. No answer: the face the drag started from decides.
    bool groupOn = false;
    const bool got = hueGetLightState("grouped_light", job.dimGroupRid, &groupOn, nullptr);
    return huePutDimming("grouped_light", job.dimGroupRid, pct,
                         hueDimGroupTurnsOn(got, groupOn, job.dimFaceKnown, job.dimFaceOn)) == HTTP_CODE_OK;
  }
  if (job.dimMode != PAGE_DIM_LIGHTS || job.dimLightCount == 0) {
    return false;
  }
  bool on[kMaxDimLights] = {};
  bool got[kMaxDimLights] = {};
  bool anyOn = false;
  for (uint8_t i = 0; i < job.dimLightCount && i < kMaxDimLights; i++) {
    if (!job.dimLights[i][0]) {
      continue;
    }
    bool lightOn = false;
    if (!hueGetLightState("light", job.dimLights[i], &lightOn, nullptr)) {
      continue;
    }
    got[i] = true;
    on[i] = lightOn;
    anyOn = anyOn || lightOn;
  }
  bool ok = false;
  for (uint8_t i = 0; i < job.dimLightCount && i < kMaxDimLights; i++) {
    if (!job.dimLights[i][0]) {
      continue;
    }
    if (anyOn) {
      if (got[i] && on[i] && huePutDimming("light", job.dimLights[i], pct, false) == HTTP_CODE_OK) {
        ok = true;
      }
    } else if (huePutDimming("light", job.dimLights[i], pct, true) == HTTP_CODE_OK) {
      ok = true;
    }
  }
  return ok;
}

// No settle delay and no readback here: the loop queues a background refresh afterwards.
inline bool hueJobRunRecipe(const HueJob &job, HueJobResult *out) {
  if (strcmp(job.action, "recall_scene") == 0) {
    if (job.sceneCount == 0) {
      return false;
    }
    uint8_t start = 0;
    for (uint8_t i = 0; i < job.sceneCount; i++) {
      if (job.rid[0] && strcmp(job.scenes[i].rid, job.rid) == 0) {
        start = i;
        break;
      }
    }
    for (uint8_t n = 0; n < job.sceneCount; n++) {
      const uint8_t i = static_cast<uint8_t>((start + n) % job.sceneCount);
      if (!job.scenes[i].rid[0]) {
        continue;
      }
      const int code = hueRecallSceneHttp(job.scenes[i].rid);
      if (code == HTTP_CODE_NOT_FOUND) {
        LOG("Hue recall 404 skip %s\n", job.scenes[i].rid);
        continue;
      }
      if (code != HTTP_CODE_OK) {
        return false;
      }
      out->haveOn = true;
      out->on = true;
      out->haveScene = true;
      recipeCopyField(out->sceneRid, sizeof(out->sceneRid), job.scenes[i].rid);
      recipeCopyField(out->sceneName, sizeof(out->sceneName), job.scenes[i].name);
      out->sceneHave = out->sceneName[0] != 0;
      return true;
    }
    return false;
  }
  if (job.sided) {
    return lightsRun(
        job.lightCount, job.resolveToggle, job.targetOn,
        [&job](uint8_t i, bool *on) { return hueLightIo(hueGetOnHttp("light", job.lights[i], on)); },
        [&job](uint8_t i, bool on) { return hueLightIo(hueSetOnHttp("light", job.lights[i], on)); },
        out->lightOut);
  }
  if (job.resolveToggle) {
    bool cur = false;
    if (!hueGetOn(job.rtype, job.rid, &cur)) {
      return false;
    }
    if (!hueSetOn(job.rtype, job.rid, !cur)) {
      return false;
    }
    out->haveOn = true;
    out->on = !cur;
    return true;
  }
  if (job.haveTargetOn) {
    if (!hueSetOn(job.rtype, job.rid, job.targetOn)) {
      return false;
    }
    out->haveOn = true;
    out->on = job.targetOn;
    return true;
  }
  return false;
}

// A result with everything the loop needs to match it to its command; ok is still false.
inline void hueResultInit(const HueJob &job, HueJobResult *r) {
  *r = HueJobResult{};
  r->kind = job.kind;
  r->gen = job.gen;
  recipeCopyField(r->pageId, sizeof(r->pageId), job.pageId);
  recipeCopyField(r->event, sizeof(r->event), job.event);
  if (strcmp(job.action, "recall_scene") == 0) {
    r->isScene = true;
    recipeCopyField(r->chosenRid, sizeof(r->chosenRid), job.rid);
    recipeCopyField(r->prevRid, sizeof(r->prevRid), job.prevRid);
  }
  r->sided = job.sided;
  r->lightCount = job.lightCount;
  memcpy(r->lights, job.lights, sizeof(r->lights));
  r->pct = job.dimPct;
}

inline void hueRunUserJob(const HueJob &job) {
  static HueJobResult r;  // hueJob task only.
  hueResultInit(job, &r);
  const unsigned long t0 = millis();
  if (cmdExpired(t0, job.postedMs)) {
    LOG("job %s waited %lums: not run\n", job.event, t0 - job.postedMs);
  } else if (job.kind == HUE_JOB_RECIPE) {
    r.ok = hueJobRunRecipe(job, &r);
  } else if (job.kind == HUE_JOB_DIM) {
    r.ok = hueJobRunDim(job, r.lightOut);
  }
  LOG("job %s %s %s %lums\n", job.kind == HUE_JOB_DIM ? "dim" : "recipe", job.event, r.ok ? "ok" : "FAIL",
      millis() - t0);
  huePostResult(r);
}

// Runs every waiting user command. True if any ran (the caller's background work is stale).
inline bool hueServeUser() {
  HueJob job;
  bool ran = false;
  while (hueTakeUser(&job)) {
    hueRunUserJob(job);
    gHueUserRunning = false;
    ran = true;
  }
  return ran;
}

// Not usable any more (pairing, Wi-Fi down): commands that were queued fail, so the loop
// can undo its optimistic paint.
inline void hueFailUser() {
  HueJob job;
  while (hueTakeUser(&job)) {
    HueJobResult r;
    hueResultInit(job, &r);
    huePostResult(r);
    gHueUserRunning = false;
  }
}

// Background state read. Gives way to user commands before each request; returns false
// (no result posted) when it did.
inline bool hueJobRunRefresh(const HueJob &job) {
  static HueJobResult out;  // hueJob task only.
  out = HueJobResult{};
  out.kind = HUE_JOB_REFRESH;
  out.gen = job.gen;
  out.ok = true;
  recipeCopyField(out.pageId, sizeof(out.pageId), job.pageId);

  const bool lightsDim = job.dimMode == PAGE_DIM_LIGHTS && job.dimLightCount > 0;
  bool half = false;  // a page with sides: a light did not answer
  if (job.sided) {
    // One GET per light, each with its own answer. pct is only for the readback's log line.
    out.sided = true;
    out.lightCount = job.lightCount;
    memcpy(out.lights, job.lights, sizeof(out.lights));
    for (uint8_t i = 0; i < job.lightCount; i++) {
      if (hueServeUser()) {
        return false;
      }
      LightOut &o = out.lightOut[i];
      const LightIo io = hueLightIo(hueGetLightHttp(job.lights[i], &o.on, &o.haveLevel, &o.level));
      o.known = io == LIGHT_OK;
      o.gone = io == LIGHT_GONE;
      half = half || io == LIGHT_FAIL;
      if (!o.known) {
        continue;
      }
      if (o.haveLevel && (!out.haveBri || (o.on && !out.on))) {
        out.haveBri = true;
        out.pct = o.level;
      }
      out.haveOn = true;
      out.on = out.on || o.on;
    }
    if (lightsNoneAnswered(out.lightOut, job.lightCount)) {
      // The Bridge does not answer: asking for each scene would only wait for more timeouts, and
      // "no scene" would be a guess. The name on the face stays.
      huePostResult(out);
      return true;
    }
  } else if (job.rid[0] && job.rid2[0] && strcmp(job.rtype, "light") == 0) {
    bool tapOn = false;
    bool dblOn = false;
    int tapBri = 50;
    int dblBri = 50;
    if (hueServeUser()) {
      return false;
    }
    const bool gotTap = hueGetLightState("light", job.rid, &tapOn, &tapBri);
    if (hueServeUser()) {
      return false;
    }
    const bool gotDbl = hueGetLightState("light", job.rid2, &dblOn, &dblBri);
    out.haveTapOn = gotTap;
    out.tapOn = tapOn;
    out.haveDblOn = gotDbl;
    out.dblOn = dblOn;
    if (gotTap || gotDbl) {
      out.haveOn = true;
      out.on = (gotTap && tapOn) || (gotDbl && dblOn);
      out.haveBri = true;
      if (gotTap && tapOn) {
        out.pct = hueJobClampPct(tapBri);
      } else if (gotDbl && dblOn) {
        out.pct = hueJobClampPct(dblBri);
      } else {
        out.pct = hueJobClampPct(gotTap ? tapBri : dblBri);
      }
    }
    huePostResult(out);  // the old pair has no scenes
    return true;
  } else if (job.dimMode == PAGE_DIM_GROUP && job.dimGroupRid[0]) {
    if (hueServeUser()) {
      return false;
    }
    bool on = false;
    int pct = 50;
    if (hueGetLightState("grouped_light", job.dimGroupRid, &on, &pct)) {
      out.haveOn = true;
      out.on = on;
      // A room or zone that is all off reports brightness 0 (the Bridge averages the lights that are
      // on): not a level. The switch keeps the one it had, which the lights come back at (TIN-1874).
      out.haveBri = on;
      out.pct = hueJobClampPct(pct);
    }
  } else if (lightsDim) {
    bool anyOn = false;
    bool got = false;
    int firstOnPct = 50;
    int fallbackPct = 50;
    for (uint8_t i = 0; i < job.dimLightCount && i < kMaxDimLights; i++) {
      if (!job.dimLights[i][0]) {
        continue;
      }
      if (hueServeUser()) {
        return false;
      }
      bool lightOn = false;
      int bri = 0;
      if (!hueGetLightState("light", job.dimLights[i], &lightOn, &bri)) {
        continue;
      }
      if (!got) {
        fallbackPct = bri;
      }
      got = true;
      if (lightOn && !anyOn) {
        anyOn = true;
        firstOnPct = bri;
      }
    }
    if (got) {
      out.haveOn = true;
      out.on = anyOn;
      out.haveBri = true;
      out.pct = hueJobClampPct(anyOn ? firstOnPct : fallbackPct);
    }
  } else if (job.rid[0] && (strcmp(job.rtype, "light") == 0 || strcmp(job.rtype, "grouped_light") == 0)) {
    if (hueServeUser()) {
      return false;
    }
    bool on = false;
    int pct = 50;
    if (hueGetLightState(job.rtype, job.rid, &on, &pct)) {
      out.haveOn = true;
      out.on = on;
      // An off light keeps its brightness; an off group reports 0, which is not a level (above).
      out.haveBri = on || strcmp(job.rtype, "light") == 0;
      out.pct = hueJobClampPct(pct);
    }
  }

  if (out.haveOn && !out.on) {
    out.haveScene = !half;  // the light that did not answer may be on, in a scene
    out.sceneHave = false;
    huePostResult(out);
    return true;
  }
  if (!job.scanScenes || job.sceneCount == 0) {
    huePostResult(out);
    return true;
  }

  // Cached scene first: usually the one on, so one GET.
  int first = -1;
  for (uint8_t i = 0; i < job.sceneCount; i++) {
    if (job.cachedSceneRid[0] && strcmp(job.scenes[i].rid, job.cachedSceneRid) == 0) {
      first = i;
      break;
    }
  }
  int found = -1;
  for (int n = -1; n < static_cast<int>(job.sceneCount) && found < 0; n++) {
    const int i = n < 0 ? first : n;
    if (i < 0 || (n >= 0 && n == first) || !job.scenes[i].rid[0]) {
      continue;
    }
    if (hueServeUser()) {
      return false;
    }
    bool act = false;
    if (hueSceneActive(job.scenes[i].rid, &act) && act) {
      found = i;
    }
  }
  out.haveScene = true;
  out.sceneHave = false;
  if (found >= 0) {
    recipeCopyField(out.sceneName, sizeof(out.sceneName), job.scenes[found].name);
    recipeCopyField(out.sceneRid, sizeof(out.sceneRid), job.scenes[found].rid);
    out.sceneHave = out.sceneName[0] != 0;
  }
  huePostResult(out);
  return true;
}

// ---------------------------------------------------------------- link state machine

static const unsigned long kLinkBackoffMs[] = {2000, 5000, 10000, 30000, 60000};
static const unsigned long kProbeBackoffMs[] = {3000, 5000, 10000, 30000, 60000};
static const unsigned long kPairFastMs = 90000;
static const unsigned long kOldKeyProbeMs = 30000;

inline unsigned long gLinkNextMs = 0;
inline uint8_t gLinkFails = 0;
inline unsigned long gPairStartMs = 0;
inline bool gPairFind = false;
inline unsigned long gOldKeyProbeAt = 0;
inline uint32_t gLinkClrSeen = 1;
inline uint32_t gLinkWifiSeen = 0;

inline unsigned long hueBackoff(const unsigned long *table, uint8_t fails) {
  const uint8_t i = fails == 0 ? 0 : (fails > 5 ? 4 : fails - 1);
  return table[i];
}

inline void hueLinkSet(HueLink l) {
  if (gHueLink != l) {
    LOG("link %u -> %u\n", (unsigned)gHueLink.load(), (unsigned)l);
    gHueLink = l;
  }
}

inline bool hueLinkCleared() { return gHuePairCancel || gHueClrEpoch != gLinkClrSeen; }

inline void hueLinkReady(bool paired) {
  if (hueLinkCleared()) {
    return;
  }
  hueSaveStore();
  gLinkFails = 0;
  gHueRejectCount = 0;
  gHueKeyRejected = false;
  hueLinkSet(LINK_READY);
  if (paired) {
    gHueBindPaired = true;
  }
  gHueBindPending = true;
}

inline void hueLinkStartPairing() {
  gPairStartMs = millis();
  gOldKeyProbeAt = millis() + kOldKeyProbeMs;
  gLinkNextMs = millis();
  hueLinkSet(LINK_PAIRING);
}

inline void hueLinkFail() {
  if (gLinkFails < 255) {
    gLinkFails++;
  }
  gLinkNextMs = millis() + hueBackoff(kLinkBackoffMs, gLinkFails);
  // First miss keeps "Loading"; from the second one the screen says "No Bridge".
  if (gLinkFails >= 2 || gHueLink != LINK_START) {
    hueLinkSet(LINK_SEARCHING);
  }
}

// Handles a keyed check's code during setup. True when the link was decided.
inline bool hueLinkOnKeyCode(int code) {
  if (code == HTTP_CODE_OK) {
    hueStrLock();
    const bool haveId = gHueBridgeId.length() > 0;
    const String ip = gHueBridgeIp;
    hueStrUnlock();
    if (!haveId) {
      String id;
      if (hueProbeBridge(ip, &id)) {
        hueSetBridgeId(id);
      }
    }
    hueLinkReady(false);
    return true;
  }
  if (code == HTTP_CODE_UNAUTHORIZED || code == HTTP_CODE_FORBIDDEN) {
    if (gHueRejectCount >= 2) {
      LOGLN("Saved key rejected twice - pairing");
      gHueKeyRejected = true;
      hueLinkStartPairing();
    } else {
      gLinkNextMs = millis() + 1000;
    }
    return true;
  }
  return false;
}

// START / SEARCHING: reach the Bridge. Never pairs because of a timeout.
inline void hueLinkSetupStep() {
  hueStrLock();
  const bool haveKey = hueLooksLikeKey(gHueAppKey);
  const bool haveIp = hueLooksLikeIp(gHueBridgeIp);
  hueStrUnlock();

  if (haveKey && haveIp && hueLinkOnKeyCode(hueKeyCheck())) {
    return;
  }
  if (hueLinkCleared()) {
    return;
  }
  // The cached IP did not answer a keyed GET (or there is no key): look for the Bridge.
  if (!hueFindBridge(haveKey && haveIp)) {
    hueLinkFail();
    return;
  }
  if (!haveKey) {
    LOGLN("No Hue key - pairing");
    hueLinkStartPairing();
    return;
  }
  if (!hueLinkOnKeyCode(hueKeyCheck())) {
    hueLinkFail();
  }
}

// PAIRING: one POST per step. With a rejected saved key, the old key is re-tried too.
inline void hueLinkPairStep() {
  const unsigned long now = millis();
  if (gPairFind) {
    gPairFind = false;
    if (!hueFindBridge()) {
      hueLinkFail();
      return;
    }
  }
  if (gHueKeyRejected && (long)(now - gOldKeyProbeAt) >= 0) {
    gOldKeyProbeAt = now + kOldKeyProbeMs;
    if (hueKeyCheck() == HTTP_CODE_OK) {
      LOGLN("Saved key works again");
      hueLinkReady(false);
      return;
    }
  }
  hueStrLock();
  const bool haveIp = hueLooksLikeIp(gHueBridgeIp);
  hueStrUnlock();
  if (!haveIp) {
    gPairFind = true;
    gLinkNextMs = now + 2000;
    return;
  }
  if (huePairStep()) {
    hueKeyCheck();
    hueLinkReady(true);
    return;
  }
  gLinkNextMs = millis() + ((millis() - gPairStartMs) < kPairFastMs ? 500 : 3000);
}

// UNREACHABLE: keyed probe with backoff. After three misses, look for a new IP too.
inline void hueLinkProbeStep() {
  if (!hueRamReady()) {
    // Key or IP gone (HUECLR, HUEPAIR): only setup can recover.
    gLinkFails = 0;
    gLinkNextMs = millis();
    hueLinkSet(LINK_START);
    return;
  }
  if (hueKeyCheck() == HTTP_CODE_OK || gHueLink != LINK_UNREACHABLE) {
    gLinkFails = 0;
    return;
  }
  if (gLinkFails < 255) {
    gLinkFails++;
  }
  if (gLinkFails >= 3 && hueFindBridge(true)) {
    if (hueKeyCheck() == HTTP_CODE_OK) {
      hueSaveStore();
      gLinkFails = 0;
      return;
    }
  }
  gLinkNextMs = millis() + hueBackoff(kProbeBackoffMs, gLinkFails);
}

// HUEPAIR / BOOT 3 s (loop). The saved key is cleared here; the task finds the Bridge
// again and pairs.
inline bool huePairRequest() {
  if (!gHueTask) {
    return false;
  }
  hueClearSavedKey();
  gHuePairCancel = false;
  gHuePairEpoch = gHueClrEpoch.load();
  gHuePairReq = true;
  hueJobNotify();
  return true;
}

inline void hueLinkCheckEvents() {
  const uint32_t clr = gHueClrEpoch;
  if (clr != gLinkClrSeen) {
    // HUECLR: everything was forgotten. Start over (the loop shows No Wi-Fi meanwhile).
    gLinkClrSeen = clr;
    hueConnClose();
    gHuePairCancel = false;
    gHueKeyRejected = false;
    gHueRejectCount = 0;
    gLinkFails = 0;
    gPairFind = false;
    gLinkNextMs = millis();
    hueLinkSet(LINK_START);
  }
  if (gHuePairReq) {
    gHuePairReq = false;
    if (gHuePairEpoch == gHueClrEpoch) {
      LOGLN("Re-pair requested");
      hueConnClose();
      gHueKeyRejected = false;
      gHueRejectCount = 0;
      gLinkFails = 0;
      gPairFind = true;
      hueLinkStartPairing();
    }
  }
  const uint32_t wifi = gHueWifiEpoch;
  if (wifi != gLinkWifiSeen) {
    gLinkWifiSeen = wifi;
    hueConnClose();
    gLinkFails = 0;
    gLinkNextMs = millis();
    if (hueLinkUsable()) {
      // Probe right away: back to READY without discovery or a new register.
      hueLinkSet(LINK_UNREACHABLE);
    }
  }
}

inline void hueSnapServe() {
  const uint32_t want = gHueSnapReqSeq;
  if (want == gHueSnapDoneSeq) {
    return;
  }
  gHueSnapOk = hueLinkUsable() && hueBuildSnapshot(&gHueSnapLights, &gHueSnapRooms, &gHueSnapScenes);
  if (!gHueSnapOk) {
    gHueSnapLights = "";
    gHueSnapRooms = "";
    gHueSnapScenes = "";
  }
  gHueSnapDoneSeq = want;
  xSemaphoreGive(gHueSnapDone);
}

inline void hueSnapFailPending() {
  const uint32_t want = gHueSnapReqSeq;
  if (want == gHueSnapDoneSeq) {
    return;
  }
  gHueSnapOk = false;
  gHueSnapDoneSeq = want;
  xSemaphoreGive(gHueSnapDone);
}

inline bool hueLinkDue() { return (long)(millis() - gLinkNextMs) >= 0; }

// The worker is inside a pass (any job: user, refresh, link setup or probe, snapshot). Read by
// the loop's light sleep gate (power.h, TIN-1774), which must never freeze the worker mid-call.
inline std::atomic<bool> gHueWorkerBusy{false};

// An update's download needs the RAM of the kept-alive Bridge connection (ota.h): while held, the
// worker keeps it closed and makes no request. gHueHeld: it is closed.
// (gHueHold itself is in hue.h: requests check it too.)
inline std::atomic<bool> gHueHeld{false};

inline void hueWorkerPass() {
  // Power management (pm_lock.h): the pass (TLS, mDNS, a snapshot stream) runs at full speed and
  // the chip does not light-sleep inside it. The idle pass at READY holds it for microseconds.
  PM_HOLD();
  struct Busy {
    Busy() { gHueWorkerBusy = true; }
    ~Busy() { gHueWorkerBusy = false; }
  } busy;
  for (uint8_t guard = 0; guard < 64; guard++) {
    if (gHueHold) {
      hueConnClose();
      gHueHeld = true;
      return;  // what is queued waits for the release
    }
    hueLinkCheckEvents();
    if (gWifiStaForgotten || WiFi.status() != WL_CONNECTED) {
      hueConnClose();
      hueFailUser();
      hueSnapFailPending();
      return;
    }
    if (!hueLinkUsable()) {
      hueFailUser();
      hueSnapFailPending();
      if (!hueLinkDue()) {
        return;
      }
      if (gHueLink == LINK_PAIRING) {
        hueLinkPairStep();
      } else {
        hueLinkSetupStep();
      }
      if (!hueLinkUsable()) {
        return;
      }
      continue;
    }
    if (hueServeUser()) {
      continue;
    }
    if (gHueLink == LINK_UNREACHABLE && hueLinkDue()) {
      hueLinkProbeStep();
      continue;
    }
    HueJob bg;
    if (hueTakeBg(&bg)) {
      const unsigned long t0 = millis();
      const bool done = hueJobRunRefresh(bg);
      LOG("job refresh %s %lums\n", done ? "ok" : "preempted", millis() - t0);
      continue;
    }
    if (gHueSnapReqSeq != gHueSnapDoneSeq) {
      hueSnapServe();
      continue;
    }
    hueConnIdleCheck();
    return;
  }
}

inline uint32_t hueWorkerWaitMs() {
  if (gHueHold) {
    return 5000;  // the release wakes it
  }
  // Wi-Fi down: nothing to do until the loop notifies the Wi-Fi up edge.
  if (gWifiStaForgotten || WiFi.status() != WL_CONNECTED) {
    return 1000;
  }
  if (!hueLinkUsable() || gHueLink == LINK_UNREACHABLE) {
    const long left = (long)(gLinkNextMs - millis());
    if (left <= 0) {
      return 10;
    }
    return left > 1000 ? 1000 : static_cast<uint32_t>(left);
  }
  return 5000;
}

// Console task: hold the worker for a download. false: still inside a request after waitMs (the
// hold stays, and takes effect at its end).
inline bool hueWorkerHold(uint32_t waitMs) {
  gHueHeld = false;
  gHueHold = true;
  hueJobNotify();
  const unsigned long t0 = millis();
  while (!gHueHeld && millis() - t0 < waitMs) {
    delay(10);
  }
  return gHueHeld;
}

inline void hueWorkerRelease() {
  gHueHold = false;
  hueJobNotify();
}

// Any task: the worker has nothing to do (no pass running, no user, refresh or snapshot job
// queued) and the link is ready or unreachable. Only then may the loop light-sleep (power.h).
// An unreachable Bridge does not keep the chip awake between probes: with tickless idle the
// worker's own timeout (hueWorkerWaitMs) keeps time across light sleep, so the probe runs when
// due, inside a pass that holds the PM locks. Setup and pairing count as busy (their steps come
// every second or faster).
inline bool hueJobWorkerIdle() {
  portENTER_CRITICAL(&gHueJobMux);
  const bool queued = gHueUserQ.count() > 0 || gHueBgSet;
  portEXIT_CRITICAL(&gHueJobMux);
  return !queued && !gHueUserRunning && !gHueWorkerBusy && gHueSnapReqSeq == gHueSnapDoneSeq &&
         hueLinkUsable();  // LINK_READY or LINK_UNREACHABLE (hue.h)
}

inline void hueJobTask(void * /*arg*/) {
  // Snapshot streams give way to taps between resources.
  gHueSnapYield = []() { hueServeUser(); };
  for (;;) {
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(hueWorkerWaitMs()));
    hueWorkerPass();
  }
}

inline void hueJobBegin() {
  if (gHueTask) {
    return;
  }
  hueStrEnsure();
  // Room for every waiting command, the running one and a refresh, with some to spare: a lost
  // result would leave the face waiting for it until the next read.
  gHueResultQ = xQueueCreate(kHueUserMax + 4, sizeof(HueJobResult));
  gHueSnapDone = xSemaphoreCreateBinary();
  gLinkClrSeen = gHueClrEpoch;
  // TLS + mDNS + snapshot streams: more stack than a recipe PUT.
  xTaskCreatePinnedToCore(hueJobTask, "hueJob", 24576, nullptr, 1, &gHueTask, 0);
}
