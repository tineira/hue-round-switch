#pragma once
// Where mbedTLS gets its memory. The core gives it internal RAM only. Each TLS session has two record
// buffers of about 16 KB. With the Bridge and the console connected at the same time (right after a
// start, and on a poll within a minute of a tap) about 3.6 KB of internal RAM was left in 0.20.1
// (Round 2, 44 lights); with this it is about 67 KB. The large blocks go to PSRAM; the small ones
// (keys, big numbers, certificates) stay in internal RAM, which is faster and which the handshake
// uses most.
#include <esp_heap_caps.h>
#include <mbedtls/platform.h>

static const size_t kTlsPsramMin = 8 * 1024;

inline void *tlsCalloc(size_t n, size_t size) {
  if (size && n > SIZE_MAX / size) {
    return nullptr;
  }
  if (n * size >= kTlsPsramMin) {
    void *p = heap_caps_calloc(n, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p) {
      return p;
    }
  }
  return heap_caps_calloc(n, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

// First thing in setup(), before any task. Blocks from the core's own allocator can still be freed:
// it uses heap_caps_free too. false: no PSRAM on this board, so everything stays in internal RAM.
inline bool tlsMemBegin() {
  return mbedtls_platform_set_calloc_free(tlsCalloc, heap_caps_free) == 0 &&
         heap_caps_get_total_size(MALLOC_CAP_SPIRAM) > 0;
}
