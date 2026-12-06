/* Standalone host stand-in for esp_timer (host gate only). */
#ifndef PIM_HOST_ESP_TIMER_H
#define PIM_HOST_ESP_TIMER_H

#include <stdint.h>

/** Wall-clock microseconds; only used for record timestamps in db.c. */
int64_t esp_timer_get_time(void);

#endif /* PIM_HOST_ESP_TIMER_H */
