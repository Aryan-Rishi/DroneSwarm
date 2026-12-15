// time_sync.c - see time_sync.h
#include "time_sync.h"
#include <stdatomic.h>
#include <sys/time.h>
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "logger.h"

static atomic_bool s_synced;
static const char *s_server;
static int64_t s_offset_us;   // wall clock minus time since boot, after the last correction
static int64_t s_step_us;     // how far the last correction moved the clock

int64_t time_now_us(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (int64_t)tv.tv_sec * 1000000 + tv.tv_usec;
}

bool time_is_synced(void)
{
    return atomic_load(&s_synced);
}

// The clock has just been set. This runs in the TCP/IP task, so it only takes
// notes; on_synced() does the rest.
static void on_clock_set(struct timeval *tv)
{
    int64_t offset = time_now_us() - esp_timer_get_time();
    s_step_us = offset - s_offset_us;
    s_offset_us = offset;
    atomic_store(&s_synced, true);
}

static void on_synced(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    // step_us lets the log tools put the lines from before the first sync on the
    // same timeline. Later steps show how far the clock drifts in an hour.
    log_line("TIME", "synced=1 server=%s step_us=%lld up_ms=%lld",
             s_server, s_step_us, esp_timer_get_time() / 1000);
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);   // the ESP-IDF default
}

static void on_got_ip(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    // With power saving on, the access point can hold back the server's reply
    // for 100 ms or more, and all of that delay would become clock error.
    esp_wifi_set_ps(WIFI_PS_NONE);
    // Ask now. Left alone, the retry delay may have grown to minutes by now.
    esp_netif_sntp_start();
}

esp_err_t time_sync_start(const char *server)
{
    s_server = server;
    s_offset_us = time_now_us() - esp_timer_get_time();

    esp_err_t err = esp_event_handler_register(NETIF_SNTP_EVENT, NETIF_SNTP_TIME_SYNC, on_synced, NULL);
    if (err == ESP_OK) err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_got_ip, NULL);
    if (err != ESP_OK) return err;

    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG(server);
    cfg.wait_for_sync = false;
    cfg.sync_cb = on_clock_set;
    return esp_netif_sntp_init(&cfg);
}
