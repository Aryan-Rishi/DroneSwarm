// Host test for the freshness rules. Build and run from the project root:
//   gcc -Wall -Wextra -fsanitize=address,undefined -Imain test/test_replay.c main/replay.c
//       -o /tmp/test_replay && /tmp/test_replay
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "replay.h"

#define T0    1765800000000LL
#define SKEW  2000

static int failures;
#define CHECK(cond, ...) do { bool ok_ = (cond); \
    printf("%s  ", ok_ ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); \
    if (!ok_) failures++; } while (0)

static replay_t r;

// Sender `id` made packet seq at ts (ms after T0); it arrives at `now`
static replay_result_t from(int id, uint16_t seq, int64_t ts, int64_t now)
{
    packet_t p = { .seq = seq, .ts_s = (T0 + ts) / 1000, .ts_ms = (T0 + ts) % 1000 };
    p.node_id[4] = id >> 8;
    p.node_id[5] = id;
    return replay_check(&r, &p, T0 + now);
}
static replay_result_t rx(uint16_t seq, int64_t ts) { return from(1, seq, ts, ts + 50); }

static const char *name(replay_result_t v)
{
    static const char *n[] = { "NEW", "LATE", "RESTART", "REPLAY", "SKEW" };
    return n[v];
}
#define EXPECT(want, got, ...) do { replay_result_t v = (got); \
    printf("%s  ", v == (want) ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf(": %s\n", name(v)); \
    if (v != (want)) failures++; } while (0)

int main(void)
{
    replay_init(&r, SKEW);
    EXPECT(REPLAY_NEW, rx(10, 0), "first packet");
    EXPECT(REPLAY_SEEN, from(1, 10, 0, 100), "the same packet again at once");
    EXPECT(REPLAY_SEEN, from(1, 10, 0, 600000), "the same packet 10 min later");
    EXPECT(REPLAY_SEEN, rx(10, 8000), "the same number with a newer time (telemetry sent over LoRa)");
    EXPECT(REPLAY_NEW, rx(11, 8000), "the next packet");
    EXPECT(REPLAY_NEW, from(2, 11, 8000, 8050), "another sender with the same number");

    // Out of order: possible only with packets close together
    replay_init(&r, SKEW);
    rx(100, 0);
    rx(103, 300);
    EXPECT(REPLAY_LATE, from(1, 101, 100, 400), "101 after 103");
    EXPECT(REPLAY_SEEN, from(1, 101, 100, 450), "101 a second time");
    EXPECT(REPLAY_LATE, from(1, 102, 200, 500), "102 after 103");
    EXPECT(REPLAY_NEW, rx(104, 600), "104");
    EXPECT(REPLAY_SEEN, from(1, 102, 200, 650), "102 again");
    EXPECT(REPLAY_LATE, from(1, 73, 0, 700), "31 behind, not seen: last place in the window");
    EXPECT(REPLAY_SEEN, from(1, 72, 0, 700), "32 behind: outside the window");
    EXPECT(REPLAY_SEEN, from(1, 100, 0, 700), "100, from before three shifts of the window");

    // Compared with a simple model: random arrivals, each number accepted exactly once
    replay_init(&r, SKEW);
    srand(1);
    static unsigned char got[4000];
    int wrong = 0, top = 0;
    from(1, 65000, 0, 0);
    for (int n = 0; n < 20000; n++) {
        int k = top - 40 + rand() % 45;
        if (k < 1 || k >= 4000) continue;
        bool want = k > top || (k > top - 32 && !got[k]);   // k: packets after the first
        bool ok = replay_accepted(from(1, (uint16_t)(65000 + k), k, k));
        wrong += ok != want;
        if (ok) got[k] = 1;
        if (k > top) top = k;
    }
    CHECK(wrong == 0 && top > 600, "20000 random arrivals up to number %d, across the rollover: %d wrong", top, wrong);

    replay_init(&r, SKEW);
    int bad = 0;
    for (int i = 0; i < 20; i++) bad += rx((uint16_t)(65530 + i), 8500 * i) != REPLAY_NEW;
    CHECK(bad == 0, "65530 to 13, across the rollover: %d rejected", bad);
    EXPECT(REPLAY_SEEN, from(1, 65535, 8500 * 5, 8500 * 20), "65535 replayed after it");

    // Sender reboots, numbers kept in NVS: it skips up to 64
    replay_init(&r, SKEW);
    bad = 0;
    uint16_t seq = 0;
    int64_t t = 0;
    for (int boot = 0; boot < 4; boot++, seq = (seq / 64 + 1) * 64, t += 15000) {
        for (int i = 0; i < 10; i++, t += 8500) bad += rx(seq++, t) != REPLAY_NEW;
    }
    CHECK(bad == 0, "three sender reboots with stored numbers: %d rejected", bad);

    // Sender reboots, numbers lost
    replay_init(&r, SKEW);
    for (int i = 0; i < 20; i++) rx(i, 8500 * i);
    EXPECT(REPLAY_RESTART, rx(0, 200000), "numbers start from 0 again, inside the window");
    EXPECT(REPLAY_NEW, rx(1, 208500), "and carry on");
    EXPECT(REPLAY_SEEN, from(1, 15, 8500 * 15, 209000), "a packet from before the restart has a higher number, but is old");
    EXPECT(REPLAY_NEW, rx(2, 217000), "the sender is not affected");
    replay_init(&r, SKEW);
    rx(5000, 0);
    EXPECT(REPLAY_RESTART, rx(0, 20000), "from 5000 to 0, outside the window");
    EXPECT(REPLAY_RESTART, rx(40000, 40000), "a jump of more than half the range also counts as a restart");

    // We reboot: the windows are empty, only the time is left
    replay_init(&r, SKEW);
    EXPECT(REPLAY_SKEW, from(1, 50, 0, 10000), "after our reboot, a 10 s old recording");
    EXPECT(REPLAY_NEW, rx(51, 10500), "after our reboot, the sender's next packet");
    EXPECT(REPLAY_SKEW, from(1, 50, 0, 11000), "the recording again: never seen by the new window, but still old");

    // Clocks
    replay_init(&r, SKEW);
    EXPECT(REPLAY_NEW, from(1, 1, 0, SKEW), "exactly 2 s old");
    EXPECT(REPLAY_SKEW, from(2, 1, 0, SKEW + 1), "just over 2 s old");
    EXPECT(REPLAY_NEW, from(3, 1, SKEW, 0), "2 s in the future");
    EXPECT(REPLAY_SKEW, from(4, 1, SKEW + 1, 0), "just over 2 s in the future");
    EXPECT(REPLAY_SKEW, from(1, 60000, 1LL << 40, 8000), "years in the future, from a known sender");
    EXPECT(REPLAY_NEW, rx(2, 8500), "which does not block its real packets");

    // More senders than slots
    replay_init(&r, SKEW);
    bad = 0;
    for (int i = 0; i < REPLAY_SENDERS + 1; i++) bad += from(i, 7, 100 * i, 100 * i) != REPLAY_NEW;
    CHECK(bad == 0, "%d senders: all accepted", REPLAY_SENDERS + 1);
    EXPECT(REPLAY_SEEN, from(1, 7, 100, 4000), "the second sender is still remembered");
    EXPECT(REPLAY_SKEW, from(0, 7, 0, 4000), "the forgotten one cannot be replayed either");

    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures != 0;
}
