// keygen - prints a new team key, once, ready to paste into main/secrets.h.
// From Lab06 Ex1.
//
// It is a separate program so that the node's own firmware never contains code
// that prints a key. Run it once per team. Every reset makes a different key.
#include <stdint.h>
#include <stdio.h>
#include "esp_err.h"
#include "esp_event.h"
#include "esp_random.h"
#include "esp_wifi.h"
#include "nvs_flash.h"

// The generator draws on true noise only while the Wi-Fi radio is on. It does
// not need to join a network.
static void radio_on(void)
{
    esp_err_t err = nvs_flash_init();   // Wi-Fi keeps calibration data here
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_start());
}

void app_main(void)
{
    radio_on();

    uint8_t key[16];
    esp_fill_random(key, sizeof(key));

    printf("\nstatic const uint8_t TEAM_KEY[16] = {");
    for (int i = 0; i < 16; i++) printf("%s0x%02x", i ? ", " : " ", key[i]);
    printf(" };\n\n");
}
