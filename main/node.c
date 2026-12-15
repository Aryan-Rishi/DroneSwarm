// node.c - see node.h
#include "node.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "esp_err.h"
#include "esp_mac.h"
#include "config.h"
#include "time_sync.h"

static uint8_t s_id[6];
static char s_id_hex[13];
static uint16_t s_next_seq;        // only the radio task uses it
static _Atomic uint16_t s_last_seq;

void node_init(void)
{
    ESP_ERROR_CHECK(esp_read_mac(s_id, ESP_MAC_WIFI_STA));
    for (int i = 0; i < 6; i++) snprintf(s_id_hex + 2 * i, 3, "%02x", s_id[i]);
}

const uint8_t *node_id(void)     { return s_id; }
const char    *node_id_hex(void) { return s_id_hex; }

uint16_t node_next_seq(void)
{
    uint16_t seq = s_next_seq++;
    atomic_store(&s_last_seq, seq);
    return seq;
}

uint16_t node_last_seq(void)     { return atomic_load(&s_last_seq); }

bool node_packet(const phys_state_t *s, uint16_t seq, packet_t *p, uint8_t buf[PACKET_BYTES])
{
    int64_t ms = time_now_us() / 1000;
    *p = (packet_t){ .version = PACKET_VERSION, .flags = 0, .team_id = TEAM_ID, .seq = seq,
                     .ts_s = ms / 1000, .ts_ms = ms % 1000, .heading_cd = s->heading };
    memcpy(p->node_id, s_id, sizeof(p->node_id));
    for (int i = 0; i < 3; i++) p->pos_mm[i] = s->pos[i];   // physics keeps it in 0..100000
    velocity_to_local(s->vel, s->heading, p->vel_mms);
    return pack_state(p, buf);
}
