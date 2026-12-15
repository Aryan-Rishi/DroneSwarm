// seqstore_nvs.c - keeps the sequence number reservation in NVS (see seqstore.h)
//
// Every write is logged as a SEQ line with its duration, as evidence of how
// often flash is written and of how long the two cores may have been held up.
#include "seqstore.h"
#include "esp_err.h"
#include "esp_timer.h"
#include "nvs.h"
#include "sdkconfig.h"
#include "logger.h"

// The rollover test must not touch the real value, or the normal build would
// repeat numbers afterwards
#define KEY (CONFIG_CW1_SEQ_FORCE >= 0 ? "seq_test" : "seq_next")

static nvs_handle_t s_nvs;
static bool s_open;
static unsigned s_writes;   // since boot

static esp_err_t open_nvs(void)
{
    if (s_open) return ESP_OK;
    esp_err_t err = nvs_open("cw1", NVS_READWRITE, &s_nvs);
    s_open = err == ESP_OK;
    return err;
}

seq_read_t seqstore_read(uint16_t *value)
{
    esp_err_t err = open_nvs();
    if (err == ESP_OK) err = nvs_get_u16(s_nvs, KEY, value);
    if (err == ESP_OK) return SEQ_FOUND;
    if (err == ESP_ERR_NVS_NOT_FOUND) return SEQ_EMPTY;
    log_line("SEQ", "ok=0 at=read err=%s", esp_err_to_name(err));
    return SEQ_ERROR;
}

bool seqstore_write(uint16_t value)
{
    int64_t t0 = esp_timer_get_time();
    esp_err_t err = open_nvs();
    if (err == ESP_OK) err = nvs_set_u16(s_nvs, KEY, value);
    if (err == ESP_OK) err = nvs_commit(s_nvs);
    unsigned took = (unsigned)(esp_timer_get_time() - t0);
    if (err != ESP_OK) {
        log_line("SEQ", "ok=0 at=write err=%s", esp_err_to_name(err));
        return false;
    }
    log_line("SEQ", "ok=1 first=%u stored=%u writes=%u write_us=%u",
             (uint16_t)(value - SEQ_BLOCK), value, ++s_writes, took);
    return true;
}
