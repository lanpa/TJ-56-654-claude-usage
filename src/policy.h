// Decision logic with no I/O: pasted-code parsing, token expiry, back-off,
// staleness and the short reason text shown on the STALE screen.
#ifndef POLICY_H
#define POLICY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// ---- Pasted login code ---------------------------------------------------

typedef enum {
    CODE_OK = 0,
    CODE_EMPTY,       // nothing but whitespace
    CODE_NO_STATE,    // no '#' (and not a callback URL with code= and state=)
    CODE_EMPTY_PART,  // "#state" or "code#"
    CODE_TOO_LONG,    // a part does not fit its buffer
    CODE_BAD_CHAR,    // characters outside [A-Za-z0-9-._~+/=]
    CODE_STATE_MISMATCH,  // not the state of the login we started
} code_parse_t;

// Accepts "code#state" as shown by the callback page (surrounding whitespace
// ignored), or the callback URL itself ("...?code=X&state=Y"). If
// expected_state is not NULL the state must match it exactly.
code_parse_t parse_code_state(const char *in, const char *expected_state,
                              char *code, size_t code_cap, char *state, size_t state_cap);

// ---- Time and tokens ------------------------------------------------------

#define REFRESH_MARGIN_S 300  // refresh 5 min before expiry

// True once NTP has set a plausible wall clock (after 2025-01-01).
bool clock_is_valid(int64_t now);

// Spec: refresh when expires_at - 5 min < now. expires_at <= 0 means unknown.
bool token_needs_refresh(int64_t now, int64_t expires_at);

// ---- Rate limiting and staleness ------------------------------------------

#define BACKOFF_CAP_S 1800        // doubling stops at 30 min
#define RETRY_AFTER_MAX_S 3600    // ignore absurd retry-after values beyond 1 h

// Wait before the next request after a 429 (or 403). retry_after is the raw
// header value or NULL. A positive integer is honoured; otherwise the wait
// doubles from 2x the poll interval, capped at 30 min. The result is never
// shorter than the poll interval. Pass the returned value as prev_s next time;
// reset prev_s to 0 after a success.
uint32_t backoff_next_s(const char *retry_after, uint32_t prev_s, uint32_t interval_s);

// Stale when the last success is older than 3x the poll interval.
// Uses a monotonic millisecond clock (no wrap with 64 bits).
bool is_stale(bool have_success, uint64_t now_ms, uint64_t last_success_ms, uint32_t interval_s);

// ---- Error reasons --------------------------------------------------------

typedef enum {
    FETCH_OK = 0,
    FETCH_NO_WIFI,
    FETCH_DNS,
    FETCH_CONNECT,
    FETCH_TLS,
    FETCH_TIMEOUT,
    FETCH_RATE_LIMITED,  // 429, or 403 (Claude Code treats both as rate limiting)
    FETCH_HTTP,          // any other non-200 status
    FETCH_BAD_RESPONSE,  // unparseable body
    FETCH_REFRESH,       // token refresh failed for a temporary reason
    FETCH_LOW_MEMORY,
} fetch_err_t;

// Short text for the STALE screen (<= 15 chars), e.g. "rate limited", "HTTP 503".
void fetch_err_text(fetch_err_t err, int http_status, char *out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif  // POLICY_H
