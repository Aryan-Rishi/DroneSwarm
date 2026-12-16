// Host test for the neighbour table and the choice of leader. Build and run from the project root:
//   gcc -Wall -Wextra -fsanitize=address,undefined -Imain test/test_neighbours.c main/neighbours.c
//       main/replay.c -lm -o /tmp/test_neighbours && /tmp/test_neighbours
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "neighbours.h"
#include "replay.h"

#define T0_S  1765800000u

static int failures;
#define CHECK(cond, ...) do { bool ok_ = (cond); \
    printf("%s  ", ok_ ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); \
    if (!ok_) failures++; } while (0)

static neighbours_t t;
static const uint8_t SELF[6] = { 0x50, 0, 0, 0, 0, 0 };

static packet_t packet(uint8_t id, uint16_t seq, double at_s)
{
    packet_t p = { .seq = seq, .node_id = { id, 1, 2, 3, 4, 5 } };
    p.ts_s = T0_S + (uint32_t)at_s;
    p.ts_ms = (uint16_t)((at_s - (uint32_t)at_s) * 1000);
    return p;
}

static const neighbour_t *last;
static nb_update_t hear(uint8_t id, uint16_t seq, double at_s)
{
    packet_t p = packet(id, seq, at_s);
    return neighbours_update(&t, &p, (int64_t)(at_s * 1e6), -60, 9, &last);
}
static const neighbour_t *expire(double at_s) { return neighbours_expire(&t, (int64_t)(at_s * 1e6)); }
static void reset(void) { neighbours_init(&t, SELF); }

static void test_expiry(void)
{
    reset();
    CHECK(hear(0x60, 0, 0) == NB_ADDED && hear(0x60, 1, 8.5) == NB_KNOWN, "a new neighbour, then a known one");
    for (int i = 2; i < 20; i++) hear(0x60, i, 8.5 * i);
    double end = 8.5 * 19;
    CHECK(last->interval_ms == 8500 && last->missed == 0, "interval measured: %u ms", (unsigned)last->interval_ms);
    CHECK(!expire(end + 8.5 * 2 + 1), "still there after two missed broadcasts");
    CHECK(!expire(end + 27.4), "still there at 27.4 s");
    const neighbour_t *gone = expire(end + 27.6);
    CHECK(gone && !gone->active && neighbours_active(&t) == 0, "gone at the third, after 27.5 s");
    CHECK(!expire(end + 100), "reported only once");
    CHECK(hear(0x60, 30, end + 93.5) == NB_BACK && neighbours_active(&t) == 1, "it comes back");
    CHECK(last->missed == 10 && last->rx == 21, "packets missed meanwhile: %u", (unsigned)last->missed);

    // Two lost packets in a row must not remove it, whatever the jitter
    reset();
    srand(1);
    double at = 0;
    int lost = 0, flaps = 0, taken = 0;
    for (int seq = 0; seq < 100000; seq++, at += 8 + rand() / (double)RAND_MAX) {
        if (expire(at)) flaps++;
        bool drop = lost < 2 && rand() % 10 == 0;   // 10 % loss, at most two in a row
        lost = drop ? lost + 1 : 0;
        if (!drop) hear(0x60, seq, at), taken++;
    }
    CHECK(flaps == 0, "100000 broadcasts, 10 %% lost, up to two in a row: gone %d times", flaps);
    CHECK(last->rx == (unsigned)taken && abs((int)last->missed - (100000 - taken)) < 100,
          "missed: counted %u, really %d", (unsigned)last->missed, 100000 - taken);
}

static void test_interval(void)
{
    reset();
    hear(0x60, 0, 0);
    CHECK(neighbour_timeout_us(last) == 26000000, "8 s is assumed at first: gone after 26 s");
    expire(27);
    hear(0x60, 1, 30);
    CHECK(last->interval_ms == 30000, "a 30 s sender is learnt from its second packet");
    CHECK(!expire(30 + 65), "and then also allowed two misses");

    reset();
    for (int i = 0; i < 50; i++) hear(0x60, i, 8.5 * i);
    for (int i = 0; i < 200; i++) hear(0x60, 50 + i, 8.5 * 50 + 0.05 * i);
    CHECK(last->interval_ms == NB_INTERVAL_MIN_MS, "a burst cannot shorten the interval below 4.6 s");

    // Reboots of a node like ours: 17 s of silence, and up to 64 numbers skipped
    int early = 0;
    unsigned worst_missed = 0, shortest = 99999;
    for (int skip = 1; skip <= 64; skip++) {
        reset();
        double at = 0;
        for (int i = 0; i < 20; i++, at += 8.5) hear(0x60, i, at);
        at += 8.5;
        early += expire(at) != NULL;
        hear(0x60, 19 + skip, at);
        if (last->missed > worst_missed) worst_missed = last->missed;
        if (last->interval_ms < shortest) shortest = last->interval_ms;
    }
    CHECK(early == 0, "a reboot with 17 s of silence: never gone");
    CHECK(worst_missed <= 1, "skipped numbers are not counted as lost packets (at most %u)", worst_missed);
    CHECK(shortest >= 7500, "nor do they upset the interval (at least %u ms)", shortest);

    reset();
    for (int i = 0; i < 20; i++) hear(0x60, i, 8.5 * i);
    hear(0x60, 0, 180);
    CHECK(last->interval_ms == 8500 && last->missed == 0 && last->state.seq == 0, "numbers restarted: nothing learnt from it");
}

static void test_out_of_order(void)
{
    reset();
    hear(0x60, 5, 10);
    hear(0x60, 7, 20);
    packet_t p = packet(0x60, 6, 15);
    nb_update_t r = neighbours_update(&t, &p, 20100000, -60, 9, &last);
    CHECK(r == NB_KNOWN && last->state.seq == 7 && last->heard_us == 20000000 && last->missed == 0,
          "a late packet does not replace a newer state");
    expire(1000);
    p = packet(0x60, 4, 9);
    r = neighbours_update(&t, &p, 1000100000, -60, 9, &last);
    CHECK(r == NB_KNOWN && neighbours_active(&t) == 0, "nor does it bring back a node that has gone");
}

static void test_turn_rate(void)
{
    reset();
    packet_t p = packet(0x60, 0, 0);
    p.heading_cd = 35000;
    neighbours_update(&t, &p, 0, -60, 9, &last);
    CHECK(last->turn_cds == 0, "turn rate: 0 until there are two headings");
    p = packet(0x60, 1, 8);
    p.heading_cd = 3000;
    neighbours_update(&t, &p, 8000000, -60, 9, &last);
    CHECK(last->turn_cds == 500, "350 to 30 degrees in 8 s is 5 degrees/s, through 0");
    p = packet(0x60, 2, 16);
    p.heading_cd = 19000;
    neighbours_update(&t, &p, 16000000, -60, 9, &last);
    CHECK(last->turn_cds == 0, "160 degrees in 8 s is not believed");
    p = packet(0x60, 3, 100);
    p.heading_cd = 19500;
    neighbours_update(&t, &p, 100000000, -60, 9, &last);
    CHECK(last->turn_cds == 0, "nor is a turn measured over 84 s");
}

static bool leader_is(uint8_t id) { return t.leader[0] == id; }

static void test_leader(void)
{
    reset();
    CHECK(leader_is(0x50) && !neighbours_select_leader(&t), "alone: we lead");
    hear(0x60, 0, 0);
    CHECK(!neighbours_select_leader(&t) && leader_is(0x50), "a higher id does not change that");
    hear(0x40, 0, 1);
    CHECK(neighbours_select_leader(&t) && leader_is(0x40), "a lower one does");
    hear(0x20, 0, 2);
    CHECK(neighbours_select_leader(&t) && leader_is(0x20), "a lower one still");
    hear(0x40, 1, 9), hear(0x60, 1, 9), hear(0x40, 2, 17), hear(0x60, 2, 17);
    expire(29);
    CHECK(neighbours_select_leader(&t) && leader_is(0x40), "it goes silent: the next lowest leads");
    hear(0x20, 1, 30);
    CHECK(neighbours_select_leader(&t) && leader_is(0x20), "it comes back and leads again");
    while (expire(500)) { }
    CHECK(neighbours_select_leader(&t) && leader_is(0x50) && neighbours_active(&t) == 0, "all gone: we lead");

    reset();
    hear(0xf0, 0, 0);
    CHECK(!neighbours_select_leader(&t), "0xf0 is higher than 0x50 (bytes are unsigned)");
}

static void test_full(void)
{
    reset();
    for (int i = 0; i < NB_MAX; i++) hear(0x60 + i, 0, i * 0.1);
    CHECK(neighbours_active(&t) == NB_MAX && hear(0x90, 0, 2) == NB_FULL && !last, "%d neighbours fit, one more does not", NB_MAX);
    for (int i = 1; i < NB_MAX; i++) hear(0x60 + i, 1, 8 + i * 0.1);
    expire(26.5);
    CHECK(hear(0x90, 1, 27) == NB_ADDED && neighbours_active(&t) == NB_MAX && last->rx == 1, "a gone one makes room");
    CHECK(hear(0x60, 2, 28) == NB_FULL, "and is then itself refused");
}

// Replay after GONE: the window must outlive the table entry
static void test_replay_after_gone(void)
{
    static replay_t r;
    replay_init(&r, 60000);   // so wide that only the window can reject it
    reset();
    packet_t p = packet(0x60, 5, 10);
    replay_check(&r, &p, T0_S * 1000LL + 10000);
    neighbours_update(&t, &p, 10000000, -60, 9, NULL);
    CHECK(expire(40) != NULL, "neighbour gone");
    CHECK(replay_check(&r, &p, T0_S * 1000LL + 41000) == REPLAY_SEEN, "its recorded packet is still refused");
}

int main(void)
{
    test_expiry();
    test_interval();
    test_out_of_order();
    test_turn_rate();
    test_leader();
    test_full();
    test_replay_after_gone();
    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures != 0;
}
