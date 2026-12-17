// PKCE (RFC 7636, S256) and base64url. Pure C, no Arduino dependencies.
// SHA-256 uses BearSSL on the ESP8266 and a portable implementation elsewhere.
#ifndef PKCE_H
#define PKCE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PKCE_RANDOM_BYTES 32
#define PKCE_STR_LEN 43  // base64url of 32 bytes, no padding

// Unpadded base64url. Returns the string length, or 0 if out_cap is too small.
size_t b64url_encode(const uint8_t *in, size_t n, char *out, size_t out_cap);

void sha256(const uint8_t *data, size_t n, uint8_t out[32]);

// verifier = base64url(rnd), challenge = base64url(SHA-256(verifier)).
// The caller supplies the random bytes (hardware RNG on the device).
void pkce_from_random(const uint8_t rnd[PKCE_RANDOM_BYTES],
                      char verifier[PKCE_STR_LEN + 1],
                      char challenge[PKCE_STR_LEN + 1]);

#ifdef __cplusplus
}
#endif

#endif  // PKCE_H
