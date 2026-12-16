// packet.h - the class-agreed 47-byte state packet (CW1_Context §3.2).
//
//   offset  0 version     1        17 x_mm        4 (uint32)
//           1 flags       1        21 y_mm        4
//           2 team_id     1        25 z_mm        4
//           3 node_id     6        29 vx_mms      4 (int32) forward
//           9 seq         2        33 vy_mms      4         left
//          11 ts_s        4        37 vz_mms      4         up
//          15 ts_ms       2        41 heading_cd  2
//                                  43 mac_tag     4  (CMAC of bytes 0..42)
//
// Integers are big-endian and written byte by byte. A struct is never copied
// into the buffer: the compiler adds padding between fields, and the ESP32 is
// little-endian.
//
// No RTOS or hardware calls, so the same code is tested on the laptop
// (test/test_packet.c).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "auth.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PACKET_BYTES         47
#define PACKET_TAGGED_BYTES  (PACKET_BYTES - AUTH_TAG_BYTES)   // what the tag covers
#define PACKET_VERSION       1

// Where fields start, for code that has only the raw bytes
#define PACKET_OFS_VERSION   0
#define PACKET_OFS_TEAM      2
#define PACKET_OFS_NODE      3

// Limits on received values. The arena and heading limits are the class rules.
// The class agreed no speed limit, so ours only catches the implausible: 30 m/s
// on any axis is 6 times our own horizontal limit. A tighter one could reject
// another team's valid design.
#define PACKET_MAX_POS_MM    100000u
#define PACKET_MAX_HEADING   35999
#define PACKET_MAX_VEL_MMS   30000

typedef struct {
    uint8_t  version;
    uint8_t  flags;
    uint8_t  team_id;
    uint8_t  node_id[6];
    uint16_t seq;
    uint32_t ts_s;         // Unix time, seconds ...
    uint16_t ts_ms;        // ... and the milliseconds, 0..999
    uint32_t pos_mm[3];    // x, y, z
    int32_t  vel_mms[3];   // forward, left, up (relative to the heading)
    uint16_t heading_cd;   // centi-degrees, 0 = +x, anticlockwise
    uint8_t  tag[AUTH_TAG_BYTES];
} packet_t;

// Why a packet was rejected. The checks are made in this order.
typedef enum {
    PACKET_OK,
    PACKET_BAD_LEN,
    PACKET_BAD_VERSION,
    PACKET_BAD_TAG,
    PACKET_BAD_RANGE,
    PACKET_BAD_TEAM,
} packet_result_t;

const char *packet_result_str(packet_result_t r);   // "OK", "LEN", "VER", "TAG", "RANGE", "TEAM"

// Write p to buf and append the tag, which is also stored in p->tag.
// Returns false if the tag could not be computed: buf must then not be sent.
bool pack_state(packet_t *p, uint8_t buf[PACKET_BYTES]);

// Check and decode a received packet. The length and version are checked before
// anything else is read, and the tag before any field is used. *out is written
// only if the result is PACKET_OK. Any flags value is accepted.
packet_result_t unpack_state(const uint8_t *buf, size_t len, uint8_t our_team, packet_t *out);

// Turn a velocity along the world axes (as physics keeps it) into the packet's
// forward / left / up.
void velocity_to_local(const int32_t world[3], uint16_t heading_cd, int32_t local[3]);

// The reverse: a received velocity, along the world axes. Needed before it can be
// added to a position.
void velocity_to_world(const int32_t local[3], uint16_t heading_cd, float world[3]);

#ifdef __cplusplus
}
#endif
