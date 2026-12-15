// wifi_psk.c - see wifi_psk.h
#include "wifi_psk.h"
#include <stdatomic.h>
#include <string.h>
#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "config.h"
#include "logger.h"

static const char *TAG = "wifi_psk";
static atomic_bool s_connected;
static esp_timer_handle_t s_retry_timer;
static int s_retry_ms = WIFI_RETRY_MIN_MS;   // only the event task uses it

// Try again in a while, waiting longer each time up to a limit. Each attempt
// scans for the network, which costs energy and air time on the Wi-Fi channel.
static void retry_later(void)
{
    esp_timer_start_once(s_retry_timer, s_retry_ms * 1000LL);   // no effect if already running
}

static void on_retry_timer(void *arg)
{
    if (atomic_load(&s_connected)) return;
    // If the attempt starts, its result arrives as an event. If it cannot even
    // start there is no event, so the next attempt has to be arranged here.
    if (esp_wifi_connect() != ESP_OK) retry_later();
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (esp_wifi_connect() != ESP_OK) retry_later();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        // Also the result of an attempt that failed
        const wifi_event_sta_disconnected_t *e = data;
        atomic_store(&s_connected, false);
        log_line("WIFI", "up=0 reason=%d retry_ms=%d", e->reason, s_retry_ms);
        retry_later();
        s_retry_ms = s_retry_ms * 2 < WIFI_RETRY_MAX_MS ? s_retry_ms * 2 : WIFI_RETRY_MAX_MS;
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *e = data;
        atomic_store(&s_connected, true);
        s_retry_ms = WIFI_RETRY_MIN_MS;
        log_line("WIFI", "up=1 ip=" IPSTR, IP2STR(&e->ip_info.ip));
    }
}

esp_err_t wifi_start(const char *ssid, const char *password)
{
    if (!ssid || !password || ssid[0] == '\0' || ssid[0] == '<') return ESP_ERR_INVALID_ARG;

    // The driver's own messages include the network name
    esp_log_level_set("wifi", ESP_LOG_WARN);

    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "netif");
    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_ERR_INVALID_STATE) ESP_RETURN_ON_ERROR(err, TAG, "event loop");   // may exist already
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&init), TAG, "init");
    // Keep the name and password out of flash storage: they are already in the
    // firmware, and flash writes briefly stop both cores.
    ESP_RETURN_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), TAG, "storage");

    const esp_timer_create_args_t timer = { .callback = on_retry_timer, .name = "wifi_retry" };
    ESP_RETURN_ON_ERROR(esp_timer_create(&timer, &s_retry_timer), TAG, "timer");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL),
                        TAG, "wifi events");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL),
                        TAG, "ip events");

    wifi_config_t cfg = { 0 };
    // Bounded copies. A name or password that fills its field has no final zero,
    // which the driver accepts.
    strncpy((char *)cfg.sta.ssid, ssid, sizeof(cfg.sta.ssid));
    strncpy((char *)cfg.sta.password, password, sizeof(cfg.sta.password));
    cfg.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;

    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "mode");
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_STA, &cfg), TAG, "config");
    return esp_wifi_start();   // WIFI_EVENT_STA_START follows, and starts the first attempt
}

bool wifi_is_connected(void)
{
    return atomic_load(&s_connected);
}
