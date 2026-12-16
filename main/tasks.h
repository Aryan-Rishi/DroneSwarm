// tasks.h - the swarm control task: runs the controller (swarm.c) at 10 Hz.
// (Physics is in physics.c, the radio in radio_task.cpp, telemetry in telemetry.c.)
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
