// replay.c - see replay.h
#include "replay.h"
#include <string.h>

void replay_init(replay_t *r, int32_t max_skew_ms)
{
    memset(r, 0, sizeof(*r));
    r->max_skew_ms = max_skew_ms;
}

static replay_slot_t *find(replay_t *r, const uint8_t id[6])
{
    for (int i = 0; i < REPLAY_SENDERS; i++) {
        if (r->slot[i].used && memcmp(r->slot[i].node_id, id, 6) == 0) return &r->slot[i];
    }
    return NULL;
}

// A slot for a new sender: an empty one, or the one quiet for longest
static replay_slot_t *claim(replay_t *r)
{
    replay_slot_t *oldest = &r->slot[0];
    for (int i = 0; i < REPLAY_SENDERS; i++) {
        if (!r->slot[i].used) return &r->slot[i];
        if (r->slot[i].ts_ms < oldest->ts_ms) oldest = &r->slot[i];
    }
    return oldest;
}

static replay_result_t judge(const replay_slot_t *s, uint16_t seq, int64_t ts_ms, int32_t max_skew_ms)
{
    int d = (int16_t)(uint16_t)(seq - s->highest);   // -32768..32767, across the rollover
    if (d > 0)  return ts_ms < s->ts_ms ? REPLAY_SEEN : REPLAY_NEW;
    if (d == 0) return REPLAY_SEEN;
    if (ts_ms > s->ts_ms + max_skew_ms) return REPLAY_RESTART;
    if (d > -REPLAY_WINDOW && !(s->seen >> -d & 1)) return REPLAY_LATE;
    return REPLAY_SEEN;
}

replay_result_t replay_check(replay_t *r, const packet_t *p, int64_t now_ms)
{
    int64_t ts_ms = packet_ts_ms(p);
    replay_slot_t *s = find(r, p->node_id);
    replay_result_t v = s ? judge(s, p->seq, ts_ms, r->max_skew_ms) : REPLAY_NEW;
    if (!replay_accepted(v)) return v;
    if (ts_ms > now_ms + r->max_skew_ms || ts_ms < now_ms - r->max_skew_ms) return REPLAY_SKEW;

    if (v == REPLAY_LATE) {
        s->seen |= 1u << (uint16_t)(s->highest - p->seq);
        return v;
    }
    if (!s || v == REPLAY_RESTART) {
        if (!s) s = claim(r);
        memset(s, 0, sizeof(*s));
        s->used = true;
        memcpy(s->node_id, p->node_id, sizeof(s->node_id));
        s->seen = 1;
    } else {
        uint16_t step = p->seq - s->highest;
        s->seen = (step < REPLAY_WINDOW ? s->seen << step : 0) | 1;
    }
    s->highest = p->seq;
    s->ts_ms = ts_ms;
    return v;
}
