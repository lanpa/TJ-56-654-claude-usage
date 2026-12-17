// Board wiring for the repurposed TJ-56-654 "mini weather clock" (ESP-01S).
#pragma once

#define PIN_I2C_SDA 0  // GPIO0, J1 SDA (also the flash-mode strap: keep high at boot)
#define PIN_I2C_SCL 2  // GPIO2, J1 SCK (also drives the ESP-01S blue LED)

// The panel is mounted upside down in this enclosure (confirmed on hardware
// 2026-12-17), so rotate 180 degrees. Override with -DOLED_ROTATION=U8G2_R0.
#ifndef OLED_ROTATION
#define OLED_ROTATION U8G2_R2
#endif

// Wi-Fi transmit power in dBm (ESP8266 default and max: 20.5). Lower power means
// smaller current peaks: on micro-USB power with the display, long frames got
// garbled at full power (small pings fine, >=500 B pings lost; 2026-12-17).
#ifndef WIFI_TX_DBM
#define WIFI_TX_DBM 13.0f
#endif
