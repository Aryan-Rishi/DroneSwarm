// seqstore.h - sequence numbers that are never used twice, even after a reboot.
//
// Writing every number to flash would wear it out, so numbers are reserved in
// blocks (Lab07 Ex2). Flash holds the first number that has NOT been reserved,
// and is updated BEFORE any number of a new block is used. After a reboot the
// node carries on from the stored value: the rest of the old block is skipped,
// and nothing is repeated.
//
// The flash access is in seqstore_nvs.c. The rest has no ESP-IDF calls, so the
// laptop test can cut the power at every possible moment (test/test_seqstore.c).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// One flash write per 64 packets: about 160 a day at one packet every 8.5 s. A
// reboot skips at most 64 numbers, which receivers see as a jump forwards.
#define SEQ_BLOCK  64

// Read the stored value and reserve the first block. Call once at boot, before
// physics starts, because a flash write stops both cores for a moment.
// force: -1 normally; 0..65535 starts there instead (rollover test only).
// Returns false if flash does not work. seq_take() then keeps trying.
bool seq_init(int32_t force);

// The next number. Returns false, with no number, if a new block is needed and
// cannot be stored: sending anyway could repeat a number after a reboot.
// Only one task may call it.
bool seq_take(uint16_t *seq);

// The last number taken. Before the first, the one before it, which will never
// be used again. Any task may call it.
uint16_t seq_last(void);

// The storage: seqstore_nvs.c on the board, a fake in the laptop test.
typedef enum { SEQ_FOUND, SEQ_EMPTY, SEQ_ERROR } seq_read_t;
seq_read_t seqstore_read(uint16_t *value);
bool seqstore_write(uint16_t value);   // true only once it is safely in flash

#ifdef __cplusplus
}
#endif
