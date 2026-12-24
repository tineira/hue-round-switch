#pragma once

// What the active page's gestures and ring act on (TIN-2004). A poll can give the page other lights
// while the switch shows, reads or waits for the old ones. What it knew was about those: a tap that
// trusted it would do the opposite of what the person sees. So when this number changes, the loop
// forgets the page's state and drops the reads on their way (ui.h, uiTargetConfigTick).
//
// No device calls, so the host tests build it.

#include <stdint.h>
#include <string.h>
#include "recipes.h"

inline uint32_t pageTargetMix(uint32_t h, const char *s) {
  for (; s && *s; s++) {
    h = (h ^ static_cast<uint8_t>(*s)) * 16777619UL;
  }
  return (h ^ 0xFFu) * 16777619UL;  // the end counts too: "a","b" is not "ab",""
}

// FNV-1a over the page's id, its recipes' actions and targets, and what its ring dims. Never 0.
// Names, themes and other pages do not count.
inline uint32_t pageTargetSig(const Page *p) {
  uint32_t h = 2166136261UL;
  if (p) {
    h = pageTargetMix(h, p->id);
    for (const char *event : {"short", "double_click", "left", "right"}) {
      const HueRecipe *r = recipesFind(p->id, event);
      h = pageTargetMix(h, r ? event : "");
      if (!r) {
        continue;
      }
      h = pageTargetMix(h, r->action);
      h = pageTargetMix(h, r->rtype);
      h = pageTargetMix(h, r->rid);
      h = pageTargetMix(h, r->rid2);
      for (uint8_t i = 0; i < r->sceneCount; i++) {
        h = pageTargetMix(h, r->scenes[i].rid);
      }
    }
    h = pageTargetMix(h, p->dimMode == PAGE_DIM_GROUP ? "group" : p->dimMode == PAGE_DIM_LIGHTS ? "lights" : "");
    if (p->dimMode == PAGE_DIM_GROUP) {
      h = pageTargetMix(h, p->dimGroupRid);
    } else if (p->dimMode == PAGE_DIM_LIGHTS) {
      for (uint8_t i = 0; i < p->dimLightCount && i < kMaxDimLights; i++) {
        h = pageTargetMix(h, p->dimLights[i]);
      }
    }
  }
  return h ? h : 1;
}

struct PageTargetWatch {
  uint32_t seen = 0;  // 0: nothing seen yet

  // True when the targets changed since the last call (never on the first).
  bool changed(uint32_t sig) {
    const bool was = seen != 0 && seen != sig;
    seen = sig;
    return was;
  }
};

// A read may set the page's state only for the page it was made for, with no command, page change or
// change of targets since it was queued (each of those moves the generation).
inline bool pageReadCurrent(const char *readPage, uint32_t readGen, const char *activePage, uint32_t gen) {
  return readGen == gen && readPage && activePage && strcmp(readPage, activePage) == 0;
}
