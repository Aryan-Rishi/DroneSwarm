// packet_json.h - a packet as the JSON message for the visualiser (MQ-03).
//
// Exactly the 15 LoRa field names, in packet order. The brief does not say how
// to write node_id and mac_tag (G8), so both forms are supported.
//
// No RTOS or hardware calls, so it is tested on the laptop (test/test_json.c).
#pragma once

#include <stddef.h>
#include "packet.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PACKET_JSON_MAX  320   // room for the longest message, with its final zero

typedef enum {
    JSON_HEX,      // "f024f9ad69f0"
    JSON_COLONS,   // "f0:24:f9:ad:69:f0"
    JSON_INT,      // 264041598380528: the bytes as one big-endian number
} json_bytes_t;

// Write p to buf as JSON. Returns the length, or -1 if it does not fit.
int packet_to_json(const packet_t *p, json_bytes_t node_id_as, json_bytes_t mac_tag_as,
                   char *buf, size_t size);

#ifdef __cplusplus
}
#endif
