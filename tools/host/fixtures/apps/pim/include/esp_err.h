/* Standalone host stand-in for the ESP-IDF error type (host gate only). */
#ifndef PIM_HOST_ESP_ERR_H
#define PIM_HOST_ESP_ERR_H

typedef int esp_err_t;

#define ESP_OK                 0
#define ESP_FAIL               -1
#define ESP_ERR_NO_MEM         0x101
#define ESP_ERR_INVALID_ARG    0x102
#define ESP_ERR_INVALID_STATE  0x103
#define ESP_ERR_NOT_FOUND      0x105
#define ESP_ERR_INVALID_SIZE   0x107

static inline const char *pim_host_err_name(esp_err_t error)
{
    switch (error) {
    case ESP_OK: return "ESP_OK";
    case ESP_ERR_NO_MEM: return "ESP_ERR_NO_MEM";
    case ESP_ERR_INVALID_ARG: return "ESP_ERR_INVALID_ARG";
    case ESP_ERR_INVALID_STATE: return "ESP_ERR_INVALID_STATE";
    case ESP_ERR_NOT_FOUND: return "ESP_ERR_NOT_FOUND";
    case ESP_ERR_INVALID_SIZE: return "ESP_ERR_INVALID_SIZE";
    default: return "ESP_FAIL";
    }
}

#define esp_err_to_name(e) pim_host_err_name(e)

/** Minimal log sink: these shims never need formatted firmware logging. */
#define ESP_LOGE(tag, fmt, ...) ((void)0)
#define ESP_LOGW(tag, fmt, ...) ((void)0)
#define ESP_LOGI(tag, fmt, ...) ((void)0)

#endif /* PIM_HOST_ESP_ERR_H */
