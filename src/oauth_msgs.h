// OAuth request builders and response parsers. No I/O and no Arduino
// dependency (ArduinoJson only), so they run in the host tests. The parsers are
// templates so the device can feed an Arduino Stream and tests a string.
#ifndef OAUTH_MSGS_H
#define OAUTH_MSGS_H

#include <ArduinoJson.h>
#include <stddef.h>
#include <stdint.h>

#ifndef FW_VERSION
#define FW_VERSION "dev"
#endif

// Confirmed against Claude Code 2.1.322 and a live login (docs/oauth-notes.md).
#define OAUTH_CLIENT_ID     "9d1c250a-e61b-44d9-88ed-5944d1962f5e"
#define OAUTH_AUTHORIZE_URL "https://claude.com/cai/oauth/authorize"
#define OAUTH_REDIRECT_URI  "https://platform.claude.com/oauth/code/callback"
#define OAUTH_SCOPE         "user:profile"  // least privilege: no inference
#define OAUTH_TOKEN_HOST    "platform.claude.com"
#define OAUTH_TOKEN_PATH    "/v1/oauth/token"
#define OAUTH_REVOKE_PATH   "/v1/oauth/token/revoke"
#define USAGE_HOST          "api.anthropic.com"
#define USAGE_PATH          "/api/oauth/usage"
#define OAUTH_BETA_HEADER   "oauth-2025-04-20"
#define HTTP_USER_AGENT     "claude-usage-monitor/" FW_VERSION " (esp8266)"

// application/x-www-form-urlencoded, like the browser URLSearchParams Claude
// Code uses (space -> '+', keep [A-Za-z0-9*-._]). False if out is too small.
bool form_urlencode(const char *in, char *out, size_t cap);

// All return the length written, or 0 if the buffer is too small.
size_t build_authorize_url(char *out, size_t cap, const char *challenge, const char *state);
size_t build_exchange_body(char *out, size_t cap, const char *code, const char *state,
                           const char *verifier);
size_t build_refresh_body(char *out, size_t cap, const char *refresh_token, const char *scope);
size_t build_revoke_body(char *out, size_t cap, const char *refresh_token);

// ---- Token endpoint response ---------------------------------------------

#define TOKEN_MAX_LEN 255  // observed: 108

struct TokenResponse {
    char access_token[TOKEN_MAX_LEN + 1];
    char refresh_token[TOKEN_MAX_LEN + 1];  // "" if not sent: keep the old one
    int64_t expires_in;                     // seconds
    int64_t refresh_expires_in;             // seconds, 0 if not sent
    char scope[96];
};

enum class TokenParse { Ok, BadJson, MissingAccessToken, BadExpiry, TooLong };

// Keeps only the five fields we use; account/organization/email never reach RAM.
void token_make_filter(JsonDocument &filter);
TokenParse token_from_doc(const JsonDocument &doc, TokenResponse *out);

template <typename TInput>
TokenParse parse_token_response(TInput &&input, TokenResponse *out) {
    JsonDocument filter;
    token_make_filter(filter);
    JsonDocument doc;
    if (deserializeJson(doc, input, DeserializationOption::Filter(filter)))
        return TokenParse::BadJson;
    return token_from_doc(doc, out);
}

// ---- Error bodies ---------------------------------------------------------

// Token endpoint: {"error":"invalid_grant",...}
// API:            {"type":"error","error":{"type":"authentication_error",...}}
// Copies the error code, or "" if the body is not one of these.
void error_kind_from_doc(const JsonDocument &doc, char *out, size_t cap);

template <typename TInput>
void parse_error_kind(TInput &&input, char *out, size_t cap) {
    JsonDocument filter;
    filter["error"] = true;
    JsonDocument doc;
    if (deserializeJson(doc, input, DeserializationOption::Filter(filter))) {
        if (cap) out[0] = '\0';
        return;
    }
    error_kind_from_doc(doc, out, cap);
}

#endif  // OAUTH_MSGS_H
