/* Host-only RNG declaration for the REAL calc.c translation unit.
 * The harness supplies a deterministic implementation; no hardware is read. */
#ifndef HOST_SPREADSHEET_ESP_RANDOM_H
#define HOST_SPREADSHEET_ESP_RANDOM_H

#include <stdint.h>

uint32_t esp_random(void);

#endif
