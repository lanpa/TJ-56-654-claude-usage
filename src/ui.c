#include "ui.h"

#include <stdio.h>
#include <string.h>

// Fonts (flash cost in bytes): keep this set small.
#define FONT_BIG   u8g2_font_logisoso28_tn  //  427, digits only
#define FONT_MED   u8g2_font_helvB12_tr     // 1509
#define FONT_TITLE u8g2_font_helvB10_tr     // 1333
#define FONT_SMALL u8g2_font_6x10_tr        //  979

#define W 128
// Rows 0..15 are the header band. On two-colour panels this is the yellow strip,
// so nothing below it may reach into these rows and vice versa.
#define BAND_H 16

static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

static void str_right(u8g2_t *g, int x_right, int y, const char *s) {
    u8g2_DrawStr(g, x_right - u8g2_GetStrWidth(g, s), y, s);
}

static void str_center(u8g2_t *g, int y, const char *s) {
    u8g2_DrawStr(g, (W - u8g2_GetStrWidth(g, s)) / 2, y, s);
}

// Copy printable ASCII only (U8g2 _tr fonts have nothing else), then shorten
// with ".." until it fits max_w in the current font.
static void fit_text(u8g2_t *g, const char *src, char *dst, size_t cap, int max_w) {
    size_t n = 0;
    for (; src && *src && n + 1 < cap; src++) {
        unsigned char c = (unsigned char)*src;
        dst[n++] = (c >= 0x20 && c < 0x7f) ? (char)c : '?';
    }
    dst[n] = '\0';
    while (n > 2 && u8g2_GetStrWidth(g, dst) > max_w) {
        n--;
        dst[n - 2] = '.';
        dst[n - 1] = '.';
        dst[n] = '\0';
    }
}

// Rounded frame with a 1 px gap around the fill. pct is clamped to 0..100.
static void draw_bar(u8g2_t *g, int x, int y, int w, int h, int pct) {
    u8g2_DrawRFrame(g, x, y, w, h, 2);
    int inner = w - 4;
    int fill = (clampi(pct, 0, 100) * inner + 50) / 100;
    if (fill > 0) u8g2_DrawBox(g, x + 2, y + 2, fill, h - 4);
}

// Small HH:MM, right-aligned in the header band.
static void draw_clock(u8g2_t *g, const UiState *s) {
    char buf[8];
    if (s->clock_hour < 0) return;
    snprintf(buf, sizeof buf, "%02d:%02d", s->clock_hour, s->clock_min);
    u8g2_SetFont(g, FONT_SMALL);
    str_right(g, W - 1, 10, buf);
}

static void draw_usage(u8g2_t *g, const UiState *s) {
    char buf[16];

    // Header band
    u8g2_SetFont(g, FONT_SMALL);
    u8g2_DrawStr(g, 0, 10, "5-HOUR");
    draw_clock(g, s);

    // 5-hour block: rows 17..54
    if (s->five_valid) {
        const int top = 17;
        u8g2_SetFont(g, FONT_BIG);
        int base = top + u8g2_GetAscent(g);
        snprintf(buf, sizeof buf, "%d", clampi(s->five_pct, 0, 999));
        u8g2_DrawStr(g, 0, base, buf);
        int x = u8g2_GetStrWidth(g, buf) + 2;
        u8g2_SetFont(g, FONT_MED);
        u8g2_DrawStr(g, x, base, "%");

        u8g2_SetFont(g, FONT_SMALL);
        str_right(g, W - 1, top + 11, "resets");
        u8g2_SetFont(g, FONT_MED);
        if (s->reset_hour >= 0)
            snprintf(buf, sizeof buf, "%02d:%02d", s->reset_hour, s->reset_min);
        else
            snprintf(buf, sizeof buf, "--:--");
        str_right(g, W - 1, base, buf);

        draw_bar(g, 0, 47, W, 8, s->five_pct);
    } else {
        u8g2_SetFont(g, FONT_MED);
        str_center(g, 32, "No active");
        str_center(g, 49, "5h window");
    }

    // Weekly row: rows 57..63 (U8g2 baseline row is part of the glyph)
    u8g2_SetFont(g, FONT_SMALL);
    u8g2_DrawStr(g, 0, 63, "WEEK");
    if (s->week_valid)
        snprintf(buf, sizeof buf, "%d%%", clampi(s->week_pct, 0, 999));
    else
        snprintf(buf, sizeof buf, "--");
    str_right(g, 55, 63, buf);
    if (s->week_valid)
        draw_bar(g, 59, 57, W - 59, 7, s->week_pct);
    else
        u8g2_DrawRFrame(g, 59, 57, W - 59, 7, 2);
}

static void draw_title(u8g2_t *g, const char *title) {
    u8g2_SetFont(g, FONT_TITLE);
    u8g2_DrawStr(g, 0, 12, title);
}

static void draw_connecting(u8g2_t *g, const UiState *s) {
    char buf[40];
    draw_title(g, "Connecting Wi-Fi");  // "..." would not fit in 128 px
    u8g2_SetFont(g, FONT_SMALL);
    u8g2_DrawStr(g, 0, 32, "Network:");
    u8g2_SetFont(g, FONT_MED);
    fit_text(g, s->ssid, buf, sizeof buf, W);
    u8g2_DrawStr(g, 0, 52, buf);
}

static void draw_syncing(u8g2_t *g) {
    draw_title(g, "Syncing time...");
    u8g2_SetFont(g, FONT_SMALL);
    u8g2_DrawStr(g, 0, 32, "NTP server:");
    u8g2_SetFont(g, FONT_MED);
    u8g2_DrawStr(g, 0, 52, "pool.ntp.org");
}

// Title, a label, then the URL split as "http://" + big "<ip>/", so even the
// longest IPv4 fits; never drop "http://" (phones may otherwise try https).
static void draw_address(u8g2_t *g, const char *title, const char *label, const char *ip) {
    char buf[24];
    draw_title(g, title);
    u8g2_SetFont(g, FONT_SMALL);
    u8g2_DrawStr(g, 0, 30, label);
    u8g2_DrawStr(g, 0, 45, "http://");
    snprintf(buf, sizeof buf, "%s/", ip ? ip : "?");
    u8g2_SetFont(g, FONT_MED);
    u8g2_DrawStr(g, 0, 62, buf);
}

static void draw_message(u8g2_t *g, const UiState *s) {
    char buf[40];
    u8g2_SetFont(g, FONT_TITLE);
    fit_text(g, s->title, buf, sizeof buf, W);
    u8g2_DrawStr(g, 0, 12, buf);
    if (s->detail) {
        u8g2_SetFont(g, FONT_SMALL);
        fit_text(g, s->detail, buf, sizeof buf, W);
        u8g2_DrawStr(g, 0, 40, buf);
    }
}

// Last success too old: no usage values, just "STALE" and why.
static void draw_stale(u8g2_t *g, const UiState *s) {
    char buf[24];
    u8g2_SetFont(g, FONT_TITLE);
    int w = u8g2_GetStrWidth(g, "STALE") + 8;
    u8g2_DrawRBox(g, 0, 0, w, 15, 2);
    u8g2_SetDrawColor(g, 0);
    u8g2_DrawStr(g, 4, 12, "STALE");
    u8g2_SetDrawColor(g, 1);
    draw_clock(g, s);
    if (s->stale_reason && *s->stale_reason) {
        u8g2_SetFont(g, FONT_MED);
        if (u8g2_GetStrWidth(g, s->stale_reason) > W) u8g2_SetFont(g, FONT_TITLE);
        fit_text(g, s->stale_reason, buf, sizeof buf, W);
        str_center(g, 45, buf);
    }
}

void draw_screen(u8g2_t *g, const UiState *s) {
    u8g2_ClearBuffer(g);
    u8g2_SetFontMode(g, 1);  // transparent glyph background
    u8g2_SetDrawColor(g, 1);
    u8g2_SetFontPosBaseline(g);
    switch (s->screen) {
        case UI_SCREEN_CONNECTING: draw_connecting(g, s); break;
        case UI_SCREEN_SYNCING:    draw_syncing(g); break;
        case UI_SCREEN_LOGIN:      draw_address(g, "Login needed", "Open in a browser:", s->ip); break;
        case UI_SCREEN_ADDRESS:    draw_address(g, s->title ? s->title : "Wi-Fi connected", "Status page:", s->ip); break;
        case UI_SCREEN_MESSAGE:    draw_message(g, s); break;
        case UI_SCREEN_STALE:      draw_stale(g, s); break;
        case UI_SCREEN_USAGE:      draw_usage(g, s); break;
    }
}
