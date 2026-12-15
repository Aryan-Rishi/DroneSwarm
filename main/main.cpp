// main.cpp - COMP0221 Coursework 1 node: boot sequence.
//
// app_main only sets things up, in dependency order, then returns (ESP-IDF
// deletes its task). All the work happens in the tasks it starts:
//
//   task        prio core  rate             role
//   physics      24   1    50 Hz            integrate kinematics (never waits)
//   radio_io     20   0    event / 50 ms    LoRa TX/RX; neighbour table   [Phase E]
//   swarm_ctrl   15   1    10 Hz            leader / follower commands    [Phase F]
//   telemetry     5   0    2 Hz             MQTT JSON                     [Phase D]
//   logger        2   0    on demand        the only task that prints
//
// Data paths (all non-blocking for the sender):
//   physics  --xQueueOverwrite(state)-->  radio_io, swarm_ctrl, telemetry (xQueuePeek, 0)
//   swarm_ctrl --xQueueOverwrite(cmd)-->  physics (xQueuePeek, 0)
//   everyone --xQueueSend(line, 0)-->     logger (dropped + counted if full)

#include <cstdio>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_idf_version.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "nvs_flash.h"
#include "auth.h"
#include "config.h"
#include "logger.h"
#include "physics.h"
#include "radio_task.h"
#include "selftest.h"
#include "tasks.h"

// The packet key. The demo build uses the published key and needs no secrets.h.
#if CONFIG_CW1_USE_DEMO_KEY
#define NODE_KEY DEMO_KEY
#elif __has_include("secrets.h")
#include "secrets.h"
#define NODE_KEY TEAM_KEY
#else
#error "No main/secrets.h. Copy main/secrets.example.h to main/secrets.h and fill it in (README, Secrets)."
#endif

static const char *reset_reason_str(esp_reset_reason_t r)
{
    switch (r) {
    case ESP_RST_POWERON:   return "POWERON";
    case ESP_RST_EXT:       return "EXT";
    case ESP_RST_SW:        return "SW";
    case ESP_RST_PANIC:     return "PANIC";
    case ESP_RST_INT_WDT:   return "INT_WDT";
    case ESP_RST_TASK_WDT:  return "TASK_WDT";
    case ESP_RST_WDT:       return "WDT";
    case ESP_RST_DEEPSLEEP: return "DEEPSLEEP";
    case ESP_RST_BROWNOUT:  return "BROWNOUT";
    case ESP_RST_SDIO:      return "SDIO";
    default:                return "UNKNOWN";
    }
}

// NVS is initialised exactly once, here, before anything that uses it
// (Wi-Fi in Phase D, the sequence-number store in Phase E). Erasing is a last
// resort: it loses the stored seq reservation, so it is logged loudly.
static bool nvs_init_once()
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
        return true;   // erased
    }
    ESP_ERROR_CHECK(err);
    return false;
}

extern "C" void app_main(void)
{
    // 1. Why did we (re)boot? Printed before anything else can fail (SEC-13).
    esp_reset_reason_t reason = esp_reset_reason();

    // 2. Persistent storage
    bool nvs_erased = nvs_init_once();

    // 3. Logging, so everything after this is timestamped and non-blocking
    logger_start();

    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);   // node_id source (G7: to be agreed)
    log_line("BOOT", "reason=%s nvs_erased=%d idf=%s node_id=%02x%02x%02x%02x%02x%02x "
             "team_id=%d freq_mhz=%.1f demo_key=%d attack_build=%d bcast_ms=%d+0..%d tick_hz=%d",
             reset_reason_str(reason), nvs_erased, esp_get_idf_version(),
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
             TEAM_ID, (double)LORA_FREQ_MHZ,
#if CONFIG_CW1_USE_DEMO_KEY
             1,
#else
             0,
#endif
#if CONFIG_CW1_ATTACK_BUILD
             1,
#else
             0,
#endif
             BCAST_INTERVAL_MS, BCAST_JITTER_MS, (int)configTICK_RATE_HZ);

    // Phase D goes here: Wi-Fi connect, then NTP (time_sync_start), so that
    // log timestamps and packet ts_s/ts_ms are real Unix time.

    // 4. Physics first: everything else reads its state
    phys_t start = {};
    start.pos[0] = start.pos[1] = start.pos[2] = PHYS_CUBE_MM / 2;   // centre of the cube
    start.heading = 0;                                                // facing +x
    physics_start(&start);
    logger_watch("physics", physics_task_handle(), physics_monitor());

    // 5. The other tasks. Without working tags or a key the radio stays off: the
    // node must not send packets that no one can check, or trust ones it cannot.
    if (!selftest_run()) {
        log_line("BOOT", "radio=off reason=selftest_failed");
    } else if (!auth_init(NODE_KEY)) {
        log_line("BOOT", "radio=off reason=no_key fix=fill_in_TEAM_KEY_in_main/secrets.h");
    } else {
        radio_start();
    }
    tasks_start();

    log_line("BOOT", "tasks_started=1 free_heap=%lu", (unsigned long)esp_get_free_heap_size());
    // app_main returns; its task is deleted. Nothing else runs here.
}
