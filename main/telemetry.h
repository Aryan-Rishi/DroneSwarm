// telemetry.h - publishes our state to the MQTT broker at 2 Hz (RT-05, MQ-01..08).
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Start the telemetry task. Call after physics_start(), wifi_start() and
// auth_init(). It always logs a STATE line at 2 Hz. It publishes only if
// `publish` is true, and never in an attack build, where the MQTT code is not
// compiled in. user and password may be NULL.
void telemetry_start(bool publish, const char *user, const char *password);

#ifdef __cplusplus
}
#endif
