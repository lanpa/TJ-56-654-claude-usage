// Usage response parsing (ArduinoJson filter) and mapping to the screen state.
// No I/O, no Arduino dependency.
#ifndef USAGE_PARSE_H
#define USAGE_PARSE_H

#include <ArduinoJson.h>
#include <stdint.h>

#include "ui_state.h"

struct UsageData {
    bool five_valid;        // false: five_hour or its utilization is null/missing
    double five_util;       // server value, e.g. 62.0 (already rounded by the server)
    bool five_reset_valid;
    int64_t five_reset;     // Unix seconds
    bool week_valid;
    double week_util;
};

enum class UsageParse { Ok, BadJson, NotObject };

// Keeps five_hour.{utilization,resets_at} and seven_day.utilization only;
// the other ~30 top-level keys of the 2.6 KB body are skipped while streaming.
void usage_make_filter(JsonDocument &filter);
UsageParse usage_from_doc(const JsonDocument &doc, UsageData *out);

template <typename TInput>
UsageParse parse_usage(TInput &&input, UsageData *out) {
    JsonDocument filter;
    usage_make_filter(filter);
    JsonDocument doc;
    if (deserializeJson(doc, input, DeserializationOption::Filter(filter))) {
        *out = UsageData{};
        return UsageParse::BadJson;
    }
    return usage_from_doc(doc, out);
}

// floor(), like Claude Code's /usage (Math.floor); clamped to 0..999.
int16_t util_to_pct(double util);

// Fills the USAGE screen; reset time in Taipei time.
void usage_to_ui(const UsageData *u, UiState *s);

#endif  // USAGE_PARSE_H
