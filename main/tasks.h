// tasks.h - the swarm control and telemetry tasks.
// (Physics is in physics.c, the radio in radio_task.cpp.)
//
// These are still STUBS that already have their final shape (priority,
// core, period or wake-up rule, watchdog, timing monitor), so the timing
// evidence collected now is representative. Their real bodies arrive in:
//   swarm_ctrl -> Phase F (leader trajectory, boids + leader attraction)
//   telemetry  -> Phase D (MQTT JSON to COMP0221/swarm/0/state)
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Start swarm_ctrl and telemetry.
// Call after logger_start() and physics_start().
void tasks_start(void);

#ifdef __cplusplus
}
#endif
