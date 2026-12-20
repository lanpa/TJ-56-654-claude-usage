// Claude Usage Monitor: state machine and scheduling.
//   Wifi -> TimeSync -> Login (no tokens) | Run (poll usage every N minutes)
// Only one TLS connection ever exists, and only inside the loop (never while a
// web page is being built). Tokens never appear on serial, screen or web.
#ifndef BRINGUP

#include <Arduino.h>
#include <ArduinoOTA.h>
#include <ESP8266WiFi.h>
#include <U8g2lib.h>
#include <time.h>

extern "C" {
#include <lwip/etharp.h>
#include <lwip/netif.h>
}

#include "app.h"
#include "log.h"
#include "board.h"
#include "net.h"
#include "oauth.h"
#include "oauth_msgs.h"
#include "store.h"
#include "timeutil.h"
#include "ui.h"
#include "usage.h"
#include "web.h"

// Secrets: .env (via the generated secrets_env.h) first, then include/secrets.h.
#include "secrets_env.h"
#ifndef WIFI_SSID
#if __has_include("secrets.h")
#include "secrets.h"
#else
#warning "No .env and no include/secrets.h: building with placeholder Wi-Fi settings"
#include "secrets.example.h"
#endif
#endif
#if !defined(WIFI_SSID) || !defined(WIFI_PASSWORD) || !defined(OTA_PASSWORD)
#error "WIFI_SSID, WIFI_PASSWORD and OTA_PASSWORD must all be set (in .env)"
#endif

ADC_MODE(ADC_VCC);  // ESP.getVcc(): watch the supply under Wi-Fi load

App app;
// Page mode (_1): 128-byte buffer instead of 1 KB; draw_screen runs once per page.
static U8G2_SSD1306_128X64_NONAME_1_HW_I2C oled(OLED_ROTATION, U8X8_PIN_NONE, PIN_I2C_SCL, PIN_I2C_SDA);
static bool g_ota_started = false, g_ota_active = false;
static volatile uint64_t g_show_ip_until = 0;  // show the address screen until then

uint64_t now_ms() { return micros64() / 1000; }
int64_t now_epoch() { return (int64_t)time(nullptr); }

static uint32_t interval_s() { return (uint32_t)app.cfg.poll_min * 60; }
static void schedule_in(uint64_t ms) { app.next_poll_ms = now_ms() + ms; }

static void wipe(void *p, size_t n) {
    volatile uint8_t *b = (volatile uint8_t *)p;
    while (n--) *b++ = 0;
}

static const char *phase_name(Phase p) {
    switch (p) {
        case Phase::Wifi: return "WIFI";
        case Phase::TimeSync: return "TIME_SYNC";
        case Phase::Login: return "LOGIN_NEEDED";
        case Phase::Run: return "RUN";
    }
    return "?";
}

static void log_heap(const char *why) {
    LOG("[heap] %s: free %u, max block %u, frag %u%%, vcc %u mV, rssi %d, up %lu s\n", why,
                  ESP.getFreeHeap(), ESP.getMaxFreeBlockSize(), ESP.getHeapFragmentation(), ESP.getVcc(),
                  WiFi.RSSI(), (unsigned long)(now_ms() / 1000));
}

static void set_phase(Phase p) {
    if (p == app.phase) return;
    LOG("[state] %s -> %s\n", phase_name(app.phase), phase_name(p));
    app.phase = p;
    log_heap("state change");
}

// ---------------------------------------------------------------- display

static void set_clock(UiState *s) {
    s->clock_hour = -1;
    if (!clock_is_valid(now_epoch())) return;
    int h, m;
    epoch_to_local_hm(now_epoch(), TAIPEI_UTC_OFFSET_S, &h, &m);
    s->clock_hour = (int8_t)h;
    s->clock_min = (int8_t)m;
}

static void update_display() {
    static uint32_t last_hash = 0;
    static int contrast = -1;
    static char ip[16], reason[24];
    if (contrast != app.cfg.contrast) {  // set from the web page; takes effect without a redraw
        contrast = app.cfg.contrast;
        oled.setContrast((uint8_t)contrast);
    }
    UiState s;
    memset(&s, 0, sizeof s);
    if (g_ota_active) {
        s.screen = UI_SCREEN_MESSAGE;
        s.title = "Updating...";
        s.detail = "firmware over Wi-Fi";
    } else if (now_ms() < g_show_ip_until) {  // the display normally never shows the IP
        s.screen = UI_SCREEN_ADDRESS;
        s.title = "Wi-Fi connected";
        snprintf_P(ip, sizeof ip, PSTR("%s"), WiFi.localIP().toString().c_str());
        s.ip = ip;
    } else {
        switch (app.phase) {
            case Phase::Wifi:
                s.screen = UI_SCREEN_CONNECTING;
                s.ssid = WIFI_SSID;
                break;
            case Phase::TimeSync:
                s.screen = UI_SCREEN_SYNCING;
                break;
            case Phase::Login:
                s.screen = UI_SCREEN_LOGIN;
                snprintf_P(ip, sizeof ip, PSTR("%s"), WiFi.localIP().toString().c_str());
                s.ip = ip;
                break;
            case Phase::Run:
                if (app.have_data && !is_stale(true, now_ms(), app.last_ok_ms, interval_s())) {
                    usage_to_ui(&app.data, &s);
                    set_clock(&s);
                } else if (app.have_data) {
                    s.screen = UI_SCREEN_STALE;
                    fetch_err_text(app.last_err, app.last_status, reason, sizeof reason);
                    s.stale_reason = reason[0] ? reason : "no update";
                    set_clock(&s);
                } else {
                    s.screen = UI_SCREEN_MESSAGE;
                    s.title = "Fetching usage...";
                    fetch_err_text(app.last_err, app.last_status, reason, sizeof reason);
                    s.detail = reason[0] ? reason : USAGE_HOST;
                }
                break;
        }
    }
    char key[160];
    snprintf_P(key, sizeof key, PSTR("%d|%d|%d|%d|%d|%d|%d|%d:%d|%s|%s|%s|%s|%s"), s.screen, s.five_valid, s.five_pct,
             s.reset_hour, s.reset_min, s.week_valid, s.week_pct, s.clock_hour, s.clock_min, s.ssid ? s.ssid : "", s.ip ? s.ip : "",
             s.title ? s.title : "", s.detail ? s.detail : "", s.stale_reason ? s.stale_reason : "");
    uint32_t h = 2166136261u;  // FNV-1a of the key: redraw only on change
    for (const char *c = key; *c; c++) h = (h ^ (uint8_t)*c) * 16777619u;
    if (h == last_hash) return;
    last_hash = h;
    oled.firstPage();
    do {
        draw_screen(oled.getU8g2(), &s);
    } while (oled.nextPage());
}

// ---------------------------------------------------------------- auth + polling

static void record_error(fetch_err_t e, int status) {
    app.last_err = e;
    app.last_status = status;
    app.last_err_epoch = now_epoch();
    char t[24];
    fetch_err_text(e, status, t, sizeof t);
    LOG("[poll] error: %s\n", t);
}

static void go_login(const char *why) {
    LOG("[auth] login needed: %s\n", why);
    store_delete_tokens();
    tokens_wipe(&app.tok);
    app.have_data = false;
    app.backoff_s = 0;
    set_phase(Phase::Login);
}

// Transient refresh failure: show the network cause if there is one.
static void refresh_failed(fetch_err_t err, int status) {
    bool network = err == FETCH_NO_WIFI || err == FETCH_DNS || err == FETCH_CONNECT || err == FETCH_TLS ||
                   err == FETCH_TIMEOUT || err == FETCH_LOW_MEMORY;
    record_error(network ? err : FETCH_REFRESH, status);
    schedule_in(interval_s() * 1000ULL);
}

static void do_poll() {
    app.last_attempt_ms = now_ms();
    fetch_err_t err;
    int status = 0;
    bool refreshed = false;

    if (token_needs_refresh(now_epoch(), app.tok.expires_at)) {
        Serial.println(F("[poll] access token due: refreshing"));
        AuthResult a = oauth_refresh(&app.tok, now_epoch(), &err, &status);
        if (a == AuthResult::Dead) return go_login("refresh token rejected");
        if (a == AuthResult::Transient) return refresh_failed(err, status);
        refreshed = true;
    }

    UsageData d;
    HttpResponse r;
    err = usage_fetch(app.tok.access_token, &d, &r);
    if (err == FETCH_HTTP && r.status == 401 && !refreshed) {  // spec: refresh once, retry once
        Serial.println(F("[poll] 401: refreshing once and retrying"));
        AuthResult a = oauth_refresh(&app.tok, now_epoch(), &err, &status);
        if (a == AuthResult::Dead) return go_login("refresh token rejected after 401");
        if (a == AuthResult::Transient) return refresh_failed(err, status);
        err = usage_fetch(app.tok.access_token, &d, &r);
    }
    if (err == FETCH_HTTP && r.status == 401) return go_login("access token rejected after refresh");

    if (err == FETCH_OK) {
        app.data = d;
        app.have_data = true;
        app.last_ok_ms = now_ms();
        app.last_ok_epoch = now_epoch();
        app.last_err = FETCH_OK;
        app.last_status = 200;
        app.backoff_s = 0;
        UiState s;
        usage_to_ui(&d, &s);
        LOG("[poll] 5h %s%d%% reset %02d:%02d, week %s%d%%\n", d.five_valid ? "" : "(none) ", s.five_pct,
                      s.reset_hour, s.reset_min, d.week_valid ? "" : "(none) ", s.week_pct);
        schedule_in(interval_s() * 1000ULL);
    } else if (err == FETCH_RATE_LIMITED) {
        app.backoff_s = backoff_next_s(r.retry_after[0] ? r.retry_after : nullptr, app.backoff_s, interval_s());
        record_error(err, r.status);
        LOG("[poll] backing off %u s\n", app.backoff_s);
        schedule_in(app.backoff_s * 1000ULL);
    } else {
        record_error(err, r.status);
        schedule_in(interval_s() * 1000ULL);
    }
    log_heap("after poll");
}

// ---------------------------------------------------------------- requests from the web page

static bool web_quiet() { return web_idle_ms() >= 1500; }

static void handle_web_requests() {
    if (!web_quiet()) return;  // TLS needs the heap that open browser connections hold
    if (app.have_code) {
        if (!clock_is_valid(now_epoch())) return;  // keep it until NTP is ready
        app.have_code = false;
        fetch_err_t err;
        int status = 0;
        AuthResult a = oauth_exchange(app.code, &app.login, &app.tok, now_epoch(), &err, &status);
        wipe(app.code, sizeof app.code);
        if (a == AuthResult::Ok) {
            app.login.active = false;
            app.have_data = false;
            app.last_err = FETCH_OK;
            app.backoff_s = 0;
            snprintf_P(app.web_msg, sizeof app.web_msg, PSTR("Logged in."));
            Serial.println(F("[auth] logged in"));
            set_phase(Phase::Run);
            schedule_in(0);
        } else if (a == AuthResult::Dead) {
            app.login.active = false;
            snprintf_P(app.web_msg, sizeof app.web_msg, PSTR("The code was rejected (HTTP %d). It may have expired or been used: start a new login."), status);
        } else {
            char t[24];
            fetch_err_text(err, status, t, sizeof t);
            snprintf_P(app.web_msg, sizeof app.web_msg, PSTR("Login failed (%s). Submit the same code again."), t);
        }
    }
    if (app.want_logout) {
        app.want_logout = false;
        static char rt[TOKEN_MAX_LEN + 1];
        memcpy(rt, app.tok.refresh_token, sizeof rt);
        go_login("logged out from the web page");
        bool revoked = rt[0] && oauth_revoke(rt);
        wipe(rt, sizeof rt);
        if (revoked)
            snprintf_P(app.web_msg, sizeof app.web_msg, PSTR("Logged out. The login was also revoked on the server."));
        else
            snprintf_P(app.web_msg, sizeof app.web_msg, PSTR("Logged out. Tokens deleted on the device (server revoke failed)."));
    }
    if (app.want_refresh) {
        app.want_refresh = false;
        uint64_t t = now_ms();
        if (app.phase != Phase::Run) {
            snprintf_P(app.web_msg, sizeof app.web_msg, PSTR("Not logged in."));
        } else if (app.backoff_s) {
            snprintf_P(app.web_msg, sizeof app.web_msg, PSTR("Rate limited: waiting %u s before the next request."),
                     app.backoff_s);
        } else if (app.last_attempt_ms && t - app.last_attempt_ms < 30000) {
            snprintf_P(app.web_msg, sizeof app.web_msg, PSTR("Updated less than 30 s ago."));
        } else {
            do_poll();
            snprintf_P(app.web_msg, sizeof app.web_msg, PSTR("%s"), app.last_err == FETCH_OK ? "Updated." : "Update failed.");
        }
    }
}

// ---------------------------------------------------------------- setup / loop

static void start_ota_once() {
    if (g_ota_started) return;
    ArduinoOTA.setHostname("claude-usage");
    ArduinoOTA.setPassword(OTA_PASSWORD);
    ArduinoOTA.onStart([]() {
        g_ota_active = true;
        update_display();
        Serial.println(F("[ota] start"));
    });
    ArduinoOTA.onEnd([]() { Serial.println(F("[ota] done, rebooting")); });
    ArduinoOTA.onError([](ota_error_t e) {
        g_ota_active = false;
        LOG("[ota] error %u\n", e);
    });
    ArduinoOTA.begin(false);  // no mDNS: upload to the IP address
    g_ota_started = true;
}

// Announce our IP/MAC every few seconds (gratuitous ARP). Some routers, mesh
// systems and extenders otherwise lose track of an ESP8266, which then still
// reaches the internet but cannot be reached from the LAN. Same fix as Tasmota.
static void wifi_keepalive() {
    static uint64_t last = 0;
    if (now_ms() - last < 5000 || WiFi.status() != WL_CONNECTED) return;
    last = now_ms();
    for (netif *n = netif_list; n; n = n->next) {
        if (n->num == STATION_IF && (n->flags & NETIF_FLAG_UP) && (n->flags & NETIF_FLAG_LINK_UP) &&
            !ip4_addr_isany_val(*netif_ip4_addr(n))) {
            etharp_gratuitous(n);
            return;
        }
    }
}

static void log_wifi_details() {
    LOG("[wifi] IP %s mask %s gw %s dns %s\n", WiFi.localIP().toString().c_str(), WiFi.subnetMask().toString().c_str(),
        WiFi.gatewayIP().toString().c_str(), WiFi.dnsIP().toString().c_str());
    LOG("[wifi] AP BSSID %s channel %d, phy mode %d (1=b 2=g 3=n), RSSI %d dBm, my MAC %s\n", WiFi.BSSIDstr().c_str(),
        WiFi.channel(), (int)WiFi.getPhyMode(), WiFi.RSSI(), WiFi.macAddress().c_str());
}

static void update_phase() {
    switch (app.phase) {
        case Phase::Wifi:
            if (WiFi.status() == WL_CONNECTED) {
                LOG("[wifi] connected, IP %s, RSSI %d dBm\n", WiFi.localIP().toString().c_str(), WiFi.RSSI());
                log_wifi_details();
                start_ota_once();
                set_phase(Phase::TimeSync);
            }
            break;
        case Phase::TimeSync:
            if (clock_is_valid(now_epoch())) {
                char buf[24];
                time_t t = (time_t)(now_epoch() + TAIPEI_UTC_OFFSET_S);
                struct tm tm;
                gmtime_r(&t, &tm);
                strftime(buf, sizeof buf, "%Y-%m-%d %H:%M:%S", &tm);
                LOG("[time] synced: %s Taipei\n", buf);
                net_probe_hosts();  // MFLN, once per host, before anyone uses the web page
                if (app.tok.valid) {
                    set_phase(Phase::Run);
                    schedule_in(0);
                } else {
                    set_phase(Phase::Login);
                }
            }
            break;
        case Phase::Run:
            if (app.tok.refresh_expires_at && now_epoch() > app.tok.refresh_expires_at)
                go_login("login (refresh token) expired");
            else if (now_ms() >= app.next_poll_ms && web_quiet())
                do_poll();
            break;
        case Phase::Login:
            break;
    }
}

void setup() {
    Serial.begin(115200);
    LOG("\n\n[boot] claude-usage-monitor %s, reset: %s\n", FW_VERSION, ESP.getResetReason().c_str());
    app.phase = Phase::Wifi;
    if (!store_begin()) Serial.println(F("[fs] LittleFS mount failed"));
    store_load_config(&app.cfg);  // before the first frame: it holds the display contrast
    // Safe fallback: a low contrast can leave the panel blank, so power-up (and the
    // reset pin, which some boards report at power-up) always starts at full
    // brightness. Restarts after an OTA update or a crash keep the saved value.
    uint32_t rst = ESP.getResetInfoPtr()->reason;
    if (rst == REASON_DEFAULT_RST || rst == REASON_EXT_SYS_RST) app.cfg.contrast = CONTRAST_POWER_ON;
    oled.begin();  // GPIO0/GPIO2 stay high (pull-ups) until the I2C bus starts here
    update_display();

    bool have_tokens = store_load_tokens(&app.tok);
    LOG("[fs] poll interval %u min, contrast %u, tokens: %s\n", app.cfg.poll_min, app.cfg.contrast,
        have_tokens ? "present" : "none");
#ifdef DEBUG_FAKE_EXPIRED_TOKEN
    if (have_tokens) {
        app.tok.expires_at = 1;
        Serial.println(F("[debug] access token marked expired: expect a refresh on the first poll"));
    }
#endif
    net_init();

    WiFi.persistent(false);  // never write credentials to the SDK flash area
    WiFi.mode(WIFI_STA);
    // Modem sleep makes some routers' ARP requests go unanswered, so the web page
    // becomes unreachable. Stay awake: costs ~50 mA more on average.
    WiFi.setSleepMode(WIFI_NONE_SLEEP);
    WiFi.setOutputPower(WIFI_TX_DBM);  // see board.h
    static WiFiEventHandler on_disc = WiFi.onStationModeDisconnected(
        [](const WiFiEventStationModeDisconnected &e) { LOG("[wifi] disconnected, reason %d\n", e.reason); });
    static WiFiEventHandler on_ip = WiFi.onStationModeGotIP(
        [](const WiFiEventStationModeGotIP &e) {
            LOG("[wifi] got IP %s\n", e.ip.toString().c_str());
            g_show_ip_until = now_ms() + 5000;  // also after a reconnect: the IP may change
        });
    WiFi.setAutoReconnect(true);
    WiFi.hostname("claude-usage");
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    configTime("CST-8", "pool.ntp.org", "time.google.com");
    web_begin();
    log_heap("setup done");
}

void loop() {
    static uint64_t last_heap_log = 0;
    web_handle();
    if (g_ota_started) ArduinoOTA.handle();
    handle_web_requests();
    update_phase();
    update_display();
    wifi_keepalive();
    if (now_ms() - last_heap_log >= 10 * 60 * 1000ULL) {  // for the 48 h soak test
        last_heap_log = now_ms();
        log_heap("periodic");
    }
    delay(5);
}

#endif  // BRINGUP
