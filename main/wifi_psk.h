#ifndef WIFI_PSK_H
#define WIFI_PSK_H

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Join a WPA2-PSK network and wait for an IPv4 address.
// Returns ESP_OK on success, ESP_ERR_TIMEOUT if the timeout expires, or another esp_err_t on setup failure.
esp_err_t wifi_connect_psk(const char *ssid,
                           const char *password,
                           int wait_ip_timeout_ms);

// True while the station is associated and has an IPv4 address.
bool wifi_is_connected(void);

// Choose whether the helper reconnects by itself when the link drops (the
// default is true). Passing true while the link is down also starts a
// reconnection straight away.
void wifi_set_auto_reconnect(bool enable);

#ifdef __cplusplus
}
#endif

#endif // WIFI_PSK_H
