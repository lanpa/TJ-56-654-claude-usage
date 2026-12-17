// What the screen should show. Plain data, no U8g2 or Arduino dependency,
// so logic code and host tests can fill it without the display library.
#ifndef UI_STATE_H
#define UI_STATE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    UI_SCREEN_CONNECTING,  // joining Wi-Fi; shows ssid
    UI_SCREEN_SYNCING,     // waiting for NTP
    UI_SCREEN_LOGIN,       // no usable tokens; shows http://<ip>/
    UI_SCREEN_MESSAGE,     // generic title + detail (first fetch, errors)
    UI_SCREEN_STALE,       // last success too old: "STALE" + reason, no values
    UI_SCREEN_ADDRESS,     // briefly after getting an IP: title + http://<ip>/
    UI_SCREEN_USAGE,       // normal usage display
} ui_screen_t;

typedef struct {
    ui_screen_t screen;

    const char *ssid;    // CONNECTING
    const char *ip;      // LOGIN, ADDRESS: dotted IPv4, e.g. "192.168.1.42"
    const char *title;   // MESSAGE, ADDRESS
    const char *detail;  // MESSAGE (may be NULL)
    const char *stale_reason;  // STALE: short cause, <= 15 chars, e.g. "rate limited"

    // USAGE
    bool    five_valid;     // false => "No active 5h window"
    int16_t five_pct;       // rounded utilisation, may exceed 100
    int8_t  reset_hour;     // Taipei local time; < 0 => unknown
    int8_t  reset_min;
    bool    week_valid;
    int16_t week_pct;

    // USAGE, STALE: small HH:MM in the header (Taipei). < 0 => hidden.
    // Also a liveness sign: if it stops moving, the device is hung.
    int8_t  clock_hour;
    int8_t  clock_min;
} UiState;

#ifdef __cplusplus
}
#endif

#endif  // UI_STATE_H
