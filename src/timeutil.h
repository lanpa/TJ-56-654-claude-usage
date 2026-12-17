// ISO 8601 parsing and local clock time. Pure C, no libc time zone database.
#ifndef TIMEUTIL_H
#define TIMEUTIL_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TAIPEI_UTC_OFFSET_S (8 * 3600)  // CST-8, no daylight saving time

// "YYYY-MM-DDTHH:MM:SS[.frac][Z|+HH:MM|+HHMM|+HH]" -> Unix seconds (UTC).
// No zone designator is read as UTC. Returns false on any malformed input.
bool iso8601_to_epoch(const char *s, int64_t *out);

// Wall-clock hour and minute at a fixed UTC offset (seconds dropped).
void epoch_to_local_hm(int64_t t, int32_t utc_offset_s, int *hour, int *minute);

#ifdef __cplusplus
}
#endif

#endif  // TIMEUTIL_H
