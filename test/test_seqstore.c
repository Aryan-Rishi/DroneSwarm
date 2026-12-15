// Host test for the sequence number reservation. Build and run from the project root:
//   gcc -Wall -Wextra -fsanitize=address,undefined -Imain test/test_seqstore.c main/seqstore.c
//       -o /tmp/test_seqstore && /tmp/test_seqstore
#include <stdio.h>
#include <string.h>
#include "seqstore.h"

static int failures;
#define CHECK(cond, ...) do { bool ok_ = (cond); \
    printf("%s  ", ok_ ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); \
    if (!ok_) failures++; } while (0)

// ---- Fake flash ----
static uint16_t flash;
static bool has_value, read_fails;
static enum { WRITE_OK, WRITE_LOST, WRITE_DONE_BUT_FAILED } write_mode;
static int writes;

seq_read_t seqstore_read(uint16_t *value)
{
    if (read_fails) return SEQ_ERROR;
    if (has_value) *value = flash;
    return has_value ? SEQ_FOUND : SEQ_EMPTY;
}

bool seqstore_write(uint16_t value)
{
    if (write_mode == WRITE_LOST) return false;
    flash = value;
    has_value = true;
    writes++;
    return write_mode == WRITE_OK;
}

static void new_board(void)
{
    has_value = read_fails = false;
    write_mode = WRITE_OK;
    writes = 0;
}

static unsigned char used[65536];

// Take n numbers. Returns how many had been used before.
static int take(int n)
{
    int repeated = 0;
    uint16_t seq;
    while (n-- > 0 && seq_take(&seq)) repeated += used[seq]++ > 0;
    return repeated;
}

int main(void)
{
    uint16_t seq = 0;

    new_board();
    CHECK(seq_init(-1) && flash == SEQ_BLOCK, "a new board reserves 0..%d before using any", SEQ_BLOCK - 1);
    CHECK(seq_last() == 65535, "before the first broadcast, telemetry does not use number 0");
    CHECK(seq_take(&seq) && seq == 0 && seq_last() == 0, "the first number is 0");

    // Reboot after every possible count within three blocks
    memset(used, 0, sizeof(used));
    new_board();
    int repeated = 0, boots = 0;
    for (int n = 0; n <= 3 * SEQ_BLOCK; n++, boots++) {
        seq_init(-1);
        uint16_t unused = seq_last();
        repeated += take(n);
        if (n == 0) repeated += seq_last() != unused;
    }
    CHECK(repeated == 0, "%d reboots, after 0 to %d packets: %d numbers repeated", boots, 3 * SEQ_BLOCK, repeated);

    // Reboot with the write cut off before or after it reached flash
    memset(used, 0, sizeof(used));
    new_board();
    repeated = 0;
    for (int i = 0; i < 200; i++) {
        write_mode = WRITE_OK;
        seq_init(-1);
        write_mode = i % 2 ? WRITE_LOST : WRITE_DONE_BUT_FAILED;
        repeated += take(SEQ_BLOCK + 10);   // stops at the end of the block
    }
    CHECK(repeated == 0, "200 resets during a write: %d numbers repeated", repeated);

    new_board();
    seq_init(-1);
    take(SEQ_BLOCK);
    write_mode = WRITE_LOST;
    CHECK(!seq_take(&seq), "no number is given out if the next block cannot be stored");
    write_mode = WRITE_OK;
    CHECK(seq_take(&seq) && seq == SEQ_BLOCK, "it carries on once flash works again");

    new_board();
    has_value = true;
    flash = 640;
    read_fails = true;
    CHECK(!seq_init(-1) && !seq_take(&seq), "a read error is not taken for a new board");
    read_fails = false;
    CHECK(seq_take(&seq) && seq == 640, "it carries on from the stored value once flash can be read");

    new_board();
    seq_init(65530);
    bool right = true;
    for (int i = 0; i < 20; i++) right &= seq_take(&seq) && seq == (uint16_t)(65530 + i);
    CHECK(right && flash == (uint16_t)(65530 + SEQ_BLOCK), "65530..65535 are followed by 0, 1, ...");
    seq_init(-1);
    CHECK(seq_take(&seq) && seq == 58, "a reboot after the rollover carries on from the stored %u", seq);

    new_board();
    seq_init(-1);
    take(10165);   // a day at 8 to 9 s
    CHECK(writes == 10165 / SEQ_BLOCK + 1, "a day of broadcasts: %d flash writes", writes);

    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures != 0;
}
