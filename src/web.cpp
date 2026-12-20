#ifndef BRINGUP

#include "web.h"
#include "log.h"

#include <ESP8266WebServer.h>
#include <ESP8266WiFi.h>
#include <time.h>

#include "app.h"
#include "oauth_msgs.h"
#include "timeutil.h"

static ESP8266WebServer server(80);
static uint64_t g_last_request_ms = 0;

uint64_t web_idle_ms() { return now_ms() - g_last_request_ms; }

static const char HEAD[] PROGMEM =
    "<!doctype html><html lang=en><head><meta charset=utf-8>"
    "<meta name=viewport content='width=device-width,initial-scale=1'><title>Claude usage</title><style>"
    ":root{--bg:#fff;--fg:#1c1c1c;--mut:#666;--line:#ddd;--box:#eef5ff;--boxl:#9bc3f0;--err:#b3261e}"
    "@media(prefers-color-scheme:dark){:root{--bg:#141414;--fg:#e6e6e6;--mut:#9a9a9a;--line:#333;"
    "--box:#14263a;--boxl:#2f5e8f;--err:#f28b82}}"
    "body{font:16px/1.45 system-ui,sans-serif;margin:16px;max-width:560px;background:var(--bg);color:var(--fg)}"
    "h1{font-size:20px;margin:0 0 8px}h2{font-size:15px;margin:22px 0 6px;padding-bottom:3px;"
    "border-bottom:1px solid var(--line)}table{border-collapse:collapse}td{padding:3px 14px 3px 0;"
    "vertical-align:top}td:first-child{color:var(--mut);white-space:nowrap}button,input{font:inherit;"
    "padding:6px 12px}form{margin:8px 0}.msg{background:var(--box);border:1px solid var(--boxl);"
    "padding:8px 10px;border-radius:6px}.err{color:var(--err)}a{color:inherit}</style>";

// Brightness slider: every move sets the contrast at once (one request in flight,
// newest value wins); releasing the slider also saves it to flash.
static const char BRIGHT_JS[] PROGMEM =
    "<script>(()=>{const r=document.getElementById('br'),o=document.getElementById('bv'),"
    "pct=v=>Math.round(v/2.55)+'%';let busy=0,next=0;"
    "const go=()=>{if(busy||!next)return;const q=next;next=0;busy=1;"
    "fetch('/brightness?v='+q.v+(q.s?'&save=1':''),{method:'POST'})"
    ".then(x=>{if(!x.ok)throw 0;if(q.s&&!next)o.textContent=pct(q.v)+' \u00b7 saved'})"
    ".catch(()=>{o.textContent='failed, try again'}).finally(()=>{busy=0;go()})};"
    "const set=s=>{next={v:r.value,s};o.textContent=pct(r.value);go()};"
    "o.textContent=pct(r.value);r.oninput=()=>set(0);r.onchange=()=>set(1)})()</script>";

static void esc(String &o, const char *s) {
    for (; s && *s; s++) {
        switch (*s) {
            case '&': o += F("&amp;"); break;
            case '<': o += F("&lt;"); break;
            case '>': o += F("&gt;"); break;
            case '"': o += F("&quot;"); break;
            case '\'': o += F("&#39;"); break;
            default: o += *s;
        }
    }
}

static void fmt_time(int64_t epoch, char *buf, size_t cap) {  // Taipei wall clock
    time_t t = (time_t)(epoch + TAIPEI_UTC_OFFSET_S);
    struct tm tm;
    gmtime_r(&t, &tm);
    strftime(buf, cap, "%Y-%m-%d %H:%M", &tm);
}

static void fmt_dur(int64_t s, char *buf, size_t cap) {
    if (s < 0) s = -s;
    if (s < 90) snprintf_P(buf, cap, PSTR("%d s"), (int)s);
    else if (s < 5400) snprintf_P(buf, cap, PSTR("%d min"), (int)(s / 60));
    else if (s < 172800) snprintf_P(buf, cap, PSTR("%d h %d min"), (int)(s / 3600), (int)(s % 3600 / 60));
    else snprintf_P(buf, cap, PSTR("%d days"), (int)(s / 86400));
}

static void page_start(String &o, int refresh_s) {
    o.reserve(4600);
    o += FPSTR(HEAD);
    if (refresh_s > 0) {
        o += F("<meta http-equiv=refresh content='");
        o += refresh_s;
        o += F(";url=/'>");
    }
    o += F("</head><body>");
}

static void page_send(String &o) {
    o += F("</body></html>");
    server.sendHeader(F("Cache-Control"), F("no-store"));
    server.send(200, F("text/html; charset=utf-8"), o);
}

static void redirect_home() {
    server.sendHeader(F("Location"), F("/"));
    server.send(303, F("text/plain"), F(""));
}

static void row(String &o, const __FlashStringHelper *label) {
    o += F("<tr><td>");
    o += label;
    o += F("<td>");
}

static void handle_root() {
    String o;
    bool busy = app.have_code || app.want_logout || app.want_refresh;
    page_start(o, busy ? 5 : 0);  // slow reload: every request costs heap
    o += F("<h1>Claude usage monitor</h1>");
    if (busy) {
        o += F("<p class=msg>Working&hellip;</p>");
    } else if (app.web_msg[0]) {
        o += F("<p class=msg>");
        esc(o, app.web_msg);
        o += F("</p>");
        app.web_msg[0] = '\0';
    }
    int64_t now = now_epoch();
    char a[40], b[24];

    o += F("<h2>Usage</h2><table>");
    if (app.have_data) {
        row(o, F("5-hour"));
        if (app.data.five_valid) {
            o += util_to_pct(app.data.five_util);
            o += '%';
            if (app.data.five_reset_valid) {
                int h, m;
                epoch_to_local_hm(app.data.five_reset, TAIPEI_UTC_OFFSET_S, &h, &m);
                snprintf_P(a, sizeof a, PSTR(" &middot; resets %02d:%02d"), h, m);
                o += a;
            }
        } else {
            o += F("no active window");
        }
        row(o, F("Weekly"));
        if (app.data.week_valid) {
            o += util_to_pct(app.data.week_util);
            o += '%';
        } else {
            o += F("&ndash;");
        }
    }
    row(o, F("Last success"));
    if (app.last_ok_epoch) {
        fmt_time(app.last_ok_epoch, a, sizeof a);
        fmt_dur(now - app.last_ok_epoch, b, sizeof b);
        o += a;
        o += F(" (");
        o += b;
        o += F(" ago)");
    } else {
        o += F("never");
    }
    row(o, F("Last error"));
    if (app.last_err != FETCH_OK) {
        fetch_err_text(app.last_err, app.last_status, b, sizeof b);
        fmt_time(app.last_err_epoch, a, sizeof a);
        o += F("<span class=err>");
        esc(o, b);
        o += F("</span> at ");
        o += a;
    } else {
        o += F("none");
    }
    if (app.phase == Phase::Run) {
        row(o, F("Next update"));
        uint64_t t = now_ms();
        fmt_dur(app.next_poll_ms > t ? (int64_t)((app.next_poll_ms - t) / 1000) : 0, b, sizeof b);
        o += F("in ");
        o += b;
        if (app.backoff_s) o += F(" (backing off: rate limited)");
    }
    o += F("</table><form method=post action=/refresh><button>Refresh now</button></form>");

    o += F("<h2>Poll interval</h2><form method=post action=/interval>"
           "<input type=number name=min min=2 max=60 required style=width:5em value=");
    o += app.cfg.poll_min;
    o += F("> minutes <button>Save</button></form>");

    o += F("<h2>Display brightness</h2><p><input type=range id=br min=0 max=255 aria-label=Brightness "
           "style='width:60%;padding:0;vertical-align:middle' value=");
    o += app.cfg.contrast;
    o += F("> <span id=bv></span></p><p><small>Back to 100% at every power-up.</small></p>");
    o += FPSTR(BRIGHT_JS);

    o += F("<h2>Login</h2>");
    if (app.tok.valid) {
        o += F("<table>");
        row(o, F("Status"));
        o += F("logged in (scope ");
        esc(o, app.tok.scope[0] ? app.tok.scope : "?");
        o += ')';
        row(o, F("Access token expires"));
        fmt_time(app.tok.expires_at, a, sizeof a);
        fmt_dur(app.tok.expires_at - now, b, sizeof b);
        o += a;
        o += app.tok.expires_at >= now ? F(" (in ") : F(" (expired ");
        o += b;
        o += app.tok.expires_at >= now ? F(")") : F(" ago, refreshes on next update)");
        row(o, F("Login expires"));
        if (app.tok.refresh_expires_at) {
            fmt_time(app.tok.refresh_expires_at, a, sizeof a);
            fmt_dur(app.tok.refresh_expires_at - now, b, sizeof b);
            o += a;
            o += F(" (in ");
            o += b;
            o += ')';
        } else {
            o += F("unknown");
        }
        o += F("</table><form method=post action=/logout "
               "onsubmit=\"return confirm('Log out and revoke this device&#39;s login?')\">"
               "<button>Log out</button></form>");
    } else {
        o += F("<p>Not logged in.</p><form action=/login><button>Log in</button></form>");
    }

    o += F("<h2>Device</h2><table>");
    row(o, F("Firmware"));
    o += F(FW_VERSION);
    row(o, F("Uptime"));
    fmt_dur((int64_t)(now_ms() / 1000), b, sizeof b);
    o += b;
    row(o, F("Free heap"));
    snprintf_P(a, sizeof a, PSTR("%u B (largest block %u B)"), ESP.getFreeHeap(), ESP.getMaxFreeBlockSize());
    o += a;
    row(o, F("Supply"));
    uint32_t mv = ESP.getVcc();
    snprintf_P(a, sizeof a, PSTR("%u.%02u V"), mv / 1000, (mv % 1000) / 10);
    o += a;
    row(o, F("Wi-Fi"));
    esc(o, WiFi.SSID().c_str());
    snprintf_P(a, sizeof a, PSTR(", %d dBm, "), WiFi.RSSI());
    o += a;
    o += WiFi.localIP().toString();
    o += F("</table>");
    page_send(o);
}

static void login_error(const __FlashStringHelper *msg) {  // our own text: no escaping needed
    String o;
    page_start(o, 0);
    o += F("<h1>Log in</h1><p class=err>");
    o += msg;
    o += F("</p><p><a href=/login>Start again</a> &middot; <a href=/>Back</a></p>");
    page_send(o);
}

static bool login_fresh() {
    return app.login.active && now_ms() - app.login.started_ms < LOGIN_TTL_MS;
}

static void handle_login_get() {
    if (!clock_is_valid(now_epoch())) {
        login_error(F("The clock is not synced yet. Wait a moment and try again."));
        return;
    }
    if (!login_fresh()) oauth_start_login(&app.login, now_ms());
    String o;
    page_start(o, 0);
    char url[400];
    build_authorize_url(url, sizeof url, app.login.challenge, app.login.state);
    o += F("<h1>Log in</h1><ol><li><a href=\"");
    esc(o, url);
    o += F("\" target=_blank rel=noopener>Open the Claude login page</a> and approve access.</li>"
           "<li>Copy the code the page shows (it contains a <code>#</code>) and paste it here:"
           "<form method=post action=/login><input name=code required autocomplete=off "
           "autocapitalize=off autocorrect=off spellcheck=false "
           "style='width:100%;box-sizing:border-box'><p><button>Log in</button></form></li></ol>"
           "<p>The device asks only for <code>user:profile</code>: it can read your usage, "
           "but it cannot use Claude on your behalf.</p><p><a href=/>Back</a></p>");
    page_send(o);
}

static void handle_login_post() {
    if (!login_fresh()) {
        login_error(F("This login link has expired. Start a new login."));
        return;
    }
    String in = server.arg("code");
    char code[sizeof app.code], state[PKCE_STR_LEN + 8];
    code_parse_t r = parse_code_state(in.c_str(), app.login.state, code, sizeof code, state, sizeof state);
    memset((void *)in.c_str(), 0, in.length());
    switch (r) {
        case CODE_OK: break;
        case CODE_EMPTY: login_error(F("Nothing was pasted.")); return;
        case CODE_NO_STATE: login_error(F("That is not the code: it should contain a '#'. Copy the whole code.")); return;
        case CODE_STATE_MISMATCH:
            login_error(F("This code belongs to a different login attempt. Use the link from the newest login page."));
            return;
        default: login_error(F("The pasted code is malformed. Copy it again with the copy button.")); return;
    }
    memcpy(app.code, code, sizeof app.code);
    memset(code, 0, sizeof code);
    app.have_code = true;
    redirect_home();
}

static void handle_logout() {
    if (app.tok.valid) app.want_logout = true;
    redirect_home();
}

static void handle_refresh() {
    app.want_refresh = true;
    redirect_home();
}

static void handle_interval() {
    long v = server.arg("min").toInt();
    if (v < POLL_MIN_MIN || v > POLL_MIN_MAX) {
        snprintf_P(app.web_msg, sizeof app.web_msg, PSTR("The interval must be %d to %d minutes."), POLL_MIN_MIN, POLL_MIN_MAX);
    } else {
        app.cfg.poll_min = (uint16_t)v;
        bool saved = store_save_config(&app.cfg);
        if (app.phase == Phase::Run && app.backoff_s == 0 && app.last_attempt_ms)
            app.next_poll_ms = app.last_attempt_ms + (uint64_t)v * 60000;  // applies now
        snprintf_P(app.web_msg, sizeof app.web_msg, PSTR("Poll interval set to %ld min%s."), v,
                 saved ? "" : " (could not save it to flash!)");
        LOG("[web] poll interval %ld min, saved: %s\n", v, saved ? "yes" : "NO");
    }
    redirect_home();
}

static void handle_brightness() {
    String a = server.arg("v");
    long v = a.toInt();
    if (a.length() == 0 || a.length() > 3 || strspn(a.c_str(), "0123456789") != a.length() || v > 255) {
        server.send(400, F("text/plain"), F("v must be 0 to 255"));
        return;
    }
    app.cfg.contrast = (uint8_t)v;  // the loop sends it to the display
    if (server.hasArg("save")) {
        bool saved = store_save_config(&app.cfg);
        LOG("[web] contrast %ld, saved: %s\n", v, saved ? "yes" : "NO");
        if (!saved) {
            server.send(500, F("text/plain"), F("could not save it to flash"));
            return;
        }
    }
    server.send(204);
}

static void handle_stats();

void web_begin() {
    // Runs at the start of every request: remember when the web server was last busy.
    server.addHook([](const String &, const String &, WiFiClient *, ESP8266WebServer::ContentTypeFunction) {
        g_last_request_ms = now_ms();
        return ESP8266WebServer::CLIENT_REQUEST_CAN_CONTINUE;
    });
    server.on("/", HTTP_GET, handle_root);
    server.on("/login", HTTP_GET, handle_login_get);
    server.on("/login", HTTP_POST, handle_login_post);
    server.on("/logout", HTTP_POST, handle_logout);
    server.on("/refresh", HTTP_POST, handle_refresh);
    server.on("/interval", HTTP_POST, handle_interval);
    server.on("/brightness", HTTP_POST, handle_brightness);
    server.on("/stats", HTTP_GET, handle_stats);
    server.onNotFound([]() { server.send(404, F("text/plain"), F("Not found")); });
    server.begin();
}

// One small packet of plain text: readable even when big frames get lost, and
// easy to log from a script (e.g. the 48-hour test without serial wires).
static void handle_stats() {
    char b[200];
    int64_t age = app.last_ok_epoch ? now_epoch() - app.last_ok_epoch : -1;
    snprintf_P(b, sizeof b,
               PSTR("fw=%s up=%lu heap=%u maxblk=%u frag=%u vcc=%u rssi=%d last_ok_age=%ld err=%d http=%d phase=%d\n"),
               FW_VERSION, (unsigned long)(now_ms() / 1000), ESP.getFreeHeap(), ESP.getMaxFreeBlockSize(),
               ESP.getHeapFragmentation(), ESP.getVcc(), WiFi.RSSI(), (long)age, (int)app.last_err,
               app.last_status, (int)app.phase);
    server.send(200, F("text/plain"), b);
}

void web_handle() { server.handleClient(); }

#endif  // BRINGUP
