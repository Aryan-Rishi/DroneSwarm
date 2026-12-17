// swarm.c - see swarm.h
#include "swarm.h"
#include <math.h>
#include <string.h>

#define PI_F          3.14159265f
#define CDEG_PER_RAD  (18000.0f / PI_F)
#define CENTRE_MM     (PHYS_CUBE_MM / 2)

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static float length(const float v[3])            { return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

void swarm_init(swarm_t *s)
{
    memset(s, 0, sizeof(*s));
    s->nearest_mm = -1;
}

void swarm_predict(const neighbour_t *n, int64_t now_us, float pos[3], float vel[3])
{
    float t = clampf((now_us - n->heard_us) / 1e6f, 0, SW_PREDICT_MAX_S);
    float v[3];
    velocity_to_world(n->state.vel_mms, n->state.heading_cd, v);

    // Flying an arc for t seconds at turn rate w: the velocity turns by a = w t, and
    // the distance is its integral, which tends to v t as w goes to 0.
    float w = n->turn_cds / CDEG_PER_RAD, a = w * t;
    float ahead = t, side = 0;
    if (fabsf(a) > 0.001f) {
        ahead = sinf(a) / w;
        side = (1 - cosf(a)) / w;
    }
    pos[0] = clampf(n->state.pos_mm[0] + v[0] * ahead - v[1] * side, 0, PHYS_CUBE_MM);
    pos[1] = clampf(n->state.pos_mm[1] + v[0] * side + v[1] * ahead, 0, PHYS_CUBE_MM);
    pos[2] = clampf(n->state.pos_mm[2] + v[2] * t, 0, PHYS_CUBE_MM);
    vel[0] = v[0] * cosf(a) - v[1] * sinf(a);
    vel[1] = v[0] * sinf(a) + v[1] * cosf(a);
    vel[2] = v[2];
}

// ---- What to add up --------------------------------------------------------------

// Separation: away from every drone nearer than r_sep, harder the nearer it is
static void add_separation(const float pos[3], const neighbours_t *t, bool leading, int64_t now_us,
                           float want[3])
{
    for (int k = 0; k < NB_MAX; k++) {
        const neighbour_t *nb = &t->nb[k];
        if (!nb->used || (!nb->active && now_us - nb->heard_us > SW_AVOID_GONE_S * 1000000LL)) continue;
        bool lower = memcmp(nb->state.node_id, t->self, 6) < 0;
        if (leading && !lower) continue;   // followers keep clear of their leader, not the reverse

        float p[3], v[3], away[3];
        swarm_predict(nb, now_us, p, v);
        for (int i = 0; i < 3; i++) away[i] = pos[i] - p[i];
        float dist = length(away);
        if (dist < 1.0f) {                 // the same place: the lower id goes down, the other up
            away[2] = lower ? 1.0f : -1.0f;
            dist = 1.0f;
        }
        if (dist >= SW_SEPARATION_MM) continue;
        for (int i = 0; i < 3; i++) want[i] += SW_K_SEPARATION * (SW_SEPARATION_MM - dist) * away[i] / dist;
    }
}

// The leader's path: head for the point of the circle a little ahead of where we
// are now. Nothing is remembered, so a new leader carries on from wherever it is.
static void add_circle(const float pos[3], float want[3])
{
    float a = atan2f(pos[1] - CENTRE_MM, pos[0] - CENTRE_MM) + SW_AHEAD_RAD;
    float to[3] = { CENTRE_MM + SW_CIRCLE_MM * cosf(a) - pos[0],
                    CENTRE_MM + SW_CIRCLE_MM * sinf(a) - pos[1],
                    CENTRE_MM - pos[2] };
    float scale = SW_LEADER_SPEED / fmaxf(hypotf(to[0], to[1]), 1.0f);
    want[0] += to[0] * scale;
    want[1] += to[1] * scale;
    want[2] += clampf(to[2] * scale, -SW_LEADER_CLIMB, SW_LEADER_CLIMB);
}

// Followers: fly as the leader and the group do, towards the leader if it is far,
// and gently towards the middle of the group. Separation is added separately.
static void add_flocking(const float pos[3], const neighbours_t *t, int64_t now_us, float want[3])
{
    float centre[3] = { 0 }, mean_vel[3] = { 0 };
    int n = 0;
    for (int k = 0; k < NB_MAX; k++) {
        const neighbour_t *nb = &t->nb[k];
        if (!nb->active) continue;
        float p[3], v[3];
        swarm_predict(nb, now_us, p, v);
        n++;
        for (int i = 0; i < 3; i++) {
            centre[i] += p[i];
            mean_vel[i] += v[i];
        }
        if (memcmp(nb->state.node_id, t->leader, 6) != 0) continue;
        float to[3];
        for (int i = 0; i < 3; i++) to[i] = p[i] - pos[i];
        float dist = length(to);
        float pull = dist > SW_STANDOFF_MM ? SW_K_LEADER * (dist - SW_STANDOFF_MM) / dist : 0;
        for (int i = 0; i < 3; i++) want[i] += (1 - SW_W_ALIGNMENT) * v[i] + pull * to[i];
    }
    for (int i = 0; n > 0 && i < 3; i++) {
        want[i] += SW_W_ALIGNMENT * mean_vel[i] / n + SW_K_COHESION * (centre[i] / n - pos[i]);
    }
}

// Stay out of the wall zone, where physics turns the drone to the centre whatever we
// ask. Slow down towards it, and once in it, fly to the centre too: if we wanted to go
// the other way, the drone would face away from that, get no speed, and never leave.
static void keep_inside(const float pos[3], float want[3])
{
    const float lo = PHYS_WALL_MM, hi = PHYS_CUBE_MM - PHYS_WALL_MM;
    bool in_zone = false;
    for (int i = 0; i < 2; i++) {
        want[i] = clampf(want[i], SW_K_WALL * (lo - pos[i]), SW_K_WALL * (hi - pos[i]));
        in_zone |= pos[i] < lo || pos[i] > hi;
    }
    if (!in_zone) return;
    float to[2] = { CENTRE_MM - pos[0], CENTRE_MM - pos[1] };
    float dist = hypotf(to[0], to[1]);      // never 0 in the zone
    float speed = fmaxf((want[0] * to[0] + want[1] * to[1]) / dist, SW_WALL_SPEED);
    for (int i = 0; i < 2; i++) want[i] = speed * to[i] / dist;
}

// ---- Command -------------------------------------------------------------------

// Turn the velocity we want into forward speed, climb and turn rate. A drone flies
// where it points, so one facing the wrong way turns first.
static void command(swarm_t *s, const phys_state_t *self, const float want[3], float max_speed, float dt)
{
    float level = hypotf(want[0], want[1]);
    float error = level < 1.0f ? 0 :
                  remainderf(atan2f(want[1], want[0]) * CDEG_PER_RAD - self->heading, 36000.0f);
    float speed = fminf(level, max_speed) * fmaxf(cosf(error / CDEG_PER_RAD), 0);

    phys_cmd_t old = s->cmd, *c = &s->cmd;
    c->speed = clampf(speed, old.speed - SW_ACCEL * dt, old.speed + SW_ACCEL * dt);
    c->climb = clampf(clampf(want[2], -PHYS_MAX_CLIMB, PHYS_MAX_CLIMB),
                      old.climb - SW_CLIMB_ACCEL * dt, old.climb + SW_CLIMB_ACCEL * dt);
    float max_yaw = fminf(PHYS_MAX_YAW, SW_TURN_ACCEL / fmaxf(c->speed, 1.0f) * CDEG_PER_RAD);
    c->yaw_rate = clampf(SW_K_YAW * error, -max_yaw, max_yaw);

    float a[3] = { (c->speed - old.speed) / dt, c->speed * c->yaw_rate / CDEG_PER_RAD,
                   (c->climb - old.climb) / dt };
    s->accel = length(a);
}

void swarm_step(swarm_t *s, const phys_state_t *self, const neighbours_t *t, int64_t now_us, float dt)
{
    const float pos[3] = { self->pos[0], self->pos[1], self->pos[2] };

    s->leading = true;
    s->leader_mm = 0;
    s->nearest_mm = -1;
    for (int k = 0; k < NB_MAX; k++) {
        const neighbour_t *nb = &t->nb[k];
        if (!nb->active) continue;
        float p[3], v[3];
        swarm_predict(nb, now_us, p, v);
        for (int i = 0; i < 3; i++) p[i] -= pos[i];
        float dist = length(p);
        if (s->nearest_mm < 0 || dist < s->nearest_mm) s->nearest_mm = dist;
        if (memcmp(nb->state.node_id, t->leader, 6) == 0) {
            s->leading = false;
            s->leader_mm = dist;
        }
    }

    float want[3] = { 0 };
    if (s->leading) add_circle(pos, want);
    else            add_flocking(pos, t, now_us, want);
    add_separation(pos, t, s->leading, now_us, want);
    keep_inside(pos, want);
    command(s, self, want, s->leading ? SW_LEADER_SPEED : SW_FOLLOW_SPEED, dt);
}

// ---- Start ---------------------------------------------------------------------

phys_t swarm_home(const uint8_t node_id[6])
{
    // A hash: boards bought together have almost the same node_id, and must still
    // start far apart. FNV-1a, then the final mixing step of MurmurHash3.
    uint32_t h = 2166136261u;
    for (int i = 0; i < 6; i++) h = (h ^ node_id[i]) * 16777619u;
    h = (h ^ h >> 16) * 0x85ebca6bu;
    h = (h ^ h >> 13) * 0xc2b2ae35u;
    h ^= h >> 16;

    phys_t p = { 0 };
    float a = (h & 0xfff) * (2 * PI_F / 4096);
    float r = 10000.0f + (h >> 12 & 0x3ff) * (20000.0f / 1024);     // 10 to 30 m from the centre
    p.pos[0] = CENTRE_MM + r * cosf(a);
    p.pos[1] = CENTRE_MM + r * sinf(a);
    p.pos[2] = 15000.0f + (h >> 22) * (20000.0f / 1024);             // 15 to 35 m up
    p.heading = fmodf(a * CDEG_PER_RAD + 9000.0f, 36000.0f);        // along the circle
    return p;
}
