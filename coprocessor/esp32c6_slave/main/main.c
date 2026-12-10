/*
 * SPDX-FileCopyrightText: 2021-2025 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_err.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

static const char *TAG = "eh_c6_slave";

/*
 * ============================================================================
 * TEMPORARY DIAGNOSTIC - V15 (host connect fails with reason 201 NO_AP_FOUND)
 * ============================================================================
 * The host calls esp_wifi_connect() over the hosted RPC and always sees
 * WIFI_REASON_NO_AP_FOUND even though a scan lists every AP. This block gives
 * the C6's own view of what happened, reported over the existing hosted link:
 * on the first reason-201 disconnect of this boot a one-shot task rescans and
 * stores a short report string in the STA SSID, which the host reads back with
 * esp_wifi_get_config().
 *
 * It is guarded so a normal connect path is unaffected: only reason 201, only
 * once per boot, and the work runs in its own task (never in the event task).
 * This whole block plus the registration line in app_main() can be removed as
 * a unit once V15 is closed.
 * ============================================================================
 */
#define DIAG_REPORT_LEN 32 /* wifi_config_t.sta.ssid is 32 bytes */
#define DIAG_MAX_AP     64 /* bound the heap buffer for scan records */
#define DIAG_TASK_STACK 4096
#define DIAG_TASK_PRIO  5

static bool s_no_ap_diag_done;

static void no_ap_diag_task(void *arg)
{
    wifi_config_t sta_cfg = { 0 };
    wifi_config_t report_cfg = { 0 };
    char target_ssid[sizeof(sta_cfg.sta.ssid) + 1] = { 0 };
    char report[DIAG_REPORT_LEN] = { 0 };
    uint8_t channel = 0;
    wifi_second_chan_t second = WIFI_SECOND_CHAN_NONE;
    uint16_t ap_num = 0;
    bool found = false;
    int best_rssi = 0;
    esp_err_t err;

    (void)arg;

    /* Let the hosted station FSM settle after the failed connect. */
    vTaskDelay(pdMS_TO_TICKS(1000));

    err = esp_wifi_get_config(WIFI_IF_STA, &sta_cfg);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "diag: get_config failed: %s", esp_err_to_name(err));
        goto write_report;
    }
    memcpy(target_ssid, sta_cfg.sta.ssid, sizeof(sta_cfg.sta.ssid));
    ESP_LOGI(TAG, "diag: target ssid \"%s\"", target_ssid);

    if (esp_wifi_get_channel(&channel, &second) != ESP_OK) {
        channel = 0;
    }
    ESP_LOGI(TAG, "diag: current channel %u", (unsigned)channel);

    err = esp_wifi_scan_start(NULL, true);
    for (int retry = 0; retry < 3 && err == ESP_ERR_WIFI_STATE; ++retry) {
        ESP_LOGW(TAG, "diag: scan busy, retry %d", retry + 1);
        vTaskDelay(pdMS_TO_TICKS(500));
        err = esp_wifi_scan_start(NULL, true);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "diag: scan failed: %s", esp_err_to_name(err));
        goto write_report;
    }

    if (esp_wifi_scan_get_ap_num(&ap_num) != ESP_OK) {
        ap_num = 0;
    }
    ESP_LOGI(TAG, "diag: scan found %u APs", (unsigned)ap_num);

    if (ap_num > 0) {
        uint16_t count = ap_num > DIAG_MAX_AP ? DIAG_MAX_AP : ap_num;
        wifi_ap_record_t *records = calloc(count, sizeof(*records));

        if (records != NULL) {
            /*
             * NOTE: esp_wifi_scan_get_ap_records() frees the driver's AP list,
             * so after a reason-201 disconnect a host "wifi lastscan" sees an
             * empty list. There is no API to peek at the list without
             * draining it, and the record data is needed for the report.
             */
            if (esp_wifi_scan_get_ap_records(&count, records) == ESP_OK) {
                size_t target_len = strlen(target_ssid);

                for (uint16_t i = 0; i < count && target_len > 0; ++i) {
                    if (memcmp(records[i].ssid, target_ssid, target_len) == 0 &&
                        records[i].ssid[target_len] == '\0') {
                        if (!found || records[i].rssi > best_rssi) {
                            best_rssi = records[i].rssi;
                        }
                        found = true;
                    }
                }
            }
            free(records);
        }
    }

write_report:
    snprintf(report, sizeof(report), "D:ch=%u,n=%u,f=%u,r=%d",
             (unsigned)channel, (unsigned)ap_num, found ? 1u : 0u, best_rssi);
    strlcpy((char *)report_cfg.sta.ssid, report, sizeof(report_cfg.sta.ssid));
    err = esp_wifi_set_config(WIFI_IF_STA, &report_cfg);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "diag: report \"%s\" stored in STA ssid", report);
    } else {
        ESP_LOGW(TAG, "diag: set_config failed: %s", esp_err_to_name(err));
    }

    vTaskDelete(NULL);
}

static void no_ap_diag_event_handler(void *arg, esp_event_base_t event_base,
                                     int32_t event_id, void *event_data)
{
    const wifi_event_sta_disconnected_t *event;
    (void)arg;

    if (event_base != WIFI_EVENT || event_id != WIFI_EVENT_STA_DISCONNECTED) {
        return;
    }
    event = (const wifi_event_sta_disconnected_t *)event_data;
    if (event == NULL || event->reason != WIFI_REASON_NO_AP_FOUND) {
        return;
    }
    if (s_no_ap_diag_done) {
        return;
    }
    s_no_ap_diag_done = true;

    if (xTaskCreate(no_ap_diag_task, "noap_diag", DIAG_TASK_STACK, NULL,
                    DIAG_TASK_PRIO, NULL) != pdPASS) {
        ESP_LOGW(TAG, "diag: could not create task");
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "ESP-Hosted 3.x C6 coprocessor starting...");

    /* Initialize NVS */
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    /* Create default event loop */
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    /* Temporary V15 diagnostic: see the reason-201 block above. */
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                               &no_ap_diag_event_handler, NULL));

    /* The esp_hosted component runs as a service on the coprocessor. */
}
