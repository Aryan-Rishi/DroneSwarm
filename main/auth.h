// auth.h - the packet's authentication tag: AES-128-CMAC, truncated to 4 bytes.
//
// The class rule (CW1_Context §3.3): the tag is the LAST four bytes of the
// 16-byte CMAC, in order. Using the first four would look just as random, but
// every other node would reject our packets.
//
// The CMAC itself is in cmac_psa.c. The rest (auth.c) has no ESP-IDF calls, so
// the laptop tests run the same code with OpenSSL's CMAC in its place.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AUTH_KEY_BYTES  16
#define AUTH_TAG_BYTES  4

// The module's published default key (Lab10 p.1): for demo day and for test
// vectors. It is public, so it protects nothing. Our real key is in secrets.h.
static const uint8_t DEMO_KEY[AUTH_KEY_BYTES] = {
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
    0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
};

// The CMAC primitive: cmac_psa.c on the board, test/cmac_openssl.c on the laptop.
// cmac_set_key() replaces any earlier key. Call it only while no other task is
// using the tags (in practice: at boot, before the radio starts).
bool cmac_set_key(const uint8_t key[AUTH_KEY_BYTES]);
bool cmac16(const uint8_t *msg, size_t len, uint8_t tag16[16]);

// Choose the key. Returns false for an all-zero key, which means secrets.h
// still holds the template.
bool auth_init(const uint8_t key[AUTH_KEY_BYTES]);

// Compute the tag of msg. Returns false, with no tag, if the CMAC fails.
bool auth_tag(const uint8_t *msg, size_t len, uint8_t tag[AUTH_TAG_BYTES]);

// True only if tag is correct for msg. Takes the same time wherever the first
// wrong byte is, so timing does not help anyone to guess a tag byte by byte.
bool auth_check(const uint8_t *msg, size_t len, const uint8_t tag[AUTH_TAG_BYTES]);

#ifdef __cplusplus
}
#endif
