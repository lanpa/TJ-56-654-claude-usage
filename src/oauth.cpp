#ifndef BRINGUP

#include "oauth.h"
#include "log.h"

#include <Arduino.h>
#include <string.h>

#include "net.h"
#include "oauth_msgs.h"

static char g_body[640];         // request body: holds secrets, wiped after use
static TokenResponse g_resp;     // parsed response: holds secrets, wiped after use

static void wipe(void *p, size_t n) {
    volatile uint8_t *b = (volatile uint8_t *)p;
    while (n--) *b++ = 0;
}

void oauth_start_login(PendingLogin *p, uint64_t now_ms) {
    uint8_t rnd[PKCE_RANDOM_BYTES], st[32];
    ESP.random(rnd, sizeof rnd);  // hardware RNG
    ESP.random(st, sizeof st);
    pkce_from_random(rnd, p->verifier, p->challenge);
    b64url_encode(st, sizeof st, p->state, sizeof p->state);
    p->started_ms = now_ms;
    p->active = true;
    wipe(rnd, sizeof rnd);
}

// POSTs g_body to the token endpoint and applies a 200 response to t.
static AuthResult token_post(const char *path, Tokens *t, int64_t now, fetch_err_t *err, int *status) {
    BearSSL::WiFiClientSecure client;
    HttpResponse r;
    https_request(client, OAUTH_TOKEN_HOST, "POST", path, nullptr, g_body, &r);
    wipe(g_body, sizeof g_body);
    *status = r.status;
    *err = r.err;
    if (r.err != FETCH_OK) {
        client.stop();
        return AuthResult::Transient;
    }
    if (r.status != 200) {
        char kind[40];
        parse_error_kind(client, kind, sizeof kind);
        client.stop();
        LOG("[oauth] token endpoint %d %s\n", r.status, kind);
        *err = (r.status == 429) ? FETCH_RATE_LIMITED : FETCH_HTTP;
        return (r.status == 400 || r.status == 401) ? AuthResult::Dead : AuthResult::Transient;
    }
    TokenParse p = parse_token_response(client, &g_resp);
    client.stop();
    if (p != TokenParse::Ok) {
        LOG("[oauth] token response unusable (%d)\n", (int)p);
        wipe(&g_resp, sizeof g_resp);
        *err = FETCH_BAD_RESPONSE;
        return AuthResult::Transient;
    }
    strcpy(t->access_token, g_resp.access_token);
    if (g_resp.refresh_token[0]) strcpy(t->refresh_token, g_resp.refresh_token);  // else keep the old one
    t->expires_at = now + g_resp.expires_in;
    if (g_resp.refresh_expires_in > 0) t->refresh_expires_at = now + g_resp.refresh_expires_in;
    if (g_resp.scope[0]) strcpy(t->scope, g_resp.scope);
    t->valid = true;
    bool rotated = g_resp.refresh_token[0] != '\0';
    wipe(&g_resp, sizeof g_resp);
    bool saved = store_save_tokens(t);  // first thing after success
    LOG("[oauth] tokens updated (rotated: %s, saved: %s, access expires in %ld s)\n",
                  rotated ? "yes" : "no", saved ? "yes" : "NO", (long)(t->expires_at - now));
    return AuthResult::Ok;
}

AuthResult oauth_exchange(const char *code, const PendingLogin *p, Tokens *t, int64_t now,
                          fetch_err_t *err, int *status) {
    if (!build_exchange_body(g_body, sizeof g_body, code, p->state, p->verifier)) {
        *err = FETCH_BAD_RESPONSE;
        *status = 0;
        return AuthResult::Dead;
    }
    tokens_wipe(t);
    return token_post(OAUTH_TOKEN_PATH, t, now, err, status);
}

AuthResult oauth_refresh(Tokens *t, int64_t now, fetch_err_t *err, int *status) {
    if (!build_refresh_body(g_body, sizeof g_body, t->refresh_token, t->scope)) {
        *err = FETCH_BAD_RESPONSE;
        *status = 0;
        return AuthResult::Dead;
    }
    return token_post(OAUTH_TOKEN_PATH, t, now, err, status);
}

bool oauth_revoke(const char *refresh_token) {
    if (!build_revoke_body(g_body, sizeof g_body, refresh_token)) return false;
    BearSSL::WiFiClientSecure client;
    HttpResponse r;
    https_request(client, OAUTH_TOKEN_HOST, "POST", OAUTH_REVOKE_PATH, nullptr, g_body, &r);
    wipe(g_body, sizeof g_body);
    client.stop();
    return r.err == FETCH_OK && r.status == 200;
}

#endif  // BRINGUP
