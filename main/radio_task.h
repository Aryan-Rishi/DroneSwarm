// radio_task.h - the LoRa task: the only code that touches the SX1276.
//
// Broadcasts this node's state on the agreed schedule, and checks and logs the
// packets that arrive. Phase E adds the replay window and the neighbour table.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Start radio_io. Call after physics_start(), which has the state to send, and
// auth_init(), which has the key.
void radio_start(void);

#ifdef __cplusplus
}
#endif
