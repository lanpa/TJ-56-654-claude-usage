// GET /api/oauth/usage and parse it with the ArduinoJson filter.
#pragma once

#include "net.h"
#include "usage_parse.h"

// FETCH_OK with *out filled on 200. FETCH_RATE_LIMITED for 429/403,
// FETCH_HTTP for other statuses (401 included: the caller refreshes and retries).
fetch_err_t usage_fetch(const char *access_token, UsageData *out, HttpResponse *r);
