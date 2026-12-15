// packet_json.c - see packet_json.h
#include "packet_json.h"
#include <inttypes.h>
#include <stdio.h>

// Up to 6 bytes as a JSON value, with its quotes if it is a string
static void bytes_value(const uint8_t *b, int n, json_bytes_t as, char out[20])
{
    if (as == JSON_INT) {
        uint64_t v = 0;
        for (int i = 0; i < n; i++) v = v << 8 | b[i];
        snprintf(out, 20, "%" PRIu64, v);
        return;
    }
    char *o = out;
    *o++ = '"';
    for (int i = 0; i < n; i++) {
        if (i > 0 && as == JSON_COLONS) *o++ = ':';
        o += snprintf(o, 3, "%02x", b[i]);
    }
    *o++ = '"';
    *o = '\0';
}

int packet_to_json(const packet_t *p, json_bytes_t node_id_as, json_bytes_t mac_tag_as,
                   char *buf, size_t size)
{
    char id[20], tag[20];
    bytes_value(p->node_id, sizeof(p->node_id), node_id_as, id);
    bytes_value(p->tag, sizeof(p->tag), mac_tag_as, tag);
    int n = snprintf(buf, size,
                     "{\"version\":%u,\"flags\":%u,\"team_id\":%u,\"node_id\":%s,\"seq\":%u,"
                     "\"ts_s\":%" PRIu32 ",\"ts_ms\":%u,"
                     "\"x_mm\":%" PRIu32 ",\"y_mm\":%" PRIu32 ",\"z_mm\":%" PRIu32 ","
                     "\"vx_mms\":%" PRId32 ",\"vy_mms\":%" PRId32 ",\"vz_mms\":%" PRId32 ","
                     "\"heading_cd\":%u,\"mac_tag\":%s}",
                     p->version, p->flags, p->team_id, id, p->seq, p->ts_s, p->ts_ms,
                     p->pos_mm[0], p->pos_mm[1], p->pos_mm[2],
                     p->vel_mms[0], p->vel_mms[1], p->vel_mms[2], p->heading_cd, tag);
    return n > 0 && (size_t)n < size ? n : -1;
}
