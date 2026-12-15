// radio_task.h - the LoRa task: the only code that touches the SX1276.
//
// Phase B: sends a 47-byte test frame on the agreed schedule and receives other
// boards' test frames. Phase C replaces the test frame with the real packet.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Start radio_io. Call after logger_start().
void radio_start(void);

#ifdef __cplusplus
}
#endif
