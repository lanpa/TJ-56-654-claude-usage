// Minimal HTTPS/1.0 client on BearSSL with pinned root CAs.
// HTTP/1.0 means no chunked bodies, so responses can be parsed straight off
// the TLS stream. One connection at a time; the caller owns and stops it.
#pragma once

#include <WiFiClientSecureBearSSL.h>

#include "policy.h"

struct HttpResponse {
    fetch_err_t err;        // FETCH_OK once a status line was received
    int status;             // HTTP status, 0 if none
    char retry_after[16];   // raw Retry-After header value, "" if absent
};

void net_init();  // parse the pinned roots once (about 2 KB of heap)

// MFLN probe of both hosts (spec: once per host). Call at a quiet moment: the
// probe's leftover receive buffers need a short pause to be released.
void net_probe_hosts();

// Sends one request. bearer and json_body may be NULL. On FETCH_OK the client
// is positioned at the start of the body; the caller reads it, then stop()s.
void https_request(BearSSL::WiFiClientSecure &client, const char *host, const char *method,
                   const char *path, const char *bearer, const char *json_body, HttpResponse *r);
