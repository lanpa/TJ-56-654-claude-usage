#include "usage_parse.h"

#include <math.h>
#include <string.h>

#include "timeutil.h"

void usage_make_filter(JsonDocument &filter) {
    filter["five_hour"]["utilization"] = true;
    filter["five_hour"]["resets_at"] = true;
    filter["seven_day"]["utilization"] = true;
}

static bool read_util(JsonVariantConst v, double *out) {
    // is<double>() is also true for integer JSON numbers; strings are rejected.
    if (!v.is<double>()) return false;
    double d = v.as<double>();
    if (!isfinite(d)) return false;
    *out = d;
    return true;
}

UsageParse usage_from_doc(const JsonDocument &doc, UsageData *out) {
    *out = UsageData{};
    if (!doc.is<JsonObjectConst>()) return UsageParse::NotObject;

    JsonVariantConst five = doc["five_hour"];
    if (five.is<JsonObjectConst>() && read_util(five["utilization"], &out->five_util)) {
        out->five_valid = true;
        int64_t t;
        if (iso8601_to_epoch(five["resets_at"].as<const char *>(), &t)) {
            out->five_reset_valid = true;
            out->five_reset = t;
        }
    }
    JsonVariantConst week = doc["seven_day"];
    if (week.is<JsonObjectConst>() && read_util(week["utilization"], &out->week_util))
        out->week_valid = true;
    return UsageParse::Ok;
}

int16_t util_to_pct(double util) {
    if (!(util > 0)) return 0;  // also catches NaN
    if (util >= 999) return 999;
    return (int16_t)floor(util);
}

void usage_to_ui(const UsageData *u, UiState *s) {
    memset(s, 0, sizeof *s);
    s->screen = UI_SCREEN_USAGE;
    s->five_valid = u->five_valid;
    s->five_pct = u->five_valid ? util_to_pct(u->five_util) : 0;
    s->reset_hour = -1;
    s->reset_min = 0;
    if (u->five_valid && u->five_reset_valid) {
        int h, m;
        epoch_to_local_hm(u->five_reset, TAIPEI_UTC_OFFSET_S, &h, &m);
        s->reset_hour = (int8_t)h;
        s->reset_min = (int8_t)m;
    }
    s->week_valid = u->week_valid;
    s->week_pct = u->week_valid ? util_to_pct(u->week_util) : 0;
    s->clock_hour = -1;  // the caller sets the clock
}
