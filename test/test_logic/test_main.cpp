// Host-side logic tests (spec §6 step 2). Run: pio test -e native
// Expected values were computed independently with Python (hashlib, datetime).
#include <unity.h>

#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

#include "oauth_msgs.h"
#include "pkce.h"
#include "policy.h"
#include "timeutil.h"
#include "usage_parse.h"

void setUp() {}
void tearDown() {}

static std::string fixture(const char *name) {
    std::string self = __FILE__;
    size_t pos = self.rfind("test_logic/");
    std::string path = self.substr(0, pos) + "fixtures/" + name;
    std::ifstream in(path);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

static std::string hex(const uint8_t *d, size_t n) {
    static const char H[] = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; i++) {
        s += H[d[i] >> 4];
        s += H[d[i] & 15];
    }
    return s;
}

static std::string sha_hex(const std::string &m) {
    uint8_t out[32];
    sha256((const uint8_t *)m.data(), m.size(), out);
    return hex(out, 32);
}

// ---------------------------------------------------------------- PKCE

static void test_sha256_vectors() {
    TEST_ASSERT_EQUAL_STRING("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", sha_hex("").c_str());
    TEST_ASSERT_EQUAL_STRING("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", sha_hex("abc").c_str());
    TEST_ASSERT_EQUAL_STRING("248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1",
                             sha_hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq").c_str());
    TEST_ASSERT_EQUAL_STRING("cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1",
                             sha_hex("abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmnoijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu").c_str());
    TEST_ASSERT_EQUAL_STRING("cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0",
                             sha_hex(std::string(1000000, 'a')).c_str());
}

static void test_sha256_padding_boundaries() {
    TEST_ASSERT_EQUAL_STRING("d5e285683cd4efc02d021a5c62014694958901005d6f71e89e0989fac77e4072", sha_hex(std::string(55, 'x')).c_str());
    TEST_ASSERT_EQUAL_STRING("04c26261370ee7541549d16dee320c723e3fd14671e66a099afe0a377c16888e", sha_hex(std::string(56, 'x')).c_str());
    TEST_ASSERT_EQUAL_STRING("75220b47218278e656f2013bb8f0c455a25eaf01e86c64924e9d48d89776d6f2", sha_hex(std::string(63, 'x')).c_str());
    TEST_ASSERT_EQUAL_STRING("7ce100971f64e7001e8fe5a51973ecdfe1ced42befe7ee8d5fd6219506b5393c", sha_hex(std::string(64, 'x')).c_str());
    TEST_ASSERT_EQUAL_STRING("000b48d4edf0fa7bee3c6236ecd2785baa5db4eeb8bb54341b029e0d9fa5fb0c", sha_hex(std::string(119, 'x')).c_str());
    TEST_ASSERT_EQUAL_STRING("13f05a0b594787f5ecd315edc96141bd3243203d1b7d4f0836f37308b276ba98", sha_hex(std::string(120, 'x')).c_str());
}

static void test_b64url_rfc4648() {
    const char *in[] = {"", "f", "fo", "foo", "foob", "fooba", "foobar"};
    const char *exp[] = {"", "Zg", "Zm8", "Zm9v", "Zm9vYg", "Zm9vYmE", "Zm9vYmFy"};
    char out[16];
    for (int i = 0; i < 7; i++) {
        TEST_ASSERT_EQUAL(strlen(exp[i]), b64url_encode((const uint8_t *)in[i], strlen(in[i]), out, sizeof out));
        TEST_ASSERT_EQUAL_STRING(exp[i], out);
    }
    const uint8_t urlsafe[] = {0xfb, 0xff};
    b64url_encode(urlsafe, 2, out, sizeof out);
    TEST_ASSERT_EQUAL_STRING("-_8", out);  // not "+/8="
    TEST_ASSERT_EQUAL(0, b64url_encode((const uint8_t *)"foobar", 6, out, 8));  // needs 9
}

static void test_pkce_rfc7636_appendix_b() {
    const uint8_t rnd[32] = {116, 24, 223, 180, 151, 153, 224, 37, 79, 250, 96, 125, 216, 173, 187, 186,
                             22, 212, 37, 77, 105, 214, 191, 240, 91, 88, 5, 88, 83, 132, 141, 121};
    char verifier[PKCE_STR_LEN + 1], challenge[PKCE_STR_LEN + 1];
    pkce_from_random(rnd, verifier, challenge);
    TEST_ASSERT_EQUAL_STRING("dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk", verifier);
    TEST_ASSERT_EQUAL_STRING("E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM", challenge);
}

// ---------------------------------------------------------------- code#state

static code_parse_t split(const char *in, const char *expect_state, std::string *code, std::string *state) {
    char c[64], s[64];
    code_parse_t r = parse_code_state(in, expect_state, c, sizeof c, s, sizeof s);
    if (r == CODE_OK) {
        *code = c;
        *state = s;
    }
    return r;
}

static void test_code_state_ok() {
    std::string c, s;
    TEST_ASSERT_EQUAL(CODE_OK, split("AbC123_-x#St4te-_x", nullptr, &c, &s));
    TEST_ASSERT_EQUAL_STRING("AbC123_-x", c.c_str());
    TEST_ASSERT_EQUAL_STRING("St4te-_x", s.c_str());
    TEST_ASSERT_EQUAL(CODE_OK, split("  \tabc#xyz \r\n", "xyz", &c, &s));  // pasted with whitespace
    TEST_ASSERT_EQUAL_STRING("abc", c.c_str());
    TEST_ASSERT_EQUAL_STRING("xyz", s.c_str());
}

static void test_code_state_callback_url() {
    std::string c, s;
    TEST_ASSERT_EQUAL(CODE_OK, split("https://platform.claude.com/oauth/code/callback?code=abc&state=xyz", "xyz", &c, &s));
    TEST_ASSERT_EQUAL_STRING("abc", c.c_str());
    TEST_ASSERT_EQUAL(CODE_OK, split("https://x/cb?state=xyz&code=abc#frag", "xyz", &c, &s));  // any order
    TEST_ASSERT_EQUAL_STRING("abc", c.c_str());
    TEST_ASSERT_EQUAL_STRING("xyz", s.c_str());
}

static void test_code_state_errors() {
    std::string c, s;
    TEST_ASSERT_EQUAL(CODE_EMPTY, split(nullptr, nullptr, &c, &s));
    TEST_ASSERT_EQUAL(CODE_EMPTY, split("", nullptr, &c, &s));
    TEST_ASSERT_EQUAL(CODE_EMPTY, split(" \n ", nullptr, &c, &s));
    TEST_ASSERT_EQUAL(CODE_NO_STATE, split("abcxyz", nullptr, &c, &s));
    TEST_ASSERT_EQUAL(CODE_EMPTY_PART, split("#xyz", nullptr, &c, &s));
    TEST_ASSERT_EQUAL(CODE_EMPTY_PART, split("abc#", nullptr, &c, &s));
    TEST_ASSERT_EQUAL(CODE_BAD_CHAR, split("ab c#xyz", nullptr, &c, &s));
    TEST_ASSERT_EQUAL(CODE_BAD_CHAR, split("abc#x\"y", nullptr, &c, &s));
    TEST_ASSERT_EQUAL(CODE_BAD_CHAR, split("abc#def#ghi", nullptr, &c, &s));
    TEST_ASSERT_EQUAL(CODE_TOO_LONG, split((std::string(64, 'a') + "#xyz").c_str(), nullptr, &c, &s));
    TEST_ASSERT_EQUAL(CODE_STATE_MISMATCH, split("abc#xyz", "xyZ", &c, &s));
    TEST_ASSERT_EQUAL(CODE_STATE_MISMATCH, split("abc#xyz", "xyzz", &c, &s));
}

// ---------------------------------------------------------------- time

static int64_t epoch(const char *s) {
    int64_t t = -1;
    TEST_ASSERT_TRUE_MESSAGE(iso8601_to_epoch(s, &t), s);
    return t;
}

static std::string taipei(const char *iso) {
    int h, m;
    epoch_to_local_hm(epoch(iso), TAIPEI_UTC_OFFSET_S, &h, &m);
    char buf[8];
    snprintf(buf, sizeof buf, "%02d:%02d", h, m);
    return buf;
}

static void test_iso8601_formats() {
    TEST_ASSERT_EQUAL_INT64(1797493800, epoch("2026-12-17T07:50:00+00:00"));  // server format
    TEST_ASSERT_EQUAL_INT64(1797493800, epoch("2026-12-17T07:50:00Z"));
    TEST_ASSERT_EQUAL_INT64(1797493800, epoch("2026-12-17T07:50:00.000Z"));
    TEST_ASSERT_EQUAL_INT64(1797493800, epoch("2026-12-17T15:50:00+08:00"));
    TEST_ASSERT_EQUAL_INT64(1797493800, epoch("2026-12-17T15:50:00+0800"));
    TEST_ASSERT_EQUAL_INT64(1797493800, epoch("2026-12-17T15:50:00+08"));
    TEST_ASSERT_EQUAL_INT64(1797493800, epoch("2026-12-17T02:20:00-05:30"));
    TEST_ASSERT_EQUAL_INT64(1797493800, epoch("2026-12-17T07:50:00"));  // no zone -> UTC
    TEST_ASSERT_EQUAL_INT64(1797489581, epoch("2026-12-17T06:39:41.074586+00:00"));  // microseconds
    TEST_ASSERT_EQUAL_INT64(1835395200, epoch("2028-02-29T00:00:00Z"));  // leap day
    TEST_ASSERT_EQUAL_INT64(0, epoch("1970-01-01T00:00:00Z"));
}

static void test_iso8601_rejects() {
    const char *bad[] = {"", "not a date", "2026-12-17", "2026-12-17T07:50", "2026-12-17T07:50:00+0",
                         "2026-12-17T07:50:00Zjunk", "2026-12-17T07:50:00.Z", "2026-13-01T00:00:00Z",
                         "2026-00-10T00:00:00Z", "2026-02-29T00:00:00Z", "2026-04-31T00:00:00Z",
                         "2026-12-17T24:00:00Z", "2026-12-17T07:60:00Z", "2026-12-17T07:50:00+24:00",
                         "2026/12/17T07:50:00Z", "2026-12-17T07:50:00 "};
    int64_t t;
    for (const char *s : bad) TEST_ASSERT_FALSE_MESSAGE(iso8601_to_epoch(s, &t), s);
    TEST_ASSERT_FALSE(iso8601_to_epoch(nullptr, &t));
}

static void test_taipei_clock() {
    TEST_ASSERT_EQUAL_STRING("15:50", taipei("2026-12-17T07:50:00+00:00").c_str());
    TEST_ASSERT_EQUAL_STRING("00:10", taipei("2026-12-17T16:10:00+00:00").c_str());  // after midnight
    TEST_ASSERT_EQUAL_STRING("00:30", taipei("2026-12-31T16:30:00Z").c_str());       // new year
    TEST_ASSERT_EQUAL_STRING("04:00", taipei("2026-12-19T20:00:00+00:00").c_str());
    TEST_ASSERT_EQUAL_STRING("08:00", taipei("1970-01-01T00:00:00Z").c_str());
    TEST_ASSERT_EQUAL_STRING("14:39", taipei("2026-12-17T06:39:41.074586+00:00").c_str());  // seconds dropped
    int h, m;
    epoch_to_local_hm(-1, 0, &h, &m);  // before 1970 still wraps correctly
    TEST_ASSERT_EQUAL(23, h);
    TEST_ASSERT_EQUAL(59, m);
}

// ---------------------------------------------------------------- tokens

static void test_token_expiry_decision() {
    const int64_t exp = 1797493800;
    TEST_ASSERT_TRUE(token_needs_refresh(exp - 9999, 0));      // unknown expiry
    TEST_ASSERT_FALSE(token_needs_refresh(exp - 301, exp));
    TEST_ASSERT_FALSE(token_needs_refresh(exp - 300, exp));    // spec: expires_at - 5 min < now
    TEST_ASSERT_TRUE(token_needs_refresh(exp - 299, exp));
    TEST_ASSERT_TRUE(token_needs_refresh(exp, exp));
    TEST_ASSERT_TRUE(token_needs_refresh(exp + 3600, exp));
    TEST_ASSERT_FALSE(token_needs_refresh(exp - 28800, exp));  // fresh 8 h token
}

static void test_clock_validity() {
    TEST_ASSERT_FALSE(clock_is_valid(0));            // NTP not synced yet
    TEST_ASSERT_FALSE(clock_is_valid(1735689599));
    TEST_ASSERT_TRUE(clock_is_valid(1735689600));
    TEST_ASSERT_TRUE(clock_is_valid(1797493800));
}

// ---------------------------------------------------------------- back-off and staleness

static void test_backoff_doubling() {
    TEST_ASSERT_EQUAL_UINT32(600, backoff_next_s(nullptr, 0, 300));
    TEST_ASSERT_EQUAL_UINT32(1200, backoff_next_s(nullptr, 600, 300));
    TEST_ASSERT_EQUAL_UINT32(1800, backoff_next_s(nullptr, 1200, 300));  // capped at 30 min
    TEST_ASSERT_EQUAL_UINT32(1800, backoff_next_s(nullptr, 1800, 300));
    TEST_ASSERT_EQUAL_UINT32(240, backoff_next_s("", 0, 120));
    TEST_ASSERT_EQUAL_UINT32(480, backoff_next_s("0", 240, 120));       // retry-after 0 = missing
    TEST_ASSERT_EQUAL_UINT32(960, backoff_next_s("abc", 480, 120));
    TEST_ASSERT_EQUAL_UINT32(1800, backoff_next_s("Wed, 21 Oct 2026 07:28:00 GMT", 960, 120));
    TEST_ASSERT_EQUAL_UINT32(3600, backoff_next_s(nullptr, 0, 3600));    // never faster than interval
}

static void test_backoff_retry_after() {
    TEST_ASSERT_EQUAL_UINT32(900, backoff_next_s("900", 0, 300));
    TEST_ASSERT_EQUAL_UINT32(900, backoff_next_s(" 900 ", 1800, 300));  // honoured even if shorter than prev
    TEST_ASSERT_EQUAL_UINT32(300, backoff_next_s("120", 0, 300));       // not faster than interval
    TEST_ASSERT_EQUAL_UINT32(3600, backoff_next_s("99999", 0, 300));    // absurd value clamped
    TEST_ASSERT_EQUAL_UINT32(3600, backoff_next_s("99999999999999", 0, 300));  // > 32 bits
}

static void test_staleness() {
    const uint64_t t0 = 5000000;
    TEST_ASSERT_FALSE(is_stale(false, t0 + 99999999, t0, 300));        // never succeeded: not "stale"
    TEST_ASSERT_FALSE(is_stale(true, t0 + 900000, t0, 300));           // exactly 3x5 min
    TEST_ASSERT_TRUE(is_stale(true, t0 + 900001, t0, 300));
    TEST_ASSERT_FALSE(is_stale(true, t0 + 359999, t0, 120));
    TEST_ASSERT_TRUE(is_stale(true, t0 + 360001, t0, 120));
    TEST_ASSERT_FALSE(is_stale(true, t0, t0 + 10, 300));              // clock went backwards
    const uint64_t past_32bit_wrap = 0x100000000ULL + 1000;            // millis() wraps at 49.7 days
    TEST_ASSERT_TRUE(is_stale(true, past_32bit_wrap, 0x100000000ULL - 1000000, 300));
}

static void test_stale_reason_texts() {
    char buf[32];
    struct { fetch_err_t e; int st; const char *want; } cases[] = {
        {FETCH_NO_WIFI, 0, "no Wi-Fi"},        {FETCH_DNS, 0, "DNS failed"},
        {FETCH_CONNECT, 0, "can't connect"},   {FETCH_TLS, 0, "TLS error"},
        {FETCH_TIMEOUT, 0, "timeout"},         {FETCH_RATE_LIMITED, 429, "rate limited"},
        {FETCH_RATE_LIMITED, 403, "HTTP 403"}, {FETCH_HTTP, 503, "HTTP 503"},
        {FETCH_BAD_RESPONSE, 200, "bad response"}, {FETCH_REFRESH, 0, "refresh failed"},
        {FETCH_LOW_MEMORY, 0, "low memory"},
    };
    for (auto &c : cases) {
        fetch_err_text(c.e, c.st, buf, sizeof buf);
        TEST_ASSERT_EQUAL_STRING(c.want, buf);
        TEST_ASSERT_TRUE_MESSAGE(strlen(buf) <= 15, buf);  // fits the STALE screen
    }
}

// ---------------------------------------------------------------- OAuth messages

static void test_form_urlencode() {
    char out[96];
    TEST_ASSERT_TRUE(form_urlencode(OAUTH_REDIRECT_URI, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("https%3A%2F%2Fplatform.claude.com%2Foauth%2Fcode%2Fcallback", out);
    TEST_ASSERT_TRUE(form_urlencode("user:profile user:inference", out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("user%3Aprofile+user%3Ainference", out);
    TEST_ASSERT_FALSE(form_urlencode("a:b", out, 5));  // needs 6
}

static void test_authorize_url_matches_live_format() {
    // The exact shape that worked against the live server (tools/oauth_probe.py).
    char url[512];
    size_t n = build_authorize_url(url, sizeof url, "E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM", "st-_ATE");
    TEST_ASSERT_TRUE(n > 0);
    TEST_ASSERT_EQUAL_STRING(
        "https://claude.com/cai/oauth/authorize?code=true&client_id=9d1c250a-e61b-44d9-88ed-5944d1962f5e"
        "&response_type=code&redirect_uri=https%3A%2F%2Fplatform.claude.com%2Foauth%2Fcode%2Fcallback"
        "&scope=user%3Aprofile&code_challenge=E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM"
        "&code_challenge_method=S256&state=st-_ATE",
        url);
    TEST_ASSERT_EQUAL(strlen(url), n);
    TEST_ASSERT_EQUAL(0, build_authorize_url(url, 100, "x", "y"));
}

static void test_request_bodies() {
    char body[512];
    JsonDocument d;

    TEST_ASSERT_TRUE(build_exchange_body(body, sizeof body, "the-code", "the-state", "the-verifier") > 0);
    TEST_ASSERT_FALSE(deserializeJson(d, body));
    TEST_ASSERT_EQUAL(6, d.as<JsonObject>().size());
    TEST_ASSERT_EQUAL_STRING("authorization_code", d["grant_type"]);
    TEST_ASSERT_EQUAL_STRING("the-code", d["code"]);
    TEST_ASSERT_EQUAL_STRING("the-state", d["state"]);
    TEST_ASSERT_EQUAL_STRING("the-verifier", d["code_verifier"]);
    TEST_ASSERT_EQUAL_STRING(OAUTH_CLIENT_ID, d["client_id"]);
    TEST_ASSERT_EQUAL_STRING(OAUTH_REDIRECT_URI, d["redirect_uri"]);

    TEST_ASSERT_TRUE(build_refresh_body(body, sizeof body, "rt\"quote", "user:profile") > 0);
    TEST_ASSERT_FALSE(deserializeJson(d, body));
    TEST_ASSERT_EQUAL(4, d.as<JsonObject>().size());
    TEST_ASSERT_EQUAL_STRING("refresh_token", d["grant_type"]);
    TEST_ASSERT_EQUAL_STRING("rt\"quote", d["refresh_token"]);  // escaped correctly
    TEST_ASSERT_EQUAL_STRING("user:profile", d["scope"]);
    TEST_ASSERT_TRUE(build_refresh_body(body, sizeof body, "rt", "") > 0);  // empty scope -> default
    TEST_ASSERT_FALSE(deserializeJson(d, body));
    TEST_ASSERT_EQUAL_STRING(OAUTH_SCOPE, d["scope"]);

    TEST_ASSERT_TRUE(build_revoke_body(body, sizeof body, "rt") > 0);
    TEST_ASSERT_FALSE(deserializeJson(d, body));
    TEST_ASSERT_EQUAL_STRING("rt", d["token"]);
    TEST_ASSERT_EQUAL_STRING("refresh_token", d["token_type_hint"]);
    TEST_ASSERT_EQUAL_STRING(OAUTH_CLIENT_ID, d["client_id"]);

    TEST_ASSERT_EQUAL(0, build_exchange_body(body, 40, "c", "s", "v"));
}

// Shape of the real token response (values made up).
static const char *TOKEN_JSON =
    "{\"token_type\":\"Bearer\",\"access_token\":\"sk-ant-oat01-AAAA\",\"expires_in\":28800,"
    "\"refresh_token\":\"sk-ant-ort01-BBBB\",\"refresh_token_expires_in\":2520025,\"scope\":\"user:profile\","
    "\"token_uuid\":\"11111111-2222-3333-4444-555555555555\","
    "\"organization\":{\"uuid\":\"org-uuid\",\"name\":\"Org\"},"
    "\"account\":{\"uuid\":\"acct-uuid\",\"email_address\":\"someone@example.com\"}}";

static void test_token_response_parse() {
    TokenResponse t;
    TEST_ASSERT_EQUAL(TokenParse::Ok, parse_token_response(TOKEN_JSON, &t));
    TEST_ASSERT_EQUAL_STRING("sk-ant-oat01-AAAA", t.access_token);
    TEST_ASSERT_EQUAL_STRING("sk-ant-ort01-BBBB", t.refresh_token);
    TEST_ASSERT_EQUAL_INT64(28800, t.expires_in);
    TEST_ASSERT_EQUAL_INT64(2520025, t.refresh_expires_in);
    TEST_ASSERT_EQUAL_STRING("user:profile", t.scope);
}

static void test_token_filter_drops_identity() {
    JsonDocument filter, doc;
    token_make_filter(filter);
    TEST_ASSERT_FALSE(deserializeJson(doc, TOKEN_JSON, DeserializationOption::Filter(filter)));
    std::string kept;
    serializeJson(doc, kept);
    TEST_ASSERT_NULL(strstr(kept.c_str(), "email"));
    TEST_ASSERT_NULL(strstr(kept.c_str(), "uuid"));
    TEST_ASSERT_NULL(strstr(kept.c_str(), "account"));
    TEST_ASSERT_EQUAL(5, doc.as<JsonObject>().size());
}

static void test_token_response_edge_cases() {
    TokenResponse t;
    // No refresh_token: allowed, caller keeps the old one.
    TEST_ASSERT_EQUAL(TokenParse::Ok, parse_token_response("{\"access_token\":\"a\",\"expires_in\":28800}", &t));
    TEST_ASSERT_EQUAL_STRING("", t.refresh_token);
    TEST_ASSERT_EQUAL_INT64(0, t.refresh_expires_in);
    TEST_ASSERT_EQUAL(TokenParse::MissingAccessToken, parse_token_response("{\"expires_in\":28800}", &t));
    TEST_ASSERT_EQUAL(TokenParse::MissingAccessToken, parse_token_response("{\"access_token\":42,\"expires_in\":1}", &t));
    TEST_ASSERT_EQUAL(TokenParse::MissingAccessToken, parse_token_response("{\"access_token\":\"\",\"expires_in\":1}", &t));
    TEST_ASSERT_EQUAL(TokenParse::BadExpiry, parse_token_response("{\"access_token\":\"a\"}", &t));
    TEST_ASSERT_EQUAL(TokenParse::BadExpiry, parse_token_response("{\"access_token\":\"a\",\"expires_in\":0}", &t));
    TEST_ASSERT_EQUAL(TokenParse::BadExpiry, parse_token_response("{\"access_token\":\"a\",\"expires_in\":\"28800\"}", &t));
    std::string big = "{\"access_token\":\"" + std::string(TOKEN_MAX_LEN + 1, 'x') + "\",\"expires_in\":1}";
    TEST_ASSERT_EQUAL(TokenParse::TooLong, parse_token_response(big.c_str(), &t));
    std::string fits = "{\"access_token\":\"" + std::string(TOKEN_MAX_LEN, 'x') + "\",\"expires_in\":1}";
    TEST_ASSERT_EQUAL(TokenParse::Ok, parse_token_response(fits.c_str(), &t));
    TEST_ASSERT_EQUAL(TokenParse::BadJson, parse_token_response("{\"access_token\":", &t));
    TEST_ASSERT_EQUAL(TokenParse::BadJson, parse_token_response("", &t));
}

static void test_error_kind() {
    char k[40];
    parse_error_kind("{\"error\":\"invalid_grant\",\"error_description\":\"Refresh token not found or invalid\"}", k, sizeof k);
    TEST_ASSERT_EQUAL_STRING("invalid_grant", k);
    parse_error_kind("{\"type\":\"error\",\"error\":{\"type\":\"authentication_error\",\"message\":\"OAuth access token has been revoked.\"}}", k, sizeof k);
    TEST_ASSERT_EQUAL_STRING("authentication_error", k);
    parse_error_kind("<html>502 Bad Gateway</html>", k, sizeof k);
    TEST_ASSERT_EQUAL_STRING("", k);
    parse_error_kind("{\"message\":\"nope\"}", k, sizeof k);
    TEST_ASSERT_EQUAL_STRING("", k);
}

// ---------------------------------------------------------------- usage JSON

static UsageData usage(const char *json, UsageParse expect = UsageParse::Ok) {
    UsageData u;
    TEST_ASSERT_EQUAL_MESSAGE((int)expect, (int)parse_usage(json, &u), json);
    return u;
}

static void test_usage_live_fixture() {
    std::string body = fixture("usage_live_1.json");
    TEST_ASSERT_TRUE_MESSAGE(body.size() > 2000, "fixture missing");
    UsageData u = usage(body.c_str());
    TEST_ASSERT_TRUE(u.five_valid);
    TEST_ASSERT_EQUAL_DOUBLE(62.0, u.five_util);  // not utilization_precise (61.9)
    TEST_ASSERT_TRUE(u.five_reset_valid);
    TEST_ASSERT_EQUAL_INT64(1797493800, u.five_reset);
    TEST_ASSERT_TRUE(u.week_valid);
    TEST_ASSERT_EQUAL_DOUBLE(39.0, u.week_util);

    UiState s;
    usage_to_ui(&u, &s);
    TEST_ASSERT_EQUAL(UI_SCREEN_USAGE, s.screen);
    TEST_ASSERT_EQUAL(62, s.five_pct);
    TEST_ASSERT_EQUAL(15, s.reset_hour);
    TEST_ASSERT_EQUAL(50, s.reset_min);
    TEST_ASSERT_EQUAL(39, s.week_pct);
}

static void test_usage_filter_keeps_only_three_fields() {
    std::string body = fixture("usage_live_1.json");
    JsonDocument filter, doc;
    usage_make_filter(filter);
    TEST_ASSERT_FALSE(deserializeJson(doc, body, DeserializationOption::Filter(filter)));
    std::string kept;
    serializeJson(doc, kept);
    TEST_ASSERT_EQUAL_STRING(
        "{\"five_hour\":{\"utilization\":62,\"resets_at\":\"2026-12-17T07:50:00+00:00\"},"
        "\"seven_day\":{\"utilization\":39}}",
        kept.c_str());
}

static void test_usage_from_stream() {
    // The device parses straight from the TLS stream; std::istream exercises the same reader path.
    std::istringstream in(fixture("usage_live_1.json"));
    UsageData u;
    TEST_ASSERT_EQUAL((int)UsageParse::Ok, (int)parse_usage(in, &u));
    TEST_ASSERT_EQUAL(62, util_to_pct(u.five_util));
}

static void test_usage_nulls_and_missing() {
    UsageData u = usage("{\"five_hour\":null,\"seven_day\":{\"utilization\":63.0}}");
    TEST_ASSERT_FALSE(u.five_valid);
    TEST_ASSERT_TRUE(u.week_valid);

    u = usage("{\"seven_day\":{\"utilization\":63.0}}");  // five_hour missing
    TEST_ASSERT_FALSE(u.five_valid);

    u = usage("{\"five_hour\":{\"utilization\":null,\"resets_at\":null},\"seven_day\":null}");
    TEST_ASSERT_FALSE(u.five_valid);
    TEST_ASSERT_FALSE(u.week_valid);

    u = usage("{\"five_hour\":{},\"seven_day\":{}}");
    TEST_ASSERT_FALSE(u.five_valid);
    TEST_ASSERT_FALSE(u.week_valid);

    u = usage("{\"five_hour\":{\"utilization\":\"42\"}}");  // string is not a number
    TEST_ASSERT_FALSE(u.five_valid);

    u = usage("{\"five_hour\":{\"utilization\":42,\"resets_at\":null}}");  // integer, no reset
    TEST_ASSERT_TRUE(u.five_valid);
    TEST_ASSERT_FALSE(u.five_reset_valid);
    UiState s;
    usage_to_ui(&u, &s);
    TEST_ASSERT_EQUAL(42, s.five_pct);
    TEST_ASSERT_EQUAL(-1, s.reset_hour);  // drawn as --:--
    TEST_ASSERT_FALSE(s.week_valid);

    u = usage("{\"five_hour\":{\"utilization\":5,\"resets_at\":\"soon\"}}");
    TEST_ASSERT_TRUE(u.five_valid);
    TEST_ASSERT_FALSE(u.five_reset_valid);

    u = usage("{}");
    TEST_ASSERT_FALSE(u.five_valid);
    TEST_ASSERT_FALSE(u.week_valid);
}

static void test_usage_bad_bodies() {
    usage("", UsageParse::BadJson);
    usage("{", UsageParse::BadJson);
    // In filter mode ArduinoJson skips a non-object root instead of failing, so
    // HTML comes back as NotObject. The firmware maps both to "bad response".
    UsageData u;
    TEST_ASSERT_TRUE(parse_usage("<html><body>502</body></html>", &u) != UsageParse::Ok);
    TEST_ASSERT_FALSE(u.five_valid);
    usage("[1,2,3]", UsageParse::NotObject);
    usage("null", UsageParse::NotObject);
}

static void test_percent_rounding() {
    TEST_ASSERT_EQUAL(0, util_to_pct(0.0));
    TEST_ASSERT_EQUAL(0, util_to_pct(0.9));
    TEST_ASSERT_EQUAL(42, util_to_pct(42.0));
    TEST_ASSERT_EQUAL(99, util_to_pct(99.6));     // floor, like Claude Code (not 100)
    TEST_ASSERT_EQUAL(100, util_to_pct(100.0));
    TEST_ASSERT_EQUAL(117, util_to_pct(117.5));   // above 100 is shown as is
    TEST_ASSERT_EQUAL(0, util_to_pct(-3.0));
    TEST_ASSERT_EQUAL(999, util_to_pct(12345.0));
}

static void test_usage_to_ui_midnight() {
    UsageData u = usage("{\"five_hour\":{\"utilization\":73.0,\"resets_at\":\"2026-12-17T16:10:00+00:00\"},"
                        "\"seven_day\":{\"utilization\":35.0}}");
    UiState s;
    usage_to_ui(&u, &s);
    TEST_ASSERT_EQUAL(0, s.reset_hour);
    TEST_ASSERT_EQUAL(10, s.reset_min);
    TEST_ASSERT_EQUAL(73, s.five_pct);
    TEST_ASSERT_EQUAL(35, s.week_pct);
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_sha256_vectors);
    RUN_TEST(test_sha256_padding_boundaries);
    RUN_TEST(test_b64url_rfc4648);
    RUN_TEST(test_pkce_rfc7636_appendix_b);
    RUN_TEST(test_code_state_ok);
    RUN_TEST(test_code_state_callback_url);
    RUN_TEST(test_code_state_errors);
    RUN_TEST(test_iso8601_formats);
    RUN_TEST(test_iso8601_rejects);
    RUN_TEST(test_taipei_clock);
    RUN_TEST(test_token_expiry_decision);
    RUN_TEST(test_clock_validity);
    RUN_TEST(test_backoff_doubling);
    RUN_TEST(test_backoff_retry_after);
    RUN_TEST(test_staleness);
    RUN_TEST(test_stale_reason_texts);
    RUN_TEST(test_form_urlencode);
    RUN_TEST(test_authorize_url_matches_live_format);
    RUN_TEST(test_request_bodies);
    RUN_TEST(test_token_response_parse);
    RUN_TEST(test_token_filter_drops_identity);
    RUN_TEST(test_token_response_edge_cases);
    RUN_TEST(test_error_kind);
    RUN_TEST(test_usage_live_fixture);
    RUN_TEST(test_usage_filter_keeps_only_three_fields);
    RUN_TEST(test_usage_from_stream);
    RUN_TEST(test_usage_nulls_and_missing);
    RUN_TEST(test_usage_bad_bodies);
    RUN_TEST(test_percent_rounding);
    RUN_TEST(test_usage_to_ui_midnight);
    return UNITY_END();
}
