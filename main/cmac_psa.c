// cmac_psa.c - AES-128-CMAC on the board (the interface is in auth.h).
//
// ESP-IDF 6 ships mbedTLS 4, where the mbedtls_cipher_cmac_*() calls used in
// Lab06 are private. PSA Crypto is the public interface to the same algorithm,
// and ESP-IDF runs it on the ESP32's AES hardware.
#include "auth.h"
#include "psa/crypto.h"

static psa_key_id_t s_key = PSA_KEY_ID_NULL;

bool cmac_set_key(const uint8_t key[AUTH_KEY_BYTES])
{
    if (psa_crypto_init() != PSA_SUCCESS) return false;   // harmless if already done
    psa_destroy_key(s_key);                               // does nothing for a null key
    s_key = PSA_KEY_ID_NULL;

    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attr, PSA_KEY_TYPE_AES);
    psa_set_key_bits(&attr, 8 * AUTH_KEY_BYTES);
    psa_set_key_algorithm(&attr, PSA_ALG_CMAC);
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_SIGN_MESSAGE);
    return psa_import_key(&attr, key, AUTH_KEY_BYTES, &s_key) == PSA_SUCCESS;
}

bool cmac16(const uint8_t *msg, size_t len, uint8_t tag16[16])
{
    size_t n = 0;
    return psa_mac_compute(s_key, PSA_ALG_CMAC, msg, len, tag16, 16, &n) == PSA_SUCCESS && n == 16;
}
