// Host test for the packet codec and its tag. Build and run from the project root:
//   gcc -Wall -Wextra -fsanitize=address,undefined -Imain test/test_packet.c test/cmac_openssl.c
//       main/packet.c main/auth.c -lcrypto -lm -o /tmp/test_packet && /tmp/test_packet
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "packet.h"
#include "packet_vectors.h"

#define TEAM 20

static int failures;
#define CHECK(cond, ...) do { \
    printf("%s  ", (cond) ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); \
    if (!(cond)) failures++; } while (0)

static bool same(const packet_t *a, const packet_t *b)
{
    return a->version == b->version && a->flags == b->flags && a->team_id == b->team_id &&
           !memcmp(a->node_id, b->node_id, 6) && a->seq == b->seq && a->ts_s == b->ts_s &&
           a->ts_ms == b->ts_ms && !memcmp(a->pos_mm, b->pos_mm, sizeof(a->pos_mm)) &&
           !memcmp(a->vel_mms, b->vel_mms, sizeof(a->vel_mms)) &&
           a->heading_cd == b->heading_cd && !memcmp(a->tag, b->tag, AUTH_TAG_BYTES);
}

static packet_t sample(void) { return PACKET_VECTORS[0].p; }

// Pack p with a correct tag, then see what the receiver makes of it
static packet_result_t send(packet_t p)
{
    uint8_t buf[PACKET_BYTES];
    packet_t out;
    if (!pack_state(&p, buf)) abort();
    return unpack_state(buf, sizeof(buf), TEAM, &out);
}

static void test_cmac(void)
{
    // RFC 4493, example 3: a 40-byte message, so the last block is padded as ours is
    static const uint8_t key[16] = { 0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6,
                                     0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f, 0x3c };
    static const uint8_t msg[40] = {
        0x6b, 0xc1, 0xbe, 0xe2, 0x2e, 0x40, 0x9f, 0x96, 0xe9, 0x3d, 0x7e, 0x11, 0x73, 0x93,
        0x17, 0x2a, 0xae, 0x2d, 0x8a, 0x57, 0x1e, 0x03, 0xac, 0x9c, 0x9e, 0xb7, 0x6f, 0xac,
        0x45, 0xaf, 0x8e, 0x51, 0x30, 0xc8, 0x1c, 0x46, 0xa3, 0x5c, 0xe4, 0x11 };
    static const uint8_t want[16] = { 0xdf, 0xa6, 0x67, 0x47, 0xde, 0x9a, 0xe6, 0x30,
                                      0x30, 0xca, 0x32, 0x61, 0x14, 0x97, 0xc8, 0x27 };
    uint8_t got[16], tag[4];
    CHECK(auth_init(key) && cmac16(msg, 40, got) && !memcmp(got, want, 16), "CMAC matches RFC 4493");
    CHECK(auth_tag(msg, 40, tag) && !memcmp(tag, want + 12, 4), "the tag is the last four bytes");
    CHECK(auth_check(msg, 40, want + 12) && !auth_check(msg, 40, want), "the first four are refused");

    static const uint8_t zero[16];
    CHECK(!auth_init(zero), "an all-zero key (the unfilled template) is refused");
}

static void test_vectors(void)
{
    for (size_t i = 0; i < PACKET_VECTOR_COUNT; i++) {
        packet_t p = PACKET_VECTORS[i].p, out;
        uint8_t buf[PACKET_BYTES];
        memset(p.tag, 0, sizeof(p.tag));
        bool packed = pack_state(&p, buf) && !memcmp(buf, PACKET_VECTORS[i].bytes, PACKET_BYTES);
        packet_result_t r = unpack_state(PACKET_VECTORS[i].bytes, PACKET_BYTES, p.team_id, &out);
        CHECK(packed, "vector %zu: packs to the same bytes as the Python codec", i);
        CHECK(r == PACKET_OK && same(&out, &PACKET_VECTORS[i].p), "vector %zu: decodes to the same fields", i);
    }
}

static void test_random_round_trip(void)
{
    srand(1);
    int bad = 0;
    for (int n = 0; n < 10000; n++) {
        packet_t p = sample(), out;
        p.flags = rand();
        for (int i = 0; i < 6; i++) p.node_id[i] = rand();
        p.seq = rand();
        p.ts_s = (uint32_t)rand() * 2;
        p.ts_ms = rand() % 1000;
        for (int i = 0; i < 3; i++) {
            p.pos_mm[i] = rand() % (PACKET_MAX_POS_MM + 1);
            p.vel_mms[i] = rand() % (2 * PACKET_MAX_VEL_MMS + 1) - PACKET_MAX_VEL_MMS;
        }
        p.heading_cd = rand() % 36000;
        uint8_t buf[PACKET_BYTES];
        bad += !pack_state(&p, buf) || unpack_state(buf, sizeof(buf), TEAM, &out) != PACKET_OK ||
               !same(&p, &out);
    }
    CHECK(bad == 0, "10000 random packets survive a round trip (%d did not)", bad);
}

static void test_malformed(void)
{
    const uint8_t *good = PACKET_VECTORS[0].bytes;
    packet_t out, before;
    memset(&out, 0x5a, sizeof(out));
    before = out;

    // Exactly len bytes are allocated, so the address sanitizer catches a read past the end
    static const size_t lens[] = { 0, 1, 43, 44, 46, 48, 50, 255 };
    for (size_t i = 0; i < sizeof(lens) / sizeof(lens[0]); i++) {
        uint8_t *buf = calloc(1, lens[i] ? lens[i] : 1);
        memcpy(buf, good, lens[i] < PACKET_BYTES ? lens[i] : PACKET_BYTES);
        packet_result_t r = unpack_state(buf, lens[i], TEAM, &out);
        CHECK(r == PACKET_BAD_LEN, "%zu bytes: %s", lens[i], packet_result_str(r));
        free(buf);
    }

    int ver = 0, tag = 0;
    for (int bit = 0; bit < 8 * PACKET_BYTES; bit++) {
        uint8_t buf[PACKET_BYTES];
        memcpy(buf, good, sizeof(buf));
        buf[bit / 8] ^= 1 << (bit % 8);
        packet_result_t r = unpack_state(buf, sizeof(buf), TEAM, &out);
        ver += r == PACKET_BAD_VERSION;
        tag += r == PACKET_BAD_TAG;
    }
    CHECK(ver == 8 && tag == 8 * (PACKET_BYTES - 1),
          "every 1-bit change is rejected: %d VER (byte 0), %d TAG (the rest)", ver, tag);
    CHECK(!memcmp(&out, &before, sizeof(out)), "a rejected packet never touches the output");

    uint8_t other_key[16];
    memset(other_key, 0x11, sizeof(other_key));
    auth_init(other_key);
    packet_result_t r = unpack_state(good, PACKET_BYTES, TEAM, &out);
    CHECK(r == PACKET_BAD_TAG, "another team's key: %s", packet_result_str(r));
    auth_init(DEMO_KEY);
}

// Correctly tagged packets whose contents are wrong
static void test_contents(void)
{
    packet_t p;
#define EXPECT(want, change, what) do { \
        p = sample(); change; packet_result_t r = send(p); \
        CHECK(r == (want), "%s: %s", what, packet_result_str(r)); } while (0)

    EXPECT(PACKET_OK, (void)0, "unchanged");
    EXPECT(PACKET_OK, p.flags = 0xff, "unknown flags");
    EXPECT(PACKET_BAD_VERSION, p.version = 2, "version 2 with a correct tag");
    EXPECT(PACKET_BAD_VERSION, p.version = 0, "version 0 with a correct tag");
    EXPECT(PACKET_BAD_TEAM, p.team_id = 21, "another team_id");
    EXPECT(PACKET_BAD_TEAM, p.team_id = 0, "team_id 0");
    EXPECT(PACKET_OK, p.pos_mm[0] = 100000, "x = 100000");
    EXPECT(PACKET_BAD_RANGE, p.pos_mm[0] = 100001, "x = 100001");
    EXPECT(PACKET_BAD_RANGE, p.pos_mm[2] = (uint32_t)-1, "z = -1 as unsigned");
    EXPECT(PACKET_OK, p.vel_mms[1] = -30000, "vy = -30000");
    EXPECT(PACKET_BAD_RANGE, p.vel_mms[1] = -30001, "vy = -30001");
    EXPECT(PACKET_BAD_RANGE, p.vel_mms[0] = 30001, "vx = 30001");
    EXPECT(PACKET_BAD_RANGE, p.vel_mms[2] = INT32_MIN, "vz = INT32_MIN");
    EXPECT(PACKET_OK, p.heading_cd = 35999, "heading 35999");
    EXPECT(PACKET_BAD_RANGE, p.heading_cd = 36000, "heading 36000");
    EXPECT(PACKET_BAD_RANGE, p.ts_ms = 1000, "ts_ms 1000");
#undef EXPECT
}

static void test_velocity(void)
{
    static const struct { int32_t world[3]; uint16_t heading; int32_t local[3]; const char *what; } t[] = {
        { { 2000, 0, 300 },  0,     { 2000, 0, 300 },  "facing +x, moving +x: forward" },
        { { 0, 2000, 0 },    0,     { 0, 2000, 0 },    "facing +x, moving +y: left" },
        { { 0, 2000, 0 },    9000,  { 2000, 0, 0 },    "facing +y, moving +y: forward" },
        { { 2000, 0, 0 },    9000,  { 0, -2000, 0 },   "facing +y, moving +x: right" },
        { { -2000, 0, -50 }, 18000, { 2000, 0, -50 },  "facing -x, moving -x: forward" },
        { { 1000, 1000, 0 }, 4500,  { 1414, 0, 0 },    "facing and moving at 45 degrees" },
    };
    for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
        int32_t l[3];
        velocity_to_local(t[i].world, t[i].heading, l);
        CHECK(!memcmp(l, t[i].local, sizeof(l)), "%s (%d, %d, %d)", t[i].what, (int)l[0], (int)l[1], (int)l[2]);
    }
}

int main(void)
{
    test_cmac();
    auth_init(DEMO_KEY);
    test_vectors();
    test_random_round_trip();
    test_malformed();
    test_contents();
    test_velocity();
    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures != 0;
}
