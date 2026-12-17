// Host test for the swarm controller: flies whole swarms with the firmware's own
// physics, neighbour table and controller. Build and run from the project root:
//   gcc -O2 -Wall -Wextra -fsanitize=address,undefined -Imain test/test_swarm.c main/swarm.c
//       main/phys_model.c main/neighbours.c main/replay.c main/packet.c main/auth.c
//       test/cmac_openssl.c -lcrypto -lm -o /tmp/test_swarm && /tmp/test_swarm
//
// The radio is simulated: every node broadcasts each 8 to 9 s, and each receiver
// loses each packet with a given probability. Our two-board runs lost 0 to 3 %.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "swarm.h"

static int failures;
#define CHECK(cond, ...) do { bool ok_ = (cond); \
    printf("%s  ", ok_ ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); \
    if (!ok_) failures++; } while (0)

#define PHYS_HZ   50
#define CTRL_EVERY 5                      // 10 Hz
#define MAX_NODES 8
#define HALF_SEP  (SW_SEPARATION_MM / 2)  // closer than this counts as a bad run

// ---- A simulated swarm -----------------------------------------------------------

typedef struct {
    uint8_t id[6];
    bool on;
    double next_tx, clock_set;
    uint16_t seq;
    phys_t phys;
    neighbours_t table;
    swarm_t swarm;
} node_t;

static node_t node[MAX_NODES];
static int nodes;
static double now_s, loss;
static float worst_accel;
static bool wide_leader;      // the leader runs another team's firmware: see fly_wide()

static double uniform(void) { return rand() / (RAND_MAX + 1.0); }

static float dist3(const float a[3], const float b[3])
{
    return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

// Switch on, or reboot: back at home, knowing nobody. Until NTP has set its clock it
// can neither send nor accept anything; that took 8 s in the joint test.
static void boot(node_t *n)
{
    n->on = true;
    n->phys = swarm_home(n->id);
    n->next_tx = now_s + 8 + uniform();
    n->clock_set = now_s + 8;
    neighbours_init(&n->table, n->id);
    swarm_init(&n->swarm);
}

static void start(int count, double loss_rate, int seed)
{
    srand(seed);
    memset(node, 0, sizeof(node));
    nodes = count;
    loss = loss_rate;
    now_s = 0;
    for (int i = 0; i < nodes; i++) {
        for (int k = 0; k < 6; k++) node[i].id[k] = rand() >> 8;
        boot(&node[i]);
    }
}

static packet_t state_of(node_t *n)
{
    phys_state_t s = physics_round(&n->phys);
    packet_t p = { .version = 1, .team_id = 20, .seq = n->seq++, .heading_cd = s.heading };
    p.ts_s = 1765800000u + (uint32_t)now_s;
    p.ts_ms = (uint16_t)((now_s - floor(now_s)) * 1000);
    memcpy(p.node_id, n->id, 6);
    for (int i = 0; i < 3; i++) p.pos_mm[i] = s.pos[i];
    velocity_to_local(s.vel, s.heading, p.vel_mms);
    return p;
}

// What another team's leader flew in the joint test of 2026-12-16: a wider circle than
// ours, at our followers' top speed. A follower outside it is in the wall zone.
static void fly_wide(phys_t *p)
{
    const float radius = 29500, speed = 2984;
    float a = speed / radius * now_s;
    p->pos[0] = PHYS_CUBE_MM / 2 + radius * cosf(a);
    p->pos[1] = PHYS_CUBE_MM / 2 + radius * sinf(a);
    p->pos[2] = PHYS_CUBE_MM / 2;
    p->vel[0] = -speed * sinf(a);
    p->vel[1] = speed * cosf(a);
    p->vel[2] = 0;
    p->heading = fmodf(a * (18000 / 3.14159265f) + 9000, 36000);
}

static int lowest(void)
{
    int l = -1;
    for (int i = 0; i < nodes; i++) {
        if (node[i].on && (l < 0 || memcmp(node[i].id, node[l].id, 6) < 0)) l = i;
    }
    return l;
}

// One 20 ms step of everything
static void step(void)
{
    static long count;
    count++;
    now_s += 1.0 / PHYS_HZ;
    int wide = wide_leader ? lowest() : -1;
    int64_t us = (int64_t)(now_s * 1e6);
    for (int i = 0; i < nodes; i++) {
        node_t *n = &node[i];
        if (!n->on) continue;
        if (i == wide) fly_wide(&n->phys);
        else physics_step(&n->phys, &n->swarm.cmd, 1.0f / PHYS_HZ);
        while (neighbours_expire(&n->table, us)) { }
        neighbours_select_leader(&n->table);
        if (count % CTRL_EVERY == 0) {
            phys_state_t s = physics_round(&n->phys);
            swarm_step(&n->swarm, &s, &n->table, us, (float)CTRL_EVERY / PHYS_HZ);
            if (n->swarm.accel > worst_accel) worst_accel = n->swarm.accel;
        }
        if (now_s < n->next_tx) continue;
        n->next_tx += 8 + uniform();
        if (now_s < n->clock_set) continue;
        packet_t p = state_of(n);
        for (int j = 0; j < nodes; j++) {
            if (j != i && node[j].on && now_s >= node[j].clock_set && uniform() >= loss) neighbours_update(&node[j].table, &p, us, -60, 9, NULL);
        }
    }
}

static float separation(void)   // really, not as any node believes
{
    float min = 1e9f;
    for (int i = 0; i < nodes; i++) {
        for (int j = 0; j < i; j++) {
            if (node[i].on && node[j].on) min = fminf(min, dist3(node[i].phys.pos, node[j].phys.pos));
        }
    }
    return min;
}

static float furthest(void)     // the follower furthest from the leader
{
    float max = 0;
    int l = lowest();
    for (int i = 0; i < nodes; i++) {
        if (node[i].on) max = fmaxf(max, dist3(node[i].phys.pos, node[l].phys.pos));
    }
    return max;
}

static bool agreed(void)        // everyone knows everyone, and follows the lowest
{
    int l = lowest(), on = 0;
    for (int i = 0; i < nodes; i++) on += node[i].on;
    for (int i = 0; i < nodes; i++) {
        if (node[i].on && (memcmp(node[i].table.leader, node[l].id, 6) != 0 ||
                           neighbours_active(&node[i].table) != on - 1)) return false;
    }
    return true;
}

static unsigned clamps(void)
{
    unsigned c = 0;
    for (int i = 0; i < nodes; i++) c += node[i].phys.clamps;
    return c;
}

static int by_size(const void *a, const void *b)
{
    float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}

// ---- Tests -------------------------------------------------------------------------

static void test_rotation(void)
{
    const int32_t world[3] = { 1234, -2345, 567 };
    float worst = 0;
    for (int h = 0; h < 36000; h += 37) {
        int32_t local[3];
        float back[3];
        velocity_to_local(world, h, local);
        velocity_to_world(local, h, back);
        for (int i = 0; i < 3; i++) worst = fmaxf(worst, fabsf(back[i] - world[i]));
    }
    CHECK(worst < 1.5f, "velocity to the packet's frame and back: at most %.2f mm/s out (rounding)", worst);
    const int32_t forward[3] = { 1000, 0, 0 };
    float v[3];
    velocity_to_world(forward, 9000, v);
    CHECK(fabsf(v[0]) < 0.1f && fabsf(v[1] - 1000) < 0.1f, "heading 90 degrees: forwards is +y");
}

// A neighbour seen at 0 s and 8 s, then predicted 20 s ahead
static float prediction_error(float speed, float yaw_rate, float climb, float ahead_s)
{
    // On the circle around the centre, so that the boundary rule stays out of it
    phys_t d = { .pos = { 50000, yaw_rate < 0 ? 75000 : 25000, 30000 } };
    phys_cmd_t c = { .speed = speed, .climb = climb, .yaw_rate = yaw_rate };
    for (int i = 0; i < 5 * PHYS_HZ; i++) physics_step(&d, &c, 1.0f / PHYS_HZ);   // reach a steady state
    node_t n = { .id = { 0x60 } };
    n.phys = d;
    neighbours_t t;
    neighbours_init(&t, (const uint8_t[6]){ 0x50 });
    now_s = 0;
    packet_t p = state_of(&n);
    neighbours_update(&t, &p, 0, 0, 0, NULL);
    for (int i = 0; i < 8 * PHYS_HZ; i++) physics_step(&n.phys, &c, 1.0f / PHYS_HZ);
    now_s = 8;
    p = state_of(&n);
    const neighbour_t *nb;
    neighbours_update(&t, &p, 8000000, 0, 0, &nb);
    for (int i = 0; i < ahead_s * PHYS_HZ; i++) physics_step(&n.phys, &c, 1.0f / PHYS_HZ);
    float pos[3], vel[3];
    swarm_predict(nb, 8000000 + (int64_t)(ahead_s * 1e6f), pos, vel);
    return dist3(pos, n.phys.pos);
}

static void test_prediction(void)
{
    float e = prediction_error(1000, 0, 500, 20);
    CHECK(e < 100, "straight and climbing, 20 s ahead: %.0f mm out", e);
    e = prediction_error(2000, 458, 0, 20);
    CHECK(e < 500, "on the leader's circle, 20 s ahead: %.0f mm out", e);
    e = prediction_error(2000, -458, 0, 20);
    CHECK(e < 500, "the same clockwise: %.0f mm out", e);

    neighbour_t n = { .used = true, .active = true };
    n.state.pos_mm[0] = 99000;
    n.state.vel_mms[0] = 5000;
    float pos[3], vel[3];
    swarm_predict(&n, 20000000, pos, vel);
    CHECK(pos[0] == PHYS_CUBE_MM, "a prediction stays inside the cube");
}

static void test_home(void)
{
    int outside = 0, close = 0;
    for (int i = 0; i < 1000; i++) {
        uint8_t a[6] = { 0x90, 0x15, 0x06, 0xd8, i >> 8, i }, b[6];
        memcpy(b, a, 6);
        b[5]++;
        phys_t p = swarm_home(a), q = swarm_home(b);
        for (int k = 0; k < 3; k++) outside += p.pos[k] < PHYS_WALL_MM || p.pos[k] > PHYS_CUBE_MM - PHYS_WALL_MM;
        outside += p.heading < 0 || p.heading >= 36000;
        close += dist3(p.pos, q.pos) < HALF_SEP;
    }
    CHECK(outside == 0, "1000 homes, all clear of the walls");
    CHECK(close < 20, "consecutive node_ids start less than %.1f m apart %d times in 1000", HALF_SEP / 1000, close);
}

static void test_leader_alone(void)
{
    start(1, 0, 1);
    while (now_s < 60) step();
    float lo = 1e9f, hi = 0, off = 0;
    while (now_s < 300) {
        step();
        const float *p = node[0].phys.pos;
        float r = hypotf(p[0] - PHYS_CUBE_MM / 2, p[1] - PHYS_CUBE_MM / 2);
        lo = fminf(lo, r);
        hi = fmaxf(hi, r);
        off = fmaxf(off, fabsf(p[2] - PHYS_CUBE_MM / 2));
    }
    CHECK(lo > SW_CIRCLE_MM - 3000 && hi < SW_CIRCLE_MM + 3000 && off < 500,
          "alone, it leads: radius %.1f to %.1f m, height within %.2f m", lo / 1000, hi / 1000, off / 1000);
    CHECK(node[0].swarm.leading && node[0].swarm.nearest_mm < 0 && node[0].swarm.leader_mm == 0, "and says so");
}

static void test_same_place(void)
{
    start(2, 0, 3);
    while (now_s < 60) step();
    int f = 1 - lowest();
    memcpy(node[f].phys.pos, node[1 - f].phys.pos, sizeof(node[f].phys.pos));
    node[f].phys.heading = node[1 - f].phys.heading;
    double t0 = now_s;
    while (separation() < HALF_SEP && now_s < t0 + 60) step();
    CHECK(now_s < t0 + 20, "two drones in the same place are %.1f m apart after %.1f s", HALF_SEP / 1000, now_s - t0);
}

// Tables that change as abruptly as they can: the command must still be smooth
static void test_no_jumps(void)
{
    start(1, 0, 4);
    node_t *n = &node[0];
    float worst = 0, worst_phys = 0;
    for (int i = 0; i < 20000; i++) {
        if (i % 7 == 0) {
            neighbours_init(&n->table, n->id);
            for (int k = rand() % 5; k > 0; k--) {
                packet_t p = { .node_id = { rand() >> 8, rand() >> 8 }, .heading_cd = rand() % 36000 };
                for (int a = 0; a < 3; a++) p.pos_mm[a] = rand() % 100001;
                for (int a = 0; a < 3; a++) p.vel_mms[a] = rand() % 60001 - 30000;
                neighbours_update(&n->table, &p, i * 100000LL, 0, 0, NULL);
            }
            neighbours_select_leader(&n->table);
        }
        phys_state_t s = physics_round(&n->phys);
        swarm_step(&n->swarm, &s, &n->table, i * 100000LL, 0.1f);
        worst = fmaxf(worst, n->swarm.accel);
        float before[3];
        memcpy(before, n->phys.vel, sizeof(before));
        for (int k = 0; k < CTRL_EVERY; k++) physics_step(&n->phys, &n->swarm.cmd, 1.0f / PHYS_HZ);
        worst_phys = fmaxf(worst_phys, dist3(before, n->phys.vel) / 0.1f);
        if (!isfinite(n->swarm.cmd.speed + n->swarm.cmd.climb + n->swarm.cmd.yaw_rate)) worst = INFINITY;
    }
    CHECK(worst <= PHYS_MAX_ACCEL, "a new random swarm every 0.7 s: commands ask for at most %.2f m/s^2 (limit %.0f)",
          worst / 1000, PHYS_MAX_ACCEL / 1000);
    CHECK(worst_phys <= PHYS_MAX_ACCEL * 1.001f, "and the drone does at most %.2f", worst_phys / 1000);
}

// Many runs of 10 min. Checked from 90 s, when everyone has met and gathered.
static void test_swarm(int count, double loss_rate, int runs, int allowed)
{
    static float sep[1000], far[1000];
    int close = 0;
    unsigned hits = 0;
    worst_accel = 0;
    for (int r = 0; r < runs; r++) {
        start(count, loss_rate, 100 + r);
        sep[r] = 1e9f;
        far[r] = 0;
        while (now_s < 600) {
            step();
            if (now_s < 90) continue;
            sep[r] = fminf(sep[r], separation());
            far[r] = fmaxf(far[r], furthest());
        }
        close += sep[r] < HALF_SEP;
        hits += clamps();
    }
    qsort(sep, runs, sizeof(float), by_size);
    qsort(far, runs, sizeof(float), by_size);
    CHECK(close <= allowed, "%d nodes, %2.0f %% loss, %d runs: closest %.1f m (median %.1f); under %.1f m in %d runs (%d allowed)",
          count, 100 * loss_rate, runs, sep[0] / 1000, sep[runs / 2] / 1000, HALF_SEP / 1000, close, allowed);
    CHECK(far[runs / 2] < 20000 && worst_accel <= PHYS_MAX_ACCEL && hits == 0,
          "      furthest from the leader: median %.1f m, worst %.1f; commands up to %.2f m/s^2; %u wall hits",
          far[runs / 2] / 1000, far[runs - 1] / 1000, worst_accel / 1000, hits);
}

// Near a wall, physics turns the drone to the centre whatever the controller asks. This
// is from the board's log of 2026-12-16: the leader flew almost straight, then a packet
// was lost. The follower ended up in the wall zone, wanting to fly away from the centre,
// so it asked for no speed and hung there for 7 s, until the next packet.
static void test_wall(void)
{
    const uint8_t self[6] = { 0xf0, 0x24, 0xf9, 0xad, 0x69, 0xf0 };
    packet_t p = { .version = 1, .team_id = 37, .node_id = { 0x90, 0x15, 0x06, 0xd8, 0x5d, 0x30 }, .seq = 6155,
                   .ts_s = 1797444791, .ts_ms = 256, .pos_mm = { 77971, 56502, 50327 },
                   .vel_mms = { 2097, 0, 207 }, .heading_cd = 11941 };
    packet_t q = { .version = 1, .team_id = 37, .node_id = { 0x90, 0x15, 0x06, 0xd8, 0x5d, 0x30 }, .seq = 6156,
                   .ts_s = 1797444796, .ts_ms = 746, .pos_mm = { 70251, 69342, 50142 },
                   .vel_mms = { 2970, 0, -72 }, .heading_cd = 12350 };
    phys_t d = { .pos = { 74601, 76540, 49604 }, .vel = { -2071, 510, 255 }, .heading = 16616 };
    neighbours_t t;
    swarm_t s;
    neighbours_init(&t, self);
    swarm_init(&s);
    s.cmd = (phys_cmd_t){ .speed = 2133, .climb = 255, .yaw_rate = 780 };
    neighbours_update(&t, &p, 1000000, 0, 0, NULL);
    neighbours_update(&t, &q, 6490000, 0, 0, NULL);
    neighbours_select_leader(&t);

    float stopped = 0, longest = 0, outside = 0;
    for (int i = 0; i < 12.8 * PHYS_HZ; i++) {   // until the next packet came
        if (i % CTRL_EVERY == 0) {
            phys_state_t r = physics_round(&d);
            swarm_step(&s, &r, &t, 6490000 + i * 20000LL, (float)CTRL_EVERY / PHYS_HZ);
        }
        physics_step(&d, &s.cmd, 1.0f / PHYS_HZ);
        stopped = hypotf(d.vel[0], d.vel[1]) > 200 ? 0 : stopped + 1.0f / PHYS_HZ;
        longest = fmaxf(longest, stopped);
        outside = fmaxf(outside, fmaxf(d.pos[0], d.pos[1]) - (PHYS_CUBE_MM - PHYS_WALL_MM));
    }
    CHECK(longest < 1.5f, "at the wall, as in the log: stops for %.1f s, %.1f m into the wall zone", longest, outside / 1000);
}

// The whole swarm behind that leader. Its followers must keep moving, and keep up.
static void test_wide_leader(int count, double loss_rate, int runs)
{
    static float sep[1000], far[1000];
    float longest = 0;
    int close = 0;
    wide_leader = true;
    for (int r = 0; r < runs; r++) {
        start(count, loss_rate, 900 + r);
        double moved[MAX_NODES] = { 0 };
        sep[r] = 1e9f;
        far[r] = 0;
        while (now_s < 600) {
            step();
            for (int i = 0; i < nodes; i++) {
                const float *v = node[i].phys.vel;
                if (now_s < 90 || hypotf(v[0], v[1]) > 200) moved[i] = now_s;
                longest = fmaxf(longest, now_s - moved[i]);
            }
            if (now_s < 90) continue;
            sep[r] = fminf(sep[r], separation());
            far[r] = fmaxf(far[r], furthest());
        }
        close += sep[r] < HALF_SEP;
    }
    wide_leader = false;
    qsort(sep, runs, sizeof(float), by_size);
    qsort(far, runs, sizeof(float), by_size);
    CHECK(longest < 3, "a wider, faster leader, %d nodes, %.0f %% loss, %d runs: no follower stops for more than %.1f s",
          count, 100 * loss_rate, runs, longest);
    CHECK(far[runs / 2] < 25000, "      furthest from the leader: median %.1f m, worst %.1f",
          far[runs / 2] / 1000, far[runs - 1] / 1000);
    printf("      closest: median %.1f m, worst %.1f; under %.1f m in %d of %d runs\n",
           sep[runs / 2] / 1000, sep[0] / 1000, HALF_SEP / 1000, close, runs);
}

// Lab10 Step 3: the leader goes off, then comes back while a follower reboots.
// Separation cannot be promised here. For up to 17 s a drone that has just booted and
// the swarm do not know of each other, and while followers race to the old leader,
// what they know of each other is up to 9 s old. So some runs may come too close.
static void test_demo(double loss_rate, int runs)
{
    static float fill[1000], lost[1000], back[1000], sep[1000];
    int never = 0, close = 0;
    for (int r = 0; r < runs; r++) {
        start(4, loss_rate, 500 + r);
        while (!agreed() && now_s < 300) step();
        fill[r] = now_s;
        while (now_s < 120 || !agreed()) step();
        sep[r] = 1e9f;

        double t0 = now_s;
        int old = lowest();
        node[old].on = false;
        while (!agreed() && now_s < t0 + 300) step(), sep[r] = fminf(sep[r], separation());
        lost[r] = now_s - t0;
        while (now_s < t0 + 90) step(), sep[r] = fminf(sep[r], separation());

        double t1 = now_s;
        boot(&node[old]);
        boot(&node[(old + 1 + r % 3) % 4]);
        while (!agreed() && now_s < t1 + 300) step(), sep[r] = fminf(sep[r], separation());
        back[r] = now_s - t1;
        while (now_s < t1 + 90) step(), sep[r] = fminf(sep[r], separation());
        never += lost[r] > 299 || back[r] > 299;
        close += sep[r] < HALF_SEP;
    }
    qsort(fill, runs, sizeof(float), by_size);
    qsort(lost, runs, sizeof(float), by_size);
    qsort(back, runs, sizeof(float), by_size);
    qsort(sep, runs, sizeof(float), by_size);
    CHECK(never == 0, "Lab10 Step 3, 4 nodes, %.0f %% loss, %d runs: they always agree again", 100 * loss_rate, runs);
    printf("      tables full %.0f s after power-on (worst %.0f); new leader everywhere after %.0f s (worst %.0f); "
           "old one back after %.0f s (worst %.0f)\n", fill[runs / 2], fill[runs - 1], lost[runs / 2], lost[runs - 1],
           back[runs / 2], back[runs - 1]);
    CHECK(close <= runs * 15 / 100, "      closest meanwhile: median %.1f m, worst %.1f; under %.1f m in %d of %d runs (15 %% allowed)",
          sep[runs / 2] / 1000, sep[0] / 1000, HALF_SEP / 1000, close, runs);
}

int main(void)
{
    test_rotation();
    test_prediction();
    test_home();
    test_leader_alone();
    test_same_place();
    test_no_jumps();
    test_swarm(2, 0.03, 100, 0);
    test_swarm(4, 0.00, 100, 0);
    test_swarm(4, 0.03, 100, 1);
    test_swarm(4, 0.10, 100, 5);
    test_swarm(8, 0.03, 50, 2);
    test_wall();
    test_wide_leader(2, 0.10, 50);
    test_wide_leader(4, 0.03, 50);
    test_demo(0.03, 100);
    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures != 0;
}
