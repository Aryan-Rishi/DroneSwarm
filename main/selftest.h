// selftest.h - checks the packet code on this chip at every boot.
//
// The laptop tests use OpenSSL's CMAC and a different compiler. This runs the
// known packets and some broken ones through the real thing: the ESP32's AES
// hardware and the code that handles every received packet. It also takes the
// freshness rules (replay.h) through a replay, a reordering, a rollover and reboots.
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Logs two TEST lines and returns true if everything passed (well under a second).
// It switches to DEMO_KEY, so call it before auth_init() with the node's key.
bool selftest_run(void);

#ifdef __cplusplus
}
#endif
