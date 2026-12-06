/* Host-only esp_timer shim: one controllable microsecond counter, no timer core. */
#ifndef AUDIO_GATE_ESP_TIMER_H
#define AUDIO_GATE_ESP_TIMER_H
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

extern int64_t audio_gate_timer_us;
int64_t esp_timer_get_time(void);

#ifdef __cplusplus
}
#endif

#endif
