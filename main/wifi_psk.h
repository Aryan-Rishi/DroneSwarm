// wifi_psk.h - joins a WPA2 network and stays on it.
// From Lab5. CW1 changes: it never waits for the network, NVS is left to
// app_main, errors are returned instead of rebooting the node, and lost links
// are retried with a back-off.
#ifndef WIFI_PSK_H
#define WIFI_PSK_H

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Start joining the network and return straight away: the rest of the node must
// run whether or not there is a network. Connecting, and reconnecting after a
// loss, happen in the background and are logged as WIFI lines.
// Call once, after nvs_flash_init() and logger_start(). Returns
// ESP_ERR_INVALID_ARG if the details are still the secrets.h template.
esp_err_t wifi_start(const char *ssid, const char *password);

// True while the station is associated and has an IPv4 address.
bool wifi_is_connected(void);

#ifdef __cplusplus
}
#endif

#endif // WIFI_PSK_H
