// phys_model.h - how the simulated drone moves, and its limits.
//
// The model from Lab8 (Week 8 Ex1, all four tests passed:
// log.sample_project.20261204172427.txt). physics.c runs it at 50 Hz.
//
// No RTOS or hardware calls, so the same model flies whole swarms on the laptop,
// faster than real time (test/test_swarm.c).
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PHYS_CUBE_MM    100000.0f  // the arena is 0 to 100 m on each axis

// Limits
#define PHYS_MAX_SPEED  5000.0f    // horizontal, mm/s
#define PHYS_MAX_CLIMB  2000.0f    // vertical, mm/s
#define PHYS_MAX_ACCEL  4000.0f    // total, mm/s^2 (about a 22 degree tilt)
#define PHYS_MAX_YAW    4500.0f    // centi-degrees/s

// Boundary rule: this close to a side wall, the drone steers for the centre.
// Turning at full speed takes a radius of about 6.4 m, so 15 m is enough.
#define PHYS_WALL_MM    15000.0f
#define PHYS_FLOOR_MM   2000.0f    // this close to floor/ceiling, it levels off

// What the drone has been asked to do
typedef struct {
    float speed;     // forward speed, mm/s
    float climb;     // vertical speed, mm/s
    float yaw_rate;  // centi-degrees/s, positive is anticlockwise
} phys_cmd_t;

// Internal state. Floats, so that half-millimetre steps are not lost.
typedef struct {
    float pos[3];    // mm
    float vel[3];    // mm/s
    float heading;   // centi-degrees, 0 <= heading < 36000
    uint32_t clamps; // times the last-resort position clamp was needed
} phys_t;

// Rounded state, in the units the packet uses
typedef struct {
    int32_t  pos[3];   // mm
    int32_t  vel[3];   // mm/s
    uint16_t heading;  // centi-degrees, 0 to 35999
} phys_state_t;

// One step of dt seconds
void physics_step(phys_t *p, const phys_cmd_t *cmd, float dt);
phys_state_t physics_round(const phys_t *p);

#ifdef __cplusplus
}
#endif
