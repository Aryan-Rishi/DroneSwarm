// main.cpp - COMP0221 Coursework 1 node: boot sequence.
//
// app_main only sets things up, in dependency order, then returns (ESP-IDF
// deletes its task). All the work happens in the tasks it starts:
//
//   task        prio core  rate             role
//   physics      24   1    50 Hz            integrate kinematics (never waits)
//   radio_io     20   0    event / 50 ms    LoRa TX/RX; neighbour table, leader
//   swarm_ctrl   15   1    10 Hz            leader / follower commands
//   telemetry     5   0    2 Hz             MQTT JSON
//   logger        2   0    on demand        the only task that prints
//
// Data paths (all non-blocking for the sender):
//   physics  --xQueueOverwrite(state)-->  radio_io, swarm_ctrl, telemetry (xQueuePeek, 0)
//   swarm_ctrl --xQueueOverwrite(cmd)-->  physics (xQueuePeek, 0)
//   radio_io --copy of the neighbour table, mutex held for one memcpy--> swarm_ctrl
//   everyone --xQueueSend(line, 0)-->     logger (dropped + counted if full)

#include <cstdio>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_idf_version.h"
#include "esp_system.h"
#include "nvs_flash.h"
#include "auth.h"
#include "config.h"
#include "logger.h"
#include "node.h"
#include "physics.h"
#include "radio_task.h"
#include "selftest.h"
#include "seqstore.h"
#include "simnodes.h"
#include "swarm.h"
#include "tasks.h"
#include "telemetry.h"
#include "time_sync.h"
#include "wifi_psk.h"

// Wi-Fi details, broker login (if any) and team key. Every build needs the file:
// the demo build has its own key, but still needs Wi-Fi.
#if __has_include("secrets.h")
#include "secrets.h"
#else
#error "No main/secrets.h. Copy main/secrets.example.h to main/secrets.h and fill it in (README, Secrets)."
#endif

#if CONFIG_CW1_USE_DEMO_KEY
#define NODE_KEY DEMO_KEY
#else
#define NODE_KEY TEAM_KEY
#endif

#ifndef MQTT_USERNAME
#define MQTT_USERNAME NULL
#endif
#ifndef MQTT_PASSWORD
#define MQTT_PASSWORD NULL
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
// (Wi-Fi, and the sequence numbers in seqstore.c). Erasing is a last resort:
// numbers start from 0 again, so it is logged (nvs_erased=1).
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

    node_init();
    log_line("BOOT", "reason=%s nvs_erased=%d idf=%s node_id=%s "
             "team_id=%d freq_mhz=%.1f demo_key=%d attack_build=%d bcast_ms=%d+0..%d tick_hz=%d",
             reset_reason_str(reason), nvs_erased, esp_get_idf_version(), node_id_hex(),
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

    // Reserve sequence numbers now: it writes to flash, which stops both cores
    if (CONFIG_CW1_SEQ_FORCE >= 0) log_line("BOOT", "seq_forced=%d", CONFIG_CW1_SEQ_FORCE);
    if (!seq_init(CONFIG_CW1_SEQ_FORCE)) log_line("BOOT", "seq=off reason=flash_error");

    // 4. Network: started, not waited for. The node flies with or without it, but
    // sends nothing until NTP has set the clock. It starts before physics because
    // the very first Wi-Fi start writes calibration data to flash, which stops
    // both cores for a moment.
    esp_err_t err = wifi_start(WIFI_SSID, WIFI_PASSWORD);
    if (err == ESP_OK) err = time_sync_start(CONFIG_CW1_NTP_SERVER);
    bool net_ok = err == ESP_OK;
    if (err == ESP_ERR_INVALID_ARG) {
        log_line("BOOT", "wifi=off reason=no_details fix=fill_in_WIFI_SSID_in_main/secrets.h");
    } else if (!net_ok) {
        log_line("BOOT", "wifi=off reason=%s", esp_err_to_name(err));
    }
#if !CONFIG_CW1_ATTACK_BUILD
    log_line("BOOT", "broker=%s topic=%s", CONFIG_CW1_BROKER_URI, CONFIG_CW1_MQTT_TOPIC);
#endif

    // 5. Physics, before the tasks that read its state
    phys_t start = swarm_home(node_id());
    log_line("BOOT", "home=%.0f,%.0f,%.0f", (double)start.pos[0], (double)start.pos[1], (double)start.pos[2]);
    physics_start(&start);
    logger_watch("physics", physics_task_handle(), physics_monitor());

    // 6. The other tasks. Without working tags or a key the radio stays off: the
    // node must not send packets that no one can check, or trust ones it cannot.
    bool key_ok = false;
    if (!selftest_run()) {
        log_line("BOOT", "radio=off reason=selftest_failed");
    } else if (!auth_init(NODE_KEY)) {
        log_line("BOOT", "radio=off reason=no_key fix=fill_in_TEAM_KEY_in_main/secrets.h");
    } else {
        key_ok = true;
        radio_start();
        simnodes_start();   // does nothing in normal builds
    }
    tasks_start();
    telemetry_start(net_ok && key_ok, MQTT_USERNAME, MQTT_PASSWORD);
    logger_watch("sys_evt", xTaskGetHandle("sys_evt"), NULL);   // these two log or
    logger_watch("tcpip", xTaskGetHandle("tcpip"), NULL);         // call our code too

    log_line("BOOT", "tasks_started=1 free_heap=%lu", (unsigned long)esp_get_free_heap_size());
    // app_main returns; its task is deleted. Nothing else runs here.
}
