// neighbours.c - see neighbours.h
#include "neighbours.h"
#include <math.h>
#include <string.h>
#include "replay.h"   // packet_ts_ms()

void neighbours_init(neighbours_t *t, const uint8_t self[6])
{
    memset(t, 0, sizeof(*t));
    memcpy(t->self, self, 6);
    memcpy(t->leader, self, 6);
}

int64_t neighbour_timeout_us(const neighbour_t *n)
{
    return (NB_MISSES * (int64_t)n->interval_ms + NB_GRACE_MS) * 1000;
}

// The node's own slot, else an empty one, else the one gone for longest
static neighbour_t *slot_for(neighbours_t *t, const uint8_t id[6])
{
    neighbour_t *best = NULL;
    for (int i = 0; i < NB_MAX; i++) {
        neighbour_t *n = &t->nb[i];
        if (n->used && memcmp(n->state.node_id, id, 6) == 0) return n;
        if (n->active) continue;
        if (!best || (best->used && (!n->used || n->heard_us < best->heard_us))) best = n;
    }
    return best;
}

// Learn from the gap since the last packet, which the sender numbered `steps` ago
static void learn_gap(neighbour_t *n, int steps, int64_t gap_us)
{
    uint32_t gap_ms = gap_us / 1000;

    // A rebooted sender skips up to a block of numbers that it never sent. So
    // count no more misses than there was time for.
    int fit = (gap_ms + n->interval_ms / 2) / n->interval_ms;
    int missed = (steps < fit ? steps : fit) - 1;
    if (missed > 0) n->missed += missed;

    // For the same reason, a long jump says nothing about the interval
    if (steps > NB_MISSES) return;
    uint32_t ms = gap_ms / steps;
    if (n->measured) ms = (3 * n->interval_ms + ms) / 4;
    if (ms < NB_INTERVAL_MIN_MS) ms = NB_INTERVAL_MIN_MS;
    if (ms > NB_INTERVAL_MAX_MS) ms = NB_INTERVAL_MAX_MS;
    n->interval_ms = ms;
    n->measured = true;
}

// How fast it has been turning since its last packet. By time, not by seq: this
// also holds across a reboot of the sender.
static float turn_rate(const packet_t *old, const packet_t *new, int64_t longest_ms)
{
    int64_t ms = packet_ts_ms(new) - packet_ts_ms(old);
    if (ms < 1000 || ms > longest_ms) return 0;
    float turned = remainderf((float)new->heading_cd - (float)old->heading_cd, 36000.0f);
    float rate = turned * 1000 / ms;
    return fabsf(rate) > NB_TURN_MAX_CDS ? 0 : rate;
}

nb_update_t neighbours_update(neighbours_t *t, const packet_t *p, int64_t now_us,
                              float rssi, float snr, const neighbour_t **out)
{
    neighbour_t *n = slot_for(t, p->node_id);
    if (out) *out = n;
    if (!n) return NB_FULL;

    nb_update_t result;
    if (!n->used || memcmp(n->state.node_id, p->node_id, 6) != 0) {
        memset(n, 0, sizeof(*n));
        n->interval_ms = NB_INTERVAL_MS;
        result = NB_ADDED;
    } else {
        result = n->active ? NB_KNOWN : NB_BACK;
        if (packet_ts_ms(p) < packet_ts_ms(&n->state)) {
            // Arrived out of order: it was counted as missed, and is not news
            n->rx++;
            if (n->missed) n->missed--;
            return NB_KNOWN;
        }
        n->turn_cds = turn_rate(&n->state, p, neighbour_timeout_us(n) / 1000);
        int steps = (int16_t)(uint16_t)(p->seq - n->state.seq);
        if (steps > 0) learn_gap(n, steps, now_us - n->heard_us);   // not after a restart
    }
    n->used = n->active = true;
    n->state = *p;
    n->heard_us = now_us;
    n->rssi = rssi;
    n->snr = snr;
    n->rx++;
    return result;
}

const neighbour_t *neighbours_expire(neighbours_t *t, int64_t now_us)
{
    for (int i = 0; i < NB_MAX; i++) {
        neighbour_t *n = &t->nb[i];
        if (n->active && now_us - n->heard_us > neighbour_timeout_us(n)) {
            n->active = false;
            return n;
        }
    }
    return NULL;
}

bool neighbours_select_leader(neighbours_t *t)
{
    const uint8_t *lowest = t->self;
    for (int i = 0; i < NB_MAX; i++) {
        const neighbour_t *n = &t->nb[i];
        if (n->active && memcmp(n->state.node_id, lowest, 6) < 0) lowest = n->state.node_id;
    }
    if (memcmp(lowest, t->leader, 6) == 0) return false;
    memcpy(t->leader, lowest, 6);
    return true;
}

int neighbours_active(const neighbours_t *t)
{
    int n = 0;
    for (int i = 0; i < NB_MAX; i++) n += t->nb[i].active;
    return n;
}
