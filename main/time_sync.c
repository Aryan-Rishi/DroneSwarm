#include <sys/time.h>
#include <time.h>
#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "time_sync.h"

static const char *TAG = "time_sync";
static volatile bool s_synced = false;

bool time_is_synced(void)
{
    return s_synced;
}

esp_err_t time_sync_start(const char *server, int timeout_ms)
{
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG(server);
    esp_err_t err = esp_netif_sntp_init(&cfg);
    if (err != ESP_OK) {
        return err;
    }
    err = esp_netif_sntp_sync_wait(pdMS_TO_TICKS(timeout_ms));
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "No reply from time server %s", server);
        return ESP_ERR_TIMEOUT;
    }
    s_synced = true;
    time_t now = time(NULL);
    struct tm utc;
    gmtime_r(&now, &utc);
    char text[32];
    strftime(text, sizeof(text), "%Y-%m-%d %H:%M:%S", &utc);
    ESP_LOGI(TAG, "Time set from %s: %s UTC", server, text);
    return ESP_OK;
}

int64_t time_now_us(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (int64_t)tv.tv_sec * 1000000 + tv.tv_usec;
}
