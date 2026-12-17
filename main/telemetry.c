// telemetry.c - see telemetry.h
//
// The task never waits for the network. It hands each message to the MQTT
// client's own task, which does the sending. While there is no connection,
// nothing is handed over: after an outage the visualiser needs where the drone
// is now, not a queue of where it was.
//
// The worst case is bounded. If the MQTT task is stuck in the middle of a send,
// it holds the client's lock for up to MQTT_TIMEOUT_MS and this task waits for
// it. Physics, the radio and the controller have higher priorities and never
// use that lock, so they are not affected (Lab05 Ex5).
#include "telemetry.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "config.h"
#include "logger.h"
#include "node.h"
#include "packet_json.h"
#include "period_monitor.h"
#include "physics.h"
#include "seqstore.h"
#include "time_sync.h"
#include "wifi_psk.h"

static period_monitor_t s_mon;

// The attack build publishes its own TRUE telemetry too, so the attacker stays
// visible on the visualiser; only false telemetry / MQTT tampering is off-limits
// (Brief p.5 Note). The replay attack never goes through MQTT (radio_task.cpp).
#include "mqtt_client.h"

// The client sends one message per poll, so a slow poll means a growing queue
#if !defined(CONFIG_MQTT_POLL_READ_TIMEOUT_MS) || CONFIG_MQTT_POLL_READ_TIMEOUT_MS > TELEM_PERIOD_MS / 2
#error "sdkconfig is older than sdkconfig.defaults: delete sdkconfig and build again"
#endif

#if CONFIG_CW1_JSON_NODE_ID_INT
#define NODE_ID_AS  JSON_INT
#elif CONFIG_CW1_JSON_NODE_ID_COLONS
#define NODE_ID_AS  JSON_COLONS
#else
#define NODE_ID_AS  JSON_HEX
#endif
#if CONFIG_CW1_JSON_MAC_TAG_INT
#define MAC_TAG_AS  JSON_INT
#else
#define MAC_TAG_AS  JSON_HEX
#endif

static esp_mqtt_client_handle_t s_client;   // NULL: do not publish
static bool s_started;
static atomic_bool s_up;                    // connected to the broker

// Counters since boot, for the SUM line
static atomic_uint s_conns;                 // successful connections
static struct {
    uint32_t pub, skip, busy, err;          // handed over; no connection or no time; last one not sent yet; failed
    int32_t  enq_max_us;                    // longest hand-over
} s_n;

// Runs in the MQTT client's task
static void on_mqtt_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    const esp_mqtt_event_handle_t e = data;
    if (id == MQTT_EVENT_CONNECTED) {
        // The node only publishes. If it ever subscribes to anything, do it
        // here, because a subscription does not survive a reconnection (Lab05 Ex5).
        atomic_store(&s_up, true);
        log_line("MQTT", "up=1 conns=%u", atomic_fetch_add(&s_conns, 1) + 1);
    } else if (id == MQTT_EVENT_DISCONNECTED) {
        // Also sent after each failed attempt: log only a real loss
        if (atomic_exchange(&s_up, false)) log_line("MQTT", "up=0");
    } else if (id == MQTT_EVENT_ERROR &&
               e->error_handle->error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED) {
        log_line("MQTT", "refused=%d", e->error_handle->connect_return_code);   // 4, 5: login
    }
}

static void mqtt_init(const char *user, const char *password)
{
    // Two clients with the same ID keep disconnecting each other, so use the MAC
    static char client_id[20];
    snprintf(client_id, sizeof(client_id), "cw1-%s", node_id_hex());

    const esp_mqtt_client_config_t cfg = {
        .broker.address.uri = CONFIG_CW1_BROKER_URI,
        .credentials = {
            .client_id = client_id,
            .username = user,
            .authentication.password = password,
        },
        .session.keepalive = MQTT_KEEPALIVE_S,
        .network = { .timeout_ms = MQTT_TIMEOUT_MS, .reconnect_timeout_ms = MQTT_RETRY_MS },
        .task.priority = TELEM_PRIO,
        .outbox.limit = MQTT_OUTBOX_BYTES,
    };
    s_client = esp_mqtt_client_init(&cfg);
    if (!s_client || esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID, on_mqtt_event, NULL) != ESP_OK) {
        s_client = NULL;
        log_line("MQTT", "off=1 reason=bad_config");
    }
}

static void publish(const phys_state_t *s)
{
    if (!s_client) return;
    if (!s_started && wifi_is_connected()) {
        // Not before: every attempt without a network would print errors
        s_started = esp_mqtt_client_start(s_client) == ESP_OK;
        if (s_started) logger_watch("mqtt", xTaskGetHandle("mqtt_task"), NULL);
    }
    if (!wifi_is_connected() || !atomic_load(&s_up) || !time_is_synced()) {
        s_n.skip++;
        return;
    }

    // Never queue behind an unsent message: on a slow network the visualiser would
    // fall further and further behind. Skip instead, and send the newest state next time.
    if (esp_mqtt_client_get_outbox_size(s_client) > 0) {
        s_n.busy++;
        return;
    }

    // seq is that of our last broadcast, not a new one. Anyone who can read the
    // broker can turn this message back into a valid packet. With a seq that has
    // already been used, sending it over LoRa gains them nothing; with a new
    // one, receivers would go on to reject our own next broadcasts as replays.
    packet_t p;
    uint8_t buf[PACKET_BYTES];
    char json[PACKET_JSON_MAX];
    int len = node_packet(s, seq_last(), &p, buf)
                  ? packet_to_json(&p, NODE_ID_AS, MAC_TAG_AS, json, sizeof(json)) : -1;
    if (len < 0) {
        s_n.err++;
        return;
    }

    // QoS 0: a lost state is replaced by the next one half a second later
    int64_t t0 = esp_timer_get_time();
    int r = esp_mqtt_client_enqueue(s_client, CONFIG_CW1_MQTT_TOPIC, json, len, 0, 0, true);
    int32_t took = (int32_t)(esp_timer_get_time() - t0);
    if (took > s_n.enq_max_us) s_n.enq_max_us = took;
    if (r < 0) s_n.err++; else s_n.pub++;
}

static void log_summary(void)
{
    log_line("SUM", "task=mqtt wifi=%d ntp=%d mqtt=%d conns=%u pub=%lu skip=%lu busy=%lu err=%lu enq_max_us=%ld",
             wifi_is_connected(), time_is_synced(), atomic_load(&s_up), atomic_load(&s_conns),
             (unsigned long)s_n.pub, (unsigned long)s_n.skip, (unsigned long)s_n.busy,
             (unsigned long)s_n.err,
             (long)s_n.enq_max_us);
}

static void telemetry_task(void *arg)
{
    TickType_t wake = xTaskGetTickCount();
    int64_t next_sum_us = esp_timer_get_time() + CONFIG_CW1_SUM_PERIOD_MS * 1000LL;

    while (1) {
        BaseType_t delayed = xTaskDelayUntil(&wake, pdMS_TO_TICKS(TELEM_PERIOD_MS));
        pm_release(&s_mon, delayed);

        phys_state_t s;
        if (physics_get(&s)) {
            // Same state as the message, so that the two can be compared
            log_line("STATE", "x=%ld y=%ld z=%ld vx=%ld vy=%ld vz=%ld hdg=%u",
                     (long)s.pos[0], (long)s.pos[1], (long)s.pos[2],
                     (long)s.vel[0], (long)s.vel[1], (long)s.vel[2], s.heading);
            publish(&s);
        }
        if (esp_timer_get_time() >= next_sum_us) {
            next_sum_us += CONFIG_CW1_SUM_PERIOD_MS * 1000LL;
            log_summary();
        }

        pm_done(&s_mon);
    }
}

void telemetry_start(bool do_publish, const char *user, const char *password)
{
    if (do_publish) mqtt_init(user, password);

    TaskHandle_t h;
    pm_init(&s_mon, "telem", TELEM_PERIOD_MS, CONFIG_CW1_SUM_PERIOD_MS);
    BaseType_t ok = xTaskCreatePinnedToCore(telemetry_task, "telemetry", TELEM_STACK, NULL,
                                            TELEM_PRIO, &h, TELEM_CORE);
    configASSERT(ok == pdPASS);
    logger_watch("telem", h, &s_mon);
}
