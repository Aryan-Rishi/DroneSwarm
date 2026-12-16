// neighbours.h - the nodes we can hear, and the leader among them.
//
// Expiry (CW1_Context §3.4): a neighbour may miss two broadcasts in a row and is
// GONE at the third. Teams broadcast at different rates, so the interval is
// measured for each sender, and the limit is 3 x interval + 2 s. At our own rate
// (8 to 9 s) that is about 27.5 s.
//
// Leader: the lowest node_id among ourselves and the active neighbours, compared
// as a 48-bit big-endian number. No messages are exchanged about it.
//
// The table belongs to one task. Others read a copy: radio_get_neighbours().
//
// Times are from esp_timer, not the NTP clock: a clock correction must not make
// neighbours disappear.
//
// No RTOS or hardware calls: tested on the laptop (test/test_neighbours.c).
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "packet.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NB_MAX              16
#define NB_MISSES           3        // GONE at this many missed broadcasts in a row
// Three jittered intervals can take 1.5 s longer than three average ones. With 1 s
// of grace, 1 in 20 neighbours that missed two broadcasts went too early
// (test/test_neighbours.c); with 2 s, none did.
#define NB_GRACE_MS         2000
#define NB_INTERVAL_MS      8000     // assumed until one has been measured
// Limits on the measured interval. 47 bytes take 46.2 ms, so 1 % duty cycle allows
// no sender to keep up less than 4.6 s. A burst must not shorten the timeout.
#define NB_INTERVAL_MIN_MS  4600
#define NB_INTERVAL_MAX_MS  60000

// A turn rate above this is not believed, and 0 is used. A packet only shows the
// heading every 8 s or so, and a fast turn may have gone round the other way.
#define NB_TURN_MAX_CDS     1000.0f

typedef struct {
    bool     used;           // the slot holds a neighbour, active or gone
    bool     active;
    packet_t state;          // its newest state (velocity relative to its heading)
    int64_t  heard_us;       // when that arrived
    float    turn_cds;       // turn rate, centi-degrees/s, from its last two headings
    uint32_t interval_ms;    // its broadcast interval, averaged
    bool     measured;       // false: interval_ms is still the assumed one
    float    rssi, snr;      // of the last packet
    uint32_t rx;             // packets accepted
    uint32_t missed;         // estimate, from gaps in seq
} neighbour_t;

typedef struct {
    uint8_t self[6];
    uint8_t leader[6];
    neighbour_t nb[NB_MAX];
} neighbours_t;

typedef enum {
    NB_KNOWN,
    NB_ADDED,   // first packet from this node
    NB_BACK,    // it was gone
    NB_FULL,    // not added: all slots hold active neighbours
} nb_update_t;

// Starts empty, with ourselves as leader
void neighbours_init(neighbours_t *t, const uint8_t self[6]);

// An accepted packet has arrived. *out (if not NULL) is the entry, or NULL for NB_FULL.
nb_update_t neighbours_update(neighbours_t *t, const packet_t *p, int64_t now_us,
                              float rssi, float snr, const neighbour_t **out);

// Marks one silent neighbour as gone and returns it, or NULL if there is none.
// Call until it returns NULL. The entry stays, in case the node comes back,
// until its slot is needed.
const neighbour_t *neighbours_expire(neighbours_t *t, int64_t now_us);

// Choose the leader again. Returns true if it changed.
bool neighbours_select_leader(neighbours_t *t);

int neighbours_active(const neighbours_t *t);
int64_t neighbour_timeout_us(const neighbour_t *n);

#ifdef __cplusplus
}
#endif
