// node.h - who this node is, and its state as a tagged packet.
//
// The radio and telemetry tasks both send our state, in different forms. They
// build it here, so that the two always agree. Sequence numbers are in seqstore.h.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "packet.h"
#include "physics.h"

#ifdef __cplusplus
extern "C" {
#endif

void node_init(void);             // reads the node_id; call before anything below

const uint8_t *node_id(void);     // 6 bytes: the Wi-Fi station MAC (G7)
const char *node_id_hex(void);    // the same as 12 hex digits

// State s, stamped with the time now, as a packet. buf gets the 47 bytes and *p
// the same fields, including the tag. Returns false if there is no working key.
bool node_packet(const phys_state_t *s, uint16_t seq, packet_t *p, uint8_t buf[PACKET_BYTES]);

#ifdef __cplusplus
}
#endif
