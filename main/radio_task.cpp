// radio_task.cpp - radio_io: LoRa transmit and receive (see radio_task.h)
//
// The task never waits for the radio. It is a small state machine:
//
//   DOWN --radio_up()--> RX --broadcast due, budget allows--> TX
//                        ^                                     |
//                        +-------- packet sent (DIO0) ---------+
//
// DIO0 goes high when a packet has been received (in RX) or sent (in TX). Its
// interrupt wakes the task and passes on the time of the event. The task then
// looks at the level of DIO0 itself, so a missed interrupt only costs time
// (at most RADIO_WAIT_MS), never a stuck radio.
//
// Every wait is at most RADIO_WAIT_MS, so the watchdog is always fed (RT-06).
#include "radio_task.h"
#include <cstring>
#include <RadioLib.h>
#include "EspHal.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_attr.h"
#include "esp_err.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "airtime.h"
#include "config.h"
#include "logger.h"

static EspHal s_hal(PIN_SPI_SCK, PIN_SPI_MISO, PIN_SPI_MOSI);
static Module s_module(&s_hal, PIN_LORA_CS, PIN_LORA_DIO0, PIN_LORA_RST, PIN_LORA_DIO1);
static SX1276 s_lora(&s_module);

enum radio_state_t { DOWN, RX, TX };

static TaskHandle_t  s_task;
static radio_state_t s_state = DOWN;
static airtime_t     s_budget;
static uint8_t       s_node_id[6];

// When things are due (esp_timer time)
static int64_t s_next_init_us;     // DOWN: next attempt to start the radio
static int64_t s_next_bcast_us;    // next broadcast
static int64_t s_tx_deadline_us;   // TX: give up waiting for "packet sent"

// The transmission in progress
static int64_t  s_tx_start_us, s_prev_tx_start_us;
static uint32_t s_tx_toa_us;
static uint16_t s_seq;             // Phase E: replaced by the NVS-backed counter

// Counters since boot, for the SUM line
static struct {
    uint32_t tx, skip, tx_err, rx, rej, log_hidden;
    uint64_t air_us;               // measured time on air
} s_n;

// ---- Interrupt ---------------------------------------------------------------

// DIO0 rose. The notification value is the low 32 bits of the time, so waking
// the task and passing the timestamp is a single atomic step.
static void IRAM_ATTR on_dio0()
{
    BaseType_t woken = pdFALSE;
    xTaskNotifyFromISR(s_task, (uint32_t)esp_timer_get_time(), eSetValueWithOverwrite, &woken);
    portYIELD_FROM_ISR(woken);
}

// ---- Test frame (Phase B only) -----------------------------------------------

// Same length as the real packet, with team_id, node_id and seq in their agreed
// places, so airtime and delivery figures carry over. Version 0 marks it as NOT
// a state packet: other teams' nodes reject it at their version check.
// The other bytes are a pattern derived from seq, so the receiver can check them.
static const uint8_t TEST_VERSION = 0;
enum { OFS_VERSION = 0, OFS_TEAM = 2, OFS_NODE = 3, OFS_SEQ = 9, OFS_PATTERN = 11 };

static uint8_t pattern(int i, uint16_t seq) { return (uint8_t)(i * 31 + seq); }

static void test_frame_pack(uint8_t *b, uint16_t seq)
{
    b[OFS_VERSION] = TEST_VERSION;
    b[1] = 0;   // flags
    b[OFS_TEAM] = TEAM_ID;
    memcpy(b + OFS_NODE, s_node_id, 6);
    b[OFS_SEQ] = seq >> 8;          // big-endian
    b[OFS_SEQ + 1] = seq & 0xff;
    for (int i = OFS_PATTERN; i < LORA_PACKET_BYTES; i++) b[i] = pattern(i, seq);
}

// Returns NULL if the frame is one of ours, or the reason it is rejected
static const char *test_frame_check(const uint8_t *b, size_t len, uint16_t *seq)
{
    if (len != LORA_PACKET_BYTES)       return "LEN";   // before reading anything
    if (b[OFS_VERSION] != TEST_VERSION) return "VER";
    if (b[OFS_TEAM] != TEAM_ID)         return "TEAM";
    *seq = (uint16_t)(b[OFS_SEQ] << 8 | b[OFS_SEQ + 1]);
    for (int i = OFS_PATTERN; i < LORA_PACKET_BYTES; i++) {
        if (b[i] != pattern(i, *seq))   return "DATA";
    }
    return NULL;
}

// ---- Radio -------------------------------------------------------------------

static void radio_down(const char *why, int code, int retry_ms)
{
    log_line("RADIO", "up=0 at=%s code=%d retry_ms=%d", why, code, retry_ms);
    s_state = DOWN;
    s_next_init_us = esp_timer_get_time() + retry_ms * 1000LL;
}

// Listen for packets. Also used after each packet, to reset the FIFO pointers.
// The receiver is off only while a few registers are written, which is short
// compared with the 6.3 ms preamble at the start of every packet.
static void enter_rx()
{
    int16_t err = s_lora.startReceive();
    if (err != RADIOLIB_ERR_NONE) {
        radio_down("start_rx", err, RADIO_RETRY_MS);
        return;
    }
    s_state = RX;
}

// Reset the chip and apply the class-agreed settings (CW1_Context §3.1)
static void radio_up()
{
    int16_t err = s_lora.begin(LORA_FREQ_MHZ, LORA_BW_KHZ, LORA_SF, LORA_CR, LORA_SYNC_WORD,
                               LORA_POWER_DBM, LORA_PREAMBLE, LORA_GAIN);
    if (err == RADIOLIB_ERR_NONE) err = s_lora.explicitHeader();
    if (err == RADIOLIB_ERR_NONE) err = s_lora.setCRC(LORA_CRC_ON);
    if (err != RADIOLIB_ERR_NONE) {
        radio_down("begin", err, RADIO_RETRY_MS);
        return;
    }
    s_lora.setDio0Action(on_dio0, RISING);
    enter_rx();
    if (s_state != RX) return;

    // RadioLib rounds the airtime UP to a whole millisecond (46.2 -> 47 ms)
    log_line("RADIO", "up=1 freq_mhz=%.1f bw_khz=%.0f sf=%d cr=4/%d dbm=%d sync=0x%02x "
             "preamble=%d crc=%d len=%d toa_us=%lu",
             (double)LORA_FREQ_MHZ, (double)LORA_BW_KHZ, LORA_SF, LORA_CR, LORA_POWER_DBM,
             LORA_SYNC_WORD, LORA_PREAMBLE, LORA_CRC_ON, LORA_PACKET_BYTES,
             (unsigned long)s_lora.getTimeOnAir(LORA_PACKET_BYTES));
}

// ---- Receive -----------------------------------------------------------------

// At most RADIO_LOG_PER_S lines a second, so a flood cannot fill the log queue
static bool may_log_packet(int64_t now)
{
    static int64_t window_us;
    static int lines;
    if (now - window_us >= 1000000) {
        window_us = now;
        lines = 0;
    }
    if (lines < RADIO_LOG_PER_S) {
        lines++;
        return true;
    }
    s_n.log_hidden++;
    return false;
}

static void receive_packet(int64_t now)
{
    static uint8_t buf[RADIOLIB_SX127X_MAX_PACKET_LENGTH];
    size_t len = s_lora.getPacketLength();
    if (len > sizeof(buf)) len = sizeof(buf);
    int16_t err = s_lora.readData(buf, len);
    float rssi = s_lora.getRSSI();
    float snr = s_lora.getSNR();
    enter_rx();   // listen again before spending time on this packet

    uint16_t seq = 0;
    const char *reason = err == RADIOLIB_ERR_CRC_MISMATCH        ? "CRC"
                       : err == RADIOLIB_ERR_LORA_HEADER_DAMAGED ? "NOCRC"   // sent without a CRC
                       : err != RADIOLIB_ERR_NONE                ? "RADIO"
                       : test_frame_check(buf, len, &seq);
    if (reason) {
        s_n.rej++;
        if (may_log_packet(now)) {
            log_line("REJ", "reason=%s len=%u rssi=%.1f snr=%.1f",
                     reason, (unsigned)len, (double)rssi, (double)snr);
        }
        return;
    }
    s_n.rx++;
    if (may_log_packet(now)) {
        const uint8_t *id = buf + OFS_NODE;
        log_line("RX", "from=%02x%02x%02x%02x%02x%02x seq=%u len=%u rssi=%.1f snr=%.1f",
                 id[0], id[1], id[2], id[3], id[4], id[5], seq, (unsigned)len,
                 (double)rssi, (double)snr);
    }
}

// ---- Transmit ----------------------------------------------------------------

// The interval plus uniform random jitter, so nodes do not stay in step
static int64_t bcast_delay_us()
{
    uint32_t jitter_us = esp_random() % (BCAST_JITTER_MS * 1000UL + 1);
    return BCAST_INTERVAL_MS * 1000LL + jitter_us;
}

static void start_broadcast(int64_t now)
{
    s_next_bcast_us = now + bcast_delay_us();

    // The budget decides first. A skipped broadcast is not sent late: by the
    // next slot there is a newer state to send instead.
    s_tx_toa_us = s_lora.getTimeOnAir(LORA_PACKET_BYTES);
    if (!airtime_try_spend(&s_budget, now, s_tx_toa_us)) {
        s_n.skip++;
        log_line("SKIP", "need_us=%lu credit_us=%.0f", (unsigned long)s_tx_toa_us,
                 airtime_credit_us(&s_budget, now));
        return;
    }

    uint8_t frame[LORA_PACKET_BYTES];
    test_frame_pack(frame, s_seq);

    // Load the packet, then start the transmitter: two steps, so that the
    // measured airtime does not include loading it.
    RadioModeConfig_t cfg = {};
    cfg.transmit.data = frame;
    cfg.transmit.len = sizeof(frame);
    int16_t err = s_lora.stageMode(RADIOLIB_RADIO_MODE_TX, &cfg);
    s_tx_start_us = esp_timer_get_time();
    if (err == RADIOLIB_ERR_NONE) err = s_lora.launchMode();
    if (err != RADIOLIB_ERR_NONE) {
        s_n.tx_err++;   // the credit stays spent: better to send too little
        radio_down("start_tx", err, RADIO_RETRY_MS);
        return;
    }
    s_state = TX;
    s_tx_deadline_us = s_tx_start_us + 2 * (int64_t)s_tx_toa_us;
}

// The packet has left (ok), or DIO0 never said so (!ok)
static void end_broadcast(int64_t end_us, bool ok)
{
    uint32_t air_us = (uint32_t)(end_us - s_tx_start_us);
    s_n.air_us += air_us;   // counted either way: the transmitter may have been on
    if (ok) s_n.tx++; else s_n.tx_err++;

    log_line("TX", "seq=%u len=%d ok=%d toa_us=%lu air_us=%lu gap_ms=%lld credit_ms=%.0f",
             s_seq, LORA_PACKET_BYTES, ok, (unsigned long)s_tx_toa_us, (unsigned long)air_us,
             s_prev_tx_start_us ? (s_tx_start_us - s_prev_tx_start_us) / 1000 : 0LL,
             airtime_credit_us(&s_budget, esp_timer_get_time()) / 1000);
    s_prev_tx_start_us = s_tx_start_us;
    s_seq++;

    if (!ok) {
        radio_down("tx_timeout", 0, 0);   // reset the chip now, to be sure it stops sending
        return;
    }
    s_lora.finishTransmit();
    enter_rx();
}

// ---- Task --------------------------------------------------------------------

static void log_summary(int64_t now)
{
    log_line("SUM", "task=radio up=%d tx=%lu skip=%lu tx_err=%lu rx=%lu rej=%lu hidden=%lu "
             "air_ms=%llu duty_pct=%.3f credit_ms=%.0f",
             s_state != DOWN, (unsigned long)s_n.tx, (unsigned long)s_n.skip,
             (unsigned long)s_n.tx_err, (unsigned long)s_n.rx, (unsigned long)s_n.rej,
             (unsigned long)s_n.log_hidden, (unsigned long long)(s_n.air_us / 1000),
             100.0 * (double)s_n.air_us / (double)now, airtime_credit_us(&s_budget, now) / 1000);
}

// Sleep until DIO0 rises, `until_us` arrives or RADIO_WAIT_MS passes.
// Returns the time of the interrupt, or 0 if there was none.
static int64_t wait_for_event(int64_t until_us)
{
    int64_t ms = (until_us - esp_timer_get_time() + 999) / 1000;
    if (ms < 1) ms = 1;   // always let lower-priority tasks run
    if (ms > RADIO_WAIT_MS) ms = RADIO_WAIT_MS;

    uint32_t stamp;
    if (xTaskNotifyWait(0, 0, &stamp, pdMS_TO_TICKS(ms)) != pdTRUE) return 0;
    int64_t now = esp_timer_get_time();
    return now - (uint32_t)((uint32_t)now - stamp);   // back to 64 bits
}

static void radio_io_task(void *arg)
{
    ESP_ERROR_CHECK(esp_task_wdt_add(NULL));
    s_task = xTaskGetCurrentTaskHandle();
    ESP_ERROR_CHECK(esp_read_mac(s_node_id, ESP_MAC_WIFI_STA));

    int64_t now = esp_timer_get_time();
    int64_t next_sum_us = now + CONFIG_CW1_SUM_PERIOD_MS * 1000LL;
    airtime_init(&s_budget, now);
    s_next_bcast_us = now + bcast_delay_us();   // jittered too: boards may boot together
    radio_up();

    while (1) {
        int64_t event_us = wait_for_event(s_state == DOWN ? s_next_init_us :
                                          s_state == TX   ? s_tx_deadline_us : s_next_bcast_us);
        esp_task_wdt_reset();
        now = esp_timer_get_time();
        bool dio0 = s_state != DOWN && gpio_get_level((gpio_num_t)PIN_LORA_DIO0);

        if (s_state == DOWN) {
            if (now >= s_next_init_us) radio_up();
        } else if (s_state == TX) {
            // An interrupt from before this transmission says nothing about it
            if (dio0) end_broadcast(event_us > s_tx_start_us ? event_us : now, true);
            else if (now >= s_tx_deadline_us) end_broadcast(now, false);
        } else if (dio0) {
            receive_packet(now);
        }

        // After any packet that was waiting, so a due broadcast never destroys it
        if (s_state == RX && now >= s_next_bcast_us) start_broadcast(now);

        if (now >= next_sum_us) {
            next_sum_us += CONFIG_CW1_SUM_PERIOD_MS * 1000LL;
            log_summary(now);
        }
    }
}

void radio_start(void)
{
    TaskHandle_t h;
    BaseType_t ok = xTaskCreatePinnedToCore(radio_io_task, "radio_io", RADIO_STACK, NULL,
                                            RADIO_PRIO, &h, RADIO_CORE);
    configASSERT(ok == pdPASS);
    logger_watch("radio_io", h, NULL);
}
