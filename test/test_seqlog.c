// Host test for the sequence number log in flash. Build and run from the project root:
//   gcc -O1 -Wall -Wextra -fsanitize=address,undefined -Imain test/test_seqlog.c main/seqlog.c main/seqstore.c
//       -o /tmp/test_seqlog && /tmp/test_seqlog
//
// The firmware's own reservation code (seqstore.c) runs on top of a fake flash
// that behaves like the real one: programming only clears bits and erasing only
// sets whole sectors. The power can go at any program or erase, leaving it half
// done, and operations can fail while the node carries on.
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "seqlog.h"
#include "seqstore.h"

static int failures;
#define CHECK(cond, ...) do { bool ok_ = (cond); \
    printf("%s  ", ok_ ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); \
    if (!ok_) failures++; } while (0)

// ---- Fake flash, with the old NVS value next to it ----

typedef struct {
    uint32_t word[SEQLOG_SECTORS][SEQLOG_WORDS];
    bool has_old;
    uint16_t old;
} flash_t;

static flash_t flash;
static int cut_at = -1;        // the power goes at this operation; -1: never
static int ops;                // programs and erases so far
static int fault_pct;          // operations that fail without a reset
static bool old_read_fails, in_flight;
static int flight_erases;
static const char *script;       // what the next operations do, see next_op()
static jmp_buf power_lost;

static uint32_t rnd(void) { return (uint32_t)rand() << 16 ^ (uint32_t)rand(); }
static bool fault(void) { return fault_pct && rand() % 100 < fault_pct; }
// For a fixed sequence of failures, one letter for each program and erase:
// '.' works, 'x' does nothing and fails, 'w' works but reports a failure
static char next_op(void) { return script && *script ? *script++ : '.'; }
static bool cut(void) { return ops++ == cut_at; }

// How much of a torn operation was done: nothing, everything, or random bits
static uint32_t torn_bits(int kind) { return kind == 0 ? 0 : kind == 1 ? ~0u : rnd(); }

static void tear_program(uint32_t *w, uint32_t value) { *w &= value | ~torn_bits(rand() % 4); }

static void tear_erase(uint32_t *sector)
{
    int kind = rand() % 4;
    for (int i = 0; i < SEQLOG_WORDS; i++) {
        // The chip first clears a sector, then erases it
        if (kind == 3 && rand() % 2) sector[i] = 0;
        else sector[i] |= torn_bits(kind);
    }
}

static bool f_read(unsigned s, unsigned i, uint32_t *value)
{
    *value = flash.word[s][i];
    return !fault();
}

static bool f_program(unsigned s, unsigned i, uint32_t value)
{
    uint32_t *w = &flash.word[s][i];
    if (cut()) {
        tear_program(w, value);
        longjmp(power_lost, 1);
    }
    if (fault()) {
        tear_program(w, value);
        return false;
    }
    char op = next_op();
    if (op != 'x') *w &= value;
    return op == '.';
}

static bool f_erase(unsigned s)
{
    flight_erases += in_flight;
    if (cut()) {
        tear_erase(flash.word[s]);
        longjmp(power_lost, 1);
    }
    if (fault()) {
        tear_erase(flash.word[s]);
        return false;
    }
    char op = next_op();
    if (op != 'x') memset(flash.word[s], 0xFF, sizeof flash.word[s]);
    return op == '.';
}

static seqlog_result_t f_old_read(uint16_t *value)
{
    if (old_read_fails || fault()) return SEQLOG_ERROR;
    if (flash.has_old) *value = flash.old;
    return flash.has_old ? SEQLOG_FOUND : SEQLOG_EMPTY;
}

static bool f_old_erase(void)
{
    if (!flash.has_old) return true;
    if (cut()) {
        flash.has_old = rand() % 2;   // NVS does it completely or not at all
        longjmp(power_lost, 1);
    }
    if (fault()) return false;
    flash.has_old = false;
    return true;
}

static const seqlog_io_t IO = { f_read, f_program, f_erase, f_old_read, f_old_erase };

// ---- The storage for seqstore.c, as in seqstore_flash.c ----

static seqlog_t nlog;
static uint16_t confirmed;      // the newest value reported as stored
static bool has_confirmed;
static int went_back;           // times the stored value was older than that

seq_read_t seqstore_read(uint16_t *value)
{
    seqlog_result_t r = seqlog_open(&nlog, &IO);
    if (r == SEQLOG_ERROR) return SEQ_ERROR;
    if (has_confirmed && (r == SEQLOG_EMPTY || (int16_t)(nlog.value - confirmed) < 0)) went_back++;
    if (r == SEQLOG_EMPTY) return SEQ_EMPTY;
    *value = nlog.value;
    return SEQ_FOUND;
}

bool seqstore_write(uint16_t value)
{
    if (!seqlog_append(&nlog, value)) {
        if (!nlog.ready) seqlog_open(&nlog, &IO);
        return false;
    }
    confirmed = value;
    has_confirmed = true;
    return true;
}

// ---- Helpers ----

static unsigned char used[65536];
static int repeated;

static bool boot(void)
{
    in_flight = false;
    bool ok = seq_init(-1);
    in_flight = true;
    return ok;
}

static void take(int n)
{
    uint16_t seq;
    while (n-- > 0) if (seq_take(&seq)) repeated += used[seq]++ > 0;
}

static void reset_counts(void)
{
    memset(used, 0, sizeof used);
    has_confirmed = false;
    repeated = went_back = flight_erases = ops = 0;
    cut_at = -1;
    fault_pct = 0;
    script = NULL;
}

static void blank_board(void)
{
    memset(&flash, 0xFF, sizeof flash);
    flash.has_old = false;
    reset_counts();
}

static uint32_t word(uint16_t v) { return (uint32_t)v << 16 | (uint16_t)~v; }

// A sector as the node leaves it after n values, the last of them being `last`
static void fill(unsigned s, uint16_t gen, int n, uint16_t last)
{
    memset(flash.word[s], 0xFF, sizeof flash.word[s]);
    flash.word[s][0] = word(gen);
    for (int i = 1; i <= n; i++) flash.word[s][i] = word(last - (uint16_t)((n - i) * SEQ_BLOCK));
}

static bool blank(unsigned s)
{
    for (int i = 0; i < SEQLOG_WORDS; i++) if (flash.word[s][i] != ~0u) return false;
    return true;
}

// Cut the power at every operation of "boot, then take n numbers", several times
// each. Then cut it again during the next boot, and then let the node boot.
static void cut_everywhere(const char *name, int n)
{
    static flash_t start;
    start = flash;
    static int total_repeated, total_back, not_booted, points, old_kept;   // static: longjmp keeps them
    total_repeated = total_back = not_booted = points = old_kept = 0;
    uint16_t first = start.has_old ? start.old : 0;
    volatile bool finished = false;
    for (volatile int k = 0; !finished; k++, points++) {
        for (volatile int tear = 0; tear < 12; tear++) {
            flash = start;
            reset_counts();
            if (start.has_old) {       // every number before the old value has been used
                confirmed = first;
                has_confirmed = true;
            }
            cut_at = k;
            if (!setjmp(power_lost)) {
                boot();
                take(n);
                finished = true;
            }
            ops = 0;
            cut_at = tear % 6;         // past the last operation: no second cut
            if (!setjmp(power_lost)) {
                boot();
                take(10);
            }
            cut_at = -1;
            not_booted += !boot();
            take(2 * SEQ_BLOCK);
            total_repeated += repeated;
            total_back += went_back;
            old_kept += flash.has_old;
        }
    }
    CHECK(total_repeated == 0 && total_back == 0 && not_booted == 0 && old_kept == 0,
          "%s: power cut at each of %d operations: %d numbers repeated, %d values lost, %d failed boots",
          name, points - 1, total_repeated, total_back, not_booted);
}

// ---- Tests ----

static void test_new_and_migration(void)
{
    uint16_t seq;

    blank_board();
    CHECK(boot() && seq_take(&seq) && seq == 0 && nlog.value == SEQ_BLOCK, "a new board starts from 0");
    boot();
    CHECK(seq_take(&seq) && seq == SEQ_BLOCK, "after a reboot it carries on from %u", seq);

    blank_board();
    flash.has_old = true;
    flash.old = 1856;
    CHECK(boot() && nlog.migrated && seq_take(&seq) && seq == 1856, "the value in NVS is carried over: first number %u", seq);
    CHECK(!flash.has_old, "and the NVS copy is gone");
    boot();
    CHECK(!nlog.migrated && seq_take(&seq) && seq == 1856 + SEQ_BLOCK, "the next boot uses the log");

    flash.has_old = true;
    flash.old = 7;
    boot();
    CHECK(!nlog.migrated && seq_take(&seq) && seq == 1856 + 2 * SEQ_BLOCK && !flash.has_old,
          "with a valid log, a value in NVS is ignored and removed");

    blank_board();
    flash.has_old = true;
    flash.old = 1856;
    old_read_fails = true;
    CHECK(!boot() && !seq_take(&seq), "an NVS error is not taken for a new board");
    old_read_fails = false;
    CHECK(seq_take(&seq) && seq == 1856, "it carries on once NVS can be read");

    blank_board();
    flash.has_old = true;
    flash.old = 1856;
    for (int i = 0; i < SEQLOG_WORDS; i++) flash.word[0][i] = flash.word[1][i] = rnd();
    CHECK(boot() && seq_take(&seq) && seq == 1856 && blank(1), "other data left in the partition is erased first");
}

static void test_torn_words(void)
{
    int wrong = 0, taken_for_valid = 0;
    for (int i = 0; i < 200000; i++) {
        blank_board();
        uint16_t value = rnd();
        uint32_t torn = ~0u & (word(value) | rnd());
        if (torn == word(value)) continue;   // complete after all
        flash.word[0][0] = word(1);
        flash.word[0][1] = word(640);
        flash.word[0][2] = torn;
        if (i >= 200) {                      // the long way round for the first 200 only
            taken_for_valid += torn >> 16 == (uint16_t)~torn;
            continue;
        }
        wrong += seqlog_open(&nlog, &IO) != SEQLOG_FOUND || nlog.value != 640;
        wrong += !seqlog_append(&nlog, 704) || flash.word[0][2] != torn;
        wrong += flash.word[0][torn == ~0u ? 2 : 3] != word(704);
        wrong += seqlog_open(&nlog, &IO) != SEQLOG_FOUND || nlog.value != 704;
    }
    CHECK(wrong == 0 && taken_for_valid == 0, "a torn word is skipped, never written again, and the value before it is kept");
}

static void test_sectors(void)
{
    const uint16_t gens[][2] = { {1, 2}, {2, 1}, {65535, 0}, {0, 65535}, {32767, 32768} };
    int wrong = 0;
    for (unsigned i = 0; i < sizeof gens / sizeof gens[0]; i++) {
        blank_board();
        fill(0, gens[i][0], 3, 1000);
        fill(1, gens[i][1], 3, 2000);
        bool second = (int16_t)(gens[i][1] - gens[i][0]) > 0;
        wrong += seqlog_open(&nlog, &IO) != SEQLOG_FOUND || nlog.value != (second ? 2000 : 1000);
    }
    CHECK(wrong == 0, "of two valid sectors the newer one is used, also across 65535 to 0");

    blank_board();
    fill(0, 5, 3, 1000);
    flash.word[1][0] = word(6);
    CHECK(seqlog_open(&nlog, &IO) == SEQLOG_FOUND && nlog.value == 1000, "a sector with a generation but no value does not count");

    blank_board();
    fill(0, 65535, 600, 1000);
    CHECK(seqlog_open(&nlog, &IO) == SEQLOG_FOUND && nlog.gen == 0 && nlog.value == 1000 && nlog.sector == 1 && blank(0),
          "the generation goes from 65535 to 0 when a fresh sector is started");
    CHECK(seqlog_open(&nlog, &IO) == SEQLOG_FOUND && nlog.value == 1000 && nlog.erases == 0, "and the next boot finds it, with nothing to erase");
}

static void test_when_it_erases(void)
{
    // word 0 is the generation, so n values leave 1023 - n free
    blank_board();
    fill(0, 1, 1023 - SEQLOG_MIN_FREE, 40000);
    seqlog_open(&nlog, &IO);
    bool kept = nlog.erases == 0 && nlog.sector == 0;
    blank_board();
    fill(0, 1, 1024 - SEQLOG_MIN_FREE, 40000);
    seqlog_open(&nlog, &IO);
    CHECK(kept && nlog.sector == 1 && nlog.next == 2 && blank(0), "a fresh sector at boot with fewer than %d free words, not before", SEQLOG_MIN_FREE);

    // The worst boot that does not start a fresh sector: exactly 512 free
    blank_board();
    fill(0, 1, 1023 - SEQLOG_MIN_FREE, 1000);
    boot();
    int in_flight_ok = 0;
    for (uint16_t v = nlog.value + SEQ_BLOCK; !nlog.erases && in_flight_ok < 2000; v += SEQ_BLOCK) in_flight_ok += seqstore_write(v);
    CHECK(in_flight_ok == SEQLOG_MIN_FREE && flight_erases == 2 && nlog.next == 3,
          "in flight, %d values are stored without erasing; the next one needs a fresh sector", in_flight_ok - 1);

    blank_board();
    boot();
    int writes = 0;
    for (uint16_t v = nlog.value + SEQ_BLOCK; writes < 500; v += SEQ_BLOCK) writes += seqstore_write(v);
    CHECK(flight_erases == 0, "%d reservations after a fresh boot: %d erases in flight", writes, flight_erases);
}

static void test_power_cuts(void)
{
    blank_board();
    cut_everywhere("new board", 3 * SEQ_BLOCK);

    blank_board();
    flash.has_old = true;
    flash.old = 1856;
    cut_everywhere("move from NVS", 3 * SEQ_BLOCK);

    blank_board();
    flash.has_old = true;
    flash.old = 65500;
    for (int i = 0; i < SEQLOG_WORDS; i++) flash.word[0][i] = flash.word[1][i] = rnd();
    cut_everywhere("move from NVS, old data in the partition, rollover", 3 * SEQ_BLOCK);

    blank_board();
    fill(1, 65535, 700, 30000);
    cut_everywhere("fresh sector at boot", 3 * SEQ_BLOCK);

    blank_board();
    fill(0, 7, 1023 - SEQLOG_MIN_FREE, 30000);
    cut_everywhere("fresh sector in flight", (SEQLOG_MIN_FREE + 3) * SEQ_BLOCK);
}

// One failure at the worst moment, without a reset. The node carries on, stores more
// values, and reboots: the newest value must still be there.
static void test_single_failures(void)
{
    // The generation of a new log fails. It must be there before any value counts
    const char *const header[] = { "x", "w" };
    int wrong = 0;
    for (int i = 0; i < 2; i++) {
        blank_board();
        seqlog_open(&nlog, &IO);
        script = header[i];
        wrong += seqlog_append(&nlog, 64);         // must not be reported as stored
        wrong += !seqlog_append(&nlog, 64) || !seqlog_append(&nlog, 128);
        wrong += seqlog_open(&nlog, &IO) != SEQLOG_FOUND || nlog.value != 128;
    }
    // Garbage in the first word, as after a torn write that the node survived
    blank_board();
    seqlog_open(&nlog, &IO);
    flash.word[0][0] = 0xFFFF00FF;
    wrong += seqlog_append(&nlog, 64);
    wrong += !seqlog_append(&nlog, 64);
    wrong += seqlog_open(&nlog, &IO) != SEQLOG_FOUND || nlog.value != 64;
    CHECK(wrong == 0, "a generation that fails to be written is written again before any value");

    // Full sector: erase the other, write generation and value, erase the old.
    // The value arrives but is reported as failed, so the fresh sector looks valid
    blank_board();
    fill(0, 7, 1023, 5000);
    nlog = (seqlog_t){ .io = &IO, .next = 1024, .gen = 7, .value = 5000, .has_value = true, .ready = true };
    script = "..w";
    wrong = seqlog_append(&nlog, 5064) || !nlog.ready || nlog.sector != 0 || !blank(1);
    CHECK(wrong == 0, "a fresh sector that failed is erased, so it cannot hide newer values");

    // The same with room left in the old sector, as at boot: later values go there
    blank_board();
    fill(0, 7, 600, 5000);
    script = "..w";
    wrong = seqlog_open(&nlog, &IO) != SEQLOG_FOUND || nlog.sector != 0;
    wrong += !seqlog_append(&nlog, 5064) || !seqlog_append(&nlog, 5128);
    wrong += seqlog_open(&nlog, &IO) != SEQLOG_FOUND || nlog.value != 5128;
    CHECK(wrong == 0, "values stored after a failed move to a fresh sector survive a reboot");

    // And that erase fails too: no value may be stored until the log is opened again
    blank_board();
    fill(0, 7, 600, 5000);
    script = "..wx";
    wrong = seqlog_open(&nlog, &IO) != SEQLOG_FOUND || nlog.value != 5000;
    wrong += seqlog_append(&nlog, 5064) || nlog.ready;
    wrong += seqlog_open(&nlog, &IO) != SEQLOG_FOUND || nlog.value != 5000;
    wrong += !seqlog_append(&nlog, 5064);
    wrong += seqlog_open(&nlog, &IO) != SEQLOG_FOUND || nlog.value != 5064;
    CHECK(wrong == 0, "if that erase fails too, nothing is stored until the log is opened again");
}

// Operations that fail, report a failure although they worked, or are half done,
// while the node carries on; mixed with resets at random moments
static void test_faults(void)
{
    static volatile int total_repeated, total_back, given, compactions;
    for (volatile int run = 0; run < 3000; run++) {
        blank_board();
        fill(run % 2, (uint16_t)(65533 + run % 5), 1023 - run % 12, 5000);
        confirmed = 5000;
        has_confirmed = true;
        for (volatile int b = 0; b < 12; b++) {
            fault_pct = run % 3 ? 20 : 3;
            cut_at = rand() % 2 ? rand() % 30 : -1;
            ops = 0;
            if (!setjmp(power_lost)) {
                // Faults while 2048 words are read would make every boot fail
                int pct = fault_pct;
                if (rand() % 4) fault_pct = 0;
                boot();
                fault_pct = pct;
                if (nlog.ready && rand() % 2) {   // nearly full, so that it has to erase in flight
                    while (nlog.next < SEQLOG_WORDS - 2) flash.word[nlog.sector][nlog.next++] = word(nlog.value);
                }
                unsigned sector = nlog.sector;
                take(rand() % (12 * SEQ_BLOCK));
                compactions += nlog.sector != sector;
            }
        }
        for (int i = 0; i < 65536; i++) given += used[i];
        total_repeated += repeated;
        total_back += went_back;
    }
    CHECK(total_repeated == 0 && total_back == 0 && compactions > 100,
          "flash faults and resets: %d numbers given out, %d fresh sectors in flight, %d numbers repeated, %d values lost",
          given, compactions, total_repeated, total_back);
}

int main(void)
{
    srand(1);
    test_new_and_migration();
    test_torn_words();
    test_sectors();
    test_when_it_erases();
    test_power_cuts();
    test_single_failures();
    test_faults();
    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures != 0;
}
