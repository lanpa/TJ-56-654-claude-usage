// Host-side renderer: draws every test state with the real ui.c into a U8g2
// frame buffer (no-op display callbacks) and dumps each frame as a PBM.
#include <stdio.h>
#include <stdlib.h>

#include "clib/u8g2.h"
#include "ui.h"

static FILE *g_out;
static void pbm_out(const char *s) { fputs(s, g_out); }

#define USAGE(f, rh, rm, w) \
    .screen = UI_SCREEN_USAGE, .five_valid = true, .five_pct = (f), \
    .reset_hour = (rh), .reset_min = (rm), .week_valid = true, .week_pct = (w), \
    .clock_hour = 16, .clock_min = 42

typedef struct {
    const char *name;
    const char *caption;
    UiState s;
} Case;

static const Case cases[] = {
    {"01_usage_0", "Normal, 0% / week 0%", {USAGE(0, 15, 40, 0)}},
    {"02_usage_42", "Normal, 42% / week 63%", {USAGE(42, 15, 40, 63)}},
    {"03_usage_99", "Normal, 99% / week 88%", {USAGE(99, 9, 5, 88)}},
    {"04_usage_100", "Normal, 100% / week 100%", {USAGE(100, 23, 59, 100)}},
    {"05_usage_117", "Over limit, 117% / week 117% (bar clamped)", {USAGE(117, 12, 0, 117)}},
    {"06_reset_after_midnight", "Reset after midnight (00:10)", {USAGE(73, 0, 10, 35)}},
    {"07_no_5h_window", "No active 5h window (five_hour = null)",
     {.screen = UI_SCREEN_USAGE, .five_valid = false, .week_valid = true, .week_pct = 63, .clock_hour = 7, .clock_min = 30}},
    {"08_stale_rate_limited", "Stale: HTTP 429",
     {.screen = UI_SCREEN_STALE, .stale_reason = "rate limited", .clock_hour = 9, .clock_min = 5}},
    {"09_stale_no_wifi", "Stale: Wi-Fi down", {.screen = UI_SCREEN_STALE, .stale_reason = "no Wi-Fi", .clock_hour = 23, .clock_min = 59}},
    {"09b_stale_longest_reason", "Stale: longest planned reason (14 chars)",
     {.screen = UI_SCREEN_STALE, .stale_reason = "refresh failed", .clock_hour = 0, .clock_min = 0}},
    {"09c_stale_overlong_reason", "Stale: over-long reason (smaller font / truncated)",
     {.screen = UI_SCREEN_STALE, .stale_reason = "TLS handshake failed badly", .clock_hour = -1}},
    {"10_week_missing", "seven_day missing",
     {.screen = UI_SCREEN_USAGE, .five_valid = true, .five_pct = 42, .reset_hour = 15,
      .reset_min = 40, .week_valid = false, .clock_hour = -1}},
    {"11_login", "Login needed (typical IP)", {.screen = UI_SCREEN_LOGIN, .ip = "192.168.1.42"}},
    {"12_login_long_ip", "Login needed (longest IP)", {.screen = UI_SCREEN_LOGIN, .ip = "192.168.100.200"}},
    {"13_connecting", "Connecting Wi-Fi", {.screen = UI_SCREEN_CONNECTING, .ssid = "HomeNet-2.4G"}},
    {"14_connecting_long_ssid", "Connecting, 32-char SSID (truncated)",
     {.screen = UI_SCREEN_CONNECTING, .ssid = "ThisIsAVeryLongNetworkName_2.4GHz"}},
    {"15_syncing", "Syncing time", {.screen = UI_SCREEN_SYNCING}},
    {"15b_address", "Shown ~5 s after getting an IP (boot / reconnect)",
     {.screen = UI_SCREEN_ADDRESS, .title = "Wi-Fi connected", .ip = "192.168.1.57"}},
    {"16_fetching", "First fetch (generic message screen)",
     {.screen = UI_SCREEN_MESSAGE, .title = "Fetching usage...", .detail = "api.anthropic.com"}},
};

int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : "out";
    u8g2_t u8g2;
    u8g2_Setup_ssd1306_i2c_128x64_noname_f(&u8g2, U8G2_R0, u8x8_byte_empty, u8x8_dummy_cb);

    char path[512];
    snprintf(path, sizeof path, "%s/captions.tsv", dir);
    FILE *cap = fopen(path, "w");
    if (!cap) { perror(path); return 1; }

    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        draw_screen(&u8g2, &cases[i].s);
        snprintf(path, sizeof path, "%s/%s.pbm", dir, cases[i].name);
        g_out = fopen(path, "w");
        if (!g_out) { perror(path); return 1; }
        u8g2_WriteBufferPBM(&u8g2, pbm_out);
        fclose(g_out);
        fprintf(cap, "%s\t%s\n", cases[i].name, cases[i].caption);
    }
    fclose(cap);
    printf("rendered %zu states into %s/\n", sizeof cases / sizeof cases[0], dir);
    return 0;
}
