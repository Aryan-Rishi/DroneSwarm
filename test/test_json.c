// Host test for the JSON message. Build and run from the project root:
//   gcc -Wall -Wextra -fsanitize=address,undefined -Imain test/test_json.c main/packet_json.c
//       -o /tmp/test_json && /tmp/test_json
#include <stdio.h>
#include <string.h>
#include "packet_json.h"
#include "packet_vectors.h"

static int failures;
#define CHECK(cond, ...) do { \
    printf("%s  ", (cond) ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); \
    if (!(cond)) failures++; } while (0)

static const char *TYPICAL =
    "{\"version\":1,\"flags\":0,\"team_id\":20,\"node_id\":\"0200000a0b0c\",\"seq\":1234,"
    "\"ts_s\":1765800000,\"ts_ms\":123,\"x_mm\":12345,\"y_mm\":50000,\"z_mm\":1500,"
    "\"vx_mms\":2000,\"vy_mms\":-25,\"vz_mms\":300,\"heading_cd\":4500,\"mac_tag\":\"a9735932\"}";

int main(void)
{
    char buf[PACKET_JSON_MAX];
    const packet_t *typical = &PACKET_VECTORS[0].p;

    int n = packet_to_json(typical, JSON_HEX, JSON_HEX, buf, sizeof(buf));
    CHECK(n == (int)strlen(TYPICAL) && !strcmp(buf, TYPICAL), "typical packet, hex strings");

    packet_to_json(typical, JSON_COLONS, JSON_HEX, buf, sizeof(buf));
    CHECK(strstr(buf, "\"node_id\":\"02:00:00:0a:0b:0c\",") != NULL, "node_id with colons");

    packet_to_json(typical, JSON_INT, JSON_INT, buf, sizeof(buf));
    CHECK(strstr(buf, "\"node_id\":2199023913740,") != NULL, "node_id as an integer");
    CHECK(strstr(buf, "\"mac_tag\":2842908978}") != NULL,
          "mac_tag as an integer, most significant byte first");

    // The longest possible message: every field at its longest, limits ignored
    packet_t big = PACKET_VECTORS[1].p;
    big.heading_cd = 65535;
    big.ts_ms = 65535;
    for (int i = 0; i < 3; i++) {
        big.pos_mm[i] = UINT32_MAX;
        big.vel_mms[i] = INT32_MIN;
    }
    n = packet_to_json(&big, JSON_COLONS, JSON_INT, buf, sizeof(buf));
    CHECK(n > 0 && n < PACKET_JSON_MAX && buf[n - 1] == '}', "longest message fits: %d of %d bytes", n, PACKET_JSON_MAX);
    CHECK(packet_to_json(&big, JSON_COLONS, JSON_INT, buf, n) == -1, "one byte too few is refused, not cut short");
    CHECK(packet_to_json(&big, JSON_COLONS, JSON_INT, buf, n + 1) == n, "exactly enough is accepted");

    printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures != 0;
}
