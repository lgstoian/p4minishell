/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
#include <ctype.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "esp_crt_bundle.h"
#include "certs.h"
#include "portal.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "p4heap.h"
#include "esp_hosted.h"
#include "esp_hosted_api_types.h"
#include "esp_hosted_host_fw_ver.h"
#include "esp_http_client.h"
#include "mbedtls/base64.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "lwip/ip4_addr.h"
#include "lwip/ip_addr.h"
#include "lwip/inet.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include "apps/ping/ping_sock.h"
#include "ansi.h"
#include "ansi_palette.h"
#include "nvs_flash.h"
#include "sdkconfig.h"
#include "soc/soc_caps.h"

#include "bluetooth.h"
#include "http_server.h"
#include "strutil.h"
#include "led.h"
#include "netbench.h"
#include "netdiag.h"
#include "networking.h"
#include "wifi_known.h"
#include "p4minishell_config.h"

/* ---- Backward-compatibility aliases ---- */
#define NETWORKING_TAG                      P4_CONFIG_NETWORKING_TAG
#define NETWORKING_WIFI_DETAIL_BYTES        P4_CONFIG_WIFI_DETAIL_BYTES
#define NETWORKING_WIFI_ORIGIN_BYTES        P4_CONFIG_WIFI_ORIGIN_BYTES
#define NETWORKING_WIFI_INIT_TASK_STACK_BYTES P4_CONFIG_WIFI_INIT_TASK_STACK
#define NETWORKING_WIFI_RUNTIME_ENABLED     P4_CONFIG_WIFI_RUNTIME_ENABLED

/* Board/SDK config mirror guard: the SDIO bus pins live in sdkconfig
 * (CONFIG_ESP_HOSTED_HOST_SDIO_*) and are mirrored as BOARD_CFG_HOSTED_SDIO_*
 * for the GPIO table and guards. A port that updates one side without the
 * other gets a silent hosted-RPC timeout, so fail the build instead. */
#include "board_config.h"
#if defined(CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CLK)
_Static_assert((int)BOARD_CFG_HOSTED_SDIO_CLK_GPIO == CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CLK,
               "BOARD_CFG_HOSTED_SDIO_CLK_GPIO must mirror CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CLK");
_Static_assert((int)BOARD_CFG_HOSTED_SDIO_CMD_GPIO == CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CMD,
               "BOARD_CFG_HOSTED_SDIO_CMD_GPIO must mirror CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CMD");
_Static_assert((int)BOARD_CFG_HOSTED_SDIO_D0_GPIO == CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D0,
               "BOARD_CFG_HOSTED_SDIO_D0_GPIO must mirror CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D0");
_Static_assert((int)BOARD_CFG_HOSTED_SDIO_D1_GPIO == CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D1,
               "BOARD_CFG_HOSTED_SDIO_D1_GPIO must mirror CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D1");
_Static_assert((int)BOARD_CFG_HOSTED_SDIO_D2_GPIO == CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D2,
               "BOARD_CFG_HOSTED_SDIO_D2_GPIO must mirror CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D2");
_Static_assert((int)BOARD_CFG_HOSTED_SDIO_D3_GPIO == CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D3,
               "BOARD_CFG_HOSTED_SDIO_D3_GPIO must mirror CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D3");
_Static_assert((int)BOARD_CFG_C6_HOST_RESET_GPIO == CONFIG_ESP_HOSTED_HOST_RESET_GPIO,
               "BOARD_CFG_C6_HOST_RESET_GPIO must mirror CONFIG_ESP_HOSTED_HOST_RESET_GPIO");
_Static_assert(BOARD_CFG_HOSTED_SDIO_SLOT == CONFIG_ESP_HOSTED_HOST_SDIO_SLOT,
               "BOARD_CFG_HOSTED_SDIO_SLOT must mirror CONFIG_ESP_HOSTED_HOST_SDIO_SLOT");
#endif

/* Optional `wifi connect <ssid> <pass> [key=value|flag ...]` tuning. A zeroed
 * struct (with scan_method = -1) is the historical behaviour: no BSSID or
 * channel hint, the default all-channel scan, no fast-connect clear and the
 * driver's default dwell times. */
typedef struct {
    bool bssid_set;
    uint8_t bssid[6];
    uint8_t channel;          /* 0 = no channel hint */
    int scan_method;          /* -1 = keep the default; else wifi_scan_method_t */
    bool clear_fast_connect;
    bool dwell_set;
    uint16_t dwell_min_ms;
    uint16_t dwell_max_ms;
} networking_wifi_connect_options_t;

typedef struct {
    bool use_defaults;
    /* True when the Wi-Fi runtime was already started when this request was
     * queued. The task must then skip networking_wifi_runtime_init(): calling
     * it again re-creates the netif and fails esp_wifi_init() with
     * ESP_ERR_INVALID_STATE, wedging Wi-Fi into the failed state (seen from
     * `chat peer` on hardware). */
    bool runtime_ready;
    char ssid[NETWORKING_WIFI_SSID_BYTES];
    char password[NETWORKING_WIFI_PASSWORD_BYTES];
    networking_wifi_connect_options_t options;
} networking_wifi_connect_request_t;

typedef struct {
    bool start_runtime;
    bool connect_with_defaults;
    bool run_diagnostic;
    char origin[NETWORKING_WIFI_ORIGIN_BYTES];
    char ssid[NETWORKING_WIFI_SSID_BYTES];
    char password[NETWORKING_WIFI_PASSWORD_BYTES];
} networking_wifi_background_request_t;

static networking_host_ops_t s_host_ops;
static networking_wifi_state_t s_wifi_state = NETWORKING_WIFI_STATE_NOT_ATTEMPTED;
static esp_err_t s_wifi_last_error = ESP_OK;
/* True between a successful esp_wifi_init() and its matching deinit, so the
 * failure cleanup can release the driver without spurious NOT_INIT errors. */
static bool s_wifi_driver_inited;
static bool s_wifi_connected;
static bool s_wifi_connect_requested;
/* True while the station should stay connected to the target: set by any
 * connect request and cleared only by a user `wifi disconnect` (or factory
 * reset). The watchdog retries against this, not s_wifi_connect_requested:
 * the DISCONNECTED handler clears the latter, which used to make the watchdog
 * exit immediately and leave the device offline forever (F4). */
static bool s_wifi_autoretry;
static bool s_wifi_boot_autoconnect = true;
static char s_wifi_target_ssid[NETWORKING_WIFI_SSID_BYTES];
static char s_wifi_target_password[NETWORKING_WIFI_PASSWORD_BYTES];
static char s_wifi_last_detail[NETWORKING_WIFI_DETAIL_BYTES];
static bool s_wifi_init_task_in_progress;
static bool s_networking_initialized;
static SemaphoreHandle_t s_wifi_mutex;  /* protects all shared Wi-Fi state */

/* Association uptime tracking: when the station last completed the 4-way
 * handshake (esp_timer_get_time(), 0 = not associated). `wifi status` uses
 * it to report how long the current association has been up. */
static int64_t s_wifi_associated_at_us;

/* Pick the steady LED status for a station that is not connected: a retrying
 * drop (target set) pulses the disconnected colour, while a station that was
 * never given a network to join (no target) settles to the idle colour instead
 * of blinking forever. Caller holds the Wi-Fi lock. */
static led_event_t networking_wifi_idle_led_event_locked(void)
{
    /* Documented contract: a station up with no target settles to steady
     * green; a configured network that drops pulses amber (not red - red is
     * reserved for the watchdog-timeout error). */
    return (s_wifi_target_ssid[0] != '\0') ? LED_EVENT_WIFI_DISCONNECTED
                                           : LED_EVENT_WIFI_IDLE;
}

/* Cached radio telemetry for the associated AP. The ESP-Hosted
 * `esp_wifi_sta_get_ap_info` RPC on this build returns only
 * SSID/BSSID/channel/authmode, so RSSI and the PHY generation flags are taken
 * from the most recent scan record that matches the association (updated by
 * every scan) or, for an explicit status request, a one-shot scan. */
static wifi_ap_record_t s_wifi_ap_cache;
static bool s_wifi_ap_cache_valid;
/* When the cache was last filled by a scan (us since boot, 0 = never). A scan
 * is a blocking RPC over the C6 link; status requests must not repeat it. */
static int64_t s_wifi_ap_cache_scanned_us;

/* ---- Persistent Wi-Fi watchdog ---- */
/* A single persistent task that monitors Wi-Fi connection state and retries
 * with exponential backoff. This is more reliable than spawning per-disconnect
 * tasks because it handles the C6's typical boot behavior: associate then
 * immediately disconnect during 4-way handshake or DHCP. */
#define WIFI_WATCHDOG_STACK_BYTES    8192
#define WIFI_WATCHDOG_DELAY_MS       1000      /* initial delay before first retry */
#define WIFI_WATCHDOG_MAX_DELAY_MS   30000     /* maximum backoff delay */
#define WIFI_WATCHDOG_TOTAL_TIMEOUT_MS 120000  /* stop retrying after this long */

static TaskHandle_t s_wifi_watchdog_task;       /* NULL when not running */
static int64_t s_wifi_watchdog_started_us;      /* when watchdog began */
static int s_wifi_watchdog_retry_count;         /* for exponential backoff */
/* Attempts across watchdog lifetimes. A disconnect respawns the watchdog with
 * a fresh budget; without this a flapping AP retried forever, flooding the
 * console (the shell looked frozen) and pinning the C6 link. */
static int s_wifi_autoretry_attempts;
#define WIFI_AUTORETRY_MAX_ATTEMPTS 6

#if NETWORKING_WIFI_RUNTIME_ENABLED
static esp_netif_t *s_wifi_sta_netif;
static esp_event_handler_instance_t s_wifi_event_any_id;
static esp_event_handler_instance_t s_wifi_got_ip_event;
#endif

static void networking_wifi_runtime_init(void);
static void networking_wifi_connect_task(void *arg);
static void networking_wifi_background_task(void *arg);
static void networking_wifi_watchdog_task(void *arg);
static void networking_wifi_start_watchdog(void);
static esp_err_t networking_wifi_connect_with_credentials(const char *ssid, const char *password);
static esp_err_t networking_wifi_connect_with_credentials_ex(const char *ssid, const char *password,
                                                             const networking_wifi_connect_options_t *options);

/* Create a Wi-Fi bring-up task, retrying briefly when internal RAM is
 * transiently held by the async boot-script task. That task's 16 KB stack is
 * freed by the idle task only once AUTOEXEC.BAT finishes, which can overlap
 * this call on the boot path; a single failed xTaskCreate used to drop Wi-Fi
 * for the whole boot (and the C6 SDIO bring-up with it). */
static bool networking_start_task_retry(TaskFunction_t fn, const char *name, void *arg)
{
    for (int attempt = 0; attempt < 20; attempt++) {
        if (xTaskCreate(fn, name, NETWORKING_WIFI_INIT_TASK_STACK_BYTES, arg,
                        tskIDLE_PRIORITY + 1, NULL) == pdPASS) {
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    return false;
}

/* Wi-Fi mutex helpers — forward declarations for use in event handler */
static void wifi_lock(void);
static void wifi_unlock(void);
static bool wifi_try_claim_init_task(void);
static void wifi_release_init_task(void);

static void networking_appendf(const char *format, ...)
{
    if (s_host_ops.transcript_append_ansi == NULL) {
        return;
    }

    char buffer[512];
    va_list args;
    va_start(args, format);
    ansi_vformat(buffer, sizeof(buffer), format, args);
    va_end(args);
    s_host_ops.transcript_append_ansi(buffer);
}

static void networking_schedulef_ansi(const char *format, ...)
{
    if (s_host_ops.transcript_append_ansi == NULL) {
        return;
    }

    char buffer[512];
    va_list args;
    va_start(args, format);
    /* Use ansi_vformat to convert @ tokens to real ANSI escape sequences */
    ansi_vformat(buffer, sizeof(buffer), format, args);
    va_end(args);

    s_host_ops.transcript_append_ansi(buffer);
}

static void networking_record_errorf(esp_err_t error, const char *format, ...)
{
    char buffer[256];
    va_list args;

    if (s_host_ops.record_error == NULL) {
        return;
    }

    va_start(args, format);
    vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    s_host_ops.record_error(NETWORKING_TAG, error, buffer);
}

static void networking_record_warningf(const char *format, ...)
{
    char buffer[256];
    va_list args;

    if (s_host_ops.record_warning == NULL) {
        return;
    }

    va_start(args, format);
    vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    s_host_ops.record_warning(NETWORKING_TAG, buffer);
}

static void networking_record_infof(const char *format, ...)
{
    char buffer[256];
    va_list args;

    if (s_host_ops.record_info == NULL) {
        return;
    }

    va_start(args, format);
    vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    s_host_ops.record_info(NETWORKING_TAG, buffer);
}

static void networking_notify_headerf(uint32_t timeout_ms, const char *format, ...)
{
    char buffer[160];
    va_list args;

    if (s_host_ops.notify_header == NULL) {
        return;
    }

    va_start(args, format);
    vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    s_host_ops.notify_header(buffer, timeout_ms);
}

static bool networking_wifi_defaults_available(void)
{
    return CONFIG_P4MINISHELL_WIFI_DEFAULT_SSID[0] != '\0';
}

static void networking_wifi_set_detail(const char *format, ...)
{
    va_list args;

    va_start(args, format);
    vsnprintf(s_wifi_last_detail, sizeof(s_wifi_last_detail), format, args);
    va_end(args);
}

static const char *networking_wifi_state_string_internal(void)
{
    switch (s_wifi_state) {
    case NETWORKING_WIFI_STATE_STARTING:
        return "starting";
    case NETWORKING_WIFI_STATE_STARTED:
        return "started";
    case NETWORKING_WIFI_STATE_FAILED:
        return "failed";
    case NETWORKING_WIFI_STATE_SKIPPED_DISABLED:
        return "disabled";
    case NETWORKING_WIFI_STATE_SKIPPED_UNSUPPORTED:
        return "unsupported";
    case NETWORKING_WIFI_STATE_NOT_ATTEMPTED:
    default:
        return "not_attempted";
    }
}

static void networking_wifi_append_step(const char *step)
{
    networking_schedulef_ansi("@C[wifi]@R %s\n", step);
    networking_record_infof("%s", step);
    networking_notify_headerf(3500, "%s", step);
}

static void networking_wifi_append_error(const char *step, esp_err_t error)
{
    s_wifi_state = NETWORKING_WIFI_STATE_FAILED;
    s_wifi_last_error = error;
    networking_schedulef_ansi("@C[wifi]@R @r%s failed@R: @r%s@R (0x%x)\n", step, esp_err_to_name(error), (unsigned int)error);
    networking_record_errorf(error, "%s failed", step);
    networking_notify_headerf(5000, "WiFi error: %s", step);
}

static void networking_wifi_cleanup_runtime_artifacts(void)
{
#if NETWORKING_WIFI_RUNTIME_ENABLED
    if (s_wifi_event_any_id != NULL) {
        (void)esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, s_wifi_event_any_id);
        s_wifi_event_any_id = NULL;
    }

    if (s_wifi_got_ip_event != NULL) {
        (void)esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, s_wifi_got_ip_event);
        s_wifi_got_ip_event = NULL;
    }

    if (s_wifi_sta_netif != NULL) {
        esp_netif_destroy_default_wifi(s_wifi_sta_netif);
        s_wifi_sta_netif = NULL;
    }

    /* Release the Wi-Fi driver itself. Without this a runtime-init failure
     * leaves esp_wifi initialized, so every later retry fails at
     * esp_wifi_init() and the only recovery is a reboot. */
    if (s_wifi_driver_inited) {
        (void)esp_wifi_stop();
        (void)esp_wifi_deinit();
        s_wifi_driver_inited = false;
    }
#endif

    s_wifi_connected = false;
    s_wifi_connect_requested = false;
    s_wifi_associated_at_us = 0;
    s_wifi_target_ssid[0] = '\0';
    s_wifi_target_password[0] = '\0';
}

/* ---- Deferred known-network autosave ----
 * The GOT_IP handler runs on the Wi-Fi event-loop task. Recording the network
 * is a load-modify-save of the SD known-network file, and SD I/O there can
 * stall event delivery (the same failure class as F17's NVS write on the lwIP
 * thread). The handler only copies the credentials into a one-slot mailbox
 * and starts a short-lived worker with a PSRAM-backed stack; the worker drains
 * the mailbox and exits. */
#define WIFI_KNOWN_RECORD_STACK_BYTES 8192

static bool s_known_record_running;
static bool s_known_record_pending;
static char s_known_record_ssid[NETWORKING_WIFI_SSID_BYTES];
static char s_known_record_password[NETWORKING_WIFI_PASSWORD_BYTES];

static void networking_wifi_known_record_task(void *arg)
{
    (void)arg;
    for (;;) {
        char ssid[NETWORKING_WIFI_SSID_BYTES];
        char password[NETWORKING_WIFI_PASSWORD_BYTES];

        wifi_lock();
        if (!s_known_record_pending) {
            s_known_record_running = false;
            wifi_unlock();
            break;
        }
        snprintf(ssid, sizeof(ssid), "%s", s_known_record_ssid);
        snprintf(password, sizeof(password), "%s", s_known_record_password);
        s_known_record_ssid[0] = '\0';
        s_known_record_password[0] = '\0';
        s_known_record_pending = false;
        wifi_unlock();

        networking_wifi_known_record_connect(ssid, password);
    }
    vTaskDeleteWithCaps(NULL);
}

/** Hand the connected network to the autosave worker without blocking the
 *  event-loop task on SD I/O. */
static void networking_wifi_known_record_queue(const char *ssid, const char *password)
{
    bool start = false;

    wifi_lock();
    snprintf(s_known_record_ssid, sizeof(s_known_record_ssid), "%s", ssid);
    snprintf(s_known_record_password, sizeof(s_known_record_password), "%s",
             password != NULL ? password : "");
    s_known_record_pending = true;
    if (!s_known_record_running) {
        s_known_record_running = true;
        start = true;
    }
    wifi_unlock();

    if (!start) {
        return;
    }
    if (xTaskCreateWithCaps(networking_wifi_known_record_task, "wifi_known",
                            WIFI_KNOWN_RECORD_STACK_BYTES, NULL,
                            tskIDLE_PRIORITY + 1, NULL,
                            MALLOC_CAP_SPIRAM) != pdPASS) {
        wifi_lock();
        s_known_record_running = false;
        s_known_record_pending = false;
        wifi_unlock();
        networking_record_warningf("Known-network autosave skipped: worker task could not start");
    }
}

static void networking_wifi_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data)
{
    (void)arg;
    led_event_t led_event = LED_EVENT_NONE;

    /* Handle deferred portal stop: the HTTP handler task sets the flag; we
     * execute the actual teardown on the event-loop task so netif/wifi
     * operations are serialised with other Wi-Fi state changes. A pending
     * post-stop join (portal form submission) starts here, after teardown. */
    if (portal_should_stop()) {
        portal_stop();
    }
    portal_connect_pending_after_stop();

    if (event_base == WIFI_EVENT) {
        switch (event_id) {
        case WIFI_EVENT_STA_START:
            networking_wifi_append_step("event: station started");
            break;

        case WIFI_EVENT_STA_CONNECTED:
            wifi_lock();
            if (event_data != NULL) {
                const wifi_event_sta_connected_t *event = (const wifi_event_sta_connected_t *)event_data;
                size_t copy_len = event->ssid_len;

                if (copy_len >= sizeof(s_wifi_target_ssid)) {
                    copy_len = sizeof(s_wifi_target_ssid) - 1;
                }

                memcpy(s_wifi_target_ssid, event->ssid, copy_len);
                s_wifi_target_ssid[copy_len] = '\0';
                s_wifi_associated_at_us = esp_timer_get_time();
                networking_schedulef_ansi("@C[wifi]@R event: @Gassociated@R with @W%s@R on channel @Z%u@R\n",
                                     s_wifi_target_ssid,
                                     (unsigned int)event->channel);
            }
            wifi_unlock();
            /* Associated but not yet assigned an IP; keep the status LED on
             * the connecting colour until DHCP completes. */
            led_notify(LED_EVENT_WIFI_CONNECTING);
            break;

        case WIFI_EVENT_STA_DISCONNECTED: {
            /* The reason code is the only clue for a failed association
             * (15 = 4-way handshake timeout, 201 = AP not found, 204/205 =
             * connect/timeout, 8 = deauth from the AP, ...). */
            const wifi_event_sta_disconnected_t *disc =
                (const wifi_event_sta_disconnected_t *)event_data;

            wifi_lock();
            s_wifi_connected = false;
            s_wifi_connect_requested = false;
            s_wifi_associated_at_us = 0;
            led_event = networking_wifi_idle_led_event_locked();
            wifi_unlock();
            networking_schedulef_ansi("@C[wifi]@R event: @ydisconnected@R (reason @Z%d@R)\n",
                                      disc != NULL ? (int)disc->reason : -1);
            networking_notify_headerf(4000, "WiFi disconnected");
            led_notify(led_event);
            /* The HTTP file server needs a reachable link; tear it down. */
            networking_httpd_maybe_stop();
            /* Start the persistent watchdog to attempt reconnection */
            networking_wifi_start_watchdog();
            break;
        }

        default:
            break;
        }
    }

    if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP && event_data != NULL) {
        const ip_event_got_ip_t *event = (const ip_event_got_ip_t *)event_data;
        char ssid_copy[NETWORKING_WIFI_SSID_BYTES];
        char pass_copy[NETWORKING_WIFI_PASSWORD_BYTES];

        wifi_lock();
        s_wifi_connected = true;
        s_wifi_connect_requested = false;
        /* A successful association is proof the stack is up: clear any
         * transient connect error (ESP_ERR_WIFI_CONN from a busy retry) so
         * `wifi status` cannot keep saying "state: failed" after recovery. */
        s_wifi_state = NETWORKING_WIFI_STATE_STARTED;
        s_wifi_last_error = ESP_OK;
        s_wifi_last_detail[0] = '\0';
        snprintf(ssid_copy, sizeof(ssid_copy), "%s", s_wifi_target_ssid);
        snprintf(pass_copy, sizeof(pass_copy), "%s", s_wifi_target_password);
        wifi_unlock();
        networking_schedulef_ansi(SH_PROMPT "[wifi]" SH_RST " event: got IP " SH_VAL IPSTR SH_RST "\n", IP2STR(&event->ip_info.ip));
        networking_notify_headerf(4000, "WiFi connected: " IPSTR, IP2STR(&event->ip_info.ip));
        led_notify(LED_EVENT_WIFI_CONNECTED);

        /* The HTTP file server rides the station link: auto-start it here. */
        networking_httpd_maybe_autostart();

        /* Remember this network on the SD known-list when autosave is on and
         * the card is present. The SD write runs on the autosave worker, never
         * on this event-loop task. */
        if (ssid_copy[0] != '\0' && P4_CONFIG_WIFI_KNOWN_AUTOSAVE) {
            networking_wifi_known_record_queue(ssid_copy, pass_copy);
        }
    }
}

static esp_err_t networking_wifi_register_event_handlers(void)
{
#if NETWORKING_WIFI_RUNTIME_ENABLED
    esp_err_t error;

    error = esp_event_handler_instance_register(WIFI_EVENT,
                                                ESP_EVENT_ANY_ID,
                                                networking_wifi_event_handler,
                                                NULL,
                                                &s_wifi_event_any_id);
    if (error != ESP_OK) {
        return error;
    }

    error = esp_event_handler_instance_register(IP_EVENT,
                                                IP_EVENT_STA_GOT_IP,
                                                networking_wifi_event_handler,
                                                NULL,
                                                &s_wifi_got_ip_event);
    if (error != ESP_OK) {
        (void)esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, s_wifi_event_any_id);
        s_wifi_event_any_id = NULL;
        return error;
    }

    return ESP_OK;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

/* @param report_failure  Log the read failure loudly. False for the first
 *  attempt, which the caller retries after a transport reset; the retry reports
 *  the terminal failure so a recovered first-RPC timeout stays quiet. */
static esp_err_t networking_wifi_validate_hosted_version(bool report_failure)
{
    esp_hosted_coprocessor_fwver_t version = { 0 };
    esp_err_t error;

    error = esp_hosted_get_coprocessor_fwversion(&version);
    if (error != ESP_OK) {
        if (report_failure) {
            networking_wifi_set_detail("ESP-Hosted connected but the shell could not read the ESP32-C6 firmware version. Wi-Fi stays off because the hosted link is not trustworthy for remote Wi-Fi init. Rebuild or externally refresh coprocessor/esp32c6_slave and retry.");
            networking_schedulef_ansi(SH_PROMPT "[wifi]" SH_RST " " SH_ERR "failed to read C6 hosted firmware version:" SH_RST " " SH_ERR "%s" SH_RST " (0x%x)\n",
                                 esp_err_to_name(error),
                                 (unsigned int)error);
            networking_schedulef_ansi(SH_PROMPT "[wifi]" SH_RST " " SH_WARN "Recovery:" SH_RST " flash a matching " SH_VAL "%u.x" SH_RST " ESP32-C6 image from " SH_PATH "coprocessor/esp32c6_slave" SH_RST " or use c6ota default with " SH_PATH "esp32c6_hosted_slave.bin" SH_RST "\n",
                                 P4_CONFIG_HOSTED_COMPAT_MAJOR);
            networking_record_warningf("Failed to read hosted firmware version: %s", esp_err_to_name(error));
        }
        return error;
    }

    /* Definitive co-processor firmware check: log the exact version fields the
     * C6 reported so the running firmware can be identified (vs the corrupted
     * reads c6ota sometimes sees). */
    networking_schedulef_ansi(SH_PROMPT "[wifi]" SH_RST " C6 hosted firmware version: " SH_VAL "%u.%u.%u" SH_RST "\n",
                         (unsigned int)version.major1,
                         (unsigned int)version.minor1,
                         (unsigned int)version.patch1);

    /* Major-only gate: esp_hosted 3.x froze its public compat version macros
     * at the 2.12.6 baseline, so ESP_HOSTED_VERSION_MAJOR_1/MINOR_1 no longer
     * track the real host version. Minor/patch float within a major (RPC-V2
     * is wire-stable there); only the C6-reported major must match
     * P4_CONFIG_HOSTED_COMPAT_MAJOR. */
    if (version.major1 != P4_CONFIG_HOSTED_COMPAT_MAJOR) {
#if P4_CONFIG_HOSTED_SKIP_VERSION_GATE
        networking_schedulef_ansi(SH_PROMPT "[wifi]" SH_RST " " SH_WARN "hosted version mismatch (gate skipped):" SH_RST " host " SH_VAL "%u.x" SH_RST ", C6 " SH_VAL "%u.%u.%u" SH_RST "\n",
                             P4_CONFIG_HOSTED_COMPAT_MAJOR,
                             version.major1,
                             version.minor1,
                             version.patch1);
        networking_record_warningf("Hosted version mismatch (gate skipped): host %u.x vs C6 %u.%u.%u",
                                   P4_CONFIG_HOSTED_COMPAT_MAJOR,
                                   version.major1,
                                   version.minor1,
                                   version.patch1);
#else
        networking_wifi_set_detail("ESP-Hosted host %u.x requires ESP32-C6 firmware %u.x, but the co-processor reports %u.%u.%u. Flash the matching hosted slave build before retrying Wi-Fi.",
                                   P4_CONFIG_HOSTED_COMPAT_MAJOR,
                                   P4_CONFIG_HOSTED_COMPAT_MAJOR,
                                   version.major1,
                                   version.minor1,
                                   version.patch1);
        networking_schedulef_ansi(SH_PROMPT "[wifi]" SH_RST " " SH_ERR "hosted version mismatch:" SH_RST " host " SH_VAL "%u.x" SH_RST ", C6 " SH_VAL "%u.%u.%u" SH_RST "\n",
                             P4_CONFIG_HOSTED_COMPAT_MAJOR,
                             version.major1,
                             version.minor1,
                             version.patch1);
        networking_schedulef_ansi(SH_PROMPT "[wifi]" SH_RST " " SH_WARN "Recovery:" SH_RST " flash a matching " SH_VAL "%u.x" SH_RST " ESP32-C6 image from " SH_PATH "coprocessor/esp32c6_slave" SH_RST " or use c6ota default with " SH_PATH "esp32c6_hosted_slave.bin" SH_RST "\n",
                             P4_CONFIG_HOSTED_COMPAT_MAJOR);
        networking_record_warningf("Hosted version mismatch: host %u.x vs C6 %u.%u.%u",
                                   P4_CONFIG_HOSTED_COMPAT_MAJOR,
                                   version.major1,
                                   version.minor1,
                                   version.patch1);
        return ESP_ERR_INVALID_STATE;
#endif
    }

    networking_record_infof("Hosted firmware compatible: host %u.x, C6 %u.%u.%u",
                            P4_CONFIG_HOSTED_COMPAT_MAJOR,
                            version.major1,
                            version.minor1,
                            version.patch1);
    return ESP_OK;
}

/* Strict `xx:xx:xx:xx:xx:xx` BSSID parser (used by `wifi connect bssid=`). */
static int networking_hex_nibble(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static bool networking_wifi_parse_bssid(const char *text, uint8_t out[6])
{
    int index;

    if (text == NULL || strlen(text) != 17) {
        return false;
    }
    for (index = 0; index < 6; index++) {
        const char *pair = text + index * 3;
        int hi = networking_hex_nibble(pair[0]);
        int lo = networking_hex_nibble(pair[1]);

        if (index < 5 && pair[2] != ':') {
            return false;
        }
        if (hi < 0 || lo < 0) {
            return false;
        }
        out[index] = (uint8_t)((hi << 4) | lo);
    }
    return true;
}

/* Strict `min:max` millisecond parser for `wifi connect ... dwell=`
 * (0..1500 ms, max >= min and max > 0 - the driver caps a channel dwell at
 * 1500 ms). */
static bool networking_wifi_parse_dwell(const char *text, uint16_t *min_ms, uint16_t *max_ms)
{
    char *end = NULL;
    long min_value;
    long max_value;

    if (text == NULL || min_ms == NULL || max_ms == NULL) {
        return false;
    }
    min_value = strtol(text, &end, 10);
    if (end == text || *end != ':') {
        return false;
    }
    text = end + 1;
    max_value = strtol(text, &end, 10);
    if (end == text || *end != '\0') {
        return false;
    }
    if (min_value < 0 || max_value < 0 || min_value > 1500 || max_value > 1500 ||
        max_value < min_value || max_value == 0) {
        return false;
    }
    *min_ms = (uint16_t)min_value;
    *max_ms = (uint16_t)max_value;
    return true;
}

static esp_err_t networking_wifi_connect_with_credentials_ex(const char *ssid, const char *password,
                                                             const networking_wifi_connect_options_t *options)
{
    esp_err_t error;
    wifi_config_t config = { 0 };

    wifi_lock();
    if (s_wifi_state != NETWORKING_WIFI_STATE_STARTED) {
        wifi_unlock();
        networking_appendf("wifi: stack is not ready (%s)\n", networking_wifi_state_string_internal());
        return ESP_ERR_INVALID_STATE;
    }
    wifi_unlock();

    snprintf((char *)config.sta.ssid, sizeof(config.sta.ssid), "%s", ssid);
    snprintf((char *)config.sta.password, sizeof(config.sta.password), "%s", password);
    /* The default fast-scan connect path may rely on a stale AP list and
     * answer NO_AP_FOUND (reason 201) for an AP a fresh scan sees. Ask for a
     * full scan and prefer the strongest match. `wifi connect ... fast` can
     * deliberately override this for diagnosis. */
    config.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    config.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    if (options != NULL) {
        if (options->bssid_set) {
            config.sta.bssid_set = true;
            memcpy(config.sta.bssid, options->bssid, sizeof(config.sta.bssid));
        }
        if (options->channel != 0) {
            config.sta.channel = options->channel;
        }
        if (options->scan_method >= 0) {
            config.sta.scan_method = (wifi_scan_method_t)options->scan_method;
        }
    }

    networking_wifi_append_step("esp_wifi_set_config(WIFI_IF_STA)");
    error = esp_wifi_set_config(WIFI_IF_STA, &config);
    if (error != ESP_OK) {
        networking_wifi_append_error("esp_wifi_set_config(WIFI_IF_STA)", error);
        return error;
    }
    {
        /* Read the config back from the radio: if the RPC silently dropped it,
         * the connect below searches for an empty SSID and reports
         * NO_AP_FOUND (201) for every AP. */
        wifi_config_t check;

        memset(&check, 0, sizeof(check));
        if (esp_wifi_get_config(WIFI_IF_STA, &check) == ESP_OK) {
            networking_schedulef_ansi("@C[wifi]@R set_config readback: ssid=@W%.32s@R len=@Z%u@R "
                                       "chan=@Z%d@R bssid_set=@Z%d@R auth=@Z%d@R scan=@Z%d@R sort=@Z%d@R\n",
                                       (const char *)check.sta.ssid,
                                       (unsigned)strnlen((const char *)check.sta.ssid, sizeof(check.sta.ssid)),
                                       (int)check.sta.channel, (int)check.sta.bssid_set,
                                       (int)check.sta.threshold.authmode,
                                       (int)check.sta.scan_method, (int)check.sta.sort_method);
        } else {
            networking_schedulef_ansi("@C[wifi]@R set_config readback unavailable\n");
        }
    }

    {
        /* Only tear down a LIVE association. disconnect() while an attempt is
         * already running aborts it (reason 8 ASSOC_LEAVE); the retry
         * watchdog then aborts every following attempt, so a slow or failing
         * association never reaches its real failure reason (seen on hardware
         * with a wrong password). get_ap_info is authoritative - the host's
         * s_wifi_connected flag is only set after DHCP. */
        wifi_ap_record_t associated;

        memset(&associated, 0, sizeof(associated));
        if (esp_wifi_sta_get_ap_info(&associated) == ESP_OK) {
            error = esp_wifi_disconnect();
            if (error != ESP_OK && error != ESP_ERR_WIFI_NOT_CONNECT) {
                networking_wifi_append_error("esp_wifi_disconnect()", error);
                return error;
            }
            /* esp_wifi_disconnect() is asynchronous: connecting while the
             * station is still tearing the old state down can report
             * NO_AP_FOUND. One short, bounded settle is cheaper than a second
             * state machine. */
            vTaskDelay(pdMS_TO_TICKS(200));
        }
    }

    /* Optional connect tuning, applied after the settle so the driver is idle:
     * a custom scan dwell time (active min/max) and an explicit fast-connect
     * cache clear. Both are diagnostic aids for V15; a failure is reported but
     * does not abort the connect attempt. */
    if (options != NULL && options->dwell_set) {
        wifi_scan_default_params_t scan_params;

        memset(&scan_params, 0, sizeof(scan_params));
        error = esp_wifi_get_scan_parameters(&scan_params);
        if (error == ESP_OK) {
            scan_params.scan_time.active.min = options->dwell_min_ms;
            scan_params.scan_time.active.max = options->dwell_max_ms;
            error = esp_wifi_set_scan_parameters(&scan_params);
        }
        if (error == ESP_OK) {
            networking_schedulef_ansi("@C[wifi]@R scan dwell set: active min=@Z%u@R max=@Z%u@R ms\n",
                                       (unsigned)options->dwell_min_ms,
                                       (unsigned)options->dwell_max_ms);
        } else {
            networking_schedulef_ansi("@C[wifi]@R @rscan dwell unavailable@R: @r%s@R (0x%x)\n",
                                       esp_err_to_name(error), (unsigned int)error);
        }
    }
    if (options != NULL && options->clear_fast_connect) {
        error = esp_wifi_clear_fast_connect();
        if (error == ESP_OK) {
            networking_schedulef_ansi("@C[wifi]@R fast-connect cache cleared\n");
        } else {
            networking_schedulef_ansi("@C[wifi]@R @rclear fast connect unavailable@R: @r%s@R (0x%x)\n",
                                       esp_err_to_name(error), (unsigned int)error);
        }
    }

    /* Already associated with this SSID: esp_wifi_connect() would fail with
     * ESP_ERR_WIFI_CONN, and treating that as a fatal init error left the
     * board reporting "state: failed" while "connected: yes" (the `wifi diag`
     * and watchdog paths both re-entered here). */
    wifi_lock();
    {
        bool already = s_wifi_connected &&
                       strncmp(s_wifi_target_ssid, ssid,
                               sizeof(s_wifi_target_ssid)) == 0;
        wifi_unlock();
        if (already) {
            networking_schedulef_ansi("@C[wifi]@R already connected to @W%s@R\n", ssid);
            return ESP_OK;
        }
    }

    wifi_lock();
    snprintf(s_wifi_target_ssid, sizeof(s_wifi_target_ssid), "%s", ssid);
    snprintf(s_wifi_target_password, sizeof(s_wifi_target_password), "%s", password);
    s_wifi_connect_requested = true;
    s_wifi_autoretry = true;
    s_wifi_connected = false;
    networking_schedulef_ansi("@C[wifi]@R @Gconnect requested@R for @W%s@R\n", s_wifi_target_ssid);
    wifi_unlock();

    led_notify(LED_EVENT_WIFI_CONNECTING);

    networking_wifi_append_step("esp_wifi_connect()");
    error = esp_wifi_connect();
    if (error != ESP_OK) {
        if (error == ESP_ERR_WIFI_CONN) {
            /* A connect/associate is already in flight (the watchdog or a
             * rapid retry). The stack is healthy; wait for the event instead
             * of poisoning the init state. */
            networking_schedulef_ansi("@C[wifi]@R esp_wifi_connect() busy (%s); waiting for the event\n",
                                      esp_err_to_name(error));
        } else {
            networking_wifi_append_error("esp_wifi_connect()", error);
        }
        return error;
    }

    return ESP_OK;
}

static esp_err_t networking_wifi_connect_with_credentials(const char *ssid, const char *password)
{
    return networking_wifi_connect_with_credentials_ex(ssid, password, NULL);
}

esp_err_t networking_wifi_shutdown(void)
{
#if NETWORKING_WIFI_RUNTIME_ENABLED
    esp_err_t error;

    if (s_wifi_state != NETWORKING_WIFI_STATE_STARTED) {
        return ESP_OK;
    }

    error = esp_wifi_stop();
    if (error != ESP_OK && error != ESP_ERR_WIFI_NOT_INIT) {
        return error;
    }

    error = esp_wifi_deinit();
    if (error != ESP_OK && error != ESP_ERR_WIFI_NOT_INIT) {
        return error;
    }
    s_wifi_driver_inited = false;

    networking_wifi_cleanup_runtime_artifacts();
    s_wifi_state = NETWORKING_WIFI_STATE_NOT_ATTEMPTED;
    s_wifi_last_error = ESP_OK;
    s_wifi_last_detail[0] = '\0';
    return ESP_OK;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

static bool networking_wifi_begin_connect_request(const char *ssid, const char *password, bool use_defaults,
                                                  const networking_wifi_connect_options_t *options)
{
#if NETWORKING_WIFI_RUNTIME_ENABLED
    networking_wifi_connect_request_t *request;

    if (!wifi_try_claim_init_task()) {
        networking_appendf("wifi: initialization is already in progress\n");
        return false;
    }

    request = (networking_wifi_connect_request_t *)calloc(1, sizeof(*request));
    if (request == NULL) {
        networking_record_errorf(ESP_ERR_NO_MEM, "Failed to allocate Wi-Fi connect request");
        wifi_release_init_task();
        return false;
    }

    request->use_defaults = use_defaults;
    /* -1 keeps the historical all-channel default when no options are given;
     * calloc alone would mean WIFI_FAST_SCAN (0). */
    request->options.scan_method = -1;
    if (options != NULL) {
        request->options = *options;
    }
    if (ssid != NULL) {
        snprintf(request->ssid, sizeof(request->ssid), "%s", ssid);
    }
    if (password != NULL) {
        snprintf(request->password, sizeof(request->password), "%s", password);
    }

    wifi_lock();
    /* The runtime may already be up (e.g. `chat peer` or the captive portal
     * connecting after boot): never re-init it. Read the state BEFORE any
     * transition, because runtime_init()'s own "already started" guard is
     * defeated once the state is STARTING. */
    request->runtime_ready = (s_wifi_state == NETWORKING_WIFI_STATE_STARTED);
    if (!request->runtime_ready) {
        s_wifi_state = NETWORKING_WIFI_STATE_STARTING;
    }
    s_wifi_last_error = ESP_OK;
    s_wifi_connected = false;
    s_wifi_connect_requested = false;
    wifi_unlock();

    if (!networking_start_task_retry(networking_wifi_connect_task, "wifi_connect", request)) {
        bool runtime_ready = request->runtime_ready;

        free(request);
        wifi_lock();
        if (!runtime_ready) {
            s_wifi_state = NETWORKING_WIFI_STATE_NOT_ATTEMPTED;
        }
        wifi_unlock();
        wifi_release_init_task();
        networking_record_errorf(ESP_FAIL, "Failed to start Wi-Fi connect task");
        return false;
    }

    return true;
#else
    (void)ssid;
    (void)password;
    (void)use_defaults;
    (void)options;
    return false;
#endif
}

bool networking_wifi_connect_to(const char *ssid, const char *password)
{
    if (ssid == NULL || ssid[0] == '\0') {
        return false;
    }
    /* A user-requested connect (command, portal, profile switch) clears the
     * auto-retry budget: the watchdog gives up on a flapping AP, but an
     * explicit request must always be tried. */
    wifi_lock();
    s_wifi_autoretry_attempts = 0;
    wifi_unlock();
    return networking_wifi_begin_connect_request(ssid, password, false, NULL);
}

static bool networking_wifi_begin_background_request(const networking_wifi_background_request_t *template_request)
{
#if NETWORKING_WIFI_RUNTIME_ENABLED
    networking_wifi_background_request_t *request;

    if (template_request == NULL) {
        return false;
    }

    if (!wifi_try_claim_init_task()) {
        networking_appendf("wifi: initialization is already in progress\n");
        return false;
    }

    request = (networking_wifi_background_request_t *)calloc(1, sizeof(*request));
    if (request == NULL) {
        networking_record_errorf(ESP_ERR_NO_MEM, "Failed to allocate Wi-Fi background request");
        wifi_release_init_task();
        return false;
    }

    *request = *template_request;
    if (request->start_runtime) {
        wifi_lock();
        s_wifi_state = NETWORKING_WIFI_STATE_STARTING;
        s_wifi_last_error = ESP_OK;
        s_wifi_connected = false;
        s_wifi_connect_requested = false;
        wifi_unlock();
    }

    if (!networking_start_task_retry(networking_wifi_background_task, "wifi_bg", request)) {
        free(request);
        if (template_request->start_runtime) {
            wifi_lock();
            s_wifi_state = NETWORKING_WIFI_STATE_NOT_ATTEMPTED;
            wifi_unlock();
        }
        wifi_release_init_task();
        networking_record_errorf(ESP_FAIL, "Failed to start Wi-Fi background task");
        return false;
    }

    return true;
#else
    (void)template_request;
    return false;
#endif
}

static void networking_wifi_connect_task(void *arg)
{
#if NETWORKING_WIFI_RUNTIME_ENABLED
    networking_wifi_connect_request_t *request = (networking_wifi_connect_request_t *)arg;

    if (!request->runtime_ready) {
        networking_wifi_runtime_init();
    }
    if (s_wifi_state == NETWORKING_WIFI_STATE_STARTED) {
        if (request->use_defaults) {
            if (networking_wifi_defaults_available()) {
                (void)networking_wifi_connect_with_credentials_ex(CONFIG_P4MINISHELL_WIFI_DEFAULT_SSID,
                                                                  CONFIG_P4MINISHELL_WIFI_DEFAULT_PASSWORD,
                                                                  &request->options);
            } else {
                /* No sdkconfig profile: fall back to the preferred SD
                 * known-list entry so a plain `wifi connect` reconnects after
                 * a manual disconnect (and on a board with no default
                 * credentials at all). */
                networking_wifi_known_entry_t known;
                if (networking_wifi_known_preferred(&known)) {
                    networking_schedulef_ansi("@C[wifi]@R no sdkconfig default; using known-list @W%s@R\n",
                                              known.ssid);
                    (void)networking_wifi_connect_with_credentials_ex(known.ssid, known.password,
                                                                      &request->options);
                } else {
                    s_wifi_state = NETWORKING_WIFI_STATE_FAILED;
                    s_wifi_last_error = ESP_ERR_INVALID_STATE;
                    networking_appendf("wifi: no sdkconfig default and no known network; use `wifi connect <ssid> <pass>`\n");
                }
            }
        } else {
            (void)networking_wifi_connect_with_credentials_ex(request->ssid, request->password,
                                                              &request->options);
        }
    }

    wifi_release_init_task();
    free(request);
#else
    (void)arg;
#endif
    vTaskDelete(NULL);
}

/* ---- Associated-AP radio telemetry cache -------------------------------
 * The ESP-Hosted `esp_wifi_sta_get_ap_info` RPC on this build returns only
 * SSID/BSSID/channel/authmode, so RSSI and the PHY generation flags are
 * unavailable from it. Every scan record DOES carry them, so the scan paths
 * cache the record matching the association; the status/diag path can ask for
 * a one-shot refresh when the cache is cold. */

static bool networking_wifi_ap_has_phy(const wifi_ap_record_t *ap)
{
    return ap->phy_11ax || ap->phy_11ac || ap->phy_11n || ap->phy_11a ||
           ap->phy_11g || ap->phy_11b || ap->phy_lr;
}

/** True when the cached record describes the AP @p assoc is associated to. */
static bool networking_wifi_ap_cache_matches(const wifi_ap_record_t *assoc)
{
    char target[NETWORKING_WIFI_SSID_BYTES];

    if (!s_wifi_ap_cache_valid || assoc == NULL) {
        return false;
    }
    /* The BSSID is the unambiguous match; fall back to the target SSID. */
    if (memcmp(assoc->bssid, s_wifi_ap_cache.bssid, sizeof(assoc->bssid)) == 0) {
        return true;
    }
    wifi_lock();
    snprintf(target, sizeof(target), "%s", s_wifi_target_ssid);
    wifi_unlock();
    return target[0] != '\0' &&
           strcmp((const char *)s_wifi_ap_cache.ssid, target) == 0;
}

/** Cache the scan record for the currently associated AP, if present. */
static bool networking_wifi_ap_cache_from_scan(const wifi_ap_record_t *records,
                                               uint16_t count)
{
    wifi_ap_record_t assoc;
    char target[NETWORKING_WIFI_SSID_BYTES];
    bool have_assoc;
    int index;
    int match = -1;

    if (records == NULL || count == 0) {
        return false;
    }
    memset(&assoc, 0, sizeof(assoc));
    have_assoc = (esp_wifi_sta_get_ap_info(&assoc) == ESP_OK);
    wifi_lock();
    snprintf(target, sizeof(target), "%s", s_wifi_target_ssid);
    wifi_unlock();

    for (index = 0; index < count; index++) {
        if (have_assoc && memcmp(records[index].bssid, assoc.bssid, sizeof(assoc.bssid)) == 0) {
            match = index;
            break;
        }
    }
    if (match < 0 && target[0] != '\0') {
        for (index = 0; index < count; index++) {
            if (strcmp((const char *)records[index].ssid, target) == 0) {
                match = index;
                break;
            }
        }
    }
    if (match < 0) {
        return false;
    }
    s_wifi_ap_cache = records[match];
    s_wifi_ap_cache_valid = true;
    return true;
}

/** One-shot scan to (re)fill the associated-AP telemetry cache. */
static esp_err_t networking_wifi_ap_cache_refresh(void)
{
    wifi_ap_record_t *records;
    uint16_t requested = P4_CONFIG_WIFI_SCAN_LIMIT;
    uint16_t record_count;
    esp_err_t error;

    if (requested < 1) {
        requested = 1;
    }
    records = calloc(requested, sizeof(*records));
    if (records == NULL) {
        return ESP_ERR_NO_MEM;
    }
    record_count = requested;
    error = esp_wifi_scan_start(NULL, true);
    if (error == ESP_OK) {
        error = esp_wifi_scan_get_ap_records(&record_count, records);
    }
    if (error == ESP_OK) {
        (void)networking_wifi_ap_cache_from_scan(records, record_count);
    }
    free(records);
    return error;
}

static esp_err_t networking_wifi_run_diagnostic(const char *origin)
{
#if NETWORKING_WIFI_RUNTIME_ENABLED
    esp_err_t error;
    wifi_ap_record_t ap_info;
    wifi_ap_record_t records[16];
    uint16_t record_count = (uint16_t)(sizeof(records) / sizeof(records[0]));
    uint16_t index;
    esp_netif_ip_info_t ip_info = { 0 };
    const char *label = (origin != NULL && origin[0] != '\0') ? origin : "runtime";

    char connected_str[24];
    char requested_str[24];
    /* Pre-colour the yes/no values with real SGR escapes (via ansi_format) so
     * they render correctly when passed as %s arguments — @-specifiers in a %s
     * argument are not converted by ansi_vformat. Real escapes pass through
     * safely and are stripped for the LVGL transcript by ansi_strip_to_plain. */
    ansi_format(connected_str, sizeof(connected_str), s_wifi_connected ? "@Gyes@R" : "@Kno@R");
    ansi_format(requested_str, sizeof(requested_str), s_wifi_connect_requested ? "@Gyes@R" : "@Kno@R");
    networking_schedulef_ansi("@C[wifi.diag]@R @Corigin@R=@W%s@R @Cstate@R=@W%s@R @Cconnected@R=%s @Crequested@R=%s\n",
                         label,
                         networking_wifi_state_string_internal(),
                         connected_str,
                         requested_str);

    if (s_wifi_state != NETWORKING_WIFI_STATE_STARTED) {
        networking_schedulef_ansi("@C[wifi.diag]@R @Corigin@R=@W%s@R @yruntime not started@R\n", label);
        return ESP_ERR_INVALID_STATE;
    }

    error = esp_wifi_sta_get_ap_info(&ap_info);
    if (error == ESP_OK) {
        /* The hosted RPC omits RSSI; use the cached scan record when it
         * matches the association (the scan below refreshes it). */
        int display_rssi = ap_info.rssi;

        if (display_rssi == 0 && networking_wifi_ap_cache_matches(&ap_info)) {
            display_rssi = s_wifi_ap_cache.rssi;
        }
        networking_schedulef_ansi("@C[wifi.diag]@R @Cconnected_ssid@R=@W%s@R @Crssi@R=@Z%d@R @Cchannel@R=@Z%u@R\n",
                             ap_info.ssid[0] != '\0' ? (const char *)ap_info.ssid : "<hidden>",
                             display_rssi,
                             (unsigned int)ap_info.primary);
    } else if (error == ESP_ERR_WIFI_NOT_CONNECT) {
        networking_schedulef_ansi("@C[wifi.diag]@R @Corigin@R=@W%s@R @Knot connected to an AP@R\n", label);
    } else {
        networking_schedulef_ansi("@C[wifi.diag]@R @rap info failed@R: @r%s@R (0x%x)\n",
                             esp_err_to_name(error),
                             (unsigned int)error);
    }

    if (s_wifi_sta_netif != NULL && esp_netif_get_ip_info(s_wifi_sta_netif, &ip_info) == ESP_OK && ip_info.ip.addr != 0) {
        networking_schedulef_ansi("@C[wifi.diag]@R @Cip@R=@W" IPSTR "@R\n", IP2STR(&ip_info.ip));
    } else {
        networking_schedulef_ansi("@C[wifi.diag]@R @Corigin@R=@W%s@R @Kip=not-assigned@R\n", label);
    }

    if (s_wifi_connect_requested && !s_wifi_connected) {
        networking_schedulef_ansi("@C[wifi.diag]@R @Corigin@R=@W%s@R @yscan skipped while station connect is in progress@R\n", label);
        return ESP_OK;
    }

    networking_schedulef_ansi("@C[wifi.diag]@R @Corigin@R=@W%s@R @Nscanning for nearby networks...@R\n", label);
    error = esp_wifi_scan_start(NULL, true);
    if (error != ESP_OK) {
        networking_schedulef_ansi("@C[wifi.diag]@R @rscan failed@R: @r%s@R (0x%x)\n", esp_err_to_name(error), (unsigned int)error);
        networking_record_warningf("diagnostic scan failed from %s", label);
        return error;
    }

    error = esp_wifi_scan_get_ap_records(&record_count, records);
    if (error != ESP_OK) {
        networking_schedulef_ansi("@C[wifi.diag]@R @rreading scan results failed@R: @r%s@R (0x%x)\n",
                             esp_err_to_name(error),
                             (unsigned int)error);
        networking_record_warningf("diagnostic scan result read failed from %s", label);
        return error;
    }
    (void)networking_wifi_ap_cache_from_scan(records, record_count);

    networking_schedulef_ansi("@C[wifi.diag]@R @Corigin@R=@W%s@R @Cnetworks@R=@Z%u@R\n", label, (unsigned int)record_count);
    if (record_count == 0) {
        networking_schedulef_ansi("@C[wifi.diag]@R @Corigin@R=@W%s@R @Kno networks found@R\n", label);
        return ESP_OK;
    }

    for (index = 0; index < record_count; index++) {
        networking_schedulef_ansi("@C[wifi.diag][%u]@R @Wssid@R=@W%s@R @Crssi@R=@Z%d@R @Cchannel@R=@Z%u@R @Cauth@R=@Z%u@R\n",
                             (unsigned int)index,
                             records[index].ssid[0] != '\0' ? (const char *)records[index].ssid : "<hidden>",
                             records[index].rssi,
                             (unsigned int)records[index].primary,
                             (unsigned int)records[index].authmode);
    }

    networking_record_infof("diagnostic scan completed from %s with %u APs", label, (unsigned int)record_count);
    return ESP_OK;
#else
    (void)origin;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

/**
 * Boot-time auto-connect to a previously-used (known) network.
 *
 * Called from the background task once the STA runtime is up and only when the
 * boot autoconnect policy (WIFI_AUTOCONNECT=ON) is in force. Loads the
 * known-network list from the SD card (safe, empty on any failure), scans for
 * visible networks, and connects to the best one (preferred / highest priority
 * / strongest RSSI). The chosen network becomes the watchdog target, so the
 * existing exponential-backoff machinery retries it.
 *
 * @return true when a connect to a visible known network was initiated, false
 *         when the list is empty / SD is unavailable / no known network is
 *         visible (caller falls back to the single-credential path).
 */
static bool networking_wifi_auto_connect_known(void)
{
#if NETWORKING_WIFI_RUNTIME_ENABLED
    esp_err_t error;
    wifi_ap_record_t *records = NULL;
    uint16_t requested = P4_CONFIG_WIFI_SCAN_LIMIT;
    uint16_t record_count;
    int best_index;

    if (!s_wifi_boot_autoconnect) {
        return false;
    }

    /* Load the known list (safe; any failure means "no known networks"). */
    if (networking_wifi_known_load() != ESP_OK) {
        return false;
    }
    if (networking_wifi_known_count() == 0) {
        return false;
    }

    records = (wifi_ap_record_t *)calloc(requested, sizeof(wifi_ap_record_t));
    if (records == NULL) {
        networking_record_warningf("Auto-connect scan allocation failed");
        return false;
    }
    record_count = requested;

    error = esp_wifi_scan_start(NULL, true);
    if (error != ESP_OK) {
        networking_record_warningf("Auto-connect scan failed: %s", esp_err_to_name(error));
        free(records);
        return false;
    }
    error = esp_wifi_scan_get_ap_records(&record_count, records);
    if (error != ESP_OK) {
        networking_record_warningf("Auto-connect scan result read failed: %s", esp_err_to_name(error));
        free(records);
        return false;
    }
    (void)networking_wifi_ap_cache_from_scan(records, record_count);

    best_index = networking_wifi_known_pick_visible(records, record_count);
    free(records);
    if (best_index < 0) {
        networking_schedulef_ansi("@C[wifi]@R @Yauto-connect:@R no known network in range\n");
        return false;
    }

    {
        networking_wifi_known_entry_t entry;
        esp_err_t connect_error;

        if (!networking_wifi_known_get(best_index, &entry)) {
            return false;
        }
        networking_schedulef_ansi("@C[wifi]@R @Yauto-connect:@R connecting to known network @W%s@R\n",
                                  entry.ssid);
        connect_error = networking_wifi_connect_with_credentials(entry.ssid, entry.password);
        if (connect_error != ESP_OK) {
            networking_record_warningf("Auto-connect to known network %s failed: %s",
                                       entry.ssid, esp_err_to_name(connect_error));
        }
    }
    return true;
#else
    return false;
#endif
}

static void networking_wifi_background_task(void *arg)
{
#if NETWORKING_WIFI_RUNTIME_ENABLED
    networking_wifi_background_request_t *request = (networking_wifi_background_request_t *)arg;

    if (request->start_runtime) {
        networking_wifi_runtime_init();
    }

    if (s_wifi_state == NETWORKING_WIFI_STATE_STARTED) {
        /* Boot auto-connect to a known network takes precedence when enabled;
         * fall back to the classic single-credential path otherwise. */
        bool connected_known = false;

        /* Only auto-connect when there is no live association. A background
         * request that does not ask to connect (for example `wifi diag`) must
         * never tear down a working link by re-running the boot auto-connect
         * scan/connect. */
        if (s_wifi_boot_autoconnect && !s_wifi_connect_requested && !s_wifi_connected) {
            connected_known = networking_wifi_auto_connect_known();
        }

        if (!connected_known) {
            if (request->connect_with_defaults) {
                if (networking_wifi_defaults_available()) {
                    esp_err_t connect_error = networking_wifi_connect_with_credentials(CONFIG_P4MINISHELL_WIFI_DEFAULT_SSID,
                                                                                       CONFIG_P4MINISHELL_WIFI_DEFAULT_PASSWORD);
                    if (connect_error != ESP_OK) {
                        networking_schedulef_ansi(SH_PROMPT "[wifi]" SH_RST " " SH_ERR "%s default connect failed:" SH_RST " " SH_ERR "%s" SH_RST " (0x%x)\n",
                                             request->origin,
                                             esp_err_to_name(connect_error),
                                             (unsigned int)connect_error);
                        networking_record_warningf("%s default connect failed", request->origin);
                    }
                } else {
                    networking_schedulef_ansi(SH_PROMPT "[wifi]" SH_RST " " SH_WARN "%s: sdkconfig default credentials are not configured" SH_RST "\n", request->origin);
                    networking_record_warningf("%s requested default connect without configured credentials", request->origin);
                }
            } else if (request->ssid[0] != '\0') {
                esp_err_t connect_error = networking_wifi_connect_with_credentials(request->ssid, request->password);
                if (connect_error != ESP_OK) {
                    networking_schedulef_ansi(SH_PROMPT "[wifi]" SH_RST " " SH_ERR "%s connect failed for " SH_VAL "%s" SH_RST ":" SH_RST " " SH_ERR "%s" SH_RST " (0x%x)\n",
                                         request->origin,
                                         request->ssid,
                                         esp_err_to_name(connect_error),
                                         (unsigned int)connect_error);
                    networking_record_warningf("%s connect failed for %s", request->origin, request->ssid);
                }
            } else if (!request->connect_with_defaults) {
                /* Wi-Fi started but there is nothing to join (no known network,
                 * no default profile, no explicit request): settle the status
                 * LED to idle instead of leaving it pulsing "connecting"
                 * forever. */
                wifi_lock();
                if (!s_wifi_connected && s_wifi_target_ssid[0] == '\0') {
                    led_notify(LED_EVENT_WIFI_IDLE);
                }
                wifi_unlock();
            }
        }

        if (request->run_diagnostic) {
            esp_err_t diagnostic_error = networking_wifi_run_diagnostic(request->origin);
            if (diagnostic_error != ESP_OK && diagnostic_error != ESP_ERR_INVALID_STATE) {
                networking_schedulef_ansi(SH_PROMPT "[wifi]" SH_RST " %s diagnostic finished with " SH_ERR "%s" SH_RST " (0x%x)\n",
                                     request->origin,
                                     esp_err_to_name(diagnostic_error),
                                     (unsigned int)diagnostic_error);
            }
        }
    } else {
        networking_schedulef_ansi(SH_PROMPT "[wifi]" SH_RST " " SH_ERR "%s could not start the Wi-Fi runtime cleanly" SH_RST "\n",
                             request->origin[0] != '\0' ? request->origin : "runtime");
        networking_record_warningf("%s failed to start Wi-Fi runtime",
                                   request->origin[0] != '\0' ? request->origin : "runtime");
    }

    wifi_release_init_task();
    free(request);
#else
    (void)arg;
#endif
    vTaskDelete(NULL);
}

static void networking_wifi_request_boot_restore(void)
{
#if NETWORKING_WIFI_RUNTIME_ENABLED
    networking_wifi_background_request_t request = {
        .start_runtime = true,
        .connect_with_defaults = networking_wifi_defaults_available(),
#if CONFIG_P4MINISHELL_WIFI_BOOT_DIAGNOSTIC
        .run_diagnostic = true,
#else
        .run_diagnostic = false,
#endif
    };

    snprintf(request.origin, sizeof(request.origin), "%s", "boot");
    if (!networking_wifi_begin_background_request(&request)) {
        networking_appendf("wifi: boot-time Wi-Fi startup request could not be queued\n");
    }
#endif
}

/** Queue a background Wi-Fi restore under @p origin (shared by the OTA and
 *  wake paths so both keep one request shape). */
static void networking_wifi_request_restore(const networking_wifi_restore_state_t *restore_state,
                                            const char *origin)
{
#if NETWORKING_WIFI_RUNTIME_ENABLED
    networking_wifi_background_request_t request = {
        .start_runtime = true,
        .connect_with_defaults = false,
        .run_diagnostic = true,
    };

    snprintf(request.origin, sizeof(request.origin), "%s", origin);
    if (restore_state != NULL && restore_state->should_restore_runtime) {
        if (restore_state->should_restore_connection && restore_state->ssid[0] != '\0') {
            snprintf(request.ssid, sizeof(request.ssid), "%s", restore_state->ssid);
            snprintf(request.password, sizeof(request.password), "%s", restore_state->password);
        } else if (networking_wifi_defaults_available()) {
            request.connect_with_defaults = true;
        }
    } else if (networking_wifi_defaults_available()) {
        request.connect_with_defaults = true;
    }

    if (!networking_wifi_begin_background_request(&request)) {
        networking_schedulef_ansi(SH_PROMPT "[wifi]" SH_RST " " SH_ERR "%s: failed to queue Wi-Fi restore" SH_RST "\n", request.origin);
    }
#else
    (void)restore_state;
    (void)origin;
#endif
}

void networking_wifi_request_post_ota_restore(const networking_wifi_restore_state_t *restore_state)
{
    networking_wifi_request_restore(restore_state, "c6ota-restore");
}

void networking_wifi_request_wake_restore(const networking_wifi_restore_state_t *restore_state)
{
    networking_wifi_request_restore(restore_state, "wake-restore");
}

void networking_wifi_capture_restore_state(networking_wifi_restore_state_t *restore_state)
{
    if (restore_state == NULL) {
        return;
    }

    memset(restore_state, 0, sizeof(*restore_state));
    if (s_wifi_state != NETWORKING_WIFI_STATE_STARTED) {
        return;
    }

    restore_state->should_restore_runtime = true;
    if (s_wifi_target_ssid[0] == '\0') {
        return;
    }

    restore_state->should_restore_connection = s_wifi_connected || s_wifi_connect_requested;
    snprintf(restore_state->ssid, sizeof(restore_state->ssid), "%s", s_wifi_target_ssid);
    snprintf(restore_state->password, sizeof(restore_state->password), "%s", s_wifi_target_password);
}

esp_err_t networking_wifi_restore_after_ota_failure(const networking_wifi_restore_state_t *restore_state)
{
#if NETWORKING_WIFI_RUNTIME_ENABLED
    esp_err_t error;

    if (restore_state == NULL || !restore_state->should_restore_runtime) {
        return ESP_OK;
    }

    networking_schedulef_ansi(SH_OTA "[c6ota]" SH_RST " restoring Wi-Fi after OTA failure\n");
    networking_wifi_runtime_init();
    if (s_wifi_state != NETWORKING_WIFI_STATE_STARTED) {
        return s_wifi_last_error != ESP_OK ? s_wifi_last_error : ESP_FAIL;
    }

    if (!restore_state->should_restore_connection || restore_state->ssid[0] == '\0') {
        return ESP_OK;
    }

    error = networking_wifi_connect_with_credentials(restore_state->ssid, restore_state->password);
    if (error != ESP_OK) {
        return error;
    }

    return ESP_OK;
#else
    (void)restore_state;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t networking_wifi_wait_for_ota(void)
{
#if NETWORKING_WIFI_RUNTIME_ENABLED
    TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(30000);
    TickType_t next_log = xTaskGetTickCount();

    if (s_wifi_state == NETWORKING_WIFI_STATE_STARTING) {
        networking_schedulef_ansi(SH_OTA "[c6ota]" SH_RST " waiting for Wi-Fi startup already in progress\n");
    }

    if (s_wifi_state != NETWORKING_WIFI_STATE_STARTED) {
        if (!networking_wifi_defaults_available()) {
            networking_schedulef_ansi(SH_OTA "[c6ota]" SH_RST " OTA requires Wi-Fi. Run wifi connect first or configure sdkconfig defaults.\n");
            return ESP_ERR_INVALID_STATE;
        }

        networking_schedulef_ansi(SH_OTA "[c6ota]" SH_RST " starting Wi-Fi with sdkconfig default credentials for OTA\n");
        networking_wifi_runtime_init();
        if (s_wifi_state != NETWORKING_WIFI_STATE_STARTED) {
            return s_wifi_last_error != ESP_OK ? s_wifi_last_error : ESP_ERR_INVALID_STATE;
        }
    }

    if (!s_wifi_connected && !s_wifi_connect_requested) {
        if (!networking_wifi_defaults_available()) {
            networking_schedulef_ansi(SH_OTA "[c6ota]" SH_RST " OTA requires an active network link. Run wifi connect <ssid> <pass> first.\n");
            return ESP_ERR_INVALID_STATE;
        }

        networking_schedulef_ansi(SH_PROMPT "[wifi]" SH_RST " ota: connecting to default SSID " SH_VAL "%s" SH_RST "\n", CONFIG_P4MINISHELL_WIFI_DEFAULT_SSID);
        if (networking_wifi_connect_with_credentials(CONFIG_P4MINISHELL_WIFI_DEFAULT_SSID,
                                                     CONFIG_P4MINISHELL_WIFI_DEFAULT_PASSWORD) != ESP_OK) {
            return s_wifi_last_error != ESP_OK ? s_wifi_last_error : ESP_FAIL;
        }
    }

    while (!s_wifi_connected) {
        TickType_t now = xTaskGetTickCount();

        if ((int32_t)(now - deadline) >= 0) {
            networking_schedulef_ansi(SH_OTA "[c6ota]" SH_RST " Wi-Fi connection timeout before OTA download\n");
            return ESP_ERR_TIMEOUT;
        }

        if ((int32_t)(now - next_log) >= 0) {
            networking_schedulef_ansi(SH_OTA "[c6ota]" SH_RST " waiting for Wi-Fi IP before OTA download\n");
            next_log = now + pdMS_TO_TICKS(5000);
        }

        vTaskDelay(pdMS_TO_TICKS(200));
    }

    return ESP_OK;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

/**
 * Map a `wifi_auth_mode_t` to the short DOS-style label used by the scan
 * table and the status report.
 */
static const char *networking_wifi_auth_label(wifi_auth_mode_t authmode)
{
    switch (authmode) {
    case WIFI_AUTH_OPEN:
        return "OPEN";
    case WIFI_AUTH_WEP:
        return "WEP";
    case WIFI_AUTH_WPA_PSK:
        return "WPA";
    case WIFI_AUTH_WPA2_PSK:
        return "WPA2";
    case WIFI_AUTH_WPA_WPA2_PSK:
        return "WPA/WPA2";
    case WIFI_AUTH_WPA2_ENTERPRISE:
        return "WPA2-EAP";
    case WIFI_AUTH_WPA3_PSK:
        return "WPA3";
    case WIFI_AUTH_WPA2_WPA3_PSK:
        return "WPA2/WPA3";
    case WIFI_AUTH_WAPI_PSK:
        return "WAPI";
    default:
        return "?";
    }
}

/**
 * Build a human-readable PHY descriptor for an AP record, e.g. "802.11n".
 * The AP record exposes the negotiated PHY generation flags but not a live
 * bitrate, so the mode plus the current STA bandwidth is the closest honest
 * "PHY rate" the hosted stack reports.
 */
static void networking_wifi_format_phy(const wifi_ap_record_t *ap,
                                       const char *bandwidth,
                                       char *out, size_t out_size)
{
    if (ap == NULL || out == NULL || out_size == 0) {
        return;
    }

    const char *bw = (bandwidth != NULL && bandwidth[0] != '\0') ? bandwidth : "";

    if (ap->phy_11ax) {
        snprintf(out, out_size, "802.11ax %s", bw);
    } else if (ap->phy_11ac) {
        snprintf(out, out_size, "802.11ac %s", bw);
    } else if (ap->phy_11n) {
        snprintf(out, out_size, "802.11n %s", bw);
    } else if (ap->phy_11g) {
        snprintf(out, out_size, "802.11g");
    } else if (ap->phy_11b) {
        snprintf(out, out_size, "802.11b");
    } else if (ap->phy_lr) {
        snprintf(out, out_size, "802.11 LR");
    } else {
        snprintf(out, out_size, "unknown");
    }
}

/**
 * Format a 6-byte BSSID as "xx:xx:xx:xx:xx:xx".
 */
static void networking_wifi_format_bssid(const uint8_t bssid[6], char *out, size_t out_size)
{
    snprintf(out, out_size, "%02x:%02x:%02x:%02x:%02x:%02x",
             bssid[0], bssid[1], bssid[2], bssid[3], bssid[4], bssid[5]);
}

/**
 * `wifi scan [/b] [max]` — sorted by RSSI, column-aligned, optionally bare.
 *
 * The AP table is heap-allocated (a busy channel can return far more records
 * than the worker task stack should hold) and sorted strongest-signal first.
 * `bare` selects the machine-readable form (bare SSID lines, no colour), so
 * `wifi scan /b > ap.txt` produces a clean list for a batch file to consume.
 */
int networking_wifi_scan_records(wifi_ap_record_t *records, int max)
{
#if NETWORKING_WIFI_RUNTIME_ENABLED
    esp_err_t error;
    uint16_t requested;
    uint16_t record_count;
    uint16_t index;
    uint16_t inner;

    if (records == NULL || max < 1) {
        return 0;
    }
    if (s_wifi_state != NETWORKING_WIFI_STATE_STARTED) {
        return 0;
    }
    requested = (uint16_t)max;
    memset(records, 0, sizeof(*records) * (size_t)max);
    record_count = requested;

    error = esp_wifi_scan_start(NULL, true);
    if (error != ESP_OK) {
        return 0;
    }
    error = esp_wifi_scan_get_ap_records(&record_count, records);
    if (error != ESP_OK) {
        return 0;
    }
    if (record_count > requested) {
        record_count = requested;
    }
    (void)networking_wifi_ap_cache_from_scan(records, record_count);

    /* Selection sort by RSSI, strongest first. The record set is bounded by
     * the driver's own caps, so the O(n^2) loop is cheap in practice. */
    for (index = 0; index < record_count; index++) {
        for (inner = index + 1; inner < record_count; inner++) {
            if (records[inner].rssi > records[index].rssi) {
                wifi_ap_record_t swap = records[index];
                records[index] = records[inner];
                records[inner] = swap;
            }
        }
    }
    return (int)record_count;
#else
    (void)records;
    (void)max;
    return 0;
#endif
}

void networking_wifi_scan(bool bare)
{
#if NETWORKING_WIFI_RUNTIME_ENABLED
    wifi_ap_record_t *records = NULL;
    uint16_t requested = P4_CONFIG_WIFI_SCAN_LIMIT;
    uint16_t record_count;
    uint16_t limit;
    uint16_t index;

    if (requested < 1) {
        requested = 1;
    }

    if (s_wifi_state != NETWORKING_WIFI_STATE_STARTED) {
        networking_appendf(SH_WARN "wifi.scan:" SH_RST " the Wi-Fi runtime is not started (@K%s@R)\n",
                           networking_wifi_state_string_internal());
        networking_record_warningf("Scan rejected because Wi-Fi is not started");
        return;
    }

    records = (wifi_ap_record_t *)calloc(requested, sizeof(wifi_ap_record_t));
    if (records == NULL) {
        networking_record_errorf(ESP_ERR_NO_MEM, "WiFi scan failed to allocate the AP table");
        return;
    }
    record_count = (uint16_t)networking_wifi_scan_records(records, requested);

    if (record_count == 0) {
        networking_appendf(SH_MUTE "wifi.scan:" SH_RST " no access points found\n");
        networking_record_infof("Scan completed with no visible APs");
        free(records);
        return;
    }

    limit = record_count;
    if (limit > P4_CONFIG_WIFI_SCAN_LIMIT) {
        limit = P4_CONFIG_WIFI_SCAN_LIMIT;
    }

    if (bare) {
        /* Machine-readable form: bare SSID lines, no colour. Redirectable
         * output that a batch file can loop over with `for /f`. */
        for (index = 0; index < limit; index++) {
            networking_appendf("%s\n", records[index].ssid[0] != '\0'
                                            ? (const char *)records[index].ssid
                                            : "<hidden>");
        }
        networking_record_infof("Scan completed with %u APs (bare)", (unsigned int)record_count);
        free(records);
        return;
    }

    networking_appendf(SH_HEAD "  %-32s %8s %4s %s" SH_RST "\n",
                       "SSID", "RSSI", "CH", "AUTH");
    for (index = 0; index < limit; index++) {
        const char *ssid = records[index].ssid[0] != '\0'
                               ? (const char *)records[index].ssid
                               : "<hidden>";
        /* Colours are applied around the width-specified field, so the
         * escape bytes never shift the column alignment. */
        networking_appendf("  " SH_VAL "%-32s" SH_RST " " SH_NUM "%8d" SH_RST " " SH_NUM "%4u" SH_RST " " SH_VAL "%s" SH_RST "\n",
                           ssid,
                           records[index].rssi,
                           (unsigned int)records[index].primary,
                           networking_wifi_auth_label(records[index].authmode));
    }
    networking_appendf(SH_MUTE "wifi.scan:" SH_RST " %u AP(s) shown (%u found, cap %u)\n",
                       (unsigned int)limit, (unsigned int)record_count, (unsigned int)P4_CONFIG_WIFI_SCAN_LIMIT);
    networking_record_infof("Scan completed with %u APs", (unsigned int)record_count);
    free(records);
#endif
}

/* ---- Wi-Fi hardware diagnostics (`wifi hwdiag`, `wifi lastscan`) ---- */

#if NETWORKING_WIFI_RUNTIME_ENABLED

static const char *networking_wifi_mode_name(wifi_mode_t mode)
{
    switch (mode) {
    case WIFI_MODE_NULL:
        return "none";
    case WIFI_MODE_STA:
        return "STA";
    case WIFI_MODE_AP:
        return "AP";
    case WIFI_MODE_APSTA:
        return "STA|AP";
    default:
        return "?";
    }
}

static const char *networking_wifi_second_chan_name(wifi_second_chan_t second)
{
    switch (second) {
    case WIFI_SECOND_CHAN_ABOVE:
        return "above";
    case WIFI_SECOND_CHAN_BELOW:
        return "below";
    case WIFI_SECOND_CHAN_NONE:
    default:
        return "none";
    }
}

static const char *networking_wifi_ps_name(wifi_ps_type_t ps)
{
    switch (ps) {
    case WIFI_PS_MIN_MODEM:
        return "min_modem";
    case WIFI_PS_MAX_MODEM:
        return "max_modem";
    case WIFI_PS_NONE:
    default:
        return "none";
    }
}

/** Join the set protocol bits into "11b|11g|11n" style text. */
static void networking_wifi_format_protocol(uint8_t protocol, char *out, size_t out_size)
{
    static const struct {
        uint8_t bit;
        const char *name;
    } flags[] = {
        { WIFI_PROTOCOL_11B, "11b" },
        { WIFI_PROTOCOL_11G, "11g" },
        { WIFI_PROTOCOL_11N, "11n" },
        { WIFI_PROTOCOL_LR, "lr" },
        { WIFI_PROTOCOL_11AX, "11ax" },
    };
    size_t used = 0;
    size_t index;

    if (out == NULL || out_size == 0) {
        return;
    }
    out[0] = '\0';
    for (index = 0; index < sizeof(flags) / sizeof(flags[0]); index++) {
        int written;

        if ((protocol & flags[index].bit) == 0) {
            continue;
        }
        written = snprintf(out + used, out_size - used, "%s%s",
                           used > 0 ? "|" : "", flags[index].name);
        if (written < 0 || (size_t)written >= out_size - used) {
            break;
        }
        used += (size_t)written;
    }
    if (used == 0) {
        snprintf(out, out_size, "none");
    }
}

/** Print `name=unavailable (ESP_ERR_...)` for a failed query; true on success. */
static bool networking_wifi_hwdiag_ok(const char *name, esp_err_t error)
{
    if (error == ESP_OK) {
        return true;
    }
    networking_schedulef_ansi("@C[wifi.hwdiag]@R @C%s@R=@runavailable@R (@r%s@R)\n",
                              name, esp_err_to_name(error));
    return false;
}

#endif /* NETWORKING_WIFI_RUNTIME_ENABLED */

/**
 * `wifi hwdiag` - dump the C6-side Wi-Fi state through the existing esp_wifi
 * API so a connect failure (V15, reason 201) can be compared against what the
 * radio actually believes: mode, channel, country, power save, protocol,
 * bandwidth, TX power, MAC, scan dwell defaults, the STA config and the
 * associated AP (when connected). Every call's return code is reported.
 */
static void networking_wifi_hwdiag(void)
{
#if NETWORKING_WIFI_RUNTIME_ENABLED
    esp_err_t error;

    if (s_wifi_state != NETWORKING_WIFI_STATE_STARTED) {
        networking_schedulef_ansi("@C[wifi.hwdiag]@R @yruntime not started@R (@K%s@R)\n",
                                  networking_wifi_state_string_internal());
        return;
    }

    {
        wifi_mode_t mode = WIFI_MODE_NULL;

        error = esp_wifi_get_mode(&mode);
        if (networking_wifi_hwdiag_ok("get_mode", error)) {
            networking_schedulef_ansi("@C[wifi.hwdiag]@R @Cmode@R=@Z%d@R (@W%s@R)\n",
                                      (int)mode, networking_wifi_mode_name(mode));
        }
    }

    {
        uint8_t primary = 0;
        wifi_second_chan_t second = WIFI_SECOND_CHAN_NONE;

        error = esp_wifi_get_channel(&primary, &second);
        if (networking_wifi_hwdiag_ok("get_channel", error)) {
            networking_schedulef_ansi("@C[wifi.hwdiag]@R @Cchannel@R=@Z%u@R @Csecond@R=@Z%d@R (@W%s@R)\n",
                                      (unsigned)primary, (int)second,
                                      networking_wifi_second_chan_name(second));
        }
    }

    {
        wifi_country_t country;

        memset(&country, 0, sizeof(country));
        error = esp_wifi_get_country(&country);
        if (networking_wifi_hwdiag_ok("get_country", error)) {
            networking_schedulef_ansi("@C[wifi.hwdiag]@R @Ccountry.cc@R=@W%.3s@R @Cschan@R=@Z%u@R "
                                      "@Cnchan@R=@Z%u@R @Cmax_tx@R=@Z%d@R @Cpolicy@R=@Z%d@R\n",
                                      country.cc, (unsigned)country.schan, (unsigned)country.nchan,
                                      (int)country.max_tx_power, (int)country.policy);
        }
    }

    {
        wifi_ps_type_t ps = WIFI_PS_NONE;

        error = esp_wifi_get_ps(&ps);
        if (networking_wifi_hwdiag_ok("get_ps", error)) {
            networking_schedulef_ansi("@C[wifi.hwdiag]@R @Cps@R=@Z%d@R (@W%s@R)\n",
                                      (int)ps, networking_wifi_ps_name(ps));
        }
    }

    {
        uint8_t protocol = 0;
        char protocol_str[48];

        error = esp_wifi_get_protocol(WIFI_IF_STA, &protocol);
        if (networking_wifi_hwdiag_ok("get_protocol", error)) {
            networking_wifi_format_protocol(protocol, protocol_str, sizeof(protocol_str));
            networking_schedulef_ansi("@C[wifi.hwdiag]@R @Cprotocol@R=@Z0x%02x@R (@W%s@R)\n",
                                      (unsigned)protocol, protocol_str);
        }
    }

    {
        wifi_bandwidth_t bandwidth = WIFI_BW_HT20;

        error = esp_wifi_get_bandwidth(WIFI_IF_STA, &bandwidth);
        if (networking_wifi_hwdiag_ok("get_bandwidth", error)) {
            networking_schedulef_ansi("@C[wifi.hwdiag]@R @Cbandwidth@R=@Z%d@R (@W%s@R)\n",
                                      (int)bandwidth, bandwidth == WIFI_BW_HT40 ? "HT40" : "HT20");
        }
    }

    {
        int8_t power = 0;

        error = esp_wifi_get_max_tx_power(&power);
        if (networking_wifi_hwdiag_ok("get_max_tx_power", error)) {
            networking_schedulef_ansi("@C[wifi.hwdiag]@R @Cmax_tx_power@R=@Z%d@R (@K0.25 dBm units@R)\n",
                                      (int)power);
        }
    }

    {
        uint8_t mac[6] = { 0 };
        char mac_str[18];

        error = esp_wifi_get_mac(WIFI_IF_STA, mac);
        if (networking_wifi_hwdiag_ok("get_mac", error)) {
            networking_wifi_format_bssid(mac, mac_str, sizeof(mac_str));
            networking_schedulef_ansi("@C[wifi.hwdiag]@R @Csta_mac@R=@W%s@R\n", mac_str);
        }
    }

    {
        wifi_scan_default_params_t params;

        memset(&params, 0, sizeof(params));
        error = esp_wifi_get_scan_parameters(&params);
        if (networking_wifi_hwdiag_ok("get_scan_parameters", error)) {
            networking_schedulef_ansi("@C[wifi.hwdiag]@R @Cscan.active@R=@Z%u@R..@Z%u@R ms "
                                      "@Cscan.passive@R=@Z%u@R ms @Chome_dwell@R=@Z%u@R ms\n",
                                      (unsigned)params.scan_time.active.min,
                                      (unsigned)params.scan_time.active.max,
                                      (unsigned)params.scan_time.passive,
                                      (unsigned)params.home_chan_dwell_time);
        }
    }

    {
        wifi_config_t config;
        char bssid_str[18];

        memset(&config, 0, sizeof(config));
        error = esp_wifi_get_config(WIFI_IF_STA, &config);
        if (networking_wifi_hwdiag_ok("get_config", error)) {
            /* The password is never printed. */
            networking_schedulef_ansi("@C[wifi.hwdiag]@R @Cssid@R=@W%.32s@R @Clen@R=@Z%u@R "
                                      "@Cchannel@R=@Z%d@R @Cbssid_set@R=@Z%d@R\n",
                                      (const char *)config.sta.ssid,
                                      (unsigned)strnlen((const char *)config.sta.ssid, sizeof(config.sta.ssid)),
                                      (int)config.sta.channel, (int)config.sta.bssid_set);
            if (config.sta.bssid_set) {
                networking_wifi_format_bssid(config.sta.bssid, bssid_str, sizeof(bssid_str));
                networking_schedulef_ansi("@C[wifi.hwdiag]@R @Cbssid@R=@W%s@R\n", bssid_str);
            }
            networking_schedulef_ansi("@C[wifi.hwdiag]@R @Cthreshold.authmode@R=@Z%d@R "
                                      "@Cthreshold.rssi@R=@Z%d@R @Cscan_method@R=@Z%d@R "
                                      "@Csort_method@R=@Z%d@R @Cpmf.capable@R=@Z%d@R "
                                      "@Cpmf.required@R=@Z%d@R\n",
                                      (int)config.sta.threshold.authmode,
                                      (int)config.sta.threshold.rssi,
                                      (int)config.sta.scan_method,
                                      (int)config.sta.sort_method,
                                      (int)config.sta.pmf_cfg.capable,
                                      (int)config.sta.pmf_cfg.required);
        }
    }

    if (!networking_wifi_is_connected()) {
        networking_schedulef_ansi("@C[wifi.hwdiag]@R @Cap_info@R=@Knot connected@R\n");
    } else {
        wifi_ap_record_t ap_info;

        memset(&ap_info, 0, sizeof(ap_info));
        error = esp_wifi_sta_get_ap_info(&ap_info);
        if (networking_wifi_hwdiag_ok("sta_get_ap_info", error)) {
            char ap_bssid[18];

            networking_wifi_format_bssid(ap_info.bssid, ap_bssid, sizeof(ap_bssid));
            networking_schedulef_ansi("@C[wifi.hwdiag]@R @Cap.ssid@R=@W%s@R @Cap.bssid@R=@W%s@R "
                                      "@Cap.channel@R=@Z%u@R @Cap.rssi@R=@Z%d@R @Cap.authmode@R=@Z%d@R\n",
                                      ap_info.ssid[0] != '\0' ? (const char *)ap_info.ssid : "<hidden>",
                                      ap_bssid, (unsigned)ap_info.primary, ap_info.rssi,
                                      (int)ap_info.authmode);
        }
    }
#else
    networking_appendf("@Cwifi:@R @Ksdkconfig does not enable the Wi-Fi stack@R\n");
#endif
}

/**
 * `wifi lastscan` - print the driver's LEFTOVER AP list without starting a
 * scan. `wifi scan` always overwrites the list with a fresh blocking scan; this
 * reads whatever the last scan left behind, including the supplicant's own
 * internal connect-scan, which is exactly what V15 needs to compare against.
 */
static void networking_wifi_lastscan(void)
{
#if NETWORKING_WIFI_RUNTIME_ENABLED
    wifi_ap_record_t *records;
    uint16_t ap_num = 0;
    uint16_t limit;
    uint16_t count;
    uint16_t index;
    uint16_t inner;
    esp_err_t error;

    if (s_wifi_state != NETWORKING_WIFI_STATE_STARTED) {
        networking_appendf(SH_WARN "wifi.lastscan:" SH_RST " the Wi-Fi runtime is not started (@K%s@R)\n",
                           networking_wifi_state_string_internal());
        return;
    }

    /* Deliberately NO esp_wifi_scan_start(): read the leftover list only. */
    error = esp_wifi_scan_get_ap_num(&ap_num);
    if (error != ESP_OK) {
        networking_appendf(SH_ERR "wifi.lastscan:" SH_RST " esp_wifi_scan_get_ap_num failed: "
                           SH_ERR "%s" SH_RST " (0x%x) - the list is usually empty after a failed connect\n",
                           esp_err_to_name(error), (unsigned int)error);
        return;
    }

    limit = ap_num;
    if (limit > P4_CONFIG_WIFI_SCAN_LIMIT) {
        limit = P4_CONFIG_WIFI_SCAN_LIMIT;
    }
    if (limit < 1) {
        limit = 1;
    }

    records = (wifi_ap_record_t *)calloc(limit, sizeof(*records));
    if (records == NULL) {
        networking_record_errorf(ESP_ERR_NO_MEM, "WiFi lastscan failed to allocate the AP table");
        return;
    }

    count = limit;
    error = esp_wifi_scan_get_ap_records(&count, records);
    if (error != ESP_OK) {
        networking_appendf(SH_ERR "wifi.lastscan:" SH_RST " esp_wifi_scan_get_ap_records failed: "
                           SH_ERR "%s" SH_RST " (0x%x) - the list may be empty after a failed connect\n",
                           esp_err_to_name(error), (unsigned int)error);
        free(records);
        return;
    }
    if (count > limit) {
        count = limit;
    }

    /* Selection sort by RSSI, strongest first - same order as `wifi scan`. */
    for (index = 0; index < count; index++) {
        for (inner = index + 1; inner < count; inner++) {
            if (records[inner].rssi > records[index].rssi) {
                wifi_ap_record_t swap = records[index];

                records[index] = records[inner];
                records[inner] = swap;
            }
        }
    }

    if (count == 0) {
        networking_appendf(SH_MUTE "wifi.lastscan:" SH_RST " no APs left in the driver list (%u reported), no scan started\n",
                           (unsigned int)ap_num);
        free(records);
        return;
    }

    networking_appendf(SH_HEAD "  %-32s %8s %4s %s" SH_RST "\n",
                       "SSID", "RSSI", "CH", "AUTH");
    for (index = 0; index < count; index++) {
        const char *ssid = records[index].ssid[0] != '\0'
                               ? (const char *)records[index].ssid
                               : "<hidden>";

        networking_appendf("  " SH_VAL "%-32s" SH_RST " " SH_NUM "%8d" SH_RST " " SH_NUM "%4u" SH_RST " " SH_VAL "%s" SH_RST "\n",
                           ssid,
                           records[index].rssi,
                           (unsigned int)records[index].primary,
                           networking_wifi_auth_label(records[index].authmode));
    }
    networking_appendf(SH_MUTE "wifi.lastscan:" SH_RST " %u AP(s) from the leftover list (%u reported, cap %u), no scan started\n",
                       (unsigned int)count, (unsigned int)ap_num,
                       (unsigned int)P4_CONFIG_WIFI_SCAN_LIMIT);
    free(records);
#else
    networking_appendf("@Cwifi:@R @Ksdkconfig does not enable the Wi-Fi stack@R\n");
#endif
}

/**
 * Read the DNS server list currently configured on the STA netif and join the
 * configured IPv4 servers into a single space-separated string for `wifi status`.
 */
static size_t networking_wifi_format_dns_servers(char *out, size_t out_size)
{
    esp_netif_dns_info_t dns_info;
    size_t count = 0;
    size_t written = 0;
    int index;

    if (out == NULL || out_size == 0) {
        return 0;
    }
    out[0] = '\0';

    if (s_wifi_sta_netif == NULL) {
        return 0;
    }

    for (index = 0; index < ESP_NETIF_DNS_MAX; index++) {
        if (esp_netif_get_dns_info(s_wifi_sta_netif, (esp_netif_dns_type_t)index, &dns_info) == ESP_OK &&
            dns_info.ip.type == ESP_IPADDR_TYPE_V4 && dns_info.ip.u_addr.ip4.addr != 0) {
            size_t need = (size_t)snprintf(out + written, out_size - written,
                                           "%s" IPSTR, count > 0 ? " " : "",
                                           IP2STR(&dns_info.ip.u_addr.ip4));
            if (need >= out_size - written) {
                break;
            }
            written += need;
            count++;
        }
    }

    return count;
}

void networking_wifi_status(void)
{
#if NETWORKING_WIFI_RUNTIME_ENABLED
    esp_err_t error;
    wifi_ap_record_t ap_info;
    esp_netif_ip_info_t ip_info;
    char bssid_str[18];
    char phy_str[24];
    char dns_str[96];
    char uptime_str[24];
    wifi_bandwidth_t bandwidth = WIFI_BW_HT20;
    int64_t associated_us;

    networking_appendf(SH_HEAD "Wi-Fi Status" SH_RST "\n");
    networking_appendf("  " SH_LBL "state:" SH_RST " %s\n", networking_wifi_state_string_internal());

    if (networking_wifi_defaults_available()) {
        networking_appendf("  " SH_LBL "default profile:" SH_RST " " SH_OK "configured" SH_RST "\n");
        networking_appendf("  " SH_LBL "default SSID:" SH_RST " " SH_VAL "%s" SH_RST "\n",
                           CONFIG_P4MINISHELL_WIFI_DEFAULT_SSID);
    } else {
        networking_appendf("  " SH_LBL "default profile:" SH_RST " " SH_WARN "missing" SH_RST "\n");
    }

    /* The known-list is the other way a board reconnects without a manual
     * `wifi connect`; without this line "default profile: missing" reads as
     * "no saved network" even when the SD known-list just auto-connected. */
    {
        int known_count = networking_wifi_known_count();
        if (known_count > 0) {
            networking_wifi_known_entry_t known_entry;
            const char *preferred = NULL;
            int known_index;

            for (known_index = 0; known_index < known_count; known_index++) {
                if (networking_wifi_known_get(known_index, &known_entry) &&
                    known_entry.preferred) {
                    preferred = known_entry.ssid;
                    break;
                }
            }
            networking_appendf("  " SH_LBL "known-list:" SH_RST " %d saved network(s)\n",
                               known_count);
            if (preferred != NULL) {
                networking_appendf("  " SH_LBL "preferred:" SH_RST " %s\n", preferred);
            }
        }
    }

    if (s_wifi_last_detail[0] != '\0') {
        networking_appendf("  " SH_LBL "note:" SH_RST " " SH_MUTE "%s" SH_RST "\n", s_wifi_last_detail);
    }

    if (s_wifi_state != NETWORKING_WIFI_STATE_STARTED) {
        if (s_wifi_state == NETWORKING_WIFI_STATE_FAILED) {
            networking_appendf("  " SH_LBL "last error:" SH_RST " " SH_ERR "%s" SH_RST " (0x%x)\n",
                               esp_err_to_name(s_wifi_last_error), (unsigned int)s_wifi_last_error);
        }
        if (s_wifi_state == NETWORKING_WIFI_STATE_STARTING) {
            networking_appendf("  " SH_LBL "progress:" SH_RST " " SH_WARN "ESP-Hosted probe is still running" SH_RST "\n");
        }
        return;
    }

    /* Colours must be literal in the format string for ansi_vformat to
     * convert them — @-specifiers passed as %s arguments are not converted.
     * Use a conditional format string for the value-dependent colour. */
    if (s_wifi_connected) {
        networking_appendf("  " SH_LBL "connected:" SH_RST " " SH_OK "yes" SH_RST "\n");
    } else {
        networking_appendf("  " SH_LBL "connected:" SH_RST " " SH_MUTE "no" SH_RST "\n");
    }

    if (s_wifi_connect_requested) {
        networking_appendf("  " SH_LBL "connect requested:" SH_RST " " SH_OK "yes" SH_RST "\n");
    }
    if (s_wifi_target_ssid[0] != '\0') {
        networking_appendf("  " SH_LBL "target SSID:" SH_RST " " SH_VAL "%s" SH_RST "\n", s_wifi_target_ssid);
    }

    memset(&ap_info, 0, sizeof(ap_info));
    error = esp_wifi_sta_get_ap_info(&ap_info);
    if (error == ESP_OK && ap_info.ssid[0] != '\0') {
        /* `radio_info` must outlive the block below: `radio` can point at it
         * for the rest of the report. */
        wifi_ap_record_t radio_info;
        const wifi_ap_record_t *radio = &ap_info;

        /* The hosted get_ap_info RPC omits RSSI/PHY, so the scan record is the
         * only source. A scan is a BLOCKING RPC over the C6 link (several
         * seconds, and the link returns "no response" under load), so refresh
         * at most once a minute: every status request asking for a scan held
         * the worker long enough to break timing-sensitive commands and
         * produced eh_host_feat_rpc timeouts in long sweeps. */
        if ((ap_info.rssi == 0 || !networking_wifi_ap_has_phy(&ap_info)) &&
            !networking_wifi_ap_cache_matches(&ap_info)) {
            int64_t now = esp_timer_get_time();
            if (s_wifi_ap_cache_scanned_us == 0 ||
                now - s_wifi_ap_cache_scanned_us > 60 * 1000 * 1000) {
                s_wifi_ap_cache_scanned_us = now;
                (void)networking_wifi_ap_cache_refresh();
            }
        }
        if (networking_wifi_ap_cache_matches(&ap_info)) {
            radio_info = s_wifi_ap_cache;
            /* Keep the authoritative identity from get_ap_info. */
            memcpy(radio_info.ssid, ap_info.ssid, sizeof(radio_info.ssid));
            memcpy(radio_info.bssid, ap_info.bssid, sizeof(radio_info.bssid));
            radio_info.primary = ap_info.primary;
            radio = &radio_info;
        }

        networking_appendf("  " SH_LBL "SSID:" SH_RST " " SH_VAL "%s" SH_RST "\n", (const char *)ap_info.ssid);
        networking_wifi_format_bssid(ap_info.bssid, bssid_str, sizeof(bssid_str));
        networking_appendf("  " SH_LBL "BSSID:" SH_RST " " SH_VAL "%s" SH_RST "\n", bssid_str);
        networking_appendf("  " SH_LBL "channel:" SH_RST " " SH_NUM "%u" SH_RST "\n", (unsigned int)ap_info.primary);
        if (radio->rssi != 0) {
            networking_appendf("  " SH_LBL "RSSI:" SH_RST " " SH_NUM "%d" SH_RST " " SH_MUTE "dBm" SH_RST "\n", radio->rssi);
        } else {
            networking_appendf("  " SH_LBL "RSSI:" SH_RST " " SH_MUTE "unknown" SH_RST "\n");
        }
        if (esp_wifi_get_bandwidth(WIFI_IF_STA, &bandwidth) == ESP_OK) {
            const char *bw = (bandwidth == WIFI_BW_HT40) ? "HT40"
                             : (bandwidth == WIFI_BW_HT20) ? "HT20"
                             : "20MHz";
            networking_wifi_format_phy(radio, bw, phy_str, sizeof(phy_str));
            networking_appendf("  " SH_LBL "PHY:" SH_RST " " SH_VAL "%s" SH_RST "\n", phy_str);
        }
    } else if (error != ESP_ERR_WIFI_NOT_CONNECT) {
        networking_appendf("  " SH_LBL "AP info error:" SH_RST " " SH_ERR "%s" SH_RST " (0x%x)\n",
                           esp_err_to_name(error), (unsigned int)error);
    }

    if (s_wifi_sta_netif != NULL && esp_netif_get_ip_info(s_wifi_sta_netif, &ip_info) == ESP_OK && ip_info.ip.addr != 0) {
        networking_appendf("  " SH_LBL "IPv4:" SH_RST " " SH_VAL IPSTR SH_RST "\n", IP2STR(&ip_info.ip));
        networking_appendf("  " SH_LBL "netmask:" SH_RST " " SH_VAL IPSTR SH_RST "\n", IP2STR(&ip_info.netmask));
        networking_appendf("  " SH_LBL "gateway:" SH_RST " " SH_VAL IPSTR SH_RST "\n", IP2STR(&ip_info.gw));
        if (networking_wifi_format_dns_servers(dns_str, sizeof(dns_str)) > 0) {
            networking_appendf("  " SH_LBL "DNS:" SH_RST " " SH_VAL "%s" SH_RST "\n", dns_str);
        }
    }

    wifi_lock();
    associated_us = s_wifi_associated_at_us;
    wifi_unlock();
    if (associated_us > 0 && s_wifi_connected) {
        uint32_t seconds = (uint32_t)((esp_timer_get_time() - associated_us) / 1000000);
        uint32_t hours = seconds / 3600;
        uint32_t mins = (seconds % 3600) / 60;
        uint32_t secs = seconds % 60;
        snprintf(uptime_str, sizeof(uptime_str), "%02u:%02u:%02u", (unsigned int)hours, (unsigned int)mins, (unsigned int)secs);
        networking_appendf("  " SH_LBL "association uptime:" SH_RST " " SH_NUM "%s" SH_RST "\n", uptime_str);
    }
#else
    networking_appendf("@Cwifi:@R @Ksdkconfig does not enable the Wi-Fi stack@R\n");
#endif
}

void networking_wifi_disconnect(void)
{
#if NETWORKING_WIFI_RUNTIME_ENABLED
    esp_err_t error;

    if (s_wifi_state == NETWORKING_WIFI_STATE_STARTING) {
        networking_appendf("@Cwifi:@R @yinitialization is in progress@R\n");
        return;
    }

    if (s_wifi_state != NETWORKING_WIFI_STATE_STARTED) {
        networking_appendf("@Cwifi:@R @ystack is not ready@R (@K%s@R)\n", networking_wifi_state_string_internal());
        return;
    }

    /* Shared state: the event handler, watchdog, connect task and shell
     * commands all mutate these under the Wi-Fi lock. */
    wifi_lock();
    s_wifi_connect_requested = false;
    s_wifi_autoretry = false;   /* user asked to stay disconnected */
    s_wifi_connected = false;
    s_wifi_target_ssid[0] = '\0';  /* no target: the LED settles to idle, not a blink */
    wifi_unlock();
    led_notify(LED_EVENT_WIFI_IDLE);
    networking_wifi_append_step("esp_wifi_disconnect()");
    error = esp_wifi_disconnect();
    if (error == ESP_OK || error == ESP_ERR_WIFI_NOT_CONNECT) {
        networking_appendf("@Cwifi:@R @gdisconnect requested@R\n");
        return;
    }

    networking_appendf("@Cwifi:@R @rdisconnect failed@R with @r%s@R (0x%x)\n", esp_err_to_name(error), (unsigned int)error);
#endif
}

/* ========================================================================
 * PING AND DNS
 * ========================================================================
 * Classic DOS-style connectivity commands. Both live here — the single owner
 * of the lwIP / esp_ping surface — and both produce transcript output, so
 * redirection and pipes capture them like any other command. The return
 * value is mapped onto ERRORLEVEL by the dispatcher in components/command.
 */

/** Shared state between the esp_ping callbacks (ping task) and the caller. */
typedef struct {
    SemaphoreHandle_t done;       /**< Given once by the on_ping_end callback. */
    esp_ping_handle_t handle;     /**< Ping session handle for profile reads. */
    ip_addr_t target;             /**< Resolved target address (IPv4). */
    char target_str[48];          /**< Dotted IPv4 text of the target. */
    volatile bool any_reply;      /**< True once at least one echo reply landed. */
    uint32_t replies;             /**< Reply count (for the min/avg/max stats). */
    uint32_t min_rtt_ms;          /**< Smallest round-trip time seen. */
    uint32_t max_rtt_ms;          /**< Largest round-trip time seen. */
    uint32_t total_rtt_ms;        /**< Sum of round-trip times (for the average). */
} networking_ping_ctx_t;

static void networking_ping_success_cb(esp_ping_handle_t hdl, void *args)
{
    networking_ping_ctx_t *ctx = (networking_ping_ctx_t *)args;
    uint32_t rtt_ms = 0;
    uint32_t seq = 0;
    uint32_t ttl = 0;
    uint32_t size = 0;

    (void)esp_ping_get_profile(hdl, ESP_PING_PROF_TIMEGAP, &rtt_ms, sizeof(rtt_ms));
    (void)esp_ping_get_profile(hdl, ESP_PING_PROF_SEQNO, &seq, sizeof(seq));
    (void)esp_ping_get_profile(hdl, ESP_PING_PROF_TTL, &ttl, sizeof(ttl));
    (void)esp_ping_get_profile(hdl, ESP_PING_PROF_SIZE, &size, sizeof(size));

    ctx->any_reply = true;
    if (ctx->replies == 0) {
        ctx->min_rtt_ms = rtt_ms;
        ctx->max_rtt_ms = rtt_ms;
    } else {
        if (rtt_ms < ctx->min_rtt_ms) {
            ctx->min_rtt_ms = rtt_ms;
        }
        if (rtt_ms > ctx->max_rtt_ms) {
            ctx->max_rtt_ms = rtt_ms;
        }
    }
    ctx->total_rtt_ms += rtt_ms;
    ctx->replies++;

    networking_appendf("Reply from " SH_VAL "%s" SH_RST ": " SH_LBL "bytes" SH_RST "=" SH_NUM "%" PRIu32 SH_RST
                       " " SH_LBL "time" SH_RST "=" SH_NUM "%" PRIu32 "ms" SH_RST
                       " " SH_LBL "TTL" SH_RST "=" SH_NUM "%" PRIu32 SH_RST "\n",
                       ctx->target_str, size, rtt_ms, ttl);
    (void)seq;
}

static void networking_ping_timeout_cb(esp_ping_handle_t hdl, void *args)
{
    networking_ping_ctx_t *ctx = (networking_ping_ctx_t *)args;

    (void)hdl;
    networking_appendf("Request to " SH_VAL "%s" SH_RST " " SH_WARN "timed out" SH_RST ".\n", ctx->target_str);
}

static void networking_ping_end_cb(esp_ping_handle_t hdl, void *args)
{
    networking_ping_ctx_t *ctx = (networking_ping_ctx_t *)args;
    uint32_t transmitted = 0;
    uint32_t received = 0;
    uint32_t loss_pct = 0;

    (void)esp_ping_get_profile(hdl, ESP_PING_PROF_REQUEST, &transmitted, sizeof(transmitted));
    (void)esp_ping_get_profile(hdl, ESP_PING_PROF_REPLY, &received, sizeof(received));

    if (transmitted > 0) {
        loss_pct = ((transmitted - received) * 100) / transmitted;
    }

    networking_appendf("\n--- " SH_VAL "%s" SH_RST " ping statistics ---\n", ctx->target_str);
    networking_appendf("    " SH_LBL "Packets:" SH_RST " " SH_LBL "Sent" SH_RST " = " SH_NUM "%" PRIu32 SH_RST
                       ", " SH_LBL "Received" SH_RST " = " SH_NUM "%" PRIu32 SH_RST
                       ", " SH_LBL "Lost" SH_RST " = " SH_NUM "%" PRIu32 SH_RST
                       " (" SH_NUM "%" PRIu32 "%%" SH_RST " loss),\n",
                       transmitted, received, transmitted - received, loss_pct);
    networking_appendf(SH_LBL "Approximate round trip times in milli-seconds:" SH_RST "\n");
    if (ctx->replies > 0) {
        networking_appendf("    " SH_LBL "Minimum" SH_RST " = " SH_NUM "%" PRIu32 "ms" SH_RST
                           ", " SH_LBL "Maximum" SH_RST " = " SH_NUM "%" PRIu32 "ms" SH_RST
                           ", " SH_LBL "Average" SH_RST " = " SH_NUM "%" PRIu32 "ms" SH_RST "\n",
                           ctx->min_rtt_ms, ctx->max_rtt_ms, ctx->total_rtt_ms / ctx->replies);
    } else {
        networking_appendf("    " SH_LBL "Minimum" SH_RST " = 0ms, " SH_LBL "Maximum" SH_RST
                           " = 0ms, " SH_LBL "Average" SH_RST " = 0ms\n");
    }

    xSemaphoreGive(ctx->done);
}

esp_err_t networking_wifi_ping(const char *host, int count)
{
#if NETWORKING_WIFI_RUNTIME_ENABLED
    networking_ping_ctx_t ctx;
    esp_ping_config_t config;
    esp_ping_callbacks_t callbacks;
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    uint32_t request_count;
    uint32_t wait_ms;
    esp_err_t error;

    if (host == NULL || host[0] == '\0') {
        networking_appendf(SH_ERR "ping:" SH_RST " missing host argument\n");
        return ESP_ERR_INVALID_ARG;
    }

    if (s_wifi_state != NETWORKING_WIFI_STATE_STARTED) {
        networking_appendf(SH_ERR "ping:" SH_RST " Wi-Fi is not started (" SH_MUTE "%s" SH_RST ")\n",
                           networking_wifi_state_string_internal());
        return ESP_ERR_INVALID_STATE;
    }
    if (!networking_wifi_is_connected()) {
        networking_appendf(SH_ERR "ping:" SH_RST " no active connection; run " SH_CMD "wifi connect" SH_RST " first\n");
        return ESP_ERR_INVALID_STATE;
    }

    request_count = (count > 0) ? (uint32_t)count : (uint32_t)P4_CONFIG_PING_COUNT_DEFAULT;
    if (request_count > (uint32_t)P4_CONFIG_PING_COUNT_MAX) {
        networking_appendf(SH_WARN "ping:" SH_RST " count clamped from " SH_NUM "%u" SH_RST " to " SH_NUM "%u" SH_RST "\n",
                           (unsigned int)request_count, (unsigned int)P4_CONFIG_PING_COUNT_MAX);
        request_count = (uint32_t)P4_CONFIG_PING_COUNT_MAX;
    }

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;

    /* Resolve a hostname or dotted IPv4 to a single A record. */
    if (getaddrinfo(host, NULL, &hints, &res) != 0 || res == NULL || res->ai_addr == NULL) {
        networking_appendf(SH_ERR "ping:" SH_RST " cannot resolve host " SH_VAL "%s" SH_RST "\n", host);
        if (res != NULL) {
            freeaddrinfo(res);
        }
        return ESP_ERR_NOT_FOUND;
    }

    memset(&ctx, 0, sizeof(ctx));
    ctx.done = xSemaphoreCreateBinary();
    if (ctx.done == NULL) {
        freeaddrinfo(res);
        networking_appendf(SH_ERR "ping:" SH_RST " out of memory\n");
        return ESP_ERR_NO_MEM;
    }

    {
        struct sockaddr_in *sin = (struct sockaddr_in *)res->ai_addr;
        ip4_addr_t ip4;

        inet_addr_to_ip4addr(&ip4, &sin->sin_addr);
        ip_addr_copy_from_ip4(ctx.target, ip4);
        snprintf(ctx.target_str, sizeof(ctx.target_str), IPSTR, IP2STR(&ip4));
    }
    freeaddrinfo(res);

    config = (esp_ping_config_t)ESP_PING_DEFAULT_CONFIG();
    config.count = request_count;
    config.interval_ms = P4_CONFIG_PING_INTERVAL_MS;
    config.timeout_ms = P4_CONFIG_PING_TIMEOUT_MS;
    config.data_size = P4_CONFIG_PING_DATA_BYTES;
    config.target_addr = ctx.target;
    /* The default ping task stack is small and overflows once the ping
     * callbacks printf() (which recurses through newlib lock/malloc) and run
     * the transcript/ANSI formatting path. Give it real headroom so `ping`
     * works reliably on this build. */
    config.task_stack_size = P4_CONFIG_PING_TASK_STACK;

    callbacks.cb_args = &ctx;
    callbacks.on_ping_success = networking_ping_success_cb;
    callbacks.on_ping_timeout = networking_ping_timeout_cb;
    callbacks.on_ping_end = networking_ping_end_cb;

    error = esp_ping_new_session(&config, &callbacks, &ctx.handle);
    if (error != ESP_OK) {
        vSemaphoreDelete(ctx.done);
        networking_appendf(SH_ERR "ping:" SH_RST " session creation failed (" SH_ERR "%s" SH_RST ")\n",
                           esp_err_to_name(error));
        return error;
    }

    error = esp_ping_start(ctx.handle);
    if (error != ESP_OK) {
        (void)esp_ping_delete_session(ctx.handle);
        vSemaphoreDelete(ctx.done);
        networking_appendf(SH_ERR "ping:" SH_RST " failed to start (" SH_ERR "%s" SH_RST ")\n",
                           esp_err_to_name(error));
        return error;
    }

    /* Block the worker task only for a strictly bounded budget: each request
     * can take at most timeout_ms (the raw-socket receive timeout) followed by
     * interval_ms of spacing, so count * (timeout + interval) plus margin is a
     * hard ceiling. A ping is supposed to block the shell, like DOS. */
    wait_ms = request_count * (P4_CONFIG_PING_TIMEOUT_MS + P4_CONFIG_PING_INTERVAL_MS) + 1000;
    if (xSemaphoreTake(ctx.done, pdMS_TO_TICKS(wait_ms)) != pdTRUE) {
        networking_appendf(SH_WARN "ping:" SH_RST " session exceeded its time budget, stopping\n");
        (void)esp_ping_stop(ctx.handle);
        /* Let the ping task reach its on_ping_end callback so ctx is no
         * longer referenced before we return. */
        (void)xSemaphoreTake(ctx.done, pdMS_TO_TICKS(P4_CONFIG_PING_TIMEOUT_MS + 1000));
        (void)esp_ping_delete_session(ctx.handle);
        vSemaphoreDelete(ctx.done);
        return ESP_ERR_TIMEOUT;
    }

    (void)esp_ping_delete_session(ctx.handle);
    vSemaphoreDelete(ctx.done);
    return ctx.any_reply ? ESP_OK : ESP_ERR_TIMEOUT;
#else
    (void)host;
    (void)count;
    networking_appendf(SH_ERR "ping:" SH_RST " the Wi-Fi stack is not enabled in sdkconfig\n");
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t networking_wifi_dns_lookup(const char *hostname)
{
#if NETWORKING_WIFI_RUNTIME_ENABLED
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct addrinfo *cur;
    char ip_str[INET_ADDRSTRLEN];
    int count = 0;

    if (hostname == NULL || hostname[0] == '\0') {
        networking_appendf(SH_ERR "dns:" SH_RST " missing hostname argument\n");
        return ESP_ERR_INVALID_ARG;
    }

    if (s_wifi_state != NETWORKING_WIFI_STATE_STARTED) {
        networking_appendf(SH_ERR "dns:" SH_RST " Wi-Fi is not started (" SH_MUTE "%s" SH_RST ")\n",
                           networking_wifi_state_string_internal());
        return ESP_ERR_INVALID_STATE;
    }

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;

    networking_appendf(SH_PROMPT "dns:" SH_RST " resolving " SH_VAL "%s" SH_RST "...\n", hostname);
    if (getaddrinfo(hostname, NULL, &hints, &res) != 0 || res == NULL) {
        networking_appendf(SH_ERR "dns:" SH_RST " could not resolve " SH_VAL "%s" SH_RST "\n", hostname);
        if (res != NULL) {
            freeaddrinfo(res);
        }
        return ESP_ERR_NOT_FOUND;
    }

    for (cur = res; cur != NULL && count < P4_CONFIG_DNS_RESULT_LIMIT; cur = cur->ai_next) {
        if (cur->ai_family == AF_INET && cur->ai_addr != NULL) {
            struct sockaddr_in *sin = (struct sockaddr_in *)cur->ai_addr;

            if (inet_ntop(AF_INET, &sin->sin_addr, ip_str, sizeof(ip_str)) != NULL) {
                networking_appendf("  " SH_LBL "%s" SH_RST "  " SH_VAL "%s" SH_RST "\n",
                                   count == 0 ? "IPv4 A:" : "        ", ip_str);
                count++;
            }
        }
    }
    freeaddrinfo(res);

    if (count == 0) {
        networking_appendf(SH_ERR "dns:" SH_RST " no A records for " SH_VAL "%s" SH_RST "\n", hostname);
        return ESP_ERR_NOT_FOUND;
    }

    networking_appendf(SH_OK "dns:" SH_RST " " SH_VAL "%s" SH_RST " resolved to " SH_NUM "%d" SH_RST " address(es)\n",
                       hostname, count);
    return ESP_OK;
#else
    (void)hostname;
    networking_appendf(SH_ERR "dns:" SH_RST " the Wi-Fi stack is not enabled in sdkconfig\n");
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

/* ========================================================================
 * HTTP CLIENT (httpget / wget)
 * ========================================================================
 * A deliberately minimal HTTPS/HTTP GET built on the same esp_http_client
 * stack c6ota uses for firmware downloads — no new HTTP library, no POST, no
 * sockets outside this module. The response body is buffered in PSRAM (capped
 * by P4_CONFIG_HTTP_MAX_BODY_BYTES) and handed to the command layer to print
 * or save to SD. Errorlevel is decided by the caller from the return code.
 */

/** Read chunk size for the body loop. Kept modest so the esp_http_client
 *  transport buffer stays small while large bodies stream through PSRAM. */
#define HTTP_READ_CHUNK_BYTES               2048

static bool networking_http_url_is_supported(const char *url)
{
    return url != NULL &&
           (strncmp(url, "http://", 7) == 0 || strncmp(url, "https://", 8) == 0);
}

/**
 * Report whether a URL carries a `user:pass@` prefix before the path.
 *
 * The credentials are consumed by esp_http_client's userinfo parsing; this
 * gate decides whether the client should advertise Basic auth so the header
 * is actually sent.
 */
static bool networking_http_url_has_userinfo(const char *url)
{
    const char *authority;
    const char *slash;
    const char *at;

    if (url == NULL) {
        return false;
    }
    authority = strstr(url, "://");
    if (authority == NULL) {
        return false;
    }
    authority += 3;
    at = strchr(authority, '@');
    if (at == NULL) {
        return false;
    }
    slash = strchr(authority, '/');
    return slash == NULL || at < slash;
}

void networking_http_result_free(networking_http_result_t *result)
{
    if (result != NULL && result->body != NULL) {
        heap_caps_free(result->body);
        result->body = NULL;
        result->body_size = 0;
    }
}

/* Cookie-jar helpers are defined in the cookie section below but used by the
 * request core, so forward-declare them here. */
static void networking_http_extract_host(const char *url, char *out, size_t out_size);
static esp_err_t networking_http_event_handler(esp_http_client_event_t *evt);
static void networking_http_apply_cookies(esp_http_client_handle_t client, const char *host);

/** Per-request event context: the cookie host plus the number of Location
 *  headers observed. esp_http_client follows redirects internally, so counting
 *  them in the ONE header hook is the only honest way to report a chain. */
typedef struct {
    char host[128];
    int redirects;
    /* Response headers captured from HTTP_EVENT_ON_HEADER. In this IDF version
     * esp_http_client_get_header() reads the REQUEST header list, so the
     * response headers are only observable through the header event. */
    char content_type[64];
    char etag[96];
    char location[256];
    char content_encoding[32];
    char last_modified[64];
    char cache_control[64];
} networking_http_ctx_t;

static esp_err_t networking_http_request_internal(esp_http_client_method_t method,
                                                  const char *url,
                                                  const char *req_content_type,
                                                  const uint8_t *req_body, size_t req_len,
                                                  const char *depth,
                                                  const char *auth_user, const char *auth_pass,
                                                  const networking_http_header_t *extra_headers,
                                                  size_t extra_header_count,
                                                  bool accept_not_modified,
                                                  networking_http_result_t *result,
                                                  bool quiet, const char *tag,
                                                  size_t max_body)
{
    esp_http_client_config_t http_config = { 0 };
    esp_http_client_handle_t client = NULL;
    networking_http_result_t *out = result;
    esp_err_t error = ESP_FAIL;
    int64_t remote_length;
    int http_status;
    uint8_t probe;
    size_t total_read = 0;
    int chunk_read;
    /* Basic-auth header material (user:pass base64). Callers bound the
     * credential pair (CardDAV login fields); stack-sized. */
    char auth_raw[192];
    char auth_b64[256];
    size_t auth_olen = 0;
    networking_http_ctx_t http_ctx;

    /* Zero the result before ANY early return so every error path leaves a
     * clean struct whose body pointer is NULL — callers run
     * networking_http_result_free() unconditionally on failure. */
    if (out != NULL) {
        memset(out, 0, sizeof(*out));
    }
    memset(&http_ctx, 0, sizeof(http_ctx));
    if (url == NULL || url[0] == '\0' || result == NULL || tag == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (max_body == 0) {
        max_body = P4_CONFIG_HTTP_MAX_BODY_BYTES;
    }
    if (extra_headers != NULL && extra_header_count == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    if (!networking_http_url_is_supported(url)) {
        if (!quiet) {
            networking_appendf(SH_ERR "%s:" SH_RST " unsupported URL scheme; use http:// or https://\n", tag);
        }
        return ESP_ERR_INVALID_ARG;
    }

    if (!networking_wifi_is_connected()) {
        if (!quiet) {
            networking_appendf(SH_ERR "%s:" SH_RST " no active connection; run " SH_CMD "wifi connect" SH_RST " first\n", tag);
        }
        return ESP_ERR_INVALID_STATE;
    }

    http_config.url = url;
    /* A `user:pass@` prefix in the URL enables HTTP Basic auth; esp_http_client
     * parses the credentials from the userinfo and sends the header only when
     * auth_type selects it. */
    if (networking_http_url_has_userinfo(url)) {
        http_config.auth_type = HTTP_AUTH_TYPE_BASIC;
    }
    http_config.timeout_ms = P4_CONFIG_HTTP_TIMEOUT_MS;
    http_config.buffer_size = HTTP_READ_CHUNK_BYTES;
    http_config.buffer_size_tx = 1024;
    http_config.user_agent = P4_CONFIG_HTTP_USER_AGENT;
    /* Follow redirects only when configured. disable_auto_redirect is the
     * master switch; max_redirection_count bounds the chain. */
    http_config.disable_auto_redirect = !P4_CONFIG_HTTP_FOLLOW_REDIRECTS;
    http_config.max_redirection_count = P4_CONFIG_HTTP_FOLLOW_REDIRECTS
                                            ? NETWORKING_HTTP_MAX_REDIRECTS : 0;
    /* Cookie jar: the request host scopes both capture (Set-Cookie) and the
     * outgoing Cookie header. The event context outlives perform() and also
     * counts Location headers, so a redirect chain is observable by the caller
     * without a second client or a second header parser. */
    networking_http_extract_host(url, http_ctx.host, sizeof(http_ctx.host));
    http_config.user_data = &http_ctx;
    http_config.event_handler = networking_http_event_handler;

    if (strncmp(url, "https://", 8) == 0) {
        if (certs_is_loaded()) {
            http_config.use_global_ca_store = true;
        } else {
            http_config.crt_bundle_attach = esp_crt_bundle_attach;
        }
    }

    if (!quiet) {
        networking_appendf(SH_PROMPT "%s:" SH_RST " downloading " SH_VAL "%s" SH_RST "\n", tag, url);
    }

    client = esp_http_client_init(&http_config);
    if (client == NULL) {
        if (!quiet) {
            networking_appendf(SH_ERR "%s:" SH_RST " failed to allocate the HTTP client\n", tag);
        }
        return ESP_ERR_NO_MEM;
    }

    if (method != HTTP_METHOD_GET) {
        esp_http_client_set_method(client, method);
    }
    if (req_content_type != NULL && req_content_type[0] != '\0') {
        esp_http_client_set_header(client, "Content-Type", req_content_type);
    }
    if (depth != NULL && depth[0] != '\0') {
        esp_http_client_set_header(client, "Depth", depth);
    }
    if (auth_user != NULL && auth_user[0] != '\0') {
        snprintf(auth_raw, sizeof(auth_raw), "%s:%s", auth_user,
                 auth_pass != NULL ? auth_pass : "");
        if (mbedtls_base64_encode((unsigned char *)auth_b64, sizeof(auth_b64), &auth_olen,
                                   (const unsigned char *)auth_raw,
                                   strlen(auth_raw)) == 0) {
            char auth_value[320];

            snprintf(auth_value, sizeof(auth_value), "Basic %s", auth_b64);
            esp_http_client_set_header(client, "Authorization", auth_value);
        }
        memset(auth_raw, 0, sizeof(auth_raw));
        memset(auth_b64, 0, sizeof(auth_b64));
    }

    /* Caller-supplied request headers. Used for conditional GET
     * (If-None-Match / If-Modified-Since) and Bearer authorization.
     *
     * Authorization is skipped here when Basic credentials were supplied
     * above, so a caller cannot accidentally emit two Authorization
     * headers; Basic wins and the caller sees the conflict as a bad feed
     * rather than a silent header mix. Empty names/values are ignored. */
    {
        size_t i;

        for (i = 0; i < extra_header_count; i++) {
            const networking_http_header_t *h = &extra_headers[i];

            if (h->name == NULL || h->name[0] == '\0' ||
                h->value == NULL || h->value[0] == '\0') {
                continue;
            }
            if (auth_user != NULL && auth_user[0] != '\0' &&
                strcasecmp(h->name, "Authorization") == 0) {
                continue;
            }
            esp_http_client_set_header(client, h->name, h->value);
        }
    }

    networking_http_apply_cookies(client, http_ctx.host);

    error = esp_http_client_open(client, (int)req_len);
    if (error != ESP_OK) {
        if (!quiet) {
            networking_appendf(SH_ERR "%s:" SH_RST " connection failed (" SH_ERR "%s" SH_RST
                               ") - check the URL or Wi-Fi routing\n", tag, esp_err_to_name(error));
        }
        goto cleanup;
    }
    if (req_body != NULL && req_len > 0) {
        int written = esp_http_client_write(client, (const char *)req_body, (int)req_len);

        if (written < 0 || (size_t)written != req_len) {
            if (!quiet) {
                networking_appendf(SH_ERR "%s:" SH_RST " request body send failed\n", tag);
            }
            error = ESP_FAIL;
            goto cleanup;
        }
    }

    remote_length = esp_http_client_fetch_headers(client);
    http_status = esp_http_client_get_status_code(client);
    out->http_status = http_status;

    /* 304 Not Modified is the success answer to a conditional GET: the
     * caller's cached copy is current. It carries no body, so it must not
     * fall through to the body-buffer path below. */
    if (http_status == 304 && accept_not_modified) {
        if (!quiet) {
            networking_appendf(SH_MUTE "%s:" SH_RST " " SH_LBL "not modified" SH_RST " (HTTP 304)\n", tag);
        }
        error = ESP_OK;
        goto cleanup;
    }

    /* 207 Multi-Status is the normal WebDAV PROPFIND answer. */
    if ((http_status < 200 || http_status >= 300) && http_status != 207) {
        if (!quiet) {
            networking_appendf(SH_ERR "%s:" SH_RST " server returned HTTP status " SH_NUM "%d" SH_RST "\n",
                               tag, http_status);
        }
        error = ESP_ERR_NOT_FOUND;
        goto cleanup;
    }

    /* Response headers arrive through HTTP_EVENT_ON_HEADER (captured in
     * http_ctx); esp_http_client_get_header() reads the REQUEST header list in
     * this IDF version, so it never sees the response Content-Type. */
    if (http_ctx.content_type[0] != '\0') {
        snprintf(out->content_type, sizeof(out->content_type), "%s",
                 http_ctx.content_type);
    }
    if (remote_length > 0) {
        out->content_length = (size_t)remote_length;
    }

    /* Parse additional response headers (captured in http_ctx). */
    if (http_ctx.etag[0] != '\0') {
        snprintf(out->etag, sizeof(out->etag), "%s", http_ctx.etag);
    }
    if (http_ctx.location[0] != '\0') {
        snprintf(out->location, sizeof(out->location), "%s", http_ctx.location);
    }
    if (http_ctx.content_encoding[0] != '\0') {
        snprintf(out->content_encoding, sizeof(out->content_encoding), "%s",
                 http_ctx.content_encoding);
    }
    if (http_ctx.last_modified[0] != '\0') {
        struct tm tm_val = {0};
        if (strptime(http_ctx.last_modified, "%a, %d %b %Y %H:%M:%S GMT", &tm_val) != NULL ||
            strptime(http_ctx.last_modified, "%a, %d-%b-%y %H:%M:%S GMT", &tm_val) != NULL) {
            out->last_modified = (uint64_t)mktime(&tm_val);
        }
    }
    if (http_ctx.cache_control[0] != '\0') {
        snprintf(out->cache_control, sizeof(out->cache_control), "%s",
                 http_ctx.cache_control);
    }
    /* Effective URL: esp_http_client exposes the final URL after its internal
     * redirect chain. The browser uses this as the render/link/image base and
     * the page-cache key; the request URL stays in history. Fall back to the
     * observed Location then the request URL if the accessor is unavailable. */
    if (esp_http_client_get_url(client, out->effective_url,
                                (int)sizeof(out->effective_url)) != ESP_OK ||
        out->effective_url[0] == '\0') {
        const char *fallback = out->location[0] != '\0' ? out->location : url;

        snprintf(out->effective_url, sizeof(out->effective_url), "%s", fallback);
    }
    out->redirects = http_ctx.redirects;
    if (out->content_length > max_body) {
        if (!quiet) {
            networking_appendf(SH_ERR "%s:" SH_RST " response of " SH_NUM "%u" SH_RST
                               " bytes exceeds the " SH_NUM "%u" SH_RST " byte limit\n",
                               tag, (unsigned int)out->content_length, (unsigned int)max_body);
        }
        error = ESP_ERR_INVALID_SIZE;
        goto cleanup;
    }

    /* Large response buffer from PSRAM (no internal spill: NULL propagates
     * to the error path below). */
    out->body = p4heap_alloc_psram(max_body);
    if (out->body == NULL) {
        if (!quiet) {
            networking_appendf(SH_ERR "%s:" SH_RST " out of memory buffering the response\n", tag);
        }
        error = ESP_ERR_NO_MEM;
        goto cleanup;
    }

    while (total_read < max_body) {
        size_t wanted = max_body - total_read;

        if (wanted > HTTP_READ_CHUNK_BYTES) {
            wanted = HTTP_READ_CHUNK_BYTES;
        }
        chunk_read = esp_http_client_read(client, (char *)(out->body + total_read), (int)wanted);
        if (chunk_read < 0) {
            if (!quiet) {
                networking_appendf(SH_ERR "%s:" SH_RST " read failed mid-response\n", tag);
            }
            error = ESP_FAIL;
            goto cleanup;
        }
        if (chunk_read == 0) {
            break;
        }
        total_read += (size_t)chunk_read;
    }
    out->body_size = total_read;

    /* If we filled the cap exactly, probe once more to tell a truncated body
     * from a body that ends right at the limit. */
    if (total_read == max_body &&
        esp_http_client_read(client, (char *)&probe, 1) > 0) {
        if (!quiet) {
            networking_appendf(SH_ERR "%s:" SH_RST " response exceeds the " SH_NUM "%u" SH_RST " byte limit\n",
                               tag, (unsigned int)max_body);
        }
        error = ESP_ERR_INVALID_SIZE;
        goto cleanup;
    }

    if (!quiet) {
        networking_appendf(SH_OK "%s:" SH_RST " " SH_LBL "status" SH_RST "=" SH_NUM "%d" SH_RST
                           " " SH_LBL "type" SH_RST "=" SH_VAL "%s" SH_RST
                           " " SH_LBL "bytes" SH_RST "=" SH_NUM "%u" SH_RST "\n",
                           tag, http_status,
                           out->content_type[0] != '\0' ? out->content_type : "n/a",
                           (unsigned int)total_read);
    }
    error = ESP_OK;

cleanup:
    if (client != NULL) {
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
    }
    if (error != ESP_OK && out->body != NULL) {
        heap_caps_free(out->body);
        out->body = NULL;
        out->body_size = 0;
    }
    return error;
}

esp_err_t networking_http_get(const char *url, networking_http_result_t *result)
{
    return networking_http_request_internal(HTTP_METHOD_GET, url, NULL, NULL, 0,
                                            NULL, NULL, NULL, NULL, 0, false,
                                            result, false, "httpget",
                                             P4_CONFIG_HTTP_MAX_BODY_BYTES);
}

esp_err_t networking_http_get_bounded(const char *url, size_t max_bytes,
                                      networking_http_result_t *result)
{
    return networking_http_request_internal(HTTP_METHOD_GET, url, NULL, NULL, 0,
                                             NULL, NULL, NULL, NULL, 0, false,
                                             result, true, "httpget", max_bytes);
}

static esp_err_t networking_http_get_internal(const char *url, networking_http_result_t *result, bool quiet)
{
    return networking_http_request_internal(HTTP_METHOD_GET, url, NULL, NULL, 0,
                                            NULL, NULL, NULL, NULL, 0, false,
                                            result, quiet, "httpget",
                                             P4_CONFIG_HTTP_MAX_BODY_BYTES);
}

/**
 * General HTTP request for in-firmware clients (CardDAV PROPFIND/GET/PUT).
 * Same TLS, timeout, redirect, body-cap, and User-Agent policy as the GET
 * core; WebDAV 207 Multi-Status counts as success. Always quiet (no
 * transcript chatter); the caller reports.
 */
esp_err_t networking_http_request(esp_http_client_method_t method, const char *url,
                                  const char *req_content_type,
                                  const uint8_t *req_body, size_t req_len,
                                  const char *depth,
                                  const char *auth_user, const char *auth_pass,
                                  networking_http_result_t *result)
{
    return networking_http_request_internal(method, url, req_content_type,
                                            req_body, req_len, depth,
                                            auth_user, auth_pass,
                                            NULL, 0, false,
                                            result, true, "carddav",
                                             P4_CONFIG_HTTP_MAX_BODY_BYTES);
}

esp_err_t networking_http_request_ex(esp_http_client_method_t method,
                                     const char *url,
                                     const char *req_content_type,
                                     const uint8_t *req_body, size_t req_len,
                                     const char *depth,
                                     const char *auth_user, const char *auth_pass,
                                     const networking_http_header_t *headers,
                                     size_t header_count,
                                     networking_http_result_t *result)
{
    return networking_http_request_internal(method, url, req_content_type,
                                            req_body, req_len, depth,
                                            auth_user, auth_pass,
                                            headers, header_count, false,
                                            result, true, "carddav",
                                            P4_CONFIG_HTTP_MAX_BODY_BYTES);
}

esp_err_t networking_http_get_ex(const char *url,
                                 const networking_http_header_t *headers,
                                 size_t header_count,
                                 const char *auth_user,
                                 const char *auth_pass,
                                 const char *bearer_token,
                                 networking_http_result_t *result)
{
    networking_http_header_t stack_headers[NETWORKING_HTTP_MAX_EXTRA_HEADERS];
    const networking_http_header_t *use = headers;
    size_t use_count = header_count;

    /* A bearer token rides as an Authorization header. When the caller did
     * not reserve a slot for it, compose the array here (bounded, stack). */
    if (bearer_token != NULL && bearer_token[0] != '\0') {
        char token_value[NETWORKING_HTTP_BEARER_MAX_BYTES];

        snprintf(token_value, sizeof(token_value), "Bearer %s", bearer_token);
        if (header_count >= NETWORKING_HTTP_MAX_EXTRA_HEADERS) {
            return ESP_ERR_INVALID_SIZE;
        }
        if (headers != NULL) {
            memcpy(stack_headers, headers, header_count * sizeof(*headers));
        }
        stack_headers[header_count].name = "Authorization";
        stack_headers[header_count].value = token_value;
        use = stack_headers;
        use_count = header_count + 1;
    }
    /* Bounded retry on transient failures only: a timeout or a 5xx server
     * error. A 4xx is final (retrying cannot fix it), so it returns at once. */
    {
        int attempts = 1 + P4_CONFIG_HTTP_MAX_RETRIES;
        esp_err_t error = ESP_FAIL;
        int i;

        for (i = 0; i < attempts; i++) {
            error = networking_http_request_internal(HTTP_METHOD_GET, url, NULL, NULL, 0,
                                                     NULL, auth_user, auth_pass,
                                                     use, use_count, true,
                                                     result, true, "rss",
                                                      P4_CONFIG_HTTP_MAX_BODY_BYTES);
            if (error == ESP_OK) {
                return ESP_OK;
            }
            if (error != ESP_ERR_TIMEOUT &&
                !(error == ESP_ERR_NOT_FOUND && result != NULL &&
                  result->http_status >= 500 && result->http_status < 600)) {
                return error;
            }
            if (i + 1 < attempts && P4_CONFIG_HTTP_RETRY_DELAY_MS > 0) {
                vTaskDelay(pdMS_TO_TICKS(P4_CONFIG_HTTP_RETRY_DELAY_MS));
            }
        }
        return error;
    }
}

/* ========================================================================
 * COOKIE JAR
 * ======================================================================== */

/* Cookie jar lives in PSRAM, allocated on first use, NOT in .bss (internal
 * RAM is the scarce boot resource; see ai-context.md). */
static networking_cookie_t *s_cookies = NULL;
static int s_cookie_count = 0;
static bool s_cookie_capture = true;
static bool s_cookie_dirty = false;

/* Lazily allocate the cookie jar (PSRAM-first, internal fallback). */
static networking_cookie_t *networking_cookies_ensure(void)
{
    if (s_cookies == NULL) {
        s_cookies = p4heap_calloc_any(P4_CONFIG_HTTP_COOKIE_MAX, sizeof(*s_cookies));
    }
    return s_cookies;
}

/** strlcpy-style bounded copy (NUL-terminated, never overflows @p cap). */
static void networking_copy_capped(char *dst, size_t cap, const char *src)
{
    size_t len;

    if (dst == NULL || cap == 0) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    len = strlen(src);
    if (len >= cap) {
        len = cap - 1;
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
}

/** Lowercase a host string in place and strip a leading '.' (domain form). */
static void networking_host_normalize(char *host)
{
    char *src = host;
    char *dst = host;

    while (*src != '\0') {
        *dst++ = (char)tolower((unsigned char)*src);
        src++;
    }
    *dst = '\0';
    if (host[0] == '.') {
        memmove(host, host + 1, strlen(host));
    }
}

/** Extract the authority host from a URL (no userinfo, no port, lowercased). */
static void networking_http_extract_host(const char *url, char *out, size_t out_size)
{
    const char *authority;
    const char *end;
    const char *at;
    const char *colon;

    out[0] = '\0';
    if (url == NULL || out_size == 0) {
        return;
    }
    authority = strstr(url, "://");
    authority = (authority != NULL) ? authority + 3 : url;
    end = authority;
    while (*end != '\0' && *end != '/' && *end != '?' && *end != '#') {
        end++;
    }
    at = memchr(authority, '@', (size_t)(end - authority));
    if (at != NULL) {
        authority = at + 1;
    }
    /* IPv6 literals keep their brackets; a port is stripped for IPv4/host. */
    colon = memchr(authority, ':', (size_t)(end - authority));
    if (colon != NULL && authority[0] != '[') {
        end = colon;
    }
    {
        size_t len = (size_t)(end - authority);
        if (len >= out_size) {
            len = out_size - 1;
        }
        memcpy(out, authority, len);
        out[len] = '\0';
    }
    networking_host_normalize(out);
}

/** True when @p host is in @p domain's scope (exact or a subdomain). */
static bool networking_host_in_domain(const char *host, const char *domain)
{
    size_t host_len;
    size_t domain_len;

    if (host == NULL || domain == NULL || domain[0] == '\0') {
        return false;
    }
    if (strcasecmp(host, domain) == 0) {
        return true;
    }
    host_len = strlen(host);
    domain_len = strlen(domain);
    if (host_len > domain_len && host[host_len - domain_len - 1] == '.' &&
        strcasecmp(host + host_len - domain_len, domain) == 0) {
        return true;
    }
    return false;
}

static int networking_cookie_find(const char *domain, const char *name)
{
    int i;

    for (i = 0; i < s_cookie_count; i++) {
        if (strcasecmp(s_cookies[i].name, name) == 0 &&
            strcasecmp(s_cookies[i].domain, domain) == 0) {
            return i;
        }
    }
    return -1;
}

void networking_http_cookie_clear(void)
{
    networking_cookie_t *jar = networking_cookies_ensure();
    if (jar != NULL) {
        memset(jar, 0, sizeof(*jar) * P4_CONFIG_HTTP_COOKIE_MAX);
    }
    s_cookie_count = 0;
    s_cookie_dirty = true;
}

bool networking_http_cookie_take_dirty(void)
{
    bool was = s_cookie_dirty;
    s_cookie_dirty = false;
    return was;
}

int networking_http_cookie_count(void)
{
    return s_cookie_count;
}

bool networking_http_cookie_at(int index, networking_cookie_t *out)
{
    if (index < 0 || index >= s_cookie_count || out == NULL ||
        s_cookies == NULL) {
        return false;
    }
    *out = s_cookies[index];
    return true;
}

bool networking_cookie_is_expired(const networking_cookie_t *cookie,
                                  uint32_t now)
{
    return cookie != NULL && cookie->expires_ts != 0 &&
           cookie->expires_ts <= now;
}

bool networking_http_cookie_add(const char *domain, const char *name,
                                const char *value, uint32_t expires_ts)
{
    networking_cookie_t *jar = networking_cookies_ensure();
    char norm_domain[sizeof(jar->domain)];
    int index;

    if (jar == NULL || name == NULL || name[0] == '\0' || domain == NULL) {
        return false;
    }
    snprintf(norm_domain, sizeof(norm_domain), "%s", domain);
    networking_host_normalize(norm_domain);
    if (norm_domain[0] == '\0') {
        return false;
    }

    index = networking_cookie_find(norm_domain, name);
    if (index < 0) {
        if (s_cookie_count >= P4_CONFIG_HTTP_COOKIE_MAX) {
            /* Evict the oldest slot so a long session keeps the most recent
             * cookies rather than silently dropping new ones. The count stays
             * at the cap: the freed last slot is about to be overwritten. */
            memmove(&jar[0], &jar[1], sizeof(*jar) * (P4_CONFIG_HTTP_COOKIE_MAX - 1));
            index = P4_CONFIG_HTTP_COOKIE_MAX - 1;
        } else {
            index = s_cookie_count++;
        }
    }
    snprintf(jar[index].domain, sizeof(jar[index].domain), "%s", norm_domain);
    snprintf(jar[index].name, sizeof(jar[index].name), "%s", name);
    snprintf(jar[index].value, sizeof(jar[index].value), "%s",
             value != NULL ? value : "");
    jar[index].expires_ts = expires_ts;
    s_cookie_dirty = true;
    return true;
}

bool networking_http_cookie_remove(const char *domain, const char *name)
{
    char norm_domain[128];
    int index;

    if (s_cookies == NULL || domain == NULL || name == NULL) {
        return false;
    }
    snprintf(norm_domain, sizeof(norm_domain), "%s", domain);
    networking_host_normalize(norm_domain);
    index = networking_cookie_find(norm_domain, name);
    if (index < 0) {
        return false;
    }
    memmove(&s_cookies[index], &s_cookies[index + 1],
            sizeof(*s_cookies) * (size_t)(s_cookie_count - index - 1));
    s_cookie_count--;
    memset(&s_cookies[s_cookie_count], 0, sizeof(*s_cookies));
    s_cookie_dirty = true;
    return true;
}

void networking_http_cookie_set_capture(bool on)
{
    s_cookie_capture = on;
}

/** Store one `Set-Cookie` header value for @p host. Public so the command
 *  layer can feed persisted cookies through the exact same parsing rules.
 *  Returns true when a cookie was stored, false when it was deleted or
 *  ignored. */
bool networking_http_cookie_store_header(const char *host, const char *header)
{
    char work[400];
    char name[64];
    char value[256];
    char cookie_domain[128];
    char *attr;
    char *sep;
    char *end;
    bool deleted = false;
    uint32_t expires_ts = 0;

    if (host == NULL || header == NULL || header[0] == '\0') {
        return false;
    }
    snprintf(work, sizeof(work), "%s", header);

    /* Split "name=value; attr; attr..." */
    sep = strchr(work, '=');
    if (sep == NULL) {
        return false;
    }
    end = strpbrk(work, ";");
    if (end != NULL) {
        *end = '\0';
    }
    {
        char *n = work;
        char *v = sep + 1;
        while (*n == ' ') n++;
        *sep = '\0';
        /* Trim trailing space on the name. */
        {
            char *tail = n + strlen(n);
            while (tail > n && tail[-1] == ' ') *--tail = '\0';
        }
        while (*v == ' ') v++;
        networking_copy_capped(name, sizeof(name), n);
        networking_copy_capped(value, sizeof(value), v);
    }
    if (end != NULL) {
        *end = ';';
    }

    networking_copy_capped(cookie_domain, sizeof(cookie_domain), host);

    /* Attribute pass. */
    if (end != NULL) {
        attr = end + 1;
        while (attr != NULL && *attr != '\0') {
            char *next = strchr(attr, ';');
            char *pair;

            if (next != NULL) {
                *next = '\0';
            }
            while (*attr == ' ') attr++;
            pair = attr;
            if (strncasecmp(pair, "domain=", 7) == 0) {
                const char *d = pair + 7;
                while (*d == ' ') d++;
                networking_copy_capped(cookie_domain, sizeof(cookie_domain), d);
                networking_host_normalize(cookie_domain);
                /* RFC 6265 section 5.3: a Domain attribute the request host
                 * does not domain-match is ignored. Without this a server can
                 * plant a cookie for an unrelated domain (cross-domain cookie
                 * injection). */
                if (!networking_host_in_domain(host, cookie_domain)) {
                    return false;
                }
            } else if (strncasecmp(pair, "max-age=", 8) == 0) {
                long age = strtol(pair + 8, NULL, 10);
                if (age <= 0) {
                    deleted = true;
                } else {
                    expires_ts = (uint32_t)((uint64_t)time(NULL) + (uint64_t)age);
                }
            } else if (strncasecmp(pair, "expires=", 8) == 0 &&
                       strstr(pair + 8, "1970") != NULL) {
                /* The conventional delete date (Unix epoch) drops the cookie;
                 * we do not track far-future expiry precisely. */
                deleted = true;
            }
            attr = (next != NULL) ? next + 1 : NULL;
        }
    }

    if (deleted) {
        (void)networking_http_cookie_remove(cookie_domain, name);
        return false;   /* a delete is not a store */
    }
    networking_http_cookie_add(cookie_domain, name, value, expires_ts);
    return true;
}

/** esp_http_client event handler: capture Set-Cookie headers as they arrive and
 *  count Location headers. `user_data` is the per-request networking_http_ctx_t
 *  set by the caller; the request host scopes the cookie jar. */
/** Record one response header into the per-request context (bounded copy). */
static void networking_http_record_header(networking_http_ctx_t *ctx,
                                          const char *key, const char *value)
{
    if (ctx == NULL || key == NULL || value == NULL) {
        return;
    }
    if (strcasecmp(key, "Content-Type") == 0) {
        snprintf(ctx->content_type, sizeof(ctx->content_type), "%s", value);
    } else if (strcasecmp(key, "ETag") == 0) {
        snprintf(ctx->etag, sizeof(ctx->etag), "%s", value);
    } else if (strcasecmp(key, "Location") == 0) {
        snprintf(ctx->location, sizeof(ctx->location), "%s", value);
    } else if (strcasecmp(key, "Content-Encoding") == 0) {
        snprintf(ctx->content_encoding, sizeof(ctx->content_encoding), "%s", value);
    } else if (strcasecmp(key, "Last-Modified") == 0) {
        snprintf(ctx->last_modified, sizeof(ctx->last_modified), "%s", value);
    } else if (strcasecmp(key, "Cache-Control") == 0) {
        snprintf(ctx->cache_control, sizeof(ctx->cache_control), "%s", value);
    }
}

static esp_err_t networking_http_event_handler(esp_http_client_event_t *evt)
{
    networking_http_ctx_t *ctx;

    if (evt == NULL || evt->event_id != HTTP_EVENT_ON_HEADER ||
        evt->header_key == NULL) {
        return ESP_OK;
    }
    ctx = (networking_http_ctx_t *)evt->user_data;
    if (ctx != NULL && strcasecmp(evt->header_key, "Location") == 0 &&
        ctx->redirects < NETWORKING_HTTP_MAX_REDIRECTS) {
        ctx->redirects++;
    }
    networking_http_record_header(ctx, evt->header_key, evt->header_value);
    if (s_cookie_capture && evt->header_value != NULL &&
        strcasecmp(evt->header_key, "Set-Cookie") == 0 && ctx != NULL) {
        networking_http_cookie_store_header(ctx->host, evt->header_value);
    }
    return ESP_OK;
}

/** Set a Cookie request header built from the jar (matching @p host). */
static void networking_http_apply_cookies(esp_http_client_handle_t client,
                                          const char *host)
{
    char header[600];
    size_t used = 0;
    uint32_t now = (uint32_t)time(NULL);
    int i;

    if (client == NULL || s_cookies == NULL || s_cookie_count == 0) {
        return;
    }
    header[0] = '\0';
    for (i = 0; i < s_cookie_count; i++) {
        int written;

        if (!networking_host_in_domain(host, s_cookies[i].domain)) {
            continue;
        }
        /* An expired cookie is never replayed. */
        if (networking_cookie_is_expired(&s_cookies[i], now)) {
            continue;
        }
        written = snprintf(header + used, sizeof(header) - used, "%s%s=%s",
                           used > 0 ? "; " : "", s_cookies[i].name,
                           s_cookies[i].value);
        if (written < 0 || (size_t)written >= sizeof(header) - used) {
            break;
        }
        used += (size_t)written;
    }
    if (used > 0) {
        esp_http_client_set_header(client, "Cookie", header);
    }
}

/* ========================================================================
 * FORM SUBMISSION
 * ======================================================================== */

esp_err_t networking_http_post_form(const char *url,
                                     const networking_form_field_t *fields,
                                     size_t field_count,
                                     networking_http_result_t *result)
{
    /* A zero-field form is legal (an empty POST body), so fields may be NULL
     * only when there are no fields. */
    if (url == NULL || (fields == NULL && field_count > 0) || result == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (field_count > P4_CONFIG_HTTP_FORM_FIELDS_MAX) {
        return ESP_ERR_INVALID_SIZE;
    }

    /* Build urlencoded body. */
    size_t body_buf_size = field_count > 0 ? field_count * 512 : 1;
    char *body_buf = heap_caps_malloc(body_buf_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (body_buf == NULL) {
        return ESP_ERR_NO_MEM;
    }

    size_t pos = 0;
    for (size_t i = 0; i < field_count && pos < body_buf_size - 4; i++) {
        if (i > 0) {
            body_buf[pos++] = '&';
        }
        /* Simple copy (no URL encoding for now — callers must encode). */
        size_t name_len = strlen(fields[i].name);
        size_t val_len = strlen(fields[i].value);
        if (pos + name_len + 1 + val_len < body_buf_size) {
            memcpy(body_buf + pos, fields[i].name, name_len);
            pos += name_len;
            body_buf[pos++] = '=';
            memcpy(body_buf + pos, fields[i].value, val_len);
            pos += val_len;
        }
    }
    body_buf[pos] = '\0';

    esp_err_t err = networking_http_request_internal(HTTP_METHOD_POST, url,
                                                     "application/x-www-form-urlencoded",
                                                     (const uint8_t *)body_buf, pos,
                                                     NULL, NULL, NULL, NULL, 0, false,
                                                     result, false, "httpget",
                                                      P4_CONFIG_HTTP_MAX_BODY_BYTES);

    /* Clear sensitive body from memory. */
    memset(body_buf, 0, body_buf_size);
    heap_caps_free(body_buf);
    return err;
}

/* ========================================================================
 * STREAMING HTTP
 * ======================================================================== */

static esp_err_t networking_http_stream_impl(const char *url,
                                             const networking_http_header_t *headers,
                                             size_t header_count,
                                             networking_stream_cb cb, void *ctx)
{
    esp_http_client_config_t http_config = {0};
    esp_http_client_handle_t client = NULL;
    uint8_t *chunk_buf = NULL;
    networking_http_ctx_t http_ctx;
    esp_err_t error = ESP_FAIL;
    size_t i;

    if (url == NULL || url[0] == '\0' || cb == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!networking_http_url_is_supported(url)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!networking_wifi_is_connected()) {
        return ESP_ERR_INVALID_STATE;
    }

    http_config.url = url;
    /* Same Basic-auth contract as the buffered GET: a `user:pass@` prefix sends
     * the Authorization header (esp_http_client parses the userinfo). */
    if (networking_http_url_has_userinfo(url)) {
        http_config.auth_type = HTTP_AUTH_TYPE_BASIC;
    }
    http_config.timeout_ms = P4_CONFIG_HTTP_TIMEOUT_MS;
    http_config.buffer_size = P4_CONFIG_HTTP_STREAM_CHUNK;
    http_config.buffer_size_tx = 1024;
    http_config.user_agent = P4_CONFIG_HTTP_USER_AGENT;
    memset(&http_ctx, 0, sizeof(http_ctx));
    http_config.disable_auto_redirect = !P4_CONFIG_HTTP_FOLLOW_REDIRECTS;
    http_config.max_redirection_count = P4_CONFIG_HTTP_FOLLOW_REDIRECTS
                                            ? NETWORKING_HTTP_MAX_REDIRECTS : 0;
    networking_http_extract_host(url, http_ctx.host, sizeof(http_ctx.host));
    http_config.user_data = &http_ctx;
    http_config.event_handler = networking_http_event_handler;

    if (strncmp(url, "https://", 8) == 0) {
        if (certs_is_loaded()) {
            http_config.use_global_ca_store = true;
        } else {
            http_config.crt_bundle_attach = esp_crt_bundle_attach;
        }
    }

    chunk_buf = heap_caps_malloc(P4_CONFIG_HTTP_STREAM_CHUNK, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (chunk_buf == NULL) {
        return ESP_ERR_NO_MEM;
    }

    client = esp_http_client_init(&http_config);
    if (client == NULL) {
        heap_caps_free(chunk_buf);
        return ESP_ERR_NO_MEM;
    }

    /* Extra request headers (e.g. `Range: bytes=N-` for a resumed download). */
    for (i = 0; i < header_count && headers != NULL; i++) {
        if (headers[i].name != NULL && headers[i].value != NULL) {
            (void)esp_http_client_set_header(client, headers[i].name, headers[i].value);
        }
    }

    networking_appendf(SH_PROMPT "httpget:" SH_RST " streaming " SH_VAL "%s" SH_RST "\n", url);

    networking_http_apply_cookies(client, http_ctx.host);

    error = esp_http_client_open(client, 0);
    if (error != ESP_OK) {
        goto cleanup;
    }

    {
        int64_t remote_length = esp_http_client_fetch_headers(client);
        int total = (remote_length > 0) ? (int)remote_length : 0;
        int total_read = 0;
        int status = esp_http_client_get_status_code(client);

        /* The streaming API reports status through its return code: never
         * hand a 4xx/5xx error page to the sink as if it were the body. */
        if (status < 200 || status >= 300) {
            networking_appendf(SH_ERR "httpget:" SH_RST
                               " server returned HTTP status " SH_NUM "%d" SH_RST "\n",
                               status);
            error = ESP_ERR_NOT_FOUND;
            goto cleanup;
        }

        while (true) {
            int chunk_read = esp_http_client_read(client, (char *)chunk_buf,
                                                   P4_CONFIG_HTTP_STREAM_CHUNK);
            if (chunk_read < 0) {
                error = ESP_FAIL;
                goto cleanup;
            }
            if (chunk_read == 0) {
                break;
            }
            total_read += chunk_read;
            esp_err_t cb_err = cb(chunk_buf, (size_t)chunk_read, (size_t)total, ctx);
            if (cb_err != ESP_OK) {
                error = cb_err;
                goto cleanup;
            }
        }
        error = ESP_OK;
    }

cleanup:
    if (client != NULL) {
        esp_http_client_cleanup(client);
    }
    if (chunk_buf != NULL) {
        heap_caps_free(chunk_buf);
    }
    return error;
}

esp_err_t networking_http_get_stream(const char *url, networking_stream_cb cb,
                                      void *ctx)
{
    return networking_http_stream_impl(url, NULL, 0, cb, ctx);
}

esp_err_t networking_http_get_stream_ex(const char *url,
                                         const networking_http_header_t *headers,
                                         size_t header_count,
                                         networking_stream_cb cb, void *ctx)
{
    if (headers == NULL && header_count > 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (header_count > NETWORKING_HTTP_MAX_EXTRA_HEADERS) {
        return ESP_ERR_INVALID_SIZE;
    }
    return networking_http_stream_impl(url, headers, header_count, cb, ctx);
}

/** Skip leading spaces/tabs and a UTF-8 BOM. */
static const char *networking_skip_ws(const char *s)
{
    if (s == NULL) {
        return NULL;
    }
    if ((unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) {
        s += 3;
    }
    while (*s == ' ' || *s == '\t' || *s == '\r') {
        s++;
    }
    return s;
}

esp_err_t networking_time_detect(int *offset_seconds_out, char *iana_out, size_t iana_size)
{
    static const char k_url[] = P4_CONFIG_TIMEZONE_URL;
    networking_http_result_t res;
    char *body;
    char line[64];
    size_t line_len = 0;
    int parsed_offset = 0;
    bool have_offset = false;
    size_t i;

    if (offset_seconds_out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    if (networking_http_get_internal(k_url, &res, true) != ESP_OK) {
        return ESP_FAIL;
    }

    /* The /line/ endpoint emits one value per line (timezone name, then the
     * UTC offset in seconds). Field order is not guaranteed, so classify each
     * non-empty line: a leading sign/digit is the offset, otherwise the name. */
    body = (char *)res.body;
    for (i = 0; i <= res.body_size; i++) {
        char c = (i < res.body_size) ? body[i] : '\n';

        if (c != '\n' && c != '\r') {
            if (line_len + 1 < sizeof(line)) {
                line[line_len++] = c;
            }
            continue;
        }
        line[line_len] = '\0';
        line_len = 0;

        {
            const char *v = networking_skip_ws(line);
            if (v == NULL || v[0] == '\0') {
                continue;
            }
            if ((v[0] == '-' || v[0] == '+' || (v[0] >= '0' && v[0] <= '9'))) {
                char *end = NULL;
                long seconds = strtol(v, &end, 10);
                if (end != NULL && *networking_skip_ws(end) == '\0') {
                    /* Plausible UTC offset: -12h .. +14h. */
                    if (seconds >= -12 * 3600 && seconds <= 14 * 3600) {
                        parsed_offset = (int)seconds;
                        have_offset = true;
                    }
                }
            } else if (iana_out != NULL && iana_size > 0) {
                snprintf(iana_out, iana_size, "%s", v);
            }
        }
    }

    networking_http_result_free(&res);

    if (!have_offset) {
        return ESP_ERR_NOT_FOUND;
    }
    *offset_seconds_out = parsed_offset;
    return ESP_OK;
}

void networking_wifi_set_boot_credentials(const char *ssid, const char *password)
{
#if NETWORKING_WIFI_RUNTIME_ENABLED
    char masked[NETWORKING_WIFI_SSID_BYTES + 16];
    char ssid_copy[NETWORKING_WIFI_SSID_BYTES];
    char pass_copy[NETWORKING_WIFI_PASSWORD_BYTES];

    if (ssid == NULL) {
        ssid = "";
    }
    if (password == NULL) {
        password = "";
    }

    /* The CONFIG.SYS parser calls this once for WIFI_SSID= and once for
     * WIFI_PASSWORD=. Update the field that was actually provided and keep the
     * other, so the pair is assembled across the two directives. An empty ssid
     * with an empty password clears the whole target. */
    wifi_lock();
    if (ssid[0] != '\0') {
        snprintf(s_wifi_target_ssid, sizeof(s_wifi_target_ssid), "%s", ssid);
    }
    if (password[0] != '\0') {
        snprintf(s_wifi_target_password, sizeof(s_wifi_target_password), "%s", password);
    }
    if (ssid[0] == '\0' && password[0] == '\0') {
        s_wifi_target_ssid[0] = '\0';
        s_wifi_target_password[0] = '\0';
    }
    snprintf(ssid_copy, sizeof(ssid_copy), "%s", s_wifi_target_ssid);
    snprintf(pass_copy, sizeof(pass_copy), "%s", s_wifi_target_password);
    if (ssid_copy[0] != '\0') {
        s_wifi_connect_requested = true;
        s_wifi_autoretry = true;
        s_wifi_connected = false;
        snprintf(masked, sizeof(masked), "%s ********", ssid_copy);
        networking_schedulef_ansi("@C[wifi]@R @Gboot credentials set@R for @W%s@R\n", masked);
    } else {
        s_wifi_connect_requested = false;
        s_wifi_autoretry = false;
        networking_schedulef_ansi("@C[wifi]@R @Kboot target cleared@R\n");
    }
    wifi_unlock();

    /* Seed the persistent known-network list from CONFIG.SYS when a target
     * SSID is configured and the SD card is present. Fully safe if absent. */
    if (ssid_copy[0] != '\0' && P4_CONFIG_WIFI_KNOWN_AUTOSAVE) {
        (void)networking_wifi_known_upsert(ssid_copy, pass_copy, -1, false);
    }
#endif
}

void networking_wifi_set_boot_autoconnect(bool enabled)
{
#if NETWORKING_WIFI_RUNTIME_ENABLED
    wifi_lock();
    s_wifi_boot_autoconnect = enabled;
    wifi_unlock();
    networking_schedulef_ansi("@C[wifi]@R @Gboot autoconnect policy@R set to @W%s@R\n", enabled ? "ON" : "OFF");
#endif
}

bool networking_wifi_get_boot_autoconnect(void)
{
#if NETWORKING_WIFI_RUNTIME_ENABLED
    bool enabled;

    wifi_lock();
    enabled = s_wifi_boot_autoconnect;
    wifi_unlock();
    return enabled;
#else
    return true;
#endif
}

void networking_wifi_diag(void)
{
#if NETWORKING_WIFI_RUNTIME_ENABLED
    networking_wifi_background_request_t request = {
        .start_runtime = (s_wifi_state != NETWORKING_WIFI_STATE_STARTED),
        .connect_with_defaults = false,
        .run_diagnostic = true,
    };

    snprintf(request.origin, sizeof(request.origin), "%s", "diag");
    (void)networking_wifi_begin_background_request(&request);
#endif
}

/**
 * `wifi throughput tx <host> [port=N] [mb=N] [udp]`
 * `wifi throughput rx [port=N] [mb=N] [udp]`
 *
 * Runs the netbench probe on the command worker (blocking) and prints the
 * measured rate. The host endpoint is `tools/wifi_bench.py`. Used to compare
 * the ESP-Hosted SDIO transport at the negotiated clock (see the 40 MHz trial
 * in changelog v0.38.0).
 */
static esp_err_t networking_wifi_throughput(int argc, char **argv)
{
    netbench_config_t cfg;
    netbench_result_t result;
    esp_err_t error;
    int i;

    if (argc < 3) {
        goto usage;
    }

    memset(&cfg, 0, sizeof(cfg));
    cfg.port = P4_CONFIG_WIFI_BENCH_PORT;
    cfg.megabytes = P4_CONFIG_WIFI_BENCH_DEFAULT_MB;
    cfg.timeout_ms = P4_CONFIG_WIFI_BENCH_TIMEOUT_MS;

    if (strutil_text_equals_ignore_case(argv[2], "tx")) {
        cfg.direction = NETBENCH_DIR_TX;
        if (argc < 4) {
            goto usage;
        }
        cfg.host = argv[3];
        i = 4;
    } else if (strutil_text_equals_ignore_case(argv[2], "rx")) {
        cfg.direction = NETBENCH_DIR_RX;
        i = 3;
    } else {
        goto usage;
    }

    for (; i < argc; i++) {
        const char *a = argv[i];

        if (strutil_text_equals_ignore_case(a, "udp")) {
            cfg.udp = true;
        } else if (strncasecmp(a, "port=", 5) == 0) {
            long v = strtol(a + 5, NULL, 10);

            if (v < 1 || v > 65535) {
                goto usage;
            }
            cfg.port = (uint16_t)v;
        } else if (strncasecmp(a, "mb=", 3) == 0) {
            long v = strtol(a + 3, NULL, 10);

            if (v < 1 || v > P4_CONFIG_WIFI_BENCH_MAX_MB) {
                goto usage;
            }
            cfg.megabytes = (uint32_t)v;
        } else {
            goto usage;
        }
    }

    if (!networking_wifi_is_connected()) {
        networking_appendf("@Cwifi:@R @yconnect to a network before running the throughput bench@R\n");
        return ESP_ERR_INVALID_STATE;
    }

    if (cfg.direction == NETBENCH_DIR_TX) {
        networking_appendf("@Cwifi throughput:@R %s%s %s %u MiB on port %u ...\n",
                           "tx ", cfg.udp ? "udp" : "tcp", cfg.host,
                           (unsigned)cfg.megabytes, (unsigned)cfg.port);
    } else {
        networking_appendf("@Cwifi throughput:@R %s%s %u MiB on port %u ...\n",
                           "rx ", cfg.udp ? "udp" : "tcp",
                           (unsigned)cfg.megabytes, (unsigned)cfg.port);
    }

    error = netbench_run(&cfg, &result);
    if (error == ESP_OK) {
        if (cfg.udp) {
            networking_appendf("@G  UDP: %.2f Mbit/s (%llu bytes, %u datagrams, %u ms)@R\n",
                               result.mbps, (unsigned long long)result.bytes,
                               (unsigned)result.datagrams, (unsigned)result.elapsed_ms);
        } else {
            networking_appendf("@G  TCP: %.2f Mbit/s (%llu bytes, %u ms)@R\n",
                               result.mbps, (unsigned long long)result.bytes,
                               (unsigned)result.elapsed_ms);
        }
    } else {
        networking_appendf("@R  bench failed: %s (%llu/%llu bytes in %u ms)@R\n",
                           esp_err_to_name(error),
                           (unsigned long long)result.bytes,
                           (unsigned long long)((uint64_t)cfg.megabytes * 1024u * 1024u),
                           (unsigned)result.elapsed_ms);
    }

    return error;

usage:
    networking_appendf("@yUsage: wifi throughput tx <host> [port=N] [mb=N] [udp]@R\n");
    networking_appendf("@y       wifi throughput rx [port=N] [mb=N] [udp]@R\n");
    return ESP_ERR_INVALID_ARG;
}

esp_err_t networking_handle_wifi_command(char *command)
{
    /* The widest accepted form is `wifi connect <ssid> <pass> [bssid=...]
     * [channel=N] [fast|allchan] [clearfast] [dwell=min:max]` = 9 tokens, so
     * keep headroom above every current verb (the earlier `argv[6]` silently
     * dropped the trailing `udp` of the throughput bench). */
    char *argv[12];
    int argc = strutil_split_args(command, argv, 12);

    if (argc <= 1 || strutil_text_equals_ignore_case(argv[1], "help")) {
        networking_appendf("@Y@BWi-Fi Commands:@R\n");
        networking_appendf("  @Gwifi status@R                 Full association and IP report (SSID/BSSID/PHY/DNS)\n");
        networking_appendf("  @Gwifi scan@R                   Scan for nearby SSIDs, sorted by RSSI\n");
        networking_appendf("  @Gwifi scan /b@R                Bare scan output (names only, redirectable)\n");
        networking_appendf("  @Gwifi diag@R                   Run a diagnostic status + scan report in the transcript\n");
        networking_appendf("  @Gwifi hwdiag@R                 C6 radio state dump (mode/channel/country/ps/protocol/config)\n");
        networking_appendf("  @Gwifi lastscan@R               Show the driver's leftover AP list WITHOUT starting a scan\n");
        networking_appendf("  @Gwifi throughput tx@R @T<host>@R [port=N] [mb=N] [udp]  Send bench, Mbit/s\n");
        networking_appendf("  @Gwifi throughput rx@R [port=N] [mb=N] [udp]              Receive bench, Mbit/s\n");
        networking_appendf("  @Gwifi connect@R                Connect using the sdkconfig default or the preferred known network\n");
        networking_appendf("  @Gwifi connect@R @T<ssid>@R @T<pass>@R  Connect using runtime credentials\n");
        networking_appendf("  @Gwifi connect@R @T<ssid>@R @T<pass>@R [bssid=..] [channel=N] [fast|allchan] [clearfast] [dwell=min:max]\n");
        networking_appendf("  @Gwifi disconnect@R             Disconnect the current station session\n");
        networking_appendf("  @Gwifi known@R                  Show saved networks (SSIDs only; SD known-list)\n");
        networking_appendf("  @Gwifi save@R [@T<ssid>@R]      Save the connected (or given) network to the known-list\n");
        networking_appendf("  @Gwifi forget@R @T<ssid>@R      Forget one saved network (@Gforget all@R clears)\n");
        networking_appendf("  @Gwifi preferred@R @T<ssid>@R  Mark a saved network as preferred for auto-connect\n");
        networking_appendf("  @Gping@R @T<host>@R [@T<count>@R]         Classic ICMP ping (sets ERRORLEVEL)\n");
        networking_appendf("  @Gdns@R @T<hostname>@R            Resolve A records (alias: nslookup)\n");
        networking_appendf("  @KWi-Fi now starts in the background on normal boot and after successful c6ota restore@R\n");
        networking_appendf("  @Kwifi connect passwords are masked in transcript history and not stored in command recall@R\n");
        return ESP_OK;
    }

    if (strutil_text_equals_ignore_case(argv[1], "status")) {
        networking_wifi_status();
        return ESP_OK;
    }

    if (strutil_text_equals_ignore_case(argv[1], "scan")) {
        bool bare = false;

        /* Parse the optional `wifi scan [/b]` argument. A leading `/b`
         * selects the bare machine-readable form; the result cap always comes
         * from P4_CONFIG_WIFI_SCAN_LIMIT. */
        if (argc > 2) {
            if (argc == 3 && argv[2][0] == '/' &&
                (argv[2][1] == 'b' || argv[2][1] == 'B') &&
                argv[2][2] == '\0') {
                bare = true;
            } else {
                networking_appendf("@yUsage: wifi scan [/b]@R\n");
                return ESP_ERR_INVALID_ARG;
            }
        }
        networking_wifi_scan(bare);
        return ESP_OK;
    }

    if (strutil_text_equals_ignore_case(argv[1], "diag")) {
        networking_wifi_diag();
        return ESP_OK;
    }

    if (strutil_text_equals_ignore_case(argv[1], "hwdiag")) {
        networking_wifi_hwdiag();
        return ESP_OK;
    }

    if (strutil_text_equals_ignore_case(argv[1], "lastscan")) {
        networking_wifi_lastscan();
        return ESP_OK;
    }

    if (strutil_text_equals_ignore_case(argv[1], "throughput") ||
        strutil_text_equals_ignore_case(argv[1], "bench")) {
        return networking_wifi_throughput(argc, argv);
    }

#if P4_CONFIG_PORTAL_ENABLE
    if (strutil_text_equals_ignore_case(argv[1], "setup")) {
        if (argc >= 3 && strutil_text_equals_ignore_case(argv[2], "on")) {
            esp_err_t error;

            /* Serialize against the background boot init: starting the AP
             * mid-init races esp_wifi_init and fails or wedges. */
            if (!wifi_try_claim_init_task()) {
                networking_appendf("wifi: initialization is already in progress\n");
                return ESP_ERR_INVALID_STATE;
            }
            error = portal_start();
            wifi_release_init_task();

            if (error == ESP_OK) {
                networking_appendf("@Gwifi:@R captive portal @Gactive@R - connect to "
                                  "@W%s@R and visit http://192.168.4.1\n",
                                  P4_CONFIG_PORTAL_AP_SSID);
            } else {
                networking_appendf("@Cwifi:@R portal start failed (@y%s@R)\n",
                                  esp_err_to_name(error));
            }
            return error;
        }
        if (argc >= 3 && strutil_text_equals_ignore_case(argv[2], "off")) {
            if (!wifi_try_claim_init_task()) {
                networking_appendf("wifi: initialization is already in progress\n");
                return ESP_ERR_INVALID_STATE;
            }
            portal_stop();
            wifi_release_init_task();
            networking_appendf("@Gwifi:@R captive portal @Mstopped@R\n");
            return ESP_OK;
        }
        if (portal_is_active()) {
            networking_appendf("@Gwifi:@R captive portal @Gactive@R - SSID "
                              "@W%s@R, http://192.168.4.1\n", P4_CONFIG_PORTAL_AP_SSID);
        } else {
            networking_appendf("@Gwifi:@R captive portal @Minactive@R\n");
        }
        return ESP_OK;
    }
#endif

    if (strutil_text_equals_ignore_case(argv[1], "disconnect")) {
        networking_wifi_disconnect();
        return ESP_OK;
    }

    if (strutil_text_equals_ignore_case(argv[1], "connect")) {
        networking_wifi_connect_options_t options = { 0 };

        /* -1 keeps the historical all-channel connect default. */
        options.scan_method = -1;

        if (argc == 2) {
            if (!networking_wifi_defaults_available()) {
                /* No sdkconfig profile: reconnect to the preferred SD
                 * known-list entry (set with `wifi save` / `wifi preferred`). */
                networking_wifi_known_entry_t known;

                if (networking_wifi_known_preferred(&known)) {
                    if (s_wifi_state == NETWORKING_WIFI_STATE_STARTED) {
                        (void)networking_wifi_connect_with_credentials(known.ssid, known.password);
                    } else {
                        networking_appendf("@Cwifi:@R @Nstarting stack on demand@R\n");
                        (void)networking_wifi_begin_connect_request(known.ssid, known.password, false, NULL);
                    }
                    return ESP_OK;
                }
                networking_appendf("@Cwifi:@R @yno sdkconfig default and no known network; use `wifi connect <ssid> <pass>`@R\n");
                return ESP_ERR_INVALID_STATE;
            }

            if (s_wifi_state == NETWORKING_WIFI_STATE_STARTED) {
                (void)networking_wifi_connect_with_credentials(CONFIG_P4MINISHELL_WIFI_DEFAULT_SSID,
                                                               CONFIG_P4MINISHELL_WIFI_DEFAULT_PASSWORD);
            } else {
                networking_appendf("@Cwifi:@R @Nstarting stack on demand@R\n");
                (void)networking_wifi_begin_connect_request(NULL, NULL, true, NULL);
            }
            return ESP_OK;
        }

        if (argc >= 4) {
            int index;

            /* Optional trailing tuning tokens; none keeps the old behaviour. */
            for (index = 4; index < argc; index++) {
                const char *token = argv[index];

                if (strncasecmp(token, "bssid=", 6) == 0) {
                    if (!networking_wifi_parse_bssid(token + 6, options.bssid)) {
                        goto connect_usage;
                    }
                    options.bssid_set = true;
                } else if (strncasecmp(token, "channel=", 8) == 0) {
                    char *end = NULL;
                    long value = strtol(token + 8, &end, 10);

                    if (end == token + 8 || *end != '\0' || value < 1 || value > 14) {
                        goto connect_usage;
                    }
                    options.channel = (uint8_t)value;
                } else if (strutil_text_equals_ignore_case(token, "fast")) {
                    options.scan_method = WIFI_FAST_SCAN;
                } else if (strutil_text_equals_ignore_case(token, "allchan")) {
                    options.scan_method = WIFI_ALL_CHANNEL_SCAN;
                } else if (strutil_text_equals_ignore_case(token, "clearfast")) {
                    options.clear_fast_connect = true;
                } else if (strncasecmp(token, "dwell=", 6) == 0) {
                    if (!networking_wifi_parse_dwell(token + 6,
                                                    &options.dwell_min_ms,
                                                    &options.dwell_max_ms)) {
                        goto connect_usage;
                    }
                    options.dwell_set = true;
                } else {
                    goto connect_usage;
                }
            }

            if (s_wifi_state == NETWORKING_WIFI_STATE_STARTED) {
                (void)networking_wifi_connect_with_credentials_ex(argv[2], argv[3], &options);
            } else {
                networking_appendf("@Cwifi:@R @Nstarting stack on demand@R\n");
                (void)networking_wifi_begin_connect_request(argv[2], argv[3], false, &options);
            }
            return ESP_OK;
        }

    connect_usage:
        networking_appendf("@yUsage: wifi connect@R or @ywifi connect <ssid> <pass>@R\n");
        networking_appendf("@y       [bssid=xx:xx:xx:xx:xx:xx] [channel=1-14] [fast|allchan] [clearfast] [dwell=min:max]@R\n");
        return ESP_ERR_INVALID_ARG;
    }

    /* ---- Persistent known-network list management ----
     * `wifi known`, `wifi save [ssid]`, `wifi forget <ssid>|all`,
     * `wifi clear known`, `wifi preferred <ssid>`. Each sets ERRORLEVEL via
     * the returned esp_err_t: ESP_OK = success, ESP_ERR_NOT_FOUND = SD
     * known-list unavailable, ESP_ERR_INVALID_ARG = usage, other = I/O error. */

    if (strutil_text_equals_ignore_case(argv[1], "known") ||
        (strutil_text_equals_ignore_case(argv[1], "list") &&
         argc >= 3 && strutil_text_equals_ignore_case(argv[2], "known"))) {
        return networking_wifi_known_list();
    }

    if (strutil_text_equals_ignore_case(argv[1], "save")) {
        char ssid[NETWORKING_WIFI_SSID_BYTES];
        char password[NETWORKING_WIFI_PASSWORD_BYTES];
        int authmode = -1;
        esp_err_t save_error;
        wifi_ap_record_t ap_info;

        ssid[0] = '\0';
        password[0] = '\0';

        if (argc >= 3) {
            snprintf(ssid, sizeof(ssid), "%s", argv[2]);
        } else {
            /* No argument: use the current connect target / connected SSID. */
            wifi_lock();
            if (s_wifi_target_ssid[0] != '\0') {
                snprintf(ssid, sizeof(ssid), "%s", s_wifi_target_ssid);
                snprintf(password, sizeof(password), "%s", s_wifi_target_password);
            }
            wifi_unlock();
        }

        if (ssid[0] == '\0') {
            networking_appendf("@Cwifi:@R @yUsage: wifi save [ssid]@R (no active target to save)\n");
            return ESP_ERR_INVALID_ARG;
        }

        /* Password: current target password if the SSID matches, else the
         * existing known entry's password, else empty (open network). */
        if (password[0] == '\0') {
            wifi_lock();
            if (strutil_text_equals_ignore_case(ssid, s_wifi_target_ssid)) {
                snprintf(password, sizeof(password), "%s", s_wifi_target_password);
            }
            wifi_unlock();
        }
        if (password[0] == '\0') {
            networking_wifi_known_entry_t entry;
            int index;
            /* Load so existing entries are visible (and preserved on save). */
            (void)networking_wifi_known_load();
            for (index = 0; index < networking_wifi_known_count(); index++) {
                if (networking_wifi_known_get(index, &entry) &&
                    strutil_text_equals_ignore_case(entry.ssid, ssid)) {
                    snprintf(password, sizeof(password), "%s", entry.password);
                    break;
                }
            }
        }

        memset(&ap_info, 0, sizeof(ap_info));
        if (esp_wifi_sta_get_ap_info(&ap_info) == ESP_OK) {
            authmode = (int)ap_info.authmode;
        }

        save_error = networking_wifi_known_upsert(ssid, password, authmode, false);
        if (save_error != ESP_OK) {
            networking_appendf("@Cwifi:@R @yknown-list unavailable@R (no SD card or write failed)\n");
            return ESP_ERR_NOT_FOUND;
        }
        networking_appendf("@Cwifi:@R @Gsaved@R @W%s@R to the known-list\n", ssid);
        return ESP_OK;
    }

    if (strutil_text_equals_ignore_case(argv[1], "forget") ||
        strutil_text_equals_ignore_case(argv[1], "delete")) {
        if (argc < 3) {
            networking_appendf("@yUsage: wifi forget <ssid> | wifi forget all@R\n");
            return ESP_ERR_INVALID_ARG;
        }
        if (strutil_text_equals_ignore_case(argv[2], "all")) {
            esp_err_t clear_error = networking_wifi_known_clear();
            if (clear_error != ESP_OK) {
                networking_appendf("@Cwifi:@R @yknown-list unavailable@R (no SD card or write failed)\n");
                return ESP_ERR_NOT_FOUND;
            }
            networking_appendf("@Cwifi:@R @Gknown-list cleared@R\n");
            return ESP_OK;
        }
        {
            esp_err_t remove_error = networking_wifi_known_remove(argv[2]);
            if (remove_error != ESP_OK) {
                networking_appendf("@Cwifi:@R @yknown-list unavailable@R (no SD card or write failed)\n");
                return ESP_ERR_NOT_FOUND;
            }
            networking_appendf("@Cwifi:@R @Gforgot@R @W%s@R\n", argv[2]);
            return ESP_OK;
        }
    }

    if (strutil_text_equals_ignore_case(argv[1], "clear") &&
        argc >= 3 && strutil_text_equals_ignore_case(argv[2], "known")) {
        esp_err_t clear_error = networking_wifi_known_clear();
        if (clear_error != ESP_OK) {
            networking_appendf("@Cwifi:@R @yknown-list unavailable@R (no SD card or write failed)\n");
            return ESP_ERR_NOT_FOUND;
        }
        networking_appendf("@Cwifi:@R @Gknown-list cleared@R\n");
        return ESP_OK;
    }

    if (strutil_text_equals_ignore_case(argv[1], "preferred")) {
        if (argc < 3) {
            networking_appendf("@yUsage: wifi preferred <ssid>@R\n");
            return ESP_ERR_INVALID_ARG;
        }
        {
            esp_err_t pref_error = networking_wifi_known_set_preferred(argv[2], true);
            if (pref_error == ESP_ERR_NOT_FOUND) {
                networking_appendf("@Cwifi:@R @y%s is not in the known-list; use wifi save first@R\n", argv[2]);
                return ESP_ERR_NOT_FOUND;
            }
            if (pref_error != ESP_OK) {
                networking_appendf("@Cwifi:@R @yknown-list unavailable@R (no SD card or write failed)\n");
                return ESP_ERR_NOT_FOUND;
            }
            networking_appendf("@Cwifi:@R @Gmarked@R @W%s@R @Gpreferred@R\n", argv[2]);
            return ESP_OK;
        }
    }

    networking_appendf("@rUnknown wifi subcommand:@R %s\n", argv[1]);
    return ESP_ERR_INVALID_ARG;
}

void networking_append_sysinfo_summary(void)
{
    switch (s_wifi_state) {
    case NETWORKING_WIFI_STATE_STARTING:
        networking_appendf("@Cwifi:@R @yruntime initialization is in progress@R\n");
        break;
    case NETWORKING_WIFI_STATE_STARTED:
        if (s_wifi_connected) {
            networking_appendf("@Cwifi:@R @Gruntime initialized@R in STA mode from sdkconfig, @Cconnected@R=@Gyes@R\n");
        } else {
            networking_appendf("@Cwifi:@R @Gruntime initialized@R in STA mode from sdkconfig, @Cconnected@R=@Kno@R\n");
        }
        break;
    case NETWORKING_WIFI_STATE_FAILED:
        networking_appendf("@Cwifi:@R @rruntime initialization failed@R with @r%s@R (0x%x)\n",
                           esp_err_to_name(s_wifi_last_error),
                           (unsigned int)s_wifi_last_error);
        break;
    case NETWORKING_WIFI_STATE_SKIPPED_DISABLED:
        networking_appendf("@Cwifi:@R @Kskipped because sdkconfig does not enable native or ESP-Hosted Wi-Fi@R\n");
        break;
    case NETWORKING_WIFI_STATE_SKIPPED_UNSUPPORTED:
        networking_appendf("@Cwifi:@R @Kunsupported on current target/SoC caps@R\n");
        break;
    case NETWORKING_WIFI_STATE_NOT_ATTEMPTED:
    default:
        networking_appendf("@Cwifi:@R @Kruntime initialization not attempted yet@R\n");
        break;
    }
}

const char *networking_wifi_state_string(void)
{
    return networking_wifi_state_string_internal();
}

networking_wifi_state_t networking_wifi_state(void)
{
    return s_wifi_state;
}

esp_err_t networking_wifi_last_error(void)
{
    return s_wifi_last_error;
}

bool networking_wifi_is_connected(void)
{
    bool connected;
    wifi_lock();
    connected = s_wifi_connected;
    wifi_unlock();
    return connected;
}

bool networking_wifi_get_rssi(int *rssi_out)
{
    wifi_ap_record_t ap_info;

    if (rssi_out == NULL) {
        return false;
    }

    /* Only query the driver while associated. Calling esp_wifi_sta_get_ap_info()
     * when disconnected returns an error and, on the hosted path, costs a
     * needless SDIO round trip on every header refresh. */
    if (!networking_wifi_is_connected()) {
        return false;
    }

    memset(&ap_info, 0, sizeof(ap_info));
    if (esp_wifi_sta_get_ap_info(&ap_info) != ESP_OK) {
        return false;
    }

    /* The hosted get_ap_info RPC reports RSSI as 0; fall back to the cached
     * scan record for this association (refreshed by the scan paths). Never
     * scan from here: this runs on the header telemetry task. */
    if (ap_info.rssi == 0) {
        if (!networking_wifi_ap_cache_matches(&ap_info) || s_wifi_ap_cache.rssi == 0) {
            return false;
        }
        *rssi_out = s_wifi_ap_cache.rssi;
        return true;
    }

    *rssi_out = ap_info.rssi;
    return true;
}

bool networking_wifi_is_starting(void)
{
    bool starting;
    wifi_lock();
    starting = (s_wifi_state == NETWORKING_WIFI_STATE_STARTING);
    wifi_unlock();
    return starting;
}

static void networking_wifi_runtime_init(void)
{
#if NETWORKING_WIFI_RUNTIME_ENABLED
    esp_err_t error;
    wifi_init_config_t wifi_init_cfg = WIFI_INIT_CONFIG_DEFAULT();

    if (s_wifi_state == NETWORKING_WIFI_STATE_STARTED) {
        return;
    }
    /* The driver is already up but the state was flipped to STARTING by a
     * queued connect request: re-running init would destroy the live netif
     * and fail esp_wifi_init() with ESP_ERR_INVALID_STATE. Adopt the running
     * stack instead (handlers are registered whenever the driver is inited). */
    if (s_wifi_driver_inited && s_wifi_sta_netif != NULL) {
        s_wifi_state = NETWORKING_WIFI_STATE_STARTED;
        return;
    }

    s_wifi_state = NETWORKING_WIFI_STATE_STARTING;
    s_wifi_last_error = ESP_OK;
    s_wifi_last_detail[0] = '\0';

    networking_wifi_append_step("queued background boot workflow");
    networking_wifi_append_step("runtime Wi-Fi initialization requested from sdkconfig");
    {
        /* Report the pins actually built from sdkconfig, not a baked-in string:
         * the ESP-Hosted SDIO pins are board-specific (see PORTING.md). */
        char backend[128];
        snprintf(backend, sizeof(backend),
                 "ESP-Hosted SDIO backend: ESP32-C6 on CLK=%d CMD=%d D0=%d D1=%d D2=%d D3=%d RESET=%d",
                 CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CLK,
                 CONFIG_ESP_HOSTED_HOST_SDIO_PIN_CMD,
                 CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D0,
                 CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D1,
                 CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D2,
                 CONFIG_ESP_HOSTED_HOST_SDIO_PIN_D3,
                 CONFIG_ESP_HOSTED_HOST_RESET_GPIO);
        networking_wifi_append_step(backend);
    }

    /* ---- Step 1: bring up the hosted transport ----
     * The SDIO link to the C6 comes up first. Everything below depends on it:
     * esp_wifi_init() is the esp_wifi_remote shim, and it has nothing to talk
     * to until the slave is connected. Bringing the transport up before NVS
     * also means a dead or mismatched co-processor is reported as a transport
     * fault rather than surfacing later as a confusing Wi-Fi init error. */
    networking_wifi_append_step("esp_hosted_init()");
    error = esp_hosted_init();
    if (error != ESP_OK && error != ESP_ERR_INVALID_STATE) {
        networking_wifi_append_error("esp_hosted_init()", error);
        return;
    }

    networking_wifi_append_step("esp_hosted_connect_to_slave()");
    error = esp_hosted_connect_to_slave();
    if (error != ESP_OK && error != ESP_ERR_INVALID_STATE) {
        /* First bring-up attempt failed. Tear the hosted transport down and
         * retry once: a shared-SDMMC-bus glitch (N1) can leave the link wedged
         * on the first probe, and the second attempt recovers cleanly. */
        networking_wifi_append_step("retrying esp_hosted transport");
        esp_err_t deinit_error = esp_hosted_deinit();
        if (deinit_error != ESP_OK) {
            ESP_LOGW(NETWORKING_TAG, "hosted deinit before retry: %s (0x%x)",
                     esp_err_to_name(deinit_error), (unsigned int)deinit_error);
        }
        vTaskDelay(pdMS_TO_TICKS(50));

        networking_wifi_append_step("esp_hosted_init() (retry)");
        error = esp_hosted_init();
        if (error != ESP_OK && error != ESP_ERR_INVALID_STATE) {
            networking_wifi_append_error("esp_hosted_init() retry", error);
            return;
        }

        networking_wifi_append_step("esp_hosted_connect_to_slave() (retry)");
        error = esp_hosted_connect_to_slave();
        if (error != ESP_OK && error != ESP_ERR_INVALID_STATE) {
            networking_wifi_append_error("esp_hosted_connect_to_slave() retry", error);
            return;
        }
    }

    /* ---- Step 2: version compatibility gate ----
     * Refuse to go any further when the C6 firmware does not match the host's
     * expected range. Running esp_wifi_remote against an incompatible slave
     * produces failures that are much harder to diagnose than this message. */
    networking_wifi_append_step("esp_hosted_get_coprocessor_fwversion()");
    error = networking_wifi_validate_hosted_version(false);
    if (error != ESP_OK && error != ESP_ERR_INVALID_STATE) {
        /* The first RPC issued right after a fresh connect can time out at the
         * SDIO layer (the slave still holds DAT0 from its power-on auto-init),
         * which shows up as "sdmmc_send_cmd 0x107" and a lost version read.
         * A full transport reset clears the stuck bus; retry once, mirroring
         * the connect-retry above and the reset c6ota performs.
         * Bounded: a definitive version mismatch (INVALID_STATE) is never
         * retried — resetting the transport cannot change the C6 image. The
         * longer settle lets the slave release DAT0 before the second probe. */
        networking_wifi_append_step("retrying hosted transport for version read");
        esp_err_t deinit_error = esp_hosted_deinit();
        if (deinit_error != ESP_OK) {
            ESP_LOGW(NETWORKING_TAG, "hosted deinit before version retry: %s (0x%x)",
                     esp_err_to_name(deinit_error), (unsigned int)deinit_error);
        }
        vTaskDelay(pdMS_TO_TICKS(200));

        error = esp_hosted_init();
        if (error == ESP_OK || error == ESP_ERR_INVALID_STATE) {
            error = esp_hosted_connect_to_slave();
            if (error == ESP_OK || error == ESP_ERR_INVALID_STATE) {
                error = networking_wifi_validate_hosted_version(true);
            }
        }
    }
    if (error != ESP_OK) {
        s_wifi_state = NETWORKING_WIFI_STATE_FAILED;
        s_wifi_last_error = error;
        return;
    }

    /* ---- Step 3: NVS ----
     * esp_wifi_init() persists calibration and configuration to NVS, so the
     * partition must be mounted before it runs. Erase-and-retry recovers a
     * partition left in a bad state by a previous firmware version. */
    error = nvs_flash_init();
    if (error == ESP_ERR_NVS_NO_FREE_PAGES || error == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        error = nvs_flash_erase();
        if (error == ESP_OK) {
            error = nvs_flash_init();
        }
    }
    if (error != ESP_OK) {
        networking_wifi_append_error("nvs_flash_init()", error);
        return;
    }
    networking_wifi_append_step("nvs_flash_init()");

    /* ---- Step 4: TCP/IP stack and event loop ---- */
    networking_wifi_append_step("esp_netif_init()");
    error = esp_netif_init();
    if (error != ESP_OK && error != ESP_ERR_INVALID_STATE) {
        networking_wifi_append_error("esp_netif_init()", error);
        networking_wifi_cleanup_runtime_artifacts();
        return;
    }

    networking_wifi_append_step("esp_event_loop_create_default()");
    error = esp_event_loop_create_default();
    if (error != ESP_OK && error != ESP_ERR_INVALID_STATE) {
        networking_wifi_append_error("esp_event_loop_create_default()", error);
        networking_wifi_cleanup_runtime_artifacts();
        return;
    }

    if (s_wifi_sta_netif != NULL) {
        esp_netif_destroy_default_wifi(s_wifi_sta_netif);
        s_wifi_sta_netif = NULL;
    }

    networking_wifi_append_step("esp_netif_create_default_wifi_sta()");
    s_wifi_sta_netif = esp_netif_create_default_wifi_sta();
    if (s_wifi_sta_netif == NULL) {
        networking_wifi_append_error("esp_netif_create_default_wifi_sta()", ESP_FAIL);
        networking_wifi_cleanup_runtime_artifacts();
        return;
    }

    networking_wifi_append_step("esp_wifi_init()");
    error = esp_wifi_init(&wifi_init_cfg);
    if (error != ESP_OK) {
        networking_wifi_append_error("esp_wifi_init()", error);
        networking_wifi_cleanup_runtime_artifacts();
        return;
    }
    s_wifi_driver_inited = true;

    networking_wifi_append_step("esp_event_handler_instance_register(...)");
    error = networking_wifi_register_event_handlers();
    if (error != ESP_OK) {
        networking_wifi_append_error("esp_event_handler_instance_register(...)", error);
        networking_wifi_cleanup_runtime_artifacts();
        return;
    }

    networking_wifi_append_step("esp_wifi_set_storage(WIFI_STORAGE_RAM)");
    error = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (error != ESP_OK) {
        networking_wifi_append_error("esp_wifi_set_storage(WIFI_STORAGE_RAM)", error);
        networking_wifi_cleanup_runtime_artifacts();
        return;
    }

    networking_wifi_append_step("esp_wifi_set_mode(WIFI_MODE_STA)");
    error = esp_wifi_set_mode(WIFI_MODE_STA);
    if (error != ESP_OK) {
        networking_wifi_append_error("esp_wifi_set_mode(WIFI_MODE_STA)", error);
        networking_wifi_cleanup_runtime_artifacts();
        return;
    }

    networking_wifi_append_step("esp_wifi_start()");
    error = esp_wifi_start();
    if (error != ESP_OK) {
        networking_wifi_append_error("esp_wifi_start()", error);
        networking_wifi_cleanup_runtime_artifacts();
        return;
    }

    /* Association needs the radio awake for the whole connect window. With
     * CONFIG_PM_ENABLE + tickless idle the station may enter modem sleep and
     * miss the AP's responses while a short scan still succeeds. This is a
     * policy choice, not a feature removal; Wi-Fi power save can be re-enabled
     * deliberately once association is proven. */
    error = esp_wifi_set_ps(WIFI_PS_NONE);
    if (error != ESP_OK) {
        networking_wifi_append_error("esp_wifi_set_ps(WIFI_PS_NONE)", error);
    } else {
        networking_wifi_append_step("esp_wifi_set_ps(WIFI_PS_NONE)");
    }

    s_wifi_state = NETWORKING_WIFI_STATE_STARTED;
    s_wifi_last_error = ESP_OK;
    s_wifi_connected = false;
    s_wifi_connect_requested = false;
    s_wifi_target_ssid[0] = '\0';
    /* Clear any detail left by a transient first-RPC failure that the
     * transport-reset retry recovered from, so `wifi status` does not show a
     * stale note after a successful start. */
    s_wifi_last_detail[0] = '\0';
    networking_wifi_append_step("Wi-Fi runtime started in STA mode");
    if (networking_wifi_defaults_available()) {
        networking_schedulef_ansi("@C[wifi]@R @Gdefault sdkconfig profile ready@R for ssid @W%s@R\n", CONFIG_P4MINISHELL_WIFI_DEFAULT_SSID);
    } else {
        networking_wifi_append_step("no default sdkconfig credentials configured; use wifi connect <ssid> <pass>");
    }
#elif SOC_WIRELESS_HOST_SUPPORTED
    s_wifi_state = NETWORKING_WIFI_STATE_SKIPPED_DISABLED;
    networking_wifi_append_step("skipped: sdkconfig does not enable native Wi-Fi or ESP-Hosted Wi-Fi");
    networking_wifi_append_step("expected CONFIG_ESP_WIFI_ENABLED, CONFIG_ESP_HOST_WIFI_ENABLED, or CONFIG_ESP_HOSTED from sdkconfig");
#else
    s_wifi_state = NETWORKING_WIFI_STATE_SKIPPED_UNSUPPORTED;
    networking_wifi_append_step("skipped: current target does not expose Wi-Fi support");
#endif
}

void networking_init(const networking_host_ops_t *ops)
{
    if (ops != NULL) {
        s_host_ops = *ops;
    }

    /* Create the Wi-Fi state mutex for thread-safe access to shared state.
     * This protects s_wifi_state, s_wifi_connected, s_wifi_target_ssid, etc.
     * from concurrent access by the event handler, init task, and shell commands. */
    if (s_wifi_mutex == NULL) {
        s_wifi_mutex = xSemaphoreCreateMutex();
    }

    bluetooth_init(&s_host_ops);
    networking_wifi_known_init(&s_host_ops);
    if (!s_networking_initialized) {
        s_networking_initialized = true;
        networking_wifi_request_boot_restore();
    }
}

const networking_host_ops_t *networking_get_host_ops(void)
{
    return &s_host_ops;
}

/* ========================================================================
 * WI-FI MUTEX HELPERS
 * ======================================================================== */

static void wifi_lock(void)
{
    if (s_wifi_mutex != NULL) {
        xSemaphoreTake(s_wifi_mutex, portMAX_DELAY);
    }
}

static void wifi_unlock(void)
{
    if (s_wifi_mutex != NULL) {
        xSemaphoreGive(s_wifi_mutex);
    }
}

static bool wifi_try_claim_init_task(void)
{
    bool claimed = false;

    wifi_lock();
    if (!s_wifi_init_task_in_progress) {
        s_wifi_init_task_in_progress = true;
        claimed = true;
    }
    wifi_unlock();

    return claimed;
}

static void wifi_release_init_task(void)
{
    wifi_lock();
    s_wifi_init_task_in_progress = false;
    wifi_unlock();
}

/* Public claim pair for higher layers that mutate netif/Wi-Fi state (the chat
 * host AP). This module owns the flag; callers must not call esp_wifi_* or
 * esp_netif_* themselves. */
bool networking_wifi_try_claim_init_task(void)
{
    return wifi_try_claim_init_task();
}

void networking_wifi_release_init_task(void)
{
    wifi_release_init_task();
}

/* ========================================================================
 * WI-FI PERSISTENT WATCHDOG
 * ========================================================================
 * A single persistent task that monitors Wi-Fi connection state and retries
 * with exponential backoff. This handles the C6's typical boot behavior:
 * associate then immediately disconnect during 4-way handshake or DHCP.
 * The watchdog runs for WIFI_WATCHDOG_TOTAL_TIMEOUT_MS then exits. */

static void networking_wifi_start_watchdog(void)
{
    /* Only start if not already running */
    wifi_lock();
    if (s_wifi_watchdog_task != NULL) {
        wifi_unlock();
        return;
    }
    if (s_wifi_autoretry_attempts >= WIFI_AUTORETRY_MAX_ATTEMPTS) {
        wifi_unlock();
        /* Said once, then silent: the AP is flapping or gone. `wifi connect`
         * (or any successful association) resets the budget. */
        if (s_wifi_autoretry_attempts == WIFI_AUTORETRY_MAX_ATTEMPTS) {
            s_wifi_autoretry_attempts++;
            networking_schedulef_ansi("@C[wifi]@R @Ywatchdog:@R @rgave up@R after @Z%d@R attempts; run @Wwifi connect@R to retry\n",
                                      WIFI_AUTORETRY_MAX_ATTEMPTS);
        }
        return;
    }
    wifi_unlock();

    s_wifi_watchdog_started_us = esp_timer_get_time();
    s_wifi_watchdog_retry_count = 0;

    if (xTaskCreate(networking_wifi_watchdog_task,
                    "wifi_wdog",
                    WIFI_WATCHDOG_STACK_BYTES,
                    NULL,
                    tskIDLE_PRIORITY + 1,
                    &s_wifi_watchdog_task) != pdPASS) {
        s_wifi_watchdog_task = NULL;
        networking_record_warningf("Failed to start Wi-Fi watchdog task");
    }
}

static void networking_wifi_watchdog_task(void *arg)
{
    (void)arg;
    int64_t total_elapsed_ms;
    int delay_ms = WIFI_WATCHDOG_DELAY_MS;

    /* Initial delay before first check */
    vTaskDelay(pdMS_TO_TICKS(WIFI_WATCHDOG_DELAY_MS));

    while (1) {
        total_elapsed_ms = (esp_timer_get_time() - s_wifi_watchdog_started_us) / 1000;

        /* Stop if total timeout exceeded */
        if (total_elapsed_ms >= WIFI_WATCHDOG_TOTAL_TIMEOUT_MS) {
            networking_schedulef_ansi("@C[wifi]@R @Ywatchdog:@R @rgiving up@R after @Z%d@R seconds\n",
                                (int)(total_elapsed_ms / 1000));
            led_notify(LED_EVENT_WIFI_ERROR);
            break;
        }

        wifi_lock();
        bool should_retry = (s_wifi_state == NETWORKING_WIFI_STATE_STARTED) &&
                            !s_wifi_connected &&
                            s_wifi_autoretry &&
                            s_wifi_boot_autoconnect &&
                            s_wifi_target_ssid[0] != '\0';
        char ssid_copy[NETWORKING_WIFI_SSID_BYTES];
        char pass_copy[NETWORKING_WIFI_PASSWORD_BYTES];
        if (should_retry) {
            snprintf(ssid_copy, sizeof(ssid_copy), "%s", s_wifi_target_ssid);
            snprintf(pass_copy, sizeof(pass_copy), "%s", s_wifi_target_password);
        }
        wifi_unlock();

        if (!should_retry) {
            /* Connected or no target — stop watchdog */
            break;
        }

        networking_schedulef_ansi("@C[wifi]@R @Ywatchdog:@R retry @Z%d@R for @W%s@R (delay @Z%d@R ms)\n",
                            s_wifi_watchdog_retry_count + 1, ssid_copy, delay_ms);

        esp_err_t error = networking_wifi_connect_with_credentials(ssid_copy, pass_copy);
        if (error == ESP_OK) {
            /* Connection attempt started — wait and check if it succeeded */
            vTaskDelay(pdMS_TO_TICKS(3000));

            wifi_lock();
            bool connected = s_wifi_connected;
            wifi_unlock();

            if (connected) {
                networking_schedulef_ansi("@C[wifi]@R @Ywatchdog:@R @Gconnected successfully@R\n");
                break;
            }
        }

        s_wifi_watchdog_retry_count++;
        wifi_lock();
        s_wifi_autoretry_attempts++;
        wifi_unlock();

        /* Exponential backoff with cap */
        delay_ms *= 2;
        if (delay_ms > WIFI_WATCHDOG_MAX_DELAY_MS) {
            delay_ms = WIFI_WATCHDOG_MAX_DELAY_MS;
        }

        vTaskDelay(pdMS_TO_TICKS((TickType_t)delay_ms));
    }

    /* Clean up */
    wifi_lock();
    s_wifi_watchdog_task = NULL;
    wifi_unlock();

    vTaskDelete(NULL);
}