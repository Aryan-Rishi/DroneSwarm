// seqstore.c - see seqstore.h
#include "seqstore.h"
#include <stdatomic.h>

// uint16_t arithmetic wraps from 65535 to 0, which is what the packet needs
static uint16_t s_next;            // the next number to use
static uint16_t s_end;             // the first number that is not reserved
static bool s_loaded;
static _Atomic uint16_t s_last;

static bool load(int32_t force)
{
    uint16_t stored = 0;   // a new board starts from 0
    // An error is not the same as nothing stored: starting from 0 would repeat numbers
    if (force < 0 && seqstore_read(&stored) == SEQ_ERROR) return false;
    s_next = s_end = force < 0 ? stored : (uint16_t)force;
    atomic_store(&s_last, (uint16_t)(s_next - 1));
    s_loaded = true;
    return true;
}

static bool reserve(void)
{
    uint16_t end = s_next + SEQ_BLOCK;
    if (!seqstore_write(end)) return false;
    s_end = end;
    return true;
}

bool seq_init(int32_t force)
{
    s_loaded = false;
    return load(force) && reserve();
}

bool seq_take(uint16_t *seq)
{
    if (!s_loaded && !load(-1)) return false;
    if (s_next == s_end && !reserve()) return false;
    *seq = s_next++;
    atomic_store(&s_last, *seq);
    return true;
}

uint16_t seq_last(void) { return atomic_load(&s_last); }
