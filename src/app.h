// Application state shared by the main loop (main.cpp) and the web pages (web.cpp).
// Web handlers never do network I/O themselves: they set a request flag and the
// loop acts on it, so at most one TLS connection exists and never during a page.
#pragma once

#include <stdint.h>

#include "oauth.h"
#include "policy.h"
#include "store.h"
#include "usage_parse.h"

enum class Phase : uint8_t { Wifi, TimeSync, Login, Run };

struct App {
    Phase phase;
    Config cfg;
    Tokens tok;
    PendingLogin login;

    // Usage data
    bool have_data;
    UsageData data;
    uint64_t last_ok_ms;      // monotonic
    int64_t last_ok_epoch;

    // Last failure (cleared on success)
    fetch_err_t last_err;
    int last_status;
    int64_t last_err_epoch;

    // Scheduling
    uint32_t backoff_s;       // non-zero while backing off after 429/403
    uint64_t next_poll_ms;
    uint64_t last_attempt_ms;

    // Requests from the web pages
    bool want_refresh;
    bool want_logout;
    bool have_code;
    char code[160];           // pasted authorization code (single use)
    char web_msg[120];        // result shown on the next status page
};

extern App app;

uint64_t now_ms();       // monotonic milliseconds (64-bit, no wrap)
int64_t now_epoch();     // Unix seconds from NTP
