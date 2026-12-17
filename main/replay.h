// replay.h - is this packet new? A correct tag does not say so: a recorded
// packet still has its correct tag when someone sends it again.
//
// For every sender we remember the highest seq accepted, which of the 31 before
// it have been seen, and the newest ts. With d = seq - highest, compared
// across the 65535 -> 0 rollover as in RFC 1982:
//
//   d > 0   new, unless its ts is older than one already accepted: then it was
//           recorded before the sender restarted its numbers
//   d = 0   REPLAY
//   d < 0   ts newer than any accepted, by more than the tolerance: the sender
//           has restarted its numbers (it lost them in a reboot). Accepted.
//           Otherwise accepted once if it is within the window and not yet
//           seen (it arrived out of order). REPLAY if not.
//
// Whatever is left must also have a ts close to our own clock, or it is SKEW.
// That covers what the window cannot: after we reboot, all windows are empty.
//
// A window is kept when its sender goes GONE from the neighbour table: deleting
// it would let the sender's old packets in again (Lab08 Ex2).
//
// These are our defaults for the class freshness rules, which it has not published.
//
// No RTOS or hardware calls: tested on the laptop (test/test_replay.c).
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "packet.h"

#ifdef __cplusplus
extern "C" {
#endif

#define REPLAY_WINDOW   32   // packets, counting the highest
#define REPLAY_SENDERS  32   // twice the neighbour table, so windows outlive entries

typedef struct {
    bool     used;
    uint8_t  node_id[6];
    uint16_t highest;
    uint32_t seen;      // bit n: highest - n has been accepted
    int64_t  ts_ms;     // newest ts accepted
} replay_slot_t;

typedef struct {
    int32_t max_skew_ms;
    replay_slot_t slot[REPLAY_SENDERS];
} replay_t;

typedef enum {
    REPLAY_NEW,       // accepted
    REPLAY_LATE,      // accepted: out of order, so it is not the sender's latest state
    REPLAY_RESTART,   // accepted: the sender started its numbers again
    REPLAY_SEEN,      // rejected, "REPLAY"
    REPLAY_SKEW,      // rejected, "SKEW"
} replay_result_t;

void replay_init(replay_t *r, int32_t max_skew_ms);

// Check a packet that unpack_state() accepted, and remember it if it is
// accepted here. A rejected packet changes nothing. now_ms is the Unix time now,
// and must come from a clock that NTP has set.
// If there are more than REPLAY_SENDERS senders, the one quiet for longest is forgotten.
replay_result_t replay_check(replay_t *r, const packet_t *p, int64_t now_ms);

static inline bool replay_accepted(replay_result_t v) { return v <= REPLAY_RESTART; }

// When the packet was made, in ms of Unix time
static inline int64_t packet_ts_ms(const packet_t *p) { return p->ts_s * 1000LL + p->ts_ms; }

#ifdef __cplusplus
}
#endif
