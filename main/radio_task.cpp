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
#include <cstdio>
#include <cstring>
#include <RadioLib.h>
#include "EspHal.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_attr.h"
#include "esp_err.h"
#include "esp_random.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "driver/gpio.h"
#include "airtime.h"
#include "config.h"
#include "logger.h"
#include "neighbours.h"
#include "node.h"
#include "packet.h"
#include "physics.h"
#include "replay.h"
#include "seqstore.h"
#include "time_sync.h"

static EspHal s_hal(PIN_SPI_SCK, PIN_SPI_MISO, PIN_SPI_MOSI);
static Module s_module(&s_hal, PIN_LORA_CS, PIN_LORA_DIO0, PIN_LORA_RST, PIN_LORA_DIO1);
static SX1276 s_lora(&s_module);

enum radio_state_t { DOWN, RX, TX };

static TaskHandle_t  s_task;
static radio_state_t s_state = DOWN;
static airtime_t     s_budget;

// When things are due (esp_timer time)
static int64_t s_next_init_us;     // DOWN: next attempt to start the radio
static int64_t s_next_bcast_us;    // next broadcast
static int64_t s_tx_deadline_us;   // TX: give up waiting for "packet sent"

// The transmission in progress
static int64_t  s_tx_start_us, s_prev_tx_start_us;
static uint32_t s_tx_toa_us;
static uint16_t s_tx_seq;

// Who we hear. Only this task uses these two.
static replay_t     s_replay;
static neighbours_t s_table;

// The copy for other tasks. The mutex is held only while copying.
static neighbours_t s_shared;
static SemaphoreHandle_t s_shared_lock;
static bool s_shared_old;          // s_table has changed since it was copied

// Counters since boot, for the SUM line
static struct {
    uint32_t tx, skip, no_time, tx_err, rx, rej, log_hidden, table_full;
    uint64_t air_us;               // measured time on air
} s_n;

#if CONFIG_CW1_ATTACK_BUILD
// Replay attack: record one frame heard on air and retransmit it on its own
// schedule, on top of the node's ordinary broadcast (both share the budget). The
// attacker stays a normal, visible swarm member; only the replay is the attack.
static uint8_t  s_capture[PACKET_BYTES];   // the last well-formed frame from another node
static uint16_t s_capture_seq;
static bool     s_have_capture;
static bool     s_attack_active;           // toggled by the BOOT button
static uint32_t s_attack_sent;
static bool     s_btn_up = true;           // BOOT button released (GPIO0 pulled up)
static int64_t  s_next_replay_us;          // when the next replay is due
static bool     s_tx_is_replay;            // the transmission in progress is a replay
#endif

// ---- Interrupt ---------------------------------------------------------------

// DIO0 rose. The notification value is the low 32 bits of the time, so waking
// the task and passing the timestamp is a single atomic step.
static void IRAM_ATTR on_dio0()
{
    BaseType_t woken = pdFALSE;
    xTaskNotifyFromISR(s_task, (uint32_t)esp_timer_get_time(), eSetValueWithOverwrite, &woken);
    portYIELD_FROM_ISR(woken);
}

// ---- Packet --------------------------------------------------------------------

static_assert(PACKET_BYTES == LORA_PACKET_BYTES);

static void id_to_hex(const uint8_t id[6], char hex[13])
{
    snprintf(hex, 13, "%02x%02x%02x%02x%02x%02x", id[0], id[1], id[2], id[3], id[4], id[5]);
}

// Our state now, as a tagged packet. Uses up a sequence number even if the
// packet is then not sent: a number must never be used twice.
// Returns NULL, or what went wrong.
static const char *build_packet(uint8_t buf[PACKET_BYTES])
{
    phys_state_t s;
    packet_t p;
    if (!physics_get(&s)) return "no_state";       // physics has not run yet
    if (!seq_take(&s_tx_seq)) return "seq_store";   // flash failed
    return node_packet(&s, s_tx_seq, &p, buf) ? NULL : "tag";
}

// The exact bytes sent, so that a receiver's decoding can be checked against
// them (tools/check_packets.py)
static void log_packet(const uint8_t buf[PACKET_BYTES])
{
    char hex[2 * PACKET_BYTES + 1];
    for (int i = 0; i < PACKET_BYTES; i++) snprintf(hex + 2 * i, 3, "%02x", buf[i]);
    log_line("PKT", "seq=%u hex=%s", s_tx_seq, hex);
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

// ---- Neighbours --------------------------------------------------------------

// Give other tasks the latest table. If one of them is copying it right now and
// takes too long, try again at the next wake.
static void share_table()
{
    if (xSemaphoreTake(s_shared_lock, pdMS_TO_TICKS(NB_COPY_WAIT_MS)) != pdTRUE) return;
    memcpy(&s_shared, &s_table, sizeof(s_shared));
    xSemaphoreGive(s_shared_lock);
    s_shared_old = false;
}

bool radio_get_neighbours(neighbours_t *out)
{
    if (!s_shared_lock || xSemaphoreTake(s_shared_lock, pdMS_TO_TICKS(NB_COPY_WAIT_MS)) != pdTRUE) return false;
    memcpy(out, &s_shared, sizeof(*out));
    xSemaphoreGive(s_shared_lock);
    return true;
}

static void update_leader()
{
    char old_id[13], new_id[13];
    id_to_hex(s_table.leader, old_id);
    if (!neighbours_select_leader(&s_table)) return;
    id_to_hex(s_table.leader, new_id);
    log_line("LEADER", "old=%s new=%s self=%d", old_id, new_id,
             memcmp(s_table.leader, s_table.self, 6) == 0);
}

static void update_table(const packet_t *p, int64_t now, float rssi, float snr)
{
    nb_update_t r = neighbours_update(&s_table, p, now, rssi, snr, NULL);
    if (r == NB_FULL) {
        s_n.table_full++;
        return;
    }
    if (r != NB_KNOWN) {
        char id[13];
        id_to_hex(p->node_id, id);
        log_line("NEW", "id=%s back=%d seq=%u active=%d", id, r == NB_BACK, p->seq,
                 neighbours_active(&s_table));
    }
    update_leader();
    s_shared_old = true;
}

static void expire_neighbours(int64_t now)
{
    bool changed = false;
    while (const neighbour_t *n = neighbours_expire(&s_table, now)) {
        char id[13];
        id_to_hex(n->state.node_id, id);
        log_line("GONE", "id=%s silent_ms=%lld limit_ms=%lld interval_ms=%lu rx=%lu missed=%lu active=%d",
                 id, (now - n->heard_us) / 1000, neighbour_timeout_us(n) / 1000,
                 (unsigned long)n->interval_ms, (unsigned long)n->rx, (unsigned long)n->missed,
                 neighbours_active(&s_table));
        changed = true;
    }
    if (!changed) return;
    update_leader();
    s_shared_old = true;
}

static void log_neighbours(int64_t now)
{
    for (int i = 0; i < NB_MAX; i++) {
        const neighbour_t *n = &s_table.nb[i];
        if (!n->active) continue;
        char id[13];
        id_to_hex(n->state.node_id, id);
        log_line("NBR", "id=%s age_ms=%lld interval_ms=%lu rx=%lu missed=%lu rssi=%.1f snr=%.1f",
                 id, (now - n->heard_us) / 1000, (unsigned long)n->interval_ms, (unsigned long)n->rx,
                 (unsigned long)n->missed, (double)n->rssi, (double)n->snr);
    }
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

// Is this correctly tagged packet new, and from someone else? Returns NULL if
// so, else the reason to reject it.
static const char *check_fresh(const packet_t *p, int64_t now_ms, bool *restarted)
{
    if (memcmp(p->node_id, node_id(), 6) == 0) return "SELF";   // our own, sent back to us
    // Our replay windows are empty after a reboot, so until NTP has set the clock
    // there is nothing to tell a new packet from a recorded one.
    if (!time_is_synced()) return "NOTIME";
    replay_result_t r = replay_check(&s_replay, p, now_ms);
    *restarted = r == REPLAY_RESTART;
    return replay_accepted(r) ? NULL : r == REPLAY_SKEW ? "SKEW" : "REPLAY";
}

// Check a packet, log it, and if it is good put its sender in the table. err is
// RadioLib's verdict on the reception.
static void handle_packet(const uint8_t *buf, size_t len, int16_t err, float rssi, float snr, int64_t now)
{
    packet_t p;
    const char *reason = NULL;
    bool restarted = false;
    bool decoded = false;          // p is filled in, and its sender has the key
    int64_t age_ms = 0;            // arrival minus the sender's ts
    if (err == RADIOLIB_ERR_CRC_MISMATCH)             reason = "CRC";
    else if (err == RADIOLIB_ERR_LORA_HEADER_DAMAGED) reason = "NOCRC";   // sent without a CRC
    else if (err != RADIOLIB_ERR_NONE)                reason = "RADIO";
    else {
        packet_result_t r = unpack_state(buf, len, TEAM_ID, &p);
        if (r != PACKET_OK) reason = packet_result_str(r);
        else {
            decoded = true;
            int64_t now_ms = time_now_us() / 1000;
            age_ms = now_ms - packet_ts_ms(&p);
            reason = check_fresh(&p, now_ms, &restarted);
        }
    }

    char from[13];
    if (reason) {
        s_n.rej++;
        if (!may_log_packet(now)) return;
        if (decoded) {
            id_to_hex(p.node_id, from);
            log_line("REJ", "reason=%s len=%u rssi=%.1f snr=%.1f claims=%s ver=%u team=%u seq=%u age_ms=%lld",
                     reason, (unsigned)len, (double)rssi, (double)snr, from, p.version, p.team_id,
                     p.seq, age_ms);
        } else if (err == RADIOLIB_ERR_NONE && len == PACKET_BYTES) {
            // Only what the packet claims: anyone could have written these bytes.
            // After a CRC error they are damaged, and identify no one.
            id_to_hex(buf + PACKET_OFS_NODE, from);
            log_line("REJ", "reason=%s len=%u rssi=%.1f snr=%.1f claims=%s ver=%u team=%u",
                     reason, (unsigned)len, (double)rssi, (double)snr, from,
                     buf[PACKET_OFS_VERSION], buf[PACKET_OFS_TEAM]);
        } else {
            log_line("REJ", "reason=%s len=%u rssi=%.1f snr=%.1f",
                     reason, (unsigned)len, (double)rssi, (double)snr);
        }
        return;
    }
    s_n.rx++;
    if (may_log_packet(now)) {
        id_to_hex(p.node_id, from);
        log_line("RX", "from=%s seq=%u ts=%lu.%03u pos=%lu,%lu,%lu vel=%ld,%ld,%ld hdg=%u "
                 "flags=%u rssi=%.1f snr=%.1f age_ms=%lld",
                 from, p.seq, (unsigned long)p.ts_s, p.ts_ms,
                 (unsigned long)p.pos_mm[0], (unsigned long)p.pos_mm[1], (unsigned long)p.pos_mm[2],
                 (long)p.vel_mms[0], (long)p.vel_mms[1], (long)p.vel_mms[2], p.heading_cd,
                 p.flags, (double)rssi, (double)snr, age_ms);
    }
    if (restarted) {
        id_to_hex(p.node_id, from);
        log_line("RESTART", "id=%s seq=%u", from, p.seq);   // it lost its numbers in a reboot
    }
    update_table(&p, now, rssi, snr);
}

#if CONFIG_CW1_ATTACK_BUILD
// Keep the most recent well-formed frame from another node of our team, to
// replay it later. The tag is not checked and the bytes are never altered: the
// attacker resends exactly what it heard, so it needs no key.
static void attack_capture(const uint8_t *buf, size_t len)
{
    if (len != PACKET_BYTES) return;
    if (buf[PACKET_OFS_VERSION] != PACKET_VERSION) return;
    if (buf[PACKET_OFS_TEAM] != TEAM_ID) return;
    if (memcmp(buf + PACKET_OFS_NODE, node_id(), 6) == 0) return;   // our own
    uint16_t seq = (uint16_t)((buf[9] << 8) | buf[10]);
    bool note = !s_have_capture || seq != s_capture_seq;
    memcpy(s_capture, buf, PACKET_BYTES);
    s_capture_seq = seq;
    s_have_capture = true;
    if (note) {
        char from[13];
        id_to_hex(buf + PACKET_OFS_NODE, from);
        log_line("ATTACK", "event=capture from=%s seq=%u", from, seq);
    }
}
#endif

static void receive_packet(int64_t now)
{
    static uint8_t buf[RADIOLIB_SX127X_MAX_PACKET_LENGTH];
    size_t len = s_lora.getPacketLength();
    if (len > sizeof(buf)) len = sizeof(buf);
    int16_t err = s_lora.readData(buf, len);
    float rssi = s_lora.getRSSI();
    float snr = s_lora.getSNR();
    enter_rx();   // listen again before spending time on this packet
#if CONFIG_CW1_ATTACK_BUILD
    if (err == RADIOLIB_ERR_NONE) attack_capture(buf, len);
#endif
    handle_packet(buf, len, err, rssi, snr, now);
}

#if CONFIG_CW1_SIM_NODES > 0
static QueueHandle_t s_sim_q;

void radio_simulate(const uint8_t buf[PACKET_BYTES])
{
    xQueueSend(s_sim_q, buf, 0);
}

static void handle_simulated(int64_t now)
{
    uint8_t buf[PACKET_BYTES];
    while (xQueueReceive(s_sim_q, buf, 0) == pdTRUE) {
        handle_packet(buf, sizeof(buf), RADIOLIB_ERR_NONE, 0, 0, now);
    }
}
#else
void radio_simulate(const uint8_t buf[PACKET_BYTES]) { }
#endif

// ---- Transmit ----------------------------------------------------------------

// The interval plus uniform random jitter, so nodes do not stay in step
static int64_t bcast_delay_us()
{
    uint32_t jitter_us = esp_random() % (BCAST_JITTER_MS * 1000UL + 1);
    return BCAST_INTERVAL_MS * 1000LL + jitter_us;
}

// Load `frame` and start the transmitter: two steps, so the measured airtime
// does not include loading it. The airtime must already be spent and s_tx_toa_us
// set. On success moves to TX and returns true; on failure resets the radio.
static bool launch_tx(const uint8_t frame[PACKET_BYTES])
{
    RadioModeConfig_t cfg = {};
    cfg.transmit.data = (uint8_t *)frame;
    cfg.transmit.len = PACKET_BYTES;
    int16_t err = s_lora.stageMode(RADIOLIB_RADIO_MODE_TX, &cfg);
    s_tx_start_us = esp_timer_get_time();
    if (err == RADIOLIB_ERR_NONE) err = s_lora.launchMode();
    if (err != RADIOLIB_ERR_NONE) {
        s_n.tx_err++;
        radio_down("start_tx", err, RADIO_RETRY_MS);
        return false;
    }
    s_state = TX;
    s_tx_deadline_us = s_tx_start_us + 2 * (int64_t)s_tx_toa_us;
    return true;
}

static void start_broadcast(int64_t now)
{
    s_next_bcast_us = now + bcast_delay_us();

    // Without NTP the packet would say 1970, and receivers may check its age (G3)
    if (!time_is_synced()) {
        s_n.no_time++;
        log_line("SKIP", "at=no_time");
        return;
    }

    // The budget decides first. A skipped broadcast is not sent late: by the
    // next slot there is a newer state to send instead.
    s_tx_toa_us = s_lora.getTimeOnAir(LORA_PACKET_BYTES);
    if (!airtime_try_spend(&s_budget, now, s_tx_toa_us)) {
        s_n.skip++;
        log_line("SKIP", "need_us=%lu credit_us=%.0f", (unsigned long)s_tx_toa_us,
                 airtime_credit_us(&s_budget, now));
        return;
    }

    uint8_t frame[PACKET_BYTES];
    const char *problem = build_packet(frame);
    if (problem) {
        s_n.tx_err++;   // the credit stays spent: better to send too little
        log_line("SKIP", "at=%s", problem);
        return;
    }

    // Load the packet and start the transmitter (launch_tx).
    if (!launch_tx(frame)) return;
    log_packet(frame);   // while it is being sent, so logging does not delay it
}

#if CONFIG_CW1_ATTACK_BUILD
// The replay attack, on its own schedule and on top of the node's ordinary
// broadcast above. Both share the airtime budget (HW-14), so the bucket throttles
// whichever send has no credit and the two together never exceed 1 %. The replay
// flag lets end_broadcast report the result as ATTACK rather than TX.
static void start_replay(int64_t now)
{
    s_next_replay_us = now + ATTACK_INTERVAL_MS * 1000LL;

    if (!s_attack_active || !s_have_capture) return;   // armed-idle, or nothing captured yet

    s_tx_toa_us = s_lora.getTimeOnAir(LORA_PACKET_BYTES);
    if (!airtime_try_spend(&s_budget, now, s_tx_toa_us)) {
        s_n.skip++;
        log_line("SKIP", "at=replay need_us=%lu credit_us=%.0f", (unsigned long)s_tx_toa_us,
                 airtime_credit_us(&s_budget, now));
        return;
    }

    uint8_t frame[PACKET_BYTES];
    memcpy(frame, s_capture, PACKET_BYTES);
    s_tx_seq = s_capture_seq;
    s_tx_is_replay = true;
    if (!launch_tx(frame)) s_tx_is_replay = false;   // end_broadcast never runs on failure
}
#endif

// The packet has left (ok), or DIO0 never said so (!ok)
static void end_broadcast(int64_t end_us, bool ok)
{
    uint32_t air_us = (uint32_t)(end_us - s_tx_start_us);
    s_n.air_us += air_us;   // counted either way: the transmitter may have been on
    if (ok) s_n.tx++; else s_n.tx_err++;

#if CONFIG_CW1_ATTACK_BUILD
    if (s_tx_is_replay) {
        s_tx_is_replay = false;
        s_attack_sent++;
        log_line("ATTACK", "event=tx seq=%u ok=%d toa_us=%lu air_us=%lu credit_ms=%.0f",
                 s_tx_seq, ok, (unsigned long)s_tx_toa_us, (unsigned long)air_us,
                 airtime_credit_us(&s_budget, esp_timer_get_time()) / 1000);
    } else
#endif
    log_line("TX", "seq=%u len=%d ok=%d toa_us=%lu air_us=%lu gap_ms=%lld credit_ms=%.0f",
             s_tx_seq, LORA_PACKET_BYTES, ok, (unsigned long)s_tx_toa_us, (unsigned long)air_us,
             s_prev_tx_start_us ? (s_tx_start_us - s_prev_tx_start_us) / 1000 : 0LL,
             airtime_credit_us(&s_budget, esp_timer_get_time()) / 1000);
    s_prev_tx_start_us = s_tx_start_us;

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
    log_line("SUM", "task=radio up=%d tx=%lu skip=%lu no_time=%lu tx_err=%lu rx=%lu rej=%lu hidden=%lu "
             "air_ms=%llu duty_pct=%.3f credit_ms=%.0f",
             s_state != DOWN, (unsigned long)s_n.tx, (unsigned long)s_n.skip,
             (unsigned long)s_n.no_time, (unsigned long)s_n.tx_err, (unsigned long)s_n.rx, (unsigned long)s_n.rej,
             (unsigned long)s_n.log_hidden, (unsigned long long)(s_n.air_us / 1000),
             100.0 * (double)s_n.air_us / (double)now, airtime_credit_us(&s_budget, now) / 1000);

    char leader[13];
    id_to_hex(s_table.leader, leader);
    log_line("SUM", "task=nbr active=%d leader=%s self=%d full=%lu", neighbours_active(&s_table), leader,
             memcmp(s_table.leader, s_table.self, 6) == 0, (unsigned long)s_n.table_full);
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

#if CONFIG_CW1_ATTACK_BUILD
static void attack_set_active(bool on)
{
    if (on == s_attack_active) return;
    s_attack_active = on;
    if (on) log_line("ATTACK", "event=start kind=replay have=%d cap_seq=%u",
                     s_have_capture, s_capture_seq);
    else    log_line("ATTACK", "event=stop kind=replay sent=%lu", (unsigned long)s_attack_sent);
}

static void attack_button_init(void)
{
    gpio_config_t io = {};
    io.pin_bit_mask = 1ULL << PIN_BOOT_BUTTON;
    io.mode = GPIO_MODE_INPUT;
    io.pull_up_en = GPIO_PULLUP_ENABLE;
    gpio_config(&io);
#if CONFIG_CW1_ATTACK_AUTOSTART
    attack_set_active(true);
#endif
}

// The BOOT button pulls GPIO0 low while held. Toggle on the press edge; the
// radio loop polls at most every RADIO_WAIT_MS, which also debounces it.
static void attack_poll_button(void)
{
    bool up = gpio_get_level((gpio_num_t)PIN_BOOT_BUTTON) != 0;
    if (s_btn_up && !up) attack_set_active(!s_attack_active);
    s_btn_up = up;
}
#endif

static void radio_io_task(void *arg)
{
    ESP_ERROR_CHECK(esp_task_wdt_add(NULL));
    s_task = xTaskGetCurrentTaskHandle();

    int64_t now = esp_timer_get_time();
    int64_t next_sum_us = now + CONFIG_CW1_SUM_PERIOD_MS * 1000LL;
    int64_t next_nbr_us = now + NB_LOG_PERIOD_MS * 1000LL;
    airtime_init(&s_budget, now);
    s_next_bcast_us = now + bcast_delay_us();   // jittered too: boards may boot together
#if CONFIG_CW1_ATTACK_BUILD
    s_next_replay_us = now + ATTACK_INTERVAL_MS * 1000LL;
    attack_button_init();
#endif
    radio_up();

    while (1) {
        int64_t event_us = wait_for_event(s_state == DOWN ? s_next_init_us :
                                          s_state == TX   ? s_tx_deadline_us : s_next_bcast_us);
        esp_task_wdt_reset();
        now = esp_timer_get_time();
#if CONFIG_CW1_ATTACK_BUILD
        attack_poll_button();
#endif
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
#if CONFIG_CW1_SIM_NODES > 0
        handle_simulated(now);
#endif

        // After any packet that was waiting, so a due broadcast never destroys it
        if (s_state == RX && now >= s_next_bcast_us) start_broadcast(now);
#if CONFIG_CW1_ATTACK_BUILD
        // Separate schedule; only one transmits per pass (the other sees TX state)
        if (s_state == RX && now >= s_next_replay_us) start_replay(now);
#endif

        // After receiving, so a neighbour whose packet was waiting is not lost
        expire_neighbours(now);
        if (s_shared_old) share_table();

        if (now >= next_nbr_us) {
            next_nbr_us += NB_LOG_PERIOD_MS * 1000LL;
            log_neighbours(now);
        }
        if (now >= next_sum_us) {
            next_sum_us += CONFIG_CW1_SUM_PERIOD_MS * 1000LL;
            log_summary(now);
        }
    }
}

void radio_start(void)
{
    char id[13];
    replay_init(&s_replay, MAX_SKEW_MS);
    neighbours_init(&s_table, node_id());
    s_shared = s_table;
    s_shared_lock = xSemaphoreCreateMutex();   // a mutex: priority inheritance
    configASSERT(s_shared_lock);
    id_to_hex(s_table.leader, id);
    log_line("LEADER", "old=none new=%s self=1", id);
#if CONFIG_CW1_SIM_NODES > 0
    s_sim_q = xQueueCreate(CONFIG_CW1_SIM_NODES, PACKET_BYTES);
    configASSERT(s_sim_q);
#endif

    TaskHandle_t h;
    BaseType_t ok = xTaskCreatePinnedToCore(radio_io_task, "radio_io", RADIO_STACK, NULL,
                                            RADIO_PRIO, &h, RADIO_CORE);
    configASSERT(ok == pdPASS);
    logger_watch("radio_io", h, NULL);
}
