// secrets.example.h - TEMPLATE. Copy to secrets.h and fill in.
//
// secrets.h is in .gitignore and must never be committed, submitted, posted,
// screenshotted or printed in logs (Brief p.4, Lab06 p.2). The submitted zip
// contains only this template (CW1_Context C10).
//
// Until TEAM_KEY is filled in, the node runs with its radio off and publishes
// nothing. Until the Wi-Fi details are filled in, it has no time from NTP, so it
// also sends nothing. The demo build uses the published key instead of TEAM_KEY,
// but still needs this file for the Wi-Fi details.
#pragma once
#include <stdint.h>

// WPA2 network, 2.4 GHz (the ESP32 has no 5 GHz). Lab network: Lab05 p.1.
#define WIFI_SSID       "<WIFI_SSID>"
#define WIFI_PASSWORD   "<WIFI_PASSWORD>"

// Broker login. Leave these out if the broker does not need one.
// #define MQTT_USERNAME   "<MQTT_USERNAME>"
// #define MQTT_PASSWORD   "<MQTT_PASSWORD>"

// Per-team pre-shared 16-byte AES-128 key. Generate it ONCE per team with
// tools/keygen (Lab06 Ex1), share it with your team only, and replace this
// definition with the line it prints.
static const uint8_t TEAM_KEY[16] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,   // <TEAM_KEY_16_BYTES>
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};
