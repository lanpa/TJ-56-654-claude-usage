#include "policy.h"

#include <stdio.h>
#include <string.h>

static bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

static bool token_char(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
           c == '-' || c == '.' || c == '_' || c == '~' || c == '+' || c == '/' || c == '=';
}

// Finds "?name=" or "&name=" inside [s, s+n) and returns the value span.
static bool find_query_param(const char *s, size_t n, const char *name,
                             const char **val, size_t *len) {
    size_t nl = strlen(name);
    for (size_t i = 0; i + nl + 1 < n; i++) {
        if ((s[i] == '?' || s[i] == '&') && memcmp(s + i + 1, name, nl) == 0 && s[i + 1 + nl] == '=') {
            const char *v = s + i + 2 + nl;
            size_t k = 0;
            while (v + k < s + n && v[k] != '&' && v[k] != '#') k++;
            *val = v;
            *len = k;
            return true;
        }
    }
    return false;
}

static code_parse_t copy_part(const char *src, size_t len, char *dst, size_t cap) {
    if (len == 0) return CODE_EMPTY_PART;
    if (len + 1 > cap) return CODE_TOO_LONG;
    for (size_t i = 0; i < len; i++)
        if (!token_char(src[i])) return CODE_BAD_CHAR;
    memcpy(dst, src, len);
    dst[len] = '\0';
    return CODE_OK;
}

code_parse_t parse_code_state(const char *in, const char *expected_state,
                              char *code, size_t code_cap, char *state, size_t state_cap) {
    if (in == NULL) return CODE_EMPTY;
    while (is_space(*in)) in++;
    size_t n = strlen(in);
    while (n > 0 && is_space(in[n - 1])) n--;
    if (n == 0) return CODE_EMPTY;

    const char *c, *s;
    size_t cl, sl;
    if (find_query_param(in, n, "code", &c, &cl) && find_query_param(in, n, "state", &s, &sl)) {
        // pasted the callback URL
    } else {
        const char *hash = memchr(in, '#', n);
        if (hash == NULL) return CODE_NO_STATE;
        c = in;
        cl = (size_t)(hash - in);
        s = hash + 1;
        sl = n - cl - 1;
    }
    code_parse_t r = copy_part(c, cl, code, code_cap);
    if (r == CODE_OK) r = copy_part(s, sl, state, state_cap);
    if (r == CODE_OK && expected_state != NULL && strcmp(state, expected_state) != 0)
        r = CODE_STATE_MISMATCH;
    return r;
}

bool clock_is_valid(int64_t now) { return now >= 1735689600; /* 2025-01-01T00:00:00Z */ }

bool token_needs_refresh(int64_t now, int64_t expires_at) {
    if (expires_at <= 0) return true;
    return expires_at - REFRESH_MARGIN_S < now;
}

// Parses a non-negative decimal integer with optional surrounding whitespace.
// HTTP-date values (also legal for Retry-After) are rejected -> doubling.
static bool parse_seconds(const char *s, uint32_t *out) {
    if (s == NULL) return false;
    while (is_space(*s)) s++;
    if (*s < '0' || *s > '9') return false;
    uint64_t v = 0;
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (uint64_t)(*s++ - '0');
        if (v > 0xFFFFFFFFu) v = 0xFFFFFFFFu;  // saturate; clamped by the caller
    }
    while (is_space(*s)) s++;
    if (*s != '\0') return false;
    *out = (uint32_t)v;
    return true;
}

uint32_t backoff_next_s(const char *retry_after, uint32_t prev_s, uint32_t interval_s) {
    uint32_t wait, ra;
    if (parse_seconds(retry_after, &ra) && ra > 0) {
        wait = ra > RETRY_AFTER_MAX_S ? RETRY_AFTER_MAX_S : ra;
    } else {
        uint64_t w = prev_s > 0 ? (uint64_t)prev_s * 2 : (uint64_t)interval_s * 2;
        wait = w > BACKOFF_CAP_S ? BACKOFF_CAP_S : (uint32_t)w;
    }
    return wait < interval_s ? interval_s : wait;
}

bool is_stale(bool have_success, uint64_t now_ms, uint64_t last_success_ms, uint32_t interval_s) {
    if (!have_success || now_ms < last_success_ms) return false;
    return now_ms - last_success_ms > (uint64_t)interval_s * 3 * 1000;
}

void fetch_err_text(fetch_err_t err, int http_status, char *out, size_t cap) {
    const char *t;
    switch (err) {
        case FETCH_OK:           t = ""; break;
        case FETCH_NO_WIFI:      t = "no Wi-Fi"; break;
        case FETCH_DNS:          t = "DNS failed"; break;
        case FETCH_CONNECT:      t = "can't connect"; break;
        case FETCH_TLS:          t = "TLS error"; break;
        case FETCH_TIMEOUT:      t = "timeout"; break;
        case FETCH_RATE_LIMITED:
            if (http_status == 403) { snprintf(out, cap, "HTTP 403"); return; }
            t = "rate limited";
            break;
        case FETCH_HTTP:         snprintf(out, cap, "HTTP %d", http_status); return;
        case FETCH_BAD_RESPONSE: t = "bad response"; break;
        case FETCH_REFRESH:      t = "refresh failed"; break;
        case FETCH_LOW_MEMORY:   t = "low memory"; break;
        default:                 t = "error"; break;
    }
    snprintf(out, cap, "%s", t);
}
