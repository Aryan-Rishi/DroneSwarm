// simnodes.h - simulated neighbours, for testing the swarm with one board
// (Lab08, "If you are behind"). Compiled in only when CW1_SIM_NODES is above 0.
//
// Up to three virtual drones run in one task, each with its own physics, table and
// controller. Their packets are packed and tagged like any others and go straight
// to our own radio task, which checks them as if they had been received.
// They are never transmitted and never published over MQTT.
//
// The first one has the lowest node_id, so it leads. Every 4 min it is switched off
// for 60 s, and this board must take over. As it comes back, the last one reboots.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void simnodes_start(void);   // call after radio_start()

#ifdef __cplusplus
}
#endif
