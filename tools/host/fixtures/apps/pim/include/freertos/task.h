/* Standalone host stand-in for the FreeRTOS delay (host gate only). */
#ifndef PIM_HOST_FREERTOS_TASK_H
#define PIM_HOST_FREERTOS_TASK_H

#include "FreeRTOS.h"

/** No-op on the host: only needed for the import yield path in db.c. */
void vTaskDelay(TickType_t ticks);

#endif /* PIM_HOST_FREERTOS_TASK_H */
