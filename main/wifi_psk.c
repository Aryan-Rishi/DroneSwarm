#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "lwip/inet.h"
#include "wifi_psk.h"

static const char *TAG = "wifi_psk";
static EventGroupHandle_t s_ev;
#define WIFI_CONNECTED_BIT BIT0

static volatile bool s_connected = false;
static volatile bool s_auto_reconnect = true;

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_connected = false;
        xEventGroupClearBits(s_ev, WIFI_CONNECTED_BIT);
        if (s_auto_reconnect) {
            ESP_LOGW(TAG, "Disconnected, retrying...");
            esp_wifi_connect();
        } else {
            ESP_LOGW(TAG, "Disconnected, auto-reconnect is off");
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *e = (const ip_event_got_ip_t *)data;
        ESP_LOGI(TAG, "Got IP: " IPSTR, IP2STR(&e->ip_info.ip));
        s_connected = true;
        xEventGroupSetBits(s_ev, WIFI_CONNECTED_BIT);
    }
}

esp_err_t wifi_connect_psk(const char *ssid,
                           const char *password,
                           int wait_ip_timeout_ms)
{
    if (!ssid || !password) return ESP_ERR_INVALID_ARG;

    // CW1: NVS is initialised ONCE in app_main (nvs_init_once), before this is
    // called. The Lab5 version initialised (and could ERASE) NVS here, which
    // would wipe the stored sequence-number reservation (Phase E).

    // Netif and default loop. CW1: tolerate a loop that already exists, so
    // other modules (MQTT) can also make sure it is there.
    ESP_ERROR_CHECK(esp_netif_init());
    esp_err_t ret = esp_event_loop_create_default();
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        ESP_ERROR_CHECK(ret);
    }
    esp_netif_create_default_wifi_sta();

    // Wi-Fi init
    wifi_init_config_t wcfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&wcfg));
    // Power save is left at the ESP-IDF default, WIFI_PS_MIN_MODEM.
    // Exercise 2 changes it with esp_wifi_set_ps() after connecting.

    // Create the event group before any event can try to use it
    s_ev = xEventGroupCreate();

    // Events
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL));

    // WPA2-PSK station config
    wifi_config_t cfg = {0};
    // Safe bounded copies
    strncpy((char *)cfg.sta.ssid,     ssid,     sizeof(cfg.sta.ssid));
    strncpy((char *)cfg.sta.password, password, sizeof(cfg.sta.password));
    cfg.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &cfg));
    ESP_ERROR_CHECK(esp_wifi_start());

    // Wait for an IP address
    EventBits_t bits = xEventGroupWaitBits(
        s_ev, WIFI_CONNECTED_BIT, pdFALSE, pdFALSE,
        pdMS_TO_TICKS(wait_ip_timeout_ms > 0 ? wait_ip_timeout_ms : 30000));

    if (!(bits & WIFI_CONNECTED_BIT)) {
        ESP_LOGE(TAG, "Timed out waiting for IP");
        return ESP_ERR_TIMEOUT;
    }
    return ESP_OK;
}

bool wifi_is_connected(void)
{
    return s_connected;
}

void wifi_set_auto_reconnect(bool enable)
{
    s_auto_reconnect = enable;
    if (enable && !s_connected) {
        esp_wifi_connect();   // bring the link back now, not at the next event
    }
}
