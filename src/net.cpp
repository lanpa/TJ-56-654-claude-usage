#ifndef BRINGUP

#include "net.h"
#include "log.h"

#include <ESP8266WiFi.h>
#include <strings.h>
#include <time.h>

#include "certs.h"
#include "oauth_msgs.h"

#ifdef TLS_INSECURE_DEBUG
#warning "TLS_INSECURE_DEBUG: certificates are NOT validated. Never ship this build."
#endif

static BearSSL::X509List *g_roots = nullptr;

struct HostCtx {
    const char *host;
    BearSSL::Session session;  // TLS session resumption: skips the full handshake next time
    int8_t mfln;               // -1 not probed, 0 unsupported, 1 supported (1 KB buffers)
};
static HostCtx g_hosts[] = {{OAUTH_TOKEN_HOST, {}, -1}, {USAGE_HOST, {}, -1}};

static HostCtx *host_ctx(const char *host) {
    for (auto &h : g_hosts)
        if (strcmp(h.host, host) == 0) return &h;
    return nullptr;
}

static void probe(HostCtx *hc) {
    hc->mfln = BearSSL::WiFiClientSecure::probeMaxFragmentLength(hc->host, 443, 1024) ? 1 : 0;
    delay(300);  // let lwIP free the probe connection's buffers
    LOG("[net] %s max fragment length 1024: %s (free %u)\n", hc->host, hc->mfln ? "supported" : "not supported",
        ESP.getFreeHeap());
}

void net_probe_hosts() {
    for (auto &h : g_hosts)
        if (h.mfln < 0 && WiFi.status() == WL_CONNECTED) probe(&h);
}

void net_init() {
    if (!g_roots) g_roots = new BearSSL::X509List(PINNED_ROOTS_PEM);
    LOG("[net] %u pinned roots loaded\n", (unsigned)g_roots->getCount());
}

// Reads one header line (CRLF stripped), discarding anything beyond cap.
static bool read_line(WiFiClient &c, char *buf, size_t cap, uint32_t deadline) {
    size_t n = 0;
    while ((int32_t)(deadline - millis()) > 0) {
        if (!c.available()) {
            if (!c.connected()) break;
            delay(1);
            continue;
        }
        int ch = c.read();
        if (ch < 0) continue;
        if (ch == '\n') {
            if (n > 0 && buf[n - 1] == '\r') n--;
            buf[n] = '\0';
            return true;
        }
        if (n + 1 < cap) buf[n++] = (char)ch;
    }
    buf[n] = '\0';
    return false;
}

void https_request(BearSSL::WiFiClientSecure &client, const char *host, const char *method,
                   const char *path, const char *bearer, const char *json_body, HttpResponse *r) {
    memset(r, 0, sizeof *r);
    r->err = FETCH_OK;
    if (WiFi.status() != WL_CONNECTED) {
        r->err = FETCH_NO_WIFI;
        return;
    }
    IPAddress ip;
    if (!WiFi.hostByName(host, ip)) {
        r->err = FETCH_DNS;
        return;
    }
    HostCtx *hc = host_ctx(host);
    if (hc && hc->mfln < 0) probe(hc);
    bool small = hc && hc->mfln == 1;
    // Measured on the device (2026-12-17, full-size buffers): a connection takes ~21.6 KB
    // beyond the BearSSL stack, which the WiFiClientSecure constructor already allocated.
    // The receive buffer is one ~16.7 KB block. Keep ~2 KB spare for parsing.
    uint32_t need_block = small ? 4096 : 17000, need_free = small ? 10000 : 23500;
    if (ESP.getMaxFreeBlockSize() < need_block || ESP.getFreeHeap() < need_free) {
        LOG("[net] low memory: free %u, max block %u\n", ESP.getFreeHeap(), ESP.getMaxFreeBlockSize());
        r->err = FETCH_LOW_MEMORY;
        return;
    }
    if (small) client.setBufferSizes(1024, 512);
#ifdef TLS_INSECURE_DEBUG
    client.setInsecure();
#else
    client.setTrustAnchors(g_roots);
    client.setX509Time(time(nullptr));  // certificate validity needs NTP time
#endif
    if (hc) client.setSession(&hc->session);
    client.setTimeout(15000);

    uint32_t t0 = millis(), free0 = ESP.getFreeHeap();
    if (!client.connect(host, 443)) {
        char why[64];
        int e = client.getLastSSLError(why, sizeof why);
        LOG("[net] connect %s failed: ssl %d %s\n", host, e, e ? why : "(tcp)");
        r->err = e ? FETCH_TLS : FETCH_CONNECT;
        return;
    }
    uint32_t t_conn = millis() - t0;
    LOG("[net] TLS up to %s: heap %u -> %u (uses %u), max block %u\n", host, free0, ESP.getFreeHeap(),
        free0 - ESP.getFreeHeap(), ESP.getMaxFreeBlockSize());

    static char req[640];  // largest request ~500 B; holds the bearer token: wiped after sending
    int n = snprintf_P(req, sizeof req,
                       PSTR("%s %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: " HTTP_USER_AGENT
                            "\r\nAccept: application/json\r\nAccept-Encoding: identity\r\nConnection: close\r\n"),
                       method, path, host);
    if (bearer && n > 0 && (size_t)n < sizeof req)
        n += snprintf_P(req + n, sizeof req - n, PSTR("Authorization: Bearer %s\r\nanthropic-beta: " OAUTH_BETA_HEADER "\r\n"), bearer);
    size_t blen = json_body ? strlen(json_body) : 0;
    if (json_body && n > 0 && (size_t)n < sizeof req)
        n += snprintf_P(req + n, sizeof req - n, PSTR("Content-Type: application/json\r\nContent-Length: %u\r\n"), (unsigned)blen);
    if (n > 0 && (size_t)n < sizeof req) n += snprintf_P(req + n, sizeof req - n, PSTR("\r\n"));
    bool fits = n > 0 && (size_t)n < sizeof req;
    bool sent = fits && client.write((const uint8_t *)req, n) == (size_t)n &&
                (blen == 0 || client.write((const uint8_t *)json_body, blen) == blen);
    memset(req, 0, sizeof req);
    if (!sent) {
        r->err = FETCH_CONNECT;
        return;
    }

    char line[160];
    uint32_t deadline = millis() + 15000;
    if (!read_line(client, line, sizeof line, deadline)) {
        r->err = FETCH_TIMEOUT;
        return;
    }
    // "HTTP/1.1 200 OK"
    const char *sp = strchr(line, ' ');
    r->status = (strncmp(line, "HTTP/", 5) == 0 && sp) ? atoi(sp + 1) : 0;
    if (r->status < 100) {
        r->err = FETCH_BAD_RESPONSE;
        return;
    }
    while (read_line(client, line, sizeof line, deadline) && line[0] != '\0') {
        if (strncasecmp(line, "retry-after:", 12) == 0) {
            const char *v = line + 12;
            while (*v == ' ') v++;
            strlcpy(r->retry_after, v, sizeof r->retry_after);  // longer values are not numbers anyway
        }
    }
    LOG("[net] %s %s%s -> %d (connect %lu ms%s)\n", method, host, path, r->status,
                  (unsigned long)t_conn, small ? ", 1K buffers" : "");
}

#endif  // BRINGUP
