// tasks.h - the swarm control task.
// (Physics is in physics.c, the radio in radio_task.cpp, telemetry in telemetry.c.)
//
// Still a STUB, but with its final shape (priority, core, period, watchdog,
// timing monitor), so the timing evidence collected now is representative. Its
// real body arrives in Phase F: leader trajectory, boids + leader attraction.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Start swarm_ctrl.
// Call after logger_start() and physics_start().
void tasks_start(void);

#ifdef __cplusplus
}
#endif
