// Pure drawing layer: renders a UiState into a U8g2 frame buffer.
// U8g2 C API only, no Arduino dependencies, so the same file builds for the
// ESP8266 and for the host-side renderer in host/.
#ifndef UI_H
#define UI_H

#include "clib/u8g2.h"
#include "ui_state.h"

#ifdef __cplusplus
extern "C" {
#endif

// Clears the buffer and draws the whole frame. Caller sends the buffer.
void draw_screen(u8g2_t *u8g2, const UiState *s);

#ifdef __cplusplus
}
#endif

#endif  // UI_H
