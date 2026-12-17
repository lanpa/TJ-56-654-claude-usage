// Hardware bring-up firmware (spec §6 step 3). Build with: pio run -e bringup
// - I2C scan on SDA=GPIO0 / SCL=GPIO2
// - alternates a test pattern (frame + corner markers: checks controller,
//   orientation and column offset) with the real usage screen from ui.c
// - on-device self-tests: PKCE RFC 7636 vector through BearSSL SHA-256,
//   usage JSON parse from flash, ISO 8601 -> Taipei
// - logs reset reason, supply voltage and heap every 10 s, so a log that is
//   attached late still has everything
#ifdef BRINGUP

#include <Arduino.h>
#include <U8g2lib.h>
#include <Wire.h>

#include "board.h"
#include "pkce.h"
#include "timeutil.h"
#include "ui.h"
#include "usage_parse.h"

ADC_MODE(ADC_VCC);  // ESP.getVcc() reads the chip's own supply voltage

#ifdef OLED_SH1106
U8G2_SH1106_128X64_NONAME_F_HW_I2C oled(OLED_ROTATION, U8X8_PIN_NONE, PIN_I2C_SCL, PIN_I2C_SDA);
static const char *kController = "SH1106";
#else
U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(OLED_ROTATION, U8X8_PIN_NONE, PIN_I2C_SCL, PIN_I2C_SDA);
static const char *kController = "SSD1306";
#endif

static uint8_t g_found[8];
static int g_found_n = 0;
static bool g_pkce_ok = false, g_usage_ok = false, g_time_ok = false;
static UiState g_sample;
static uint32_t g_min_vcc = 99999;

static uint8_t g_err3c = 255, g_err3d = 255;  // Wire.endTransmission(): 0 ok, 2 addr NACK, 3 data NACK, 4 bus busy
static int g_sda_idle = -1, g_scl_idle = -1;
static bool g_oled_started = false;

static void i2c_scan() {
    Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
    g_sda_idle = digitalRead(PIN_I2C_SDA);  // both must idle high (pull-ups)
    g_scl_idle = digitalRead(PIN_I2C_SCL);
    g_found_n = 0;
    for (uint8_t a = 1; a < 127; a++) {
        Wire.beginTransmission(a);
        uint8_t e = Wire.endTransmission();
        if (a == 0x3C) g_err3c = e;
        if (a == 0x3D) g_err3d = e;
        if (e == 0 && g_found_n < (int)sizeof g_found) g_found[g_found_n++] = a;
    }
}

static void self_tests() {
    static const uint8_t rnd[32] = {116, 24, 223, 180, 151, 153, 224, 37, 79, 250, 96, 125, 216, 173, 187, 186,
                                    22, 212, 37, 77, 105, 214, 191, 240, 91, 88, 5, 88, 83, 132, 141, 121};
    char v[PKCE_STR_LEN + 1], c[PKCE_STR_LEN + 1];
    pkce_from_random(rnd, v, c);
    g_pkce_ok = strcmp(v, "dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk") == 0 &&
                strcmp(c, "E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM") == 0;

    // Trimmed copy of the live response (extra fields kept so the filter has work to do).
    UsageData u;
    UsageParse r = parse_usage(F(
        "{\"five_hour\":{\"utilization\":62.0,\"utilization_precise\":61.9,"
        "\"resets_at\":\"2026-12-17T07:50:00+00:00\",\"limit_dollars\":null},"
        "\"seven_day\":{\"utilization\":39.0,\"resets_at\":\"2026-12-19T20:00:00+00:00\"},"
        "\"seven_day_opus\":null,\"limits\":[{\"kind\":\"session\",\"percent\":62}],"
        "\"extra_usage\":{\"is_enabled\":false}}"), &u);
    usage_to_ui(&u, &g_sample);
    g_usage_ok = r == UsageParse::Ok && g_sample.five_pct == 62 && g_sample.reset_hour == 15 &&
                 g_sample.reset_min == 50 && g_sample.week_pct == 39;

    int64_t t;
    int h, m;
    g_time_ok = iso8601_to_epoch("2026-12-17T16:10:00+00:00", &t) && t == 1797523800;
    epoch_to_local_hm(t, TAIPEI_UTC_OFFSET_S, &h, &m);
    g_time_ok = g_time_ok && h == 0 && m == 10;
}

static void draw_test_pattern() {
    char line[32];
    oled.clearBuffer();
    oled.drawFrame(0, 0, 128, 64);          // all four edges must be visible
    oled.drawBox(2, 2, 4, 4);               // top-left marker
    oled.drawBox(122, 58, 4, 4);            // bottom-right marker
    oled.setFont(u8g2_font_helvB12_tr);
    oled.drawStr(10, 22, "Hello!");
    oled.setFont(u8g2_font_6x10_tr);
    snprintf(line, sizeof line, "%s @0x%02X", kController, g_found_n ? g_found[0] : 0);
    oled.drawStr(10, 36, line);
    snprintf(line, sizeof line, "Vcc %.2fV", ESP.getVcc() / 1000.0);
    oled.drawStr(10, 48, line);
    snprintf(line, sizeof line, "tests %s", (g_pkce_ok && g_usage_ok && g_time_ok) ? "PASS" : "FAIL");
    oled.drawStr(10, 59, line);
    oled.sendBuffer();
}

static void report() {
    uint32_t vcc = ESP.getVcc();
    if (vcc < g_min_vcc) g_min_vcc = vcc;
    Serial.printf("\n[bringup] fw %s  up %lus  reset: %s\n", FW_VERSION, millis() / 1000,
                  ESP.getResetReason().c_str());
    Serial.printf("  chip %06X  flash id %06X real %u B  core %s  sdk %s\n", ESP.getChipId(),
                  ESP.getFlashChipId(), ESP.getFlashChipRealSize(), ESP.getCoreVersion().c_str(),
                  ESP.getSdkVersion());
    Serial.printf("  sketch %u B, free for OTA %u B\n", ESP.getSketchSize(), ESP.getFreeSketchSpace());
    Serial.printf("  Vcc %u mV (min %u)  heap free %u  max block %u  frag %u%%\n", vcc, g_min_vcc,
                  ESP.getFreeHeap(), ESP.getMaxFreeBlockSize(), ESP.getHeapFragmentation());
    Serial.printf("  I2C devices (%d):", g_found_n);
    for (int i = 0; i < g_found_n; i++) Serial.printf(" 0x%02X", g_found[i]);
    Serial.printf("\n  I2C idle SDA(GPIO0)=%d SCL(GPIO2)=%d  err 0x3C=%u 0x3D=%u  (0 ok, 2 NACK, 4 bus busy)\n",
                  g_sda_idle, g_scl_idle, g_err3c, g_err3d);
    Serial.printf("  controller: %s  rotation: %s\n", kController, OLED_ROTATION == U8G2_R2 ? "180" : "0/other");
    Serial.printf("  self-test PKCE/BearSSL %s, usage parse %s, ISO8601->Taipei %s\n",
                  g_pkce_ok ? "PASS" : "FAIL", g_usage_ok ? "PASS" : "FAIL", g_time_ok ? "PASS" : "FAIL");
}

// Always drive the display (U8g2 ignores a missing panel); re-send the init
// sequence whenever the panel starts answering, e.g. after it gets power.
static void try_start_display() {
    static bool was_found = false;
    bool found = g_found_n > 0;
    if (!g_oled_started || (found && !was_found)) {
        oled.begin();
        g_oled_started = true;
    }
    was_found = found;
}

void setup() {
    Serial.begin(115200);
    delay(300);  // some OLED modules hold themselves in reset briefly after power-up
    i2c_scan();  // GPIO0/2 stay pulled high by the OLED until here
    self_tests();
    try_start_display();
    report();
}

void loop() {
    static uint32_t last_report = 0, last_swap = 0;
    static bool pattern = false;
    if (millis() - last_swap >= 4000 || last_swap == 0) {
        last_swap = millis() | 1;
        pattern = !pattern;
        if (pattern) {
            draw_test_pattern();
        } else {
            draw_screen(oled.getU8g2(), &g_sample);
            oled.sendBuffer();
        }
    }
    if (millis() - last_report >= 10000) {
        last_report = millis();
        i2c_scan();  // re-scan, e.g. after rewiring
        try_start_display();
        report();
    }
    delay(10);
}

#endif  // BRINGUP
