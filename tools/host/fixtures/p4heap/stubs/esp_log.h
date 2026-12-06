/* Host-only no-op logging shim for the p4heap gate (test fixture, not firmware). */
#ifndef P4HEAP_GATE_ESP_LOG_H
#define P4HEAP_GATE_ESP_LOG_H
#define ESP_LOGW(tag, fmt, ...) ((void)0)
#define ESP_LOGE(tag, fmt, ...) ((void)0)
#define ESP_LOGI(tag, fmt, ...) ((void)0)
#define ESP_LOGD(tag, fmt, ...) ((void)0)
#endif
