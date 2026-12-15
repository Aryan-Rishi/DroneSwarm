// selftest.c - see selftest.h
#include "selftest.h"
#include <string.h>
#include "esp_timer.h"
#include "logger.h"
#include "packet.h"
#include "packet_vectors.h"
#include "replay.h"

// A correctly tagged packet, changed by the caller, as the receiver sees it
static packet_result_t receive(packet_t p, size_t len, uint8_t our_team)
{
    uint8_t buf[PACKET_BYTES + 3] = { 0 };
    packet_t out;
    if (!pack_state(&p, buf)) return PACKET_OK;   // counts as a failure: no caller expects OK
    return unpack_state(buf, len, our_team, &out);
}

// ---- Freshness ---------------------------------------------------------------

#define T0_MS  1765800000000LL
static replay_t s_r;   // static: 1 kB

// A packet numbered seq, made at_s seconds into the test and received now_s into it
static replay_result_t arrive(uint16_t seq, int at_s, int now_s)
{
    packet_t p = PACKET_VECTORS[0].p;
    p.seq = seq;
    p.ts_s = T0_MS / 1000 + at_s;
    p.ts_ms = 0;
    return replay_check(&s_r, &p, T0_MS + now_s * 1000LL);
}

static bool fresh_test(void)
{
    replay_init(&s_r, 2000);
    bool replay = arrive(100, 0, 0) == REPLAY_NEW && arrive(100, 0, 1) == REPLAY_SEEN;
    bool reorder = arrive(102, 2, 2) == REPLAY_NEW && arrive(101, 1, 2) == REPLAY_LATE &&
                   arrive(101, 1, 2) == REPLAY_SEEN;
    bool reboot = arrive(164, 20, 20) == REPLAY_NEW && arrive(102, 2, 21) == REPLAY_SEEN;   // numbers kept
    bool lost = arrive(0, 40, 40) == REPLAY_RESTART && arrive(1, 50, 50) == REPLAY_NEW &&   // numbers lost
                arrive(164, 20, 51) == REPLAY_SEEN;
    replay_init(&s_r, 2000);
    bool rollover = arrive(65535, 60, 60) == REPLAY_NEW && arrive(0, 68, 68) == REPLAY_NEW &&
                    arrive(65535, 60, 69) == REPLAY_SEEN;
    replay_init(&s_r, 2000);   // we reboot: the windows are empty
    bool receiver = arrive(0, 68, 80) == REPLAY_SKEW && arrive(1, 80, 80) == REPLAY_NEW;

    bool ok = replay && reorder && reboot && lost && rollover && receiver;
    log_line("TEST", "part=fresh ok=%d replay=%d reorder=%d sender_reboot=%d seq_lost=%d rollover=%d "
             "receiver_reboot=%d", ok, replay, reorder, reboot, lost, rollover, receiver);
    return ok;
}

bool selftest_run(void)
{
    if (!auth_init(DEMO_KEY)) {
        log_line("TEST", "ok=0 at=auth_init");
        return false;
    }

    // Known packets: exact bytes out, and accepted back
    unsigned vectors = 0;
    for (size_t i = 0; i < PACKET_VECTOR_COUNT; i++) {
        packet_t p = PACKET_VECTORS[i].p, out;
        uint8_t buf[PACKET_BYTES];
        vectors += pack_state(&p, buf) && memcmp(buf, PACKET_VECTORS[i].bytes, sizeof(buf)) == 0 &&
                   unpack_state(buf, sizeof(buf), p.team_id, &out) == PACKET_OK;
    }

    // Every possible 1-bit change must be rejected
    unsigned flips = 0;
    int64_t t0 = esp_timer_get_time();
    for (int bit = 0; bit < 8 * PACKET_BYTES; bit++) {
        packet_t out;
        uint8_t buf[PACKET_BYTES];
        memcpy(buf, PACKET_VECTORS[0].bytes, sizeof(buf));
        buf[bit / 8] ^= 1 << (bit % 8);
        packet_result_t want = bit / 8 == PACKET_OFS_VERSION ? PACKET_BAD_VERSION : PACKET_BAD_TAG;
        flips += unpack_state(buf, sizeof(buf), PACKET_VECTORS[0].p.team_id, &out) == want;
    }
    unsigned check_us = (unsigned)((esp_timer_get_time() - t0) / (8 * PACKET_BYTES));

    // One of each other kind of bad packet
    const packet_t good = PACKET_VECTORS[0].p;
    packet_t v2 = good, far = good;
    v2.version = 2;
    far.pos_mm[0] = PACKET_MAX_POS_MM + 1;
    packet_result_t shorter = receive(good, PACKET_BYTES - 3, good.team_id);
    packet_result_t longer  = receive(good, PACKET_BYTES + 3, good.team_id);
    packet_result_t version = receive(v2, PACKET_BYTES, good.team_id);
    packet_result_t range   = receive(far, PACKET_BYTES, good.team_id);
    packet_result_t team    = receive(good, PACKET_BYTES, good.team_id + 1);

    bool ok = vectors == PACKET_VECTOR_COUNT && flips == 8 * PACKET_BYTES &&
              shorter == PACKET_BAD_LEN && longer == PACKET_BAD_LEN &&
              version == PACKET_BAD_VERSION && range == PACKET_BAD_RANGE && team == PACKET_BAD_TEAM;
    log_line("TEST", "ok=%d vectors=%u/%u bit_flips=%u/%d short=%s long=%s version2=%s "
             "outside=%s other_team=%s check_us=%u",
             ok, vectors, (unsigned)PACKET_VECTOR_COUNT, flips, 8 * PACKET_BYTES,
             packet_result_str(shorter), packet_result_str(longer), packet_result_str(version),
             packet_result_str(range), packet_result_str(team), check_us);
    return fresh_test() && ok;
}
