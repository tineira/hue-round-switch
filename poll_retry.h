#pragma once
// A config poll that got no useful answer is tried again soon, not at the normal interval (a
// failed first poll after a restart used to wait the full hour: TIN-1972; console
// docs/device-api.md, "Poll cadence"). Plain C++: the host tests include it.

#include <stdint.h>

constexpr uint32_t kPollRetryFirstSec = 60;

// The retry interval after a poll that ended with HTTP `code` (< 0: no answer), from the previous
// one, in seconds. No answer, a 5xx, 408 or 429: 60, then doubling, never above `capSec`. Any other
// answer (200, 204, 401, other 4xx): 0, the normal interval.
inline uint32_t pollRetryAfter(int code, uint32_t prevSec, uint32_t capSec) {
  if (!(code < 0 || code >= 500 || code == 408 || code == 429)) {
    return 0;
  }
  const uint32_t next = prevSec ? prevSec * 2 : kPollRetryFirstSec;
  return next > capSec ? capSec : next;
}

// A poll is due at `now` (ms): the normal interval since the last poll started, or the retry
// interval since the failed one ended (`retryAtMs`), whichever comes first.
inline bool pollDue(uint32_t now, uint32_t lastPollMs, uint32_t normalMs, uint32_t retrySec, uint32_t retryAtMs) {
  if (now - lastPollMs >= normalMs) {
    return true;
  }
  // Signed: the failed poll can end after `now` was read in this loop pass.
  return retrySec && static_cast<int32_t>(now - retryAtMs) >= static_cast<int32_t>(retrySec * 1000UL);
}
