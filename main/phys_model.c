// phys_model.c - see phys_model.h
#include "phys_model.h"
#include <math.h>

#define RAD_PER_CDEG  (3.14159265f / 18000.0f)

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

void physics_step(phys_t *p, const phys_cmd_t *cmd, float dt)
{
    float speed = clampf(cmd->speed, 0, PHYS_MAX_SPEED);
    float climb = clampf(cmd->climb, -PHYS_MAX_CLIMB, PHYS_MAX_CLIMB);
    float yaw   = clampf(cmd->yaw_rate, -PHYS_MAX_YAW, PHYS_MAX_YAW);

    // Boundary rule: near a side wall, ignore the commanded yaw and steer for
    // the centre. Near the floor or ceiling, stop moving towards it.
    const float lo = PHYS_WALL_MM, hi = PHYS_CUBE_MM - PHYS_WALL_MM;
    if (p->pos[0] < lo || p->pos[0] > hi || p->pos[1] < lo || p->pos[1] > hi) {
        float to_centre = atan2f(PHYS_CUBE_MM / 2 - p->pos[1],
                                 PHYS_CUBE_MM / 2 - p->pos[0]) / RAD_PER_CDEG;
        float error = remainderf(to_centre - p->heading, 36000.0f);  // shortest way
        yaw = clampf(error / dt, -PHYS_MAX_YAW, PHYS_MAX_YAW);
    }
    if (p->pos[2] < PHYS_FLOOR_MM && climb < 0) climb = 0;
    if (p->pos[2] > PHYS_CUBE_MM - PHYS_FLOOR_MM && climb > 0) climb = 0;

    // Turn, wrapping into 0 <= heading < 36000
    p->heading += yaw * dt;
    if (p->heading >= 36000.0f) p->heading -= 36000.0f;
    if (p->heading < 0.0f)      p->heading += 36000.0f;
    if (p->heading >= 36000.0f) p->heading = 0.0f;  // -tiny + 36000 rounds up

    // The velocity we want points along the heading. Move towards it, changing
    // by no more than the acceleration limit allows in one step.
    float want[3] = { speed * cosf(p->heading * RAD_PER_CDEG),
                      speed * sinf(p->heading * RAD_PER_CDEG),
                      climb };
    float dv[3], size = 0;
    for (int i = 0; i < 3; i++) {
        dv[i] = want[i] - p->vel[i];
        size += dv[i] * dv[i];
    }
    size = sqrtf(size);
    float scale = size > PHYS_MAX_ACCEL * dt ? PHYS_MAX_ACCEL * dt / size : 1.0f;

    for (int i = 0; i < 3; i++) {
        p->vel[i] += dv[i] * scale;
        p->pos[i] += p->vel[i] * dt;
        // Last resort: the boundary rule should mean this never happens
        if (p->pos[i] < 0 || p->pos[i] > PHYS_CUBE_MM) {
            p->pos[i] = clampf(p->pos[i], 0, PHYS_CUBE_MM);
            p->vel[i] = 0;
            p->clamps++;
        }
    }
}

phys_state_t physics_round(const phys_t *p)
{
    phys_state_t s;
    for (int i = 0; i < 3; i++) {
        s.pos[i] = lroundf(p->pos[i]);
        s.vel[i] = lroundf(p->vel[i]);
    }
    s.heading = lroundf(p->heading) % 36000;  // 35999.7 rounds to 0, not 36000
    return s;
}
