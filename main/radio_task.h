// radio_task.h - the LoRa task: the only code that touches the SX1276.
//
// Broadcasts this node's state on the agreed schedule, checks the packets that
// arrive, and keeps the neighbour table and the choice of leader.
#pragma once

#include <stdbool.h>
#include "neighbours.h"
#include "packet.h"

#ifdef __cplusplus
extern "C" {
#endif

// Start radio_io. Call after physics_start(), which has the state to send, and
// auth_init(), which has the key.
void radio_start(void);

// Copy the neighbour table, as it was after the last change. *out is 1.4 kB:
// make it static, not a local variable. Returns false, leaving *out alone, if
// the radio was never started or the copy is busy (for at most NB_COPY_WAIT_MS).
bool radio_get_neighbours(neighbours_t *out);

// Handle a packet as if it had just been received. It is not transmitted. Only for
// simulated neighbours (simnodes.c); dropped in other builds, or if the queue is full.
void radio_simulate(const uint8_t buf[PACKET_BYTES]);

#ifdef __cplusplus
}
#endif
