// LittleFS persistence: /config.json (poll interval, display contrast) and /tokens.json.
// Both are written atomically: write *.tmp, then rename over the real file.
#pragma once

#include <stdint.h>

#include "oauth_msgs.h"  // TOKEN_MAX_LEN

#define POLL_MIN_DEFAULT 5
#define POLL_MIN_MIN 2
#define POLL_MIN_MAX 60

// SSD1306 contrast (command 0x81), 0-255. 207 (0xCF) is what U8g2 sets at begin().
#define CONTRAST_DEFAULT 207
// Used at power-up whatever was saved (main.cpp): a low value can leave the panel blank.
#define CONTRAST_POWER_ON 255

struct Config {
    uint16_t poll_min;
    uint8_t contrast;
};

struct Tokens {
    bool valid;
    char access_token[TOKEN_MAX_LEN + 1];
    char refresh_token[TOKEN_MAX_LEN + 1];
    int64_t expires_at;          // Unix seconds
    int64_t refresh_expires_at;  // Unix seconds, 0 = unknown
    char scope[96];
};

bool store_begin();  // mounts LittleFS, formatting it if it is empty or foreign
void store_load_config(Config *c);
bool store_save_config(const Config *c);
bool store_load_tokens(Tokens *t);
bool store_save_tokens(const Tokens *t);
void store_delete_tokens();
void tokens_wipe(Tokens *t);  // zero the RAM copy
