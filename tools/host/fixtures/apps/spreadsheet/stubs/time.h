/* Host-only <time.h> shim for the real calc.c translation unit.
 *
 * calc.c uses POSIX localtime_r() for its DATE/TODAY functions. Linux/WSL
 * provides it directly; the native Windows host lane provides localtime_s()
 * instead, so the shim adapts the call without touching production code. */
#ifndef HOST_SPREADSHEET_TIME_H
#define HOST_SPREADSHEET_TIME_H

#include_next <time.h>

#ifdef _WIN32
static inline struct tm *host_localtime_r(const time_t *timer, struct tm *result)
{
    if (localtime_s(result, timer) != 0) {
        return NULL;
    }
    return result;
}
#define localtime_r(timer, result) host_localtime_r((timer), (result))
#endif

#endif
