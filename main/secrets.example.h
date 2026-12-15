// secrets.example.h - TEMPLATE. Copy to secrets.h and fill in.
//
// secrets.h is in .gitignore and must never be committed, submitted, posted,
// screenshotted or printed in logs (Brief p.4, Lab06 p.2). The submitted zip
// contains only this template (CW1_Context C10).
//
// Until TEAM_KEY is filled in, the node runs with its radio off. The Wi-Fi
// details are not used until Phase D.
#pragma once
#include <stdint.h>

// Lab network (Lab05 p.1). Replace with the real values in secrets.h.
#define WIFI_SSID       "<WIFI_SSID>"
#define WIFI_PASSWORD   "<WIFI_PASSWORD>"

// Per-team pre-shared 16-byte AES-128 key. Generate it ONCE per team with
// tools/keygen (Lab06 Ex1), share it with your team only, and replace this
// definition with the line it prints.
static const uint8_t TEAM_KEY[16] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,   // <TEAM_KEY_16_BYTES>
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};
