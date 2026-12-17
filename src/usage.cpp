#ifndef BRINGUP

#include "usage.h"
#include "log.h"

#include <Arduino.h>

#include "oauth_msgs.h"

fetch_err_t usage_fetch(const char *access_token, UsageData *out, HttpResponse *r) {
    BearSSL::WiFiClientSecure client;
    https_request(client, USAGE_HOST, "GET", USAGE_PATH, access_token, nullptr, r);
    if (r->err != FETCH_OK) {
        client.stop();
        return r->err;
    }
    fetch_err_t e;
    if (r->status == 200) {
        e = (parse_usage(client, out) == UsageParse::Ok) ? FETCH_OK : FETCH_BAD_RESPONSE;
    } else {
        char kind[40];
        parse_error_kind(client, kind, sizeof kind);
        LOG("[usage] HTTP %d %s retry-after='%s'\n", r->status, kind, r->retry_after);
        e = (r->status == 429 || r->status == 403) ? FETCH_RATE_LIMITED : FETCH_HTTP;
    }
    client.stop();
    return e;
}

#endif  // BRINGUP
