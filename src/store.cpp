#ifndef BRINGUP

#include "store.h"

#include <ArduinoJson.h>
#include <LittleFS.h>
#include <string.h>

static const char CONFIG_PATH[] = "/config.json";
static const char CONFIG_TMP[] = "/config.tmp";
static const char TOKENS_PATH[] = "/tokens.json";
static const char TOKENS_TMP[] = "/tokens.tmp";

bool store_begin() {
    LittleFSConfig cfg;
    cfg.setAutoFormat(true);
    LittleFS.setConfig(cfg);
    return LittleFS.begin();
}

static bool write_atomic(const char *path, const char *tmp, const JsonDocument &doc) {
    File f = LittleFS.open(tmp, "w");
    if (!f) return false;
    size_t want = measureJson(doc);
    size_t got = serializeJson(doc, f);
    f.close();
    if (got != want) {
        LittleFS.remove(tmp);
        return false;
    }
    return LittleFS.rename(tmp, path);  // lfs_rename replaces path atomically
}

void store_load_config(Config *c) {
    c->poll_min = POLL_MIN_DEFAULT;
    c->contrast = CONTRAST_DEFAULT;
    File f = LittleFS.open(CONFIG_PATH, "r");
    if (!f) return;
    JsonDocument doc;
    if (!deserializeJson(doc, f)) {
        int v = doc["poll_min"] | POLL_MIN_DEFAULT;
        if (v >= POLL_MIN_MIN && v <= POLL_MIN_MAX) c->poll_min = (uint16_t)v;
        int k = doc["contrast"] | CONTRAST_DEFAULT;
        if (k >= 0 && k <= 255) c->contrast = (uint8_t)k;
    }
    f.close();
}

bool store_save_config(const Config *c) {
    JsonDocument doc;
    doc["poll_min"] = c->poll_min;
    doc["contrast"] = c->contrast;
    return write_atomic(CONFIG_PATH, CONFIG_TMP, doc);
}

static bool copy_field(JsonVariantConst v, char *out, size_t cap) {
    const char *s = v.as<const char *>();
    if (s == nullptr || *s == '\0' || strlen(s) + 1 > cap) return false;
    strcpy(out, s);
    return true;
}

bool store_load_tokens(Tokens *t) {
    tokens_wipe(t);
    File f = LittleFS.open(TOKENS_PATH, "r");
    if (!f) return false;
    JsonDocument doc;
    DeserializationError e = deserializeJson(doc, f);
    f.close();
    if (e) return false;
    if (!copy_field(doc["access_token"], t->access_token, sizeof t->access_token) ||
        !copy_field(doc["refresh_token"], t->refresh_token, sizeof t->refresh_token)) {
        tokens_wipe(t);
        return false;
    }
    t->expires_at = doc["expires_at"] | (int64_t)0;
    t->refresh_expires_at = doc["refresh_expires_at"] | (int64_t)0;
    copy_field(doc["scope"], t->scope, sizeof t->scope);
    t->valid = true;
    doc.clear();
    return true;
}

bool store_save_tokens(const Tokens *t) {
    JsonDocument doc;
    doc["access_token"] = t->access_token;
    doc["refresh_token"] = t->refresh_token;
    doc["expires_at"] = t->expires_at;
    doc["refresh_expires_at"] = t->refresh_expires_at;
    doc["scope"] = t->scope;
    bool ok = write_atomic(TOKENS_PATH, TOKENS_TMP, doc);
    doc.clear();
    return ok;
}

void store_delete_tokens() {
    LittleFS.remove(TOKENS_TMP);
    LittleFS.remove(TOKENS_PATH);
}

void tokens_wipe(Tokens *t) {
    volatile uint8_t *p = (volatile uint8_t *)t;  // volatile: do not optimise the wipe away
    for (size_t i = 0; i < sizeof *t; i++) p[i] = 0;
}

#endif  // BRINGUP
