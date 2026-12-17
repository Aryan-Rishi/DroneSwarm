// swarm.h - where to fly: the leader's path, and how followers flock to it.
//
// The leader (the lowest node_id we know of) flies a circle. Everyone else adds
// up velocities: the leader's own, a pull towards it, alignment and cohesion
// with all neighbours, and separation from any that are too close.
//
// A neighbour's state is up to 9 s old, and older if packets are lost. So its
// position now is predicted, from its velocity and turn rate.
//
// GONE means not heard, not that the drone is not there. Nobody follows a gone
// neighbour, but for a while we still keep clear of where it should be.
//
// Every command changes by a limited amount per step, so a new leader cannot
// cause a jump.
//
// No RTOS or hardware calls: whole swarms are flown on the laptop in
// test/test_swarm.c, which is also how the numbers below were chosen.
// tasks.c runs it on the board.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "neighbours.h"
#include "phys_model.h"

#ifdef __cplusplus
extern "C" {
#endif

// ---- The leader's circle -----------------------------------------------------
// Level, at a steady speed and turn rate: then a prediction from two packets stays
// right for as long as needed. With a circle tilted by 8 m, the leader was 5 m from
// where followers expected it after two lost packets, and they came too close.
#define SW_CIRCLE_MM      25000.0f   // radius, around the centre of the cube
#define SW_LEADER_SPEED   2000.0f    // mm/s: one lap in 79 s
#define SW_LEADER_CLIMB   1000.0f    // mm/s
#define SW_AHEAD_RAD      0.35f      // steer for the point this far ahead on it

// ---- Followers ---------------------------------------------------------------
#define SW_SEPARATION_MM   7000.0f   // r_sep, between any two drones: closer than this, push apart
#define SW_STANDOFF_MM    12000.0f   // the leader pulls only from beyond this
#define SW_FOLLOW_SPEED   3000.0f    // mm/s, horizontal. Faster gathers 3 s sooner, but is harder to predict
#define SW_K_SEPARATION   0.3f       // velocity (mm/s) per mm too close
#define SW_K_LEADER       0.10f      // ... per mm beyond the standoff
#define SW_K_COHESION     0.01f      // ... per mm from the centre of the group
#define SW_W_ALIGNMENT    0.3f       // share of the group's mean velocity; the rest is the leader's

#define SW_K_WALL         0.3f       // fastest towards a wall, per mm before the wall zone
#define SW_WALL_SPEED     1000.0f    // mm/s: slowest flight back out of the wall zone

#define SW_PREDICT_MAX_S  30.0f      // predict no further ahead than this
#define SW_AVOID_GONE_S   60         // keep clear of a gone neighbour until this long after its last packet

// ---- Commands ----------------------------------------------------------------
// Together at most 3.5 m/s^2, below the 4 m/s^2 of the physics
#define SW_ACCEL          2000.0f    // change of forward speed, mm/s^2
#define SW_CLIMB_ACCEL    1500.0f    // change of climb speed, mm/s^2
#define SW_TURN_ACCEL     2500.0f    // speed x turn rate, mm/s^2
#define SW_K_YAW          1.0f       // turn rate per heading error, 1/s

typedef struct {
    phys_cmd_t cmd;          // the command, for physics

    // For the log
    bool  leading;
    float leader_mm;         // distance to where the leader should be now (0: we lead)
    float nearest_mm;        // the same for the nearest neighbour (-1: none)
    float accel;             // acceleration this command asks for, mm/s^2
} swarm_t;

void swarm_init(swarm_t *s);

// Work out the next command, dt seconds after the last one. now_us is the same
// clock as the table's heard_us.
void swarm_step(swarm_t *s, const phys_state_t *self, const neighbours_t *t, int64_t now_us, float dt);

// Where a node starts: always the same place for the same node_id, and different
// for different ones, so that drones do not start on top of each other. It is 15 to
// 35 m up, below the swarm: a node that reboots appears here before anyone has heard
// it, and needs about 20 s to climb, which is long enough to hear them.
phys_t swarm_home(const uint8_t node_id[6]);

// Where a neighbour should be now, in mm, and its velocity along the world axes
void swarm_predict(const neighbour_t *n, int64_t now_us, float pos[3], float vel[3]);

#ifdef __cplusplus
}
#endif
