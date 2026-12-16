// packet.c - see packet.h
#include "packet.h"
#include <math.h>
#include <string.h>

// ---- Big-endian integers -----------------------------------------------------

// Each call moves the position on, so fields are written and read in wire order
static void put(uint8_t **b, uint32_t v, int bytes)
{
    for (int i = bytes - 1; i >= 0; i--) *(*b)++ = (uint8_t)(v >> (8 * i));
}

static uint32_t get(const uint8_t **b, int bytes)
{
    uint32_t v = 0;
    for (int i = 0; i < bytes; i++) v = v << 8 | *(*b)++;
    return v;
}

// ---- Packet ------------------------------------------------------------------

const char *packet_result_str(packet_result_t r)
{
    switch (r) {
    case PACKET_OK:          return "OK";
    case PACKET_BAD_LEN:     return "LEN";
    case PACKET_BAD_VERSION: return "VER";
    case PACKET_BAD_TAG:     return "TAG";
    case PACKET_BAD_RANGE:   return "RANGE";
    case PACKET_BAD_TEAM:    return "TEAM";
    }
    return "?";
}

bool pack_state(packet_t *p, uint8_t buf[PACKET_BYTES])
{
    uint8_t *b = buf;
    put(&b, p->version, 1);
    put(&b, p->flags, 1);
    put(&b, p->team_id, 1);
    memcpy(b, p->node_id, sizeof(p->node_id));   // already in wire order
    b += sizeof(p->node_id);
    put(&b, p->seq, 2);
    put(&b, p->ts_s, 4);
    put(&b, p->ts_ms, 2);
    for (int i = 0; i < 3; i++) put(&b, p->pos_mm[i], 4);
    for (int i = 0; i < 3; i++) put(&b, (uint32_t)p->vel_mms[i], 4);   // two's complement
    put(&b, p->heading_cd, 2);

    if (!auth_tag(buf, PACKET_TAGGED_BYTES, p->tag)) return false;
    memcpy(b, p->tag, AUTH_TAG_BYTES);
    return true;
}

static bool in_range(const packet_t *p)
{
    for (int i = 0; i < 3; i++) {
        if (p->pos_mm[i] > PACKET_MAX_POS_MM) return false;
        // Two comparisons, not abs(): abs(INT32_MIN) overflows
        if (p->vel_mms[i] > PACKET_MAX_VEL_MMS || p->vel_mms[i] < -PACKET_MAX_VEL_MMS) return false;
    }
    return p->heading_cd <= PACKET_MAX_HEADING && p->ts_ms <= 999;
}

packet_result_t unpack_state(const uint8_t *buf, size_t len, uint8_t our_team, packet_t *out)
{
    if (len != PACKET_BYTES)                       return PACKET_BAD_LEN;
    if (buf[PACKET_OFS_VERSION] != PACKET_VERSION) return PACKET_BAD_VERSION;
    if (!auth_check(buf, PACKET_TAGGED_BYTES, buf + PACKET_TAGGED_BYTES)) return PACKET_BAD_TAG;

    packet_t p;
    const uint8_t *b = buf;
    p.version = get(&b, 1);
    p.flags = get(&b, 1);
    p.team_id = get(&b, 1);
    memcpy(p.node_id, b, sizeof(p.node_id));
    b += sizeof(p.node_id);
    p.seq = get(&b, 2);
    p.ts_s = get(&b, 4);
    p.ts_ms = get(&b, 2);
    for (int i = 0; i < 3; i++) p.pos_mm[i] = get(&b, 4);
    for (int i = 0; i < 3; i++) p.vel_mms[i] = (int32_t)get(&b, 4);
    p.heading_cd = get(&b, 2);
    memcpy(p.tag, b, AUTH_TAG_BYTES);

    // A valid tag shows that the sender has the key, not that its values make sense
    if (!in_range(&p))         return PACKET_BAD_RANGE;
    if (p.team_id != our_team) return PACKET_BAD_TEAM;
    *out = p;
    return PACKET_OK;
}

void velocity_to_local(const int32_t world[3], uint16_t heading_cd, int32_t local[3])
{
    float a = heading_cd * (3.14159265f / 18000.0f);
    float c = cosf(a), s = sinf(a);
    local[0] = lroundf( c * world[0] + s * world[1]);
    local[1] = lroundf(-s * world[0] + c * world[1]);
    local[2] = world[2];
}

void velocity_to_world(const int32_t local[3], uint16_t heading_cd, float world[3])
{
    float a = heading_cd * (3.14159265f / 18000.0f);
    float c = cosf(a), s = sinf(a);
    world[0] = c * local[0] - s * local[1];
    world[1] = s * local[0] + c * local[1];
    world[2] = local[2];
}
