// cmac_openssl.c - AES-128-CMAC for the laptop tests, in place of main/cmac_psa.c
#include <string.h>
#include <openssl/core_names.h>
#include <openssl/evp.h>
#include "auth.h"

static uint8_t s_key[AUTH_KEY_BYTES];

bool cmac_set_key(const uint8_t key[AUTH_KEY_BYTES])
{
    memcpy(s_key, key, sizeof(s_key));
    return true;
}

bool cmac16(const uint8_t *msg, size_t len, uint8_t tag16[16])
{
    size_t n = 0;
    OSSL_PARAM params[] = {
        OSSL_PARAM_construct_utf8_string(OSSL_MAC_PARAM_CIPHER, "AES-128-CBC", 0),
        OSSL_PARAM_construct_end(),
    };
    EVP_MAC *mac = EVP_MAC_fetch(NULL, "CMAC", NULL);
    EVP_MAC_CTX *ctx = EVP_MAC_CTX_new(mac);
    bool ok = ctx && EVP_MAC_init(ctx, s_key, sizeof(s_key), params) &&
              EVP_MAC_update(ctx, msg, len) && EVP_MAC_final(ctx, tag16, &n, 16) && n == 16;
    EVP_MAC_CTX_free(ctx);
    EVP_MAC_free(mac);
    return ok;
}
