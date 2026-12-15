// time_sync.h - Unix time from an NTP server.
// From Lab5. CW1 changes: it never waits for the server, a late reply still
// counts, and every correction is logged.
#ifndef TIME_SYNC_H
#define TIME_SYNC_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Start asking the server for the time, and return straight away. The node asks
// again each time Wi-Fi connects, and then every hour. Every reply corrects the
// clock and is logged as a TIME line.
// Call once, after wifi_start().
esp_err_t time_sync_start(const char *server);

// Microseconds since 1 January 1970 (UTC). Before the first sync after a
// power-on it counts from 1970 instead, so check time_is_synced() if it matters.
int64_t time_now_us(void);

// True once the server has set the clock since this boot. Until then the node
// must not send or publish packets: their timestamps would be wrong.
bool time_is_synced(void);

#ifdef __cplusplus
}
#endif

#endif // TIME_SYNC_H
