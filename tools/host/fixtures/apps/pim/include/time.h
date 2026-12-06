/* Standalone host stand-in for localtime_r (MinGW lacks the POSIX spelling).
 * The firmware keeps the real localtime_r; this header is host-gate only. */
#ifndef PIM_HOST_TIME_H
#define PIM_HOST_TIME_H

#include_next <time.h>

static inline struct tm *pim_host_localtime_r(const time_t *clock, struct tm *out)
{
    struct tm *source = localtime(clock);

    if (source == NULL || out == NULL) {
        return NULL;
    }
    *out = *source;
    return out;
}

#define localtime_r(clock, out) pim_host_localtime_r((clock), (out))

#endif /* PIM_HOST_TIME_H */
