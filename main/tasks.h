// tasks.h - the non-physics tasks of the node.
//
// Phase A: these are STUBS that already have their final shape (priority,
// core, period or wake-up rule, watchdog, timing monitor), so the timing
// evidence collected now is representative. Their real bodies arrive in:
//   radio_io   -> Phase B (LoRa), C (packet/CMAC), E (freshness, neighbour table)
//   swarm_ctrl -> Phase F (leader trajectory, boids + leader attraction)
//   telemetry  -> Phase D (MQTT JSON to COMP0221/swarm/0/state)
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Start radio_io, swarm_ctrl, telemetry (and stress tasks if configured).
// Call after logger_start() and physics_start().
void tasks_start(void);

#ifdef __cplusplus
}
#endif
