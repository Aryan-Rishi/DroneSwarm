// auth.c - see auth.h
#include "auth.h"
#include <string.h>

bool auth_init(const uint8_t key[AUTH_KEY_BYTES])
{
    uint8_t any = 0;
    for (int i = 0; i < AUTH_KEY_BYTES; i++) any |= key[i];
    return any != 0 && cmac_set_key(key);
}

bool auth_tag(const uint8_t *msg, size_t len, uint8_t tag[AUTH_TAG_BYTES])
{
    uint8_t tag16[16];
    if (!cmac16(msg, len, tag16)) return false;
    memcpy(tag, tag16 + sizeof(tag16) - AUTH_TAG_BYTES, AUTH_TAG_BYTES);   // the last four
    return true;
}

bool auth_check(const uint8_t *msg, size_t len, const uint8_t tag[AUTH_TAG_BYTES])
{
    uint8_t want[AUTH_TAG_BYTES];
    if (!auth_tag(msg, len, want)) return false;   // cannot check it, so do not trust it
    uint8_t diff = 0;
    for (int i = 0; i < AUTH_TAG_BYTES; i++) diff |= want[i] ^ tag[i];   // no early exit
    return diff == 0;
}
