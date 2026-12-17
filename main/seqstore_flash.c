// seqstore_flash.c - keeps the sequence number reservation in the seqlog
// partition (see seqstore.h for the reservation, seqlog.h for the format)
//
// Every write is logged as a SEQ line with its duration, as evidence of how
// often flash is written and of how long the two cores may have been held up.
#include "seqstore.h"
#include "esp_err.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "nvs.h"
#include "sdkconfig.h"
#include "logger.h"
#include "seqlog.h"

#define SUBTYPE 0x40   // partitions.csv

static const esp_partition_t *s_part;
static seqlog_t s_log;
static esp_err_t s_err;      // the last flash error, for the log
static unsigned s_writes;    // since boot

static bool ok(esp_err_t err)
{
    if (err != ESP_OK) s_err = err;
    return err == ESP_OK;
}

// ---- The log partition ----

static size_t offset(unsigned sector, unsigned word)
{
    return (sector * SEQLOG_WORDS + word) * sizeof(uint32_t);
}

static bool flash_read(unsigned sector, unsigned word, uint32_t *value)
{
    return ok(esp_partition_read(s_part, offset(sector, word), value, sizeof *value));
}

static bool flash_program(unsigned sector, unsigned word, uint32_t value)
{
    return ok(esp_partition_write(s_part, offset(sector, word), &value, sizeof value));
}

static bool flash_erase(unsigned sector)
{
    return ok(esp_partition_erase_range(s_part, offset(sector, 0), SEQLOG_WORDS * sizeof(uint32_t)));
}

// ---- NVS, where the number was kept before ----

static seqlog_result_t nvs_old_read(uint16_t *value)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open("cw1", NVS_READONLY, &nvs);
    if (err == ESP_OK) {
        err = nvs_get_u16(nvs, "seq_next", value);
        nvs_close(nvs);
    }
    if (err == ESP_ERR_NVS_NOT_FOUND) return SEQLOG_EMPTY;
    return ok(err) ? SEQLOG_FOUND : SEQLOG_ERROR;
}

static bool nvs_old_erase(void)
{
    uint16_t value;
    if (nvs_old_read(&value) == SEQLOG_EMPTY) return true;   // the usual case: nothing to write
    nvs_handle_t nvs;
    esp_err_t err = nvs_open("cw1", NVS_READWRITE, &nvs);
    if (err == ESP_OK) {
        err = nvs_erase_key(nvs, "seq_next");
        if (err == ESP_OK) err = nvs_commit(nvs);
        nvs_close(nvs);
    }
    if (!ok(err)) log_line("SEQ", "old_copy=kept err=%s", esp_err_to_name(err));
    return err == ESP_OK;
}

static const seqlog_io_t IO = {
    .read = flash_read,
    .program = flash_program,
    .erase = flash_erase,
    .old_read = nvs_old_read,
    .old_erase = nvs_old_erase,
};

static seqlog_result_t open_log(void)
{
    int64_t t0 = esp_timer_get_time();
    s_err = ESP_OK;
    s_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, SUBTYPE, "seqlog");
    if (!s_part || s_part->size < SEQLOG_SECTORS * SEQLOG_WORDS * sizeof(uint32_t)) {
        s_err = ESP_ERR_NOT_FOUND;   // flashed without the new partition table
        return SEQLOG_ERROR;
    }
    seqlog_result_t result = seqlog_open(&s_log, &IO);
    if (result != SEQLOG_ERROR)
        log_line("SEQ", "open=1 found=%u migrated=%d sector=%u gen=%u next_slot=%u erases=%u open_us=%u",
                 s_log.value, s_log.migrated, s_log.sector, s_log.gen, s_log.next, s_log.erases,
                 (unsigned)(esp_timer_get_time() - t0));
    return result;
}

// ---- The storage for seqstore.c ----

seq_read_t seqstore_read(uint16_t *value)
{
    switch (open_log()) {
    case SEQLOG_FOUND: *value = s_log.value; return SEQ_FOUND;
    case SEQLOG_EMPTY: return SEQ_EMPTY;
    default:
        log_line("SEQ", "ok=0 at=read err=%s", esp_err_to_name(s_err));
        return SEQ_ERROR;
    }
}

bool seqstore_write(uint16_t value)
{
    uint16_t first = value - SEQ_BLOCK;
    if (CONFIG_CW1_SEQ_FORCE >= 0) {
        // The rollover test starts from the same number at every boot, so it has
        // nothing to keep, and it must not touch the normal build's numbers
        log_line("SEQ", "ok=1 first=%u stored=%u writes=%u write_us=0 store=none", first, value, ++s_writes);
        return true;
    }
    int64_t t0 = esp_timer_get_time();
    unsigned erases = s_log.erases;
    s_err = ESP_OK;
    bool done = seqlog_append(&s_log, value);
    unsigned took = (unsigned)(esp_timer_get_time() - t0);
    const char *erased = s_log.erases != erases ? " erase=1" : "";
    if (!done) {
        log_line("SEQ", "ok=0 at=write err=%s slot=%u%s",
                 s_err == ESP_OK ? "read_back" : esp_err_to_name(s_err), s_log.next, erased);
        // Look at what is really in flash before the next try
        if (!s_log.ready) open_log();
        return false;
    }
    log_line("SEQ", "ok=1 first=%u stored=%u writes=%u write_us=%u slot=%u%s",
             first, value, ++s_writes, took, s_log.next - 1, erased);
    return true;
}
