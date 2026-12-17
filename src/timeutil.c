#include "timeutil.h"

#include <stddef.h>

// Reads exactly n decimal digits. Stops at the first non-digit (including the
// terminating NUL), so it never reads past the end of the string.
static bool read_digits(const char **p, int n, int *out) {
    int v = 0;
    for (int i = 0; i < n; i++) {
        char c = (*p)[i];
        if (c < '0' || c > '9') return false;
        v = v * 10 + (c - '0');
    }
    *p += n;
    *out = v;
    return true;
}

static bool is_leap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

static int days_in_month(int y, int m) {
    static const int dim[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return (m == 2 && is_leap(y)) ? 29 : dim[m - 1];
}

// Days since 1970-01-01 for a proleptic Gregorian date (H. Hinnant's algorithm).
static int64_t days_from_civil(int y, int m, int d) {
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    int yoe = (int)(y - era * 400);
    int doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

bool iso8601_to_epoch(const char *s, int64_t *out) {
    if (s == NULL) return false;
    const char *p = s;
    int Y, M, D, h, m, sec;
    if (!read_digits(&p, 4, &Y) || *p++ != '-' || !read_digits(&p, 2, &M) ||
        *p++ != '-' || !read_digits(&p, 2, &D))
        return false;
    if (*p != 'T' && *p != 't' && *p != ' ') return false;
    p++;
    if (!read_digits(&p, 2, &h) || *p++ != ':' || !read_digits(&p, 2, &m) ||
        *p++ != ':' || !read_digits(&p, 2, &sec))
        return false;

    if (*p == '.' || *p == ',') {  // fractional seconds: validated, then dropped
        p++;
        if (*p < '0' || *p > '9') return false;
        while (*p >= '0' && *p <= '9') p++;
    }

    int32_t offset = 0;
    if (*p == 'Z' || *p == 'z') {
        p++;
    } else if (*p == '+' || *p == '-') {
        int sign = (*p == '-') ? -1 : 1;
        int oh, om = 0;
        p++;
        if (!read_digits(&p, 2, &oh)) return false;
        if (*p == ':') p++;
        if (*p != '\0' && !read_digits(&p, 2, &om)) return false;
        if (oh > 23 || om > 59) return false;
        offset = sign * (oh * 3600 + om * 60);
    }
    if (*p != '\0') return false;

    if (M < 1 || M > 12 || D < 1 || D > days_in_month(Y, M) || h > 23 || m > 59 || sec > 60)
        return false;

    *out = days_from_civil(Y, M, D) * 86400 + (int64_t)h * 3600 + m * 60 + sec - offset;
    return true;
}

void epoch_to_local_hm(int64_t t, int32_t utc_offset_s, int *hour, int *minute) {
    int64_t local = t + utc_offset_s;
    int64_t sod = ((local % 86400) + 86400) % 86400;  // also correct before 1970
    *hour = (int)(sod / 3600);
    *minute = (int)((sod % 3600) / 60);
}
