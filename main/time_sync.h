#ifndef TIME_SYNC_H
#define TIME_SYNC_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Ask the SNTP time server for the time and wait until this board's clock has
// been set. Call it after wifi_connect_psk(). The lab time server is
// "192.168.1.2". Returns ESP_OK, or ESP_ERR_TIMEOUT if no reply arrived within
// timeout_ms. The clock is then corrected again periodically in the background.
esp_err_t time_sync_start(const char *server, int timeout_ms);

// The synchronised time: microseconds since 1 January 1970 (UTC).
// Meaningful only after time_sync_start() has returned ESP_OK.
int64_t time_now_us(void);

// CW1: true once the clock has been set by NTP at least once. Until then
// time_now_us() is 1970 + time since boot, and the node must not transmit
// packets (their ts_s/ts_ms would be meaningless).
bool time_is_synced(void);

#ifdef __cplusplus
}
#endif

#endif // TIME_SYNC_H
