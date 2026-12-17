// config.h - every tunable constant of the CW1 node in one place.
//
// Build-time choices that change between testing and demo day (team_id,
// channel, key, broadcast interval) come from menuconfig (Kconfig.projbuild),
// so switching to demo settings is one `idf.py menuconfig` (or -D) and rebuild.
#pragma once

#include <assert.h>   // static_assert in both C and C++
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"

// ---------------------------------------------------------------------------
// Radio: the class-agreed settings (CW1_Context §3.1). Do not change these
// alone: every node in the class must match.
// ---------------------------------------------------------------------------
#define LORA_FREQ_MHZ        (CONFIG_CW1_LORA_FREQ_KHZ / 1000.0f)
#define LORA_BW_KHZ          250.0f
#define LORA_SF              7
#define LORA_CR              5          // RadioLib denominator: 5 means 4/5
#define LORA_POWER_DBM       5          // legal limit is 14 dBm (25 mW e.r.p.)
#define LORA_SYNC_WORD       0x12
#define LORA_PREAMBLE        8
#define LORA_CRC_ON          1
#define LORA_GAIN            0          // 0 = automatic gain control
#define LORA_PACKET_BYTES    47         // the agreed state packet

// LILYGO LoRa32 v1.6.1 pins (from Lab4 ex4.cpp)
#define PIN_SPI_SCK          5
#define PIN_SPI_MISO         19
#define PIN_SPI_MOSI         27
#define PIN_LORA_CS          18
#define PIN_LORA_RST         23
#define PIN_LORA_DIO0        26
#define PIN_LORA_DIO1        33
#define PIN_BOOT_BUTTON      0          // on-board BOOT button: attack control

#define TEAM_ID              CONFIG_CW1_TEAM_ID
#define BCAST_INTERVAL_MS    CONFIG_CW1_BCAST_INTERVAL_MS
#define BCAST_JITTER_MS      CONFIG_CW1_BCAST_JITTER_MS

#if CONFIG_CW1_ATTACK_BUILD
#define ATTACK_INTERVAL_MS   CONFIG_CW1_ATTACK_INTERVAL_MS   // replay cadence (budget still caps it)
#endif

// ---------------------------------------------------------------------------
// Network. The addresses and topic come from menuconfig; the Wi-Fi details and
// any broker login come from secrets.h.
// ---------------------------------------------------------------------------
#define WIFI_RETRY_MIN_MS    1000    // first wait after losing Wi-Fi; doubles each time ...
#define WIFI_RETRY_MAX_MS    4000    // ... up to this
#define MQTT_KEEPALIVE_S     10      // a dead connection is noticed within about 15 s
#define MQTT_TIMEOUT_MS      3000    // longest one network operation may take
#define MQTT_RETRY_MS        3000    // wait between attempts to reach the broker
#define MQTT_OUTBOX_BYTES    4096    // most data waiting to be sent: about 10 messages

#define RADIO_RETRY_MS       5000    // wait between attempts to start a failed radio
// Receiving (replay.h, neighbours.h have the rest)
#define MAX_SKEW_MS          CONFIG_CW1_MAX_SKEW_MS
#define NB_LOG_PERIOD_MS     10000   // one NBR line per neighbour this often
#define NB_COPY_WAIT_MS      5       // longest wait for the shared copy of the table

#define RADIO_LOG_PER_S      5       // RX + REJ lines per second; the rest are counted (RT-12)

// ---------------------------------------------------------------------------
// Tasks (RT-01: at least 4, distinct roles and priorities).
//
// configMAX_PRIORITIES is 25 on ESP-IDF, so 24 is the highest. ESP-IDF's own
// tasks that matter: Wi-Fi (23, core 0), esp_timer (22, core 0),
// lwIP tcpip (18), event loop (20). Physics is pinned to core 1 so the Wi-Fi
// stack on core 0 can never pre-empt it.
// ---------------------------------------------------------------------------
//                       priority                    core  stack  period
#define PHYS_PRIO        (configMAX_PRIORITIES - 1)   // 24
#define PHYS_CORE        1
#define PHYS_STACK       4096
// PHYS_PERIOD_MS (20) is defined in physics.h

#define RADIO_PRIO       20
#define RADIO_CORE       0
#define RADIO_STACK      6144
#define RADIO_WAIT_MS    50          // longest the radio task ever blocks at once

#define CTRL_PRIO        15
#define CTRL_CORE        1
#define CTRL_STACK       6144
#define CTRL_PERIOD_MS   100         // 10 Hz: see README "Task rates"

#define TELEM_PRIO       5
#define TELEM_CORE       0
#define TELEM_STACK      6144
#define TELEM_PERIOD_MS  500         // 2 Hz (Brief p.4, agreed)

#define LOGGER_PRIO      2
#define LOGGER_CORE      0
#define LOGGER_STACK     4096

// Simulated neighbours, only in test builds (simnodes.h)
#define SIM_PRIO         3
#define SIM_CORE         0
#define SIM_STACK        6144
#define SIM_LOSS_PCT     5
#define SIM_LEADER_ON_S  180
#define SIM_LEADER_OFF_S 60

// The tick must divide every period exactly, or xTaskDelayUntil rounds.
static_assert((20 * configTICK_RATE_HZ) % 1000 == 0, "physics period must be whole ticks");
static_assert((CTRL_PERIOD_MS * configTICK_RATE_HZ) % 1000 == 0, "ctrl period must be whole ticks");
static_assert((TELEM_PERIOD_MS * configTICK_RATE_HZ) % 1000 == 0, "telemetry period must be whole ticks");
static_assert(configTICK_RATE_HZ == 1000, "sdkconfig.defaults sets CONFIG_FREERTOS_HZ=1000; delete sdkconfig to re-apply");

// Legality checks (HW-07, HW-13)
static_assert(LORA_POWER_DBM >= 2 && LORA_POWER_DBM <= 14, "power must be 2..14 dBm");
static_assert(CONFIG_CW1_LORA_FREQ_KHZ == 868100 || CONFIG_CW1_LORA_FREQ_KHZ == 868300 ||
               CONFIG_CW1_LORA_FREQ_KHZ == 868500, "agreed channels only");
