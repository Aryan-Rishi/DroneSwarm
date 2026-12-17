// seqlog.h - one 16-bit number kept in flash, without erasing flash in flight.
//
// On the ESP32 every flash operation stops both cores. Programming a word takes
// well under 1 ms, but erasing a sector takes tens of ms and makes physics miss
// its deadline. So each new value is appended to flash that was erased earlier,
// and erasing is done at boot, before physics starts.
//
// Two sectors of 1024 words. A word is (v << 16) | (uint16_t)~v, so each bit of
// v is stored once as it is and once inverted. Programming can only clear bits:
// a word that was cut off half-way has a pair of bits that are both 1, and is
// not valid. The same goes for an erased word.
//   word 0         generation number of the sector
//   words 1..1023  the values, oldest first
// A sector counts only if it has a valid generation and at least one valid value.
// The one with the newer generation is active, and its last valid value is current.
//
// There are no ESP-IDF calls here, so the laptop test can cut the power at every
// flash operation (test/test_seqlog.c). The board's side is in seqstore_flash.c.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SEQLOG_SECTORS   2
#define SEQLOG_WORDS     1024   // 4 KB
#define SEQLOG_MIN_FREE  512    // with fewer free words than this at boot, start a fresh sector

typedef enum { SEQLOG_FOUND, SEQLOG_EMPTY, SEQLOG_ERROR } seqlog_result_t;

// All return false if the operation failed
typedef struct {
    bool (*read)(unsigned sector, unsigned word, uint32_t *value);
    bool (*program)(unsigned sector, unsigned word, uint32_t value);
    bool (*erase)(unsigned sector);
    // The store used before this one (NVS), which is moved into the log once
    seqlog_result_t (*old_read)(uint16_t *value);
    bool (*old_erase)(void);   // true also if there was nothing to erase
} seqlog_io_t;

typedef struct {
    const seqlog_io_t *io;
    unsigned sector;      // the active one
    unsigned next;        // the next free word in it; 0 if it has no generation yet
    uint16_t gen;
    uint16_t value;       // valid if has_value
    bool has_value;
    bool ready;           // values can be stored; if not, call seqlog_open() again
    bool migrated;        // seqlog_open() took the value from the old store
    unsigned erases;      // since seqlog_open() started
} seqlog_t;

// Find the current value and make room for new ones. It may erase flash, so call
// it before physics starts. FOUND: the value is in log->value. EMPTY: nothing was
// ever stored, here or in the old store. ERROR: flash failed; call it again.
seqlog_result_t seqlog_open(seqlog_t *log, const seqlog_io_t *io);

// Store a new value. Returns true only if it was read back correctly. It programs
// one word, unless the sector is full (after 511 or more values since boot): then
// it has to erase, which shows in log->erases.
bool seqlog_append(seqlog_t *log, uint16_t value);

#ifdef __cplusplus
}
#endif
