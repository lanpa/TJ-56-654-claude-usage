// Serial logging with the format string kept in flash (string literals would
// otherwise sit in the ESP8266's scarce RAM). Never pass tokens to LOG.
#pragma once
#include <Arduino.h>
#define LOG(fmt, ...) Serial.printf_P(PSTR(fmt), ##__VA_ARGS__)
