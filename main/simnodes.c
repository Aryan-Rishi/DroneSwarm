// simnodes.c - see simnodes.h
#include "simnodes.h"
#include "sdkconfig.h"

#if CONFIG_CW1_SIM_NODES > 0
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "config.h"
#include "logger.h"
#include "node.h"
#include "physics.h"
#include "radio_task.h"
#include "swarm.h"
#include "time_sync.h"

#define STEPS  (CTRL_PERIOD_MS / PHYS_PERIOD_MS)   // physics steps per control step

typedef struct {
    uint8_t id[6];
    bool on;
    phys_t phys;
    swarm_t swarm;
    neighbours_t table;
    uint16_t seq;
    int64_t next_tx_us;
} sim_t;

static sim_t s_sim[CONFIG_CW1_SIM_NODES];

static int64_t next_slot(int64_t now)
{
    return now + BCAST_INTERVAL_MS * 1000LL + esp_random() % (BCAST_JITTER_MS * 1000UL + 1);
}

// Switch on, or reboot: back at its home, knowing nobody. Its numbers carry on.
static void sim_boot(sim_t *n, int64_t now)
{
    n->on = true;
    n->phys = swarm_home(n->id);
    n->next_tx_us = next_slot(now);
    neighbours_init(&n->table, n->id);
    swarm_init(&n->swarm);
}

static void log_switch(const sim_t *n, const char *what)
{
    log_line("SIM", "id=%02x%02x%02x%02x%02x%02x event=%s",
             n->id[0], n->id[1], n->id[2], n->id[3], n->id[4], n->id[5], what);
}

static packet_t sim_state(const uint8_t id[6], const phys_state_t *s, uint16_t seq)
{
    int64_t ms = time_now_us() / 1000;
    packet_t p = { .version = PACKET_VERSION, .team_id = TEAM_ID, .seq = seq,
                   .ts_s = ms / 1000, .ts_ms = ms % 1000, .heading_cd = s->heading };
    memcpy(p.node_id, id, 6);
    for (int i = 0; i < 3; i++) p.pos_mm[i] = s->pos[i];
    velocity_to_local(s->vel, s->heading, p.vel_mms);
    return p;
}

static bool lost(void) { return esp_random() % 100 < SIM_LOSS_PCT; }

// To every virtual drone except the sender
static void deliver(const packet_t *p, int64_t now)
{
    for (int i = 0; i < CONFIG_CW1_SIM_NODES; i++) {
        sim_t *n = &s_sim[i];
        if (n->on && memcmp(n->id, p->node_id, 6) != 0 && !lost()) neighbours_update(&n->table, p, now, 0, 0, NULL);
    }
}

static void fly(sim_t *n, int64_t now)
{
    for (int k = 0; k < STEPS; k++) physics_step(&n->phys, &n->swarm.cmd, PHYS_PERIOD_MS / 1000.0f);
    while (neighbours_expire(&n->table, now)) { }
    neighbours_select_leader(&n->table);
    phys_state_t s = physics_round(&n->phys);
    swarm_step(&n->swarm, &s, &n->table, now, CTRL_PERIOD_MS / 1000.0f);

    if (now < n->next_tx_us) return;
    n->next_tx_us = next_slot(now);
    packet_t p = sim_state(n->id, &s, n->seq++);
    uint8_t buf[PACKET_BYTES];
    if (pack_state(&p, buf) && !lost()) radio_simulate(buf);
    deliver(&p, now);
}

static void log_states(void)
{
    for (int i = 0; i < CONFIG_CW1_SIM_NODES; i++) {
        const sim_t *n = &s_sim[i];
        if (!n->on) continue;
        phys_state_t s = physics_round(&n->phys);
        log_line("SIM", "id=%02x%02x%02x%02x%02x%02x x=%ld y=%ld z=%ld hdg=%u",
                 n->id[0], n->id[1], n->id[2], n->id[3], n->id[4], n->id[5],
                 (long)s.pos[0], (long)s.pos[1], (long)s.pos[2], s.heading);
    }
}

static void simnodes_task(void *arg)
{
    // Without the time from NTP, our radio task would refuse their packets
    while (!time_is_synced()) vTaskDelay(pdMS_TO_TICKS(200));

    int64_t now = esp_timer_get_time();
    for (int i = 0; i < CONFIG_CW1_SIM_NODES; i++) {
        // 02... is lower than nearly every real board's id, and fe... higher. Both have the
        // bit set that marks an address as made up.
        const uint8_t id[6] = { i == 0 ? 0x02 : 0xfe, 0, 0, 0, 0, i + 1 };
        memcpy(s_sim[i].id, id, 6);
        sim_boot(&s_sim[i], now);
        log_switch(&s_sim[i], "on");
    }
    int64_t next_switch_us = now + SIM_LEADER_ON_S * 1000000LL;
    int64_t next_log_us = now, next_ours_us = next_slot(now);
    uint16_t our_seq = 0;

    TickType_t wake = xTaskGetTickCount();
    while (1) {
        xTaskDelayUntil(&wake, pdMS_TO_TICKS(CTRL_PERIOD_MS));
        now = esp_timer_get_time();

        if (now >= next_switch_us) {
            sim_t *leader = &s_sim[0];
            if (leader->on) {
                leader->on = false;
                log_switch(leader, "off");
                next_switch_us = now + SIM_LEADER_OFF_S * 1000000LL;
            } else {
                sim_boot(leader, now);
                log_switch(leader, "on");
                if (CONFIG_CW1_SIM_NODES > 1) {
                    sim_boot(&s_sim[CONFIG_CW1_SIM_NODES - 1], now);
                    log_switch(&s_sim[CONFIG_CW1_SIM_NODES - 1], "reboot");
                }
                next_switch_us = now + SIM_LEADER_ON_S * 1000000LL;
            }
        }

        // They hear this board too, at its own broadcast rate
        phys_state_t ours;
        if (now >= next_ours_us && physics_get(&ours)) {
            next_ours_us = next_slot(now);
            packet_t p = sim_state(node_id(), &ours, our_seq++);
            deliver(&p, now);
        }
        for (int i = 0; i < CONFIG_CW1_SIM_NODES; i++) {
            if (s_sim[i].on) fly(&s_sim[i], now);
        }
        if (now >= next_log_us) {
            next_log_us += 1000000;
            log_states();
        }
    }
}

void simnodes_start(void)
{
    TaskHandle_t h;
    log_line("BOOT", "sim_nodes=%d loss_pct=%d leader_on_s=%d leader_off_s=%d",
             CONFIG_CW1_SIM_NODES, SIM_LOSS_PCT, SIM_LEADER_ON_S, SIM_LEADER_OFF_S);
    BaseType_t ok = xTaskCreatePinnedToCore(simnodes_task, "simnodes", SIM_STACK, NULL, SIM_PRIO, &h, SIM_CORE);
    configASSERT(ok == pdPASS);
    logger_watch("simnodes", h, NULL);
}

#else
void simnodes_start(void) { }
#endif
