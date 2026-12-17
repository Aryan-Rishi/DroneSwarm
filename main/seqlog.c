// seqlog.c - see seqlog.h
#include "seqlog.h"

#define ERASED 0xFFFFFFFFu

typedef struct {
    bool blank;       // every word is erased
    bool valid;       // has a generation and at least one value
    uint16_t gen;
    uint16_t value;   // the last valid one
    unsigned next;    // after the last word that is not erased
} sector_t;

static uint32_t encode(uint16_t v) { return (uint32_t)v << 16 | (uint16_t)~v; }

static bool decode(uint32_t word, uint16_t *v)
{
    *v = word >> 16;
    return word == encode(*v);
}

static bool scan(const seqlog_io_t *io, unsigned sector, sector_t *s)
{
    bool has_gen = false, has_value = false;
    *s = (sector_t){ .blank = true };
    // To the end, not to the first erased word: a failed write may leave a gap
    for (unsigned i = 0; i < SEQLOG_WORDS; i++) {
        uint32_t word;
        uint16_t v;
        if (!io->read(sector, i, &word)) return false;
        if (word == ERASED) continue;
        s->blank = false;
        s->next = i + 1;
        if (!decode(word, &v)) continue;   // cut off by a reset
        if (i == 0) {
            s->gen = v;
            has_gen = true;
        } else {
            s->value = v;
            has_value = true;
        }
    }
    s->valid = has_gen && has_value;
    return true;
}

static bool erase(seqlog_t *log, unsigned sector)
{
    log->erases++;
    return log->io->erase(sector);
}

// Program the next free word. A word that did not come out right is left behind.
static bool put(seqlog_t *log, uint16_t v)
{
    uint32_t word;
    bool ok = log->io->program(log->sector, log->next, encode(v));
    bool read = log->io->read(log->sector, log->next, &word);
    if (!read || word != ERASED) log->next++;
    return ok && read && word == encode(v);
}

// Move the current value to a fresh sector. The old sector is erased last, so
// there is a valid sector with the newest value at every moment.
static bool compact(seqlog_t *log)
{
    unsigned old = log->sector, other = (old + 1) % SEQLOG_SECTORS;
    if (!erase(log, other)) return false;

    seqlog_t fresh = *log;
    fresh.sector = other;
    fresh.next = 0;
    fresh.gen++;
    if (!put(&fresh, fresh.gen) || !put(&fresh, log->value)) {
        // The old sector stays active. The fresh one may be valid all the same, and
        // would then hide every value stored from now on, so it has to go first
        if (!erase(log, other)) log->ready = false;
        return false;
    }
    *log = fresh;
    // If this fails, the generation still tells the two apart, and the next boot
    // or the next compaction erases it
    erase(log, old);
    return true;
}

// Both sectors are free to use: there is no valid value in either
static seqlog_result_t start_new(seqlog_t *log, const sector_t s[SEQLOG_SECTORS])
{
    uint16_t old;
    seqlog_result_t found = log->io->old_read(&old);
    if (found == SEQLOG_ERROR) return SEQLOG_ERROR;   // not the same as nothing stored
    for (unsigned i = 0; i < SEQLOG_SECTORS; i++)
        if (!s[i].blank && !erase(log, i)) return SEQLOG_ERROR;
    log->sector = 0;
    log->next = 0;
    log->gen = 1;
    log->ready = true;
    if (found == SEQLOG_EMPTY) return SEQLOG_EMPTY;
    if (!seqlog_append(log, old)) {
        log->ready = false;
        return SEQLOG_ERROR;
    }
    log->migrated = true;
    return SEQLOG_FOUND;
}

seqlog_result_t seqlog_open(seqlog_t *log, const seqlog_io_t *io)
{
    sector_t s[SEQLOG_SECTORS];
    *log = (seqlog_t){ .io = io };
    for (unsigned i = 0; i < SEQLOG_SECTORS; i++)
        if (!scan(io, i, &s[i])) return SEQLOG_ERROR;

    if (!s[0].valid && !s[1].valid) {
        seqlog_result_t result = start_new(log, s);
        if (result != SEQLOG_FOUND) return result;
    } else {
        // Generations wrap from 65535 to 0, so compare their distance
        unsigned a = !s[0].valid || (s[1].valid && (int16_t)(s[1].gen - s[0].gen) > 0);
        log->sector = a;
        log->next = s[a].next;
        log->gen = s[a].gen;
        log->value = s[a].value;
        log->has_value = true;
        log->ready = true;
        if (SEQLOG_WORDS - log->next < SEQLOG_MIN_FREE || !s[1 - a].blank) {
            // Without it there is still a value to go on from, and maybe room
            compact(log);
        }
    }
    // The value is safe here now. The old copy must go, or it could be taken for
    // the newest one if this log were ever lost. If this fails, the next boot retries.
    io->old_erase();
    return SEQLOG_FOUND;
}

bool seqlog_append(seqlog_t *log, uint16_t value)
{
    if (!log->ready) return false;
    if (log->next >= SEQLOG_WORDS && !(log->has_value && compact(log))) return false;
    if (log->next == 0 && !put(log, log->gen)) {
        // Without a generation, no value in this sector would count
        erase(log, log->sector);
        log->next = 0;
        return false;
    }
    if (!put(log, value)) return false;
    log->value = value;
    log->has_value = true;
    return true;
}
