#include "oauth_msgs.h"

#include <stdio.h>
#include <string.h>

bool form_urlencode(const char *in, char *out, size_t cap) {
    static const char HEXDIGITS[] = "0123456789ABCDEF";  // not HEX: Arduino defines HEX
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *)in; *p; p++) {
        unsigned char c = *p;
        bool keep = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                    c == '*' || c == '-' || c == '.' || c == '_';
        size_t need = (keep || c == ' ') ? 1 : 3;
        if (o + need + 1 > cap) return false;
        if (keep) {
            out[o++] = (char)c;
        } else if (c == ' ') {
            out[o++] = '+';
        } else {
            out[o++] = '%';
            out[o++] = HEXDIGITS[c >> 4];
            out[o++] = HEXDIGITS[c & 15];
        }
    }
    if (cap == 0) return false;
    out[o] = '\0';
    return true;
}

size_t build_authorize_url(char *out, size_t cap, const char *challenge, const char *state) {
    char redirect[96], scope[64], ch[64], st[64];
    if (!form_urlencode(OAUTH_REDIRECT_URI, redirect, sizeof redirect) ||
        !form_urlencode(OAUTH_SCOPE, scope, sizeof scope) ||
        !form_urlencode(challenge, ch, sizeof ch) || !form_urlencode(state, st, sizeof st))
        return 0;
    // Same parameter order as Claude Code.
    int n = snprintf(out, cap,
                     "%s?code=true&client_id=%s&response_type=code&redirect_uri=%s"
                     "&scope=%s&code_challenge=%s&code_challenge_method=S256&state=%s",
                     OAUTH_AUTHORIZE_URL, OAUTH_CLIENT_ID, redirect, scope, ch, st);
    return (n < 0 || (size_t)n >= cap) ? 0 : (size_t)n;
}

static size_t serialize_into(const JsonDocument &d, char *out, size_t cap) {
    if (measureJson(d) + 1 > cap) return 0;
    return serializeJson(d, out, cap);
}

size_t build_exchange_body(char *out, size_t cap, const char *code, const char *state,
                           const char *verifier) {
    JsonDocument d;
    d["grant_type"] = "authorization_code";
    d["code"] = code;
    d["redirect_uri"] = OAUTH_REDIRECT_URI;
    d["client_id"] = OAUTH_CLIENT_ID;
    d["code_verifier"] = verifier;
    d["state"] = state;
    return serialize_into(d, out, cap);
}

size_t build_refresh_body(char *out, size_t cap, const char *refresh_token, const char *scope) {
    JsonDocument d;
    d["grant_type"] = "refresh_token";
    d["refresh_token"] = refresh_token;
    d["client_id"] = OAUTH_CLIENT_ID;
    d["scope"] = (scope && *scope) ? scope : OAUTH_SCOPE;  // Claude Code sends scope too
    return serialize_into(d, out, cap);
}

size_t build_revoke_body(char *out, size_t cap, const char *refresh_token) {
    JsonDocument d;
    d["token"] = refresh_token;
    d["token_type_hint"] = "refresh_token";
    d["client_id"] = OAUTH_CLIENT_ID;
    return serialize_into(d, out, cap);
}

void token_make_filter(JsonDocument &filter) {
    filter["access_token"] = true;
    filter["refresh_token"] = true;
    filter["expires_in"] = true;
    filter["refresh_token_expires_in"] = true;
    filter["scope"] = true;
}

static bool copy_str(JsonVariantConst v, char *out, size_t cap, bool *too_long) {
    const char *s = v.as<const char *>();
    if (!v.is<const char *>() || s == nullptr || *s == '\0') return false;
    size_t n = strlen(s);
    if (n + 1 > cap) {
        *too_long = true;
        return false;
    }
    memcpy(out, s, n + 1);
    return true;
}

TokenParse token_from_doc(const JsonDocument &doc, TokenResponse *out) {
    memset(out, 0, sizeof *out);
    bool too_long = false;
    if (!copy_str(doc["access_token"], out->access_token, sizeof out->access_token, &too_long))
        return too_long ? TokenParse::TooLong : TokenParse::MissingAccessToken;
    if (!copy_str(doc["refresh_token"], out->refresh_token, sizeof out->refresh_token, &too_long) &&
        too_long)
        return TokenParse::TooLong;
    JsonVariantConst exp = doc["expires_in"];
    if (!exp.is<int64_t>() || exp.as<int64_t>() <= 0) return TokenParse::BadExpiry;
    out->expires_in = exp.as<int64_t>();
    JsonVariantConst rexp = doc["refresh_token_expires_in"];
    out->refresh_expires_in = (rexp.is<int64_t>() && rexp.as<int64_t>() > 0) ? rexp.as<int64_t>() : 0;
    bool scope_too_long = false;
    if (!copy_str(doc["scope"], out->scope, sizeof out->scope, &scope_too_long))
        out->scope[0] = '\0';  // optional; an over-long scope is not fatal
    return TokenParse::Ok;
}

void error_kind_from_doc(const JsonDocument &doc, char *out, size_t cap) {
    if (cap == 0) return;
    out[0] = '\0';
    JsonVariantConst e = doc["error"];
    const char *kind = nullptr;
    if (e.is<const char *>())
        kind = e.as<const char *>();
    else if (e["type"].is<const char *>())
        kind = e["type"].as<const char *>();
    if (kind) snprintf(out, cap, "%s", kind);
}
