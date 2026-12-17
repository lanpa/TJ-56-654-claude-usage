// Device OAuth: PKCE login (manual code paste), refresh, revoke.
#pragma once

#include <stdint.h>

#include "pkce.h"
#include "policy.h"
#include "store.h"

#define LOGIN_TTL_MS (15UL * 60 * 1000)  // a started login stays valid this long

struct PendingLogin {
    bool active;
    uint64_t started_ms;
    char verifier[PKCE_STR_LEN + 1];  // never leaves the device
    char state[PKCE_STR_LEN + 1];
    char challenge[PKCE_STR_LEN + 1];  // the URL is rebuilt from this when shown
};

enum class AuthResult {
    Ok,         // tokens updated (and already saved)
    Dead,       // 400/401: code or refresh token rejected -> login needed
    Transient,  // network, 429, 5xx: try again later
};

// Fresh verifier/state from the hardware RNG and the authorize URL.
void oauth_start_login(PendingLogin *p, uint64_t now_ms);

// Exchanges a pasted code. On Ok the new tokens are saved before returning.
AuthResult oauth_exchange(const char *code, const PendingLogin *p, Tokens *t, int64_t now,
                          fetch_err_t *err, int *status);

// Refreshes t in place. The rotated pair is saved immediately on success,
// because the old refresh token is dead from that moment (no grace period).
AuthResult oauth_refresh(Tokens *t, int64_t now, fetch_err_t *err, int *status);

// Best effort; also invalidates the access token server-side.
bool oauth_revoke(const char *refresh_token);
