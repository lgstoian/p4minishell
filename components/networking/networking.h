/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
#ifndef P4MINISHELL_NETWORKING_H
#define P4MINISHELL_NETWORKING_H

/**
 * @file networking.h
 * @module networking
 * @layer leaf
 * @domain net
 * @provides Wi-Fi/BLE host, HTTP server, MQTT event service
 * @status experimental
 * @test test/main/test_wifi_state.c, test/main/test_netsvc.c, test/main/test_tcpterm.c, test/main/test_httpget.c
 * @hard-rule ai-context.md#module-layering-rules
 * @brief Hosted networking module for P4MiniShell.
 *
 * The single owner of every ESP-Hosted and esp_wifi_remote call in the
 * firmware. Wi-Fi and Bluetooth both run on the ESP32-C6 co-processor over
 * SDIO; this module owns the transport bring-up, the Wi-Fi station lifecycle,
 * the hosted NimBLE lifecycle (delegated to bluetooth.c), status reporting,
 * and the OTA wait/restore hooks.
 *
 * Only the official Espressif path is used: `espressif/esp_hosted` for the
 * transport and `espressif/esp_wifi_remote` for the Wi-Fi API. There is no
 * custom RPC, no alternative transport, and no re-implemented control plane.
 *
 * Ownership rule:
 *   No `esp_hosted_*`, `esp_wifi_*`, `esp_netif_*`, or NimBLE call may appear
 *   outside `components/networking/`. The one sanctioned exception is
 *   `components/c6ota/`, which drives `esp_hosted_slave_ota_*` because
 *   co-processor firmware update is its entire purpose. Consumers that need
 *   networking state use the status helpers below.
 *
 * ---------------------------------------------------------------------------
 * CANONICAL INITIALIZATION ORDER
 * ---------------------------------------------------------------------------
 * `networking_wifi_start_runtime()` performs these steps in exactly this
 * order. The order is load-bearing, not stylistic:
 *
 *   1. esp_hosted_init()
 *   2. esp_hosted_connect_to_slave()
 *        The SDIO link must exist before anything else. esp_wifi_init() is
 *        the esp_wifi_remote shim and has no peer to talk to until the slave
 *        is connected.
 *   3. version compatibility gate
 *        Refuse to continue when the C6 firmware is outside the host's
 *        supported range. Proceeding produces failures far harder to diagnose.
 *   4. nvs_flash_init()          (erase-and-retry on a corrupt partition)
 *        esp_wifi_init() persists calibration and config to NVS.
 *   5. esp_netif_init()
 *   6. esp_event_loop_create_default()
 *   7. esp_netif_create_default_wifi_sta()
 *   8. esp_wifi_init()           (via esp_wifi_remote)
 *   9. event handler registration
 *  10. esp_wifi_set_mode(WIFI_MODE_STA)   — station only, always
 *  11. esp_wifi_start()
 *
 * Hosted NimBLE is brought up separately and lazily by bluetooth.c, which
 * receives the same host callback surface during networking_init().
 *
 * Station-only is a hard constraint: no SoftAP, no APSTA, no concurrent modes.
 */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "esp_err.h"
#include "esp_http_client.h"
#include "esp_wifi_types.h"

#define NETWORKING_WIFI_SSID_BYTES 33
#define NETWORKING_WIFI_PASSWORD_BYTES 65

/** Wi-Fi runtime state enum for status reporting. */
typedef enum {
    NETWORKING_WIFI_STATE_NOT_ATTEMPTED = 0,
    NETWORKING_WIFI_STATE_STARTING,
    NETWORKING_WIFI_STATE_STARTED,
    NETWORKING_WIFI_STATE_FAILED,
    NETWORKING_WIFI_STATE_SKIPPED_DISABLED,
    NETWORKING_WIFI_STATE_SKIPPED_UNSUPPORTED,
} networking_wifi_state_t;

/** OTA restore state: captures Wi-Fi configuration before OTA for later recovery. */
typedef struct {
    bool should_restore_runtime;
    bool should_restore_connection;
    char ssid[NETWORKING_WIFI_SSID_BYTES];
    char password[NETWORKING_WIFI_PASSWORD_BYTES];
} networking_wifi_restore_state_t;

/**
 * Host callback table shared by Wi-Fi and Bluetooth modules.
 * Filled by main.c and passed to networking_init().
 */
typedef struct {
    void (*transcript_append_text)(const char *text);
    void (*schedule_transcript_append_text)(const char *text);
    void (*transcript_append_ansi)(const char *text);
    void (*record_error)(const char *tag, esp_err_t error, const char *message);
    void (*record_warning)(const char *tag, const char *message);
    void (*record_info)(const char *tag, const char *message);
    void (*notify_header)(const char *text, uint32_t timeout_ms);
    /** BLE HID keyboard input callback. Called from the NimBLE host task when
     *  a HID report arrives from a connected BLE keyboard. Uses the same
     *  signature as usb_keyboard_input_cb_t (USB HID key code + modifiers +
     *  press/release event). NULL when not registered. */
    void (*bluetooth_keyboard_input)(uint8_t key_code, uint8_t modifiers, bool pressed);
    /** BLE HID mouse wheel scroll, in transcript pixels (positive scrolls up,
     *  matching the USB mouse convention). Called from the NimBLE host task;
     *  the implementation must hop to the LVGL task itself. NULL when not
     *  registered (wheel reports are then ignored). */
    void (*bluetooth_mouse_scroll)(int32_t pixels);
} networking_host_ops_t;

/** Initialize networking: stores host callbacks, starts boot-time Wi-Fi restore, bootstraps Bluetooth. */
void networking_init(const networking_host_ops_t *ops);

/**
 * Get the host callback table registered by networking_init().
 *
 * Internal helper for the networking component's own translation units
 * (http_server.c, netdiag.c, bluetooth.c) so they share one transcript and
 * debug-history surface. Returns NULL before networking_init() runs.
 */
const networking_host_ops_t *networking_get_host_ops(void);

// ---- Shell-facing Wi-Fi commands ----

/**
 * Dispatch a `wifi ...` command line (family-routed from the command module).
 * Returns ESP_OK on success and a non-OK error for the known-network
 * management subcommands (known/save/forget/clear/preferred) when they fail or
 * the SD known-network list is unavailable, so the command layer can map the
 * result onto ERRORLEVEL. Existing subcommands (status/scan/connect/...) return
 * ESP_OK and leave the previous ERRORLEVEL semantics unchanged.
 */
esp_err_t networking_handle_wifi_command(char *command);
void networking_wifi_status(void);

/**
 * Run a `wifi scan` and print the results sorted by RSSI (strongest first).
 *
 * @param bare  When true, print bare SSID lines without colour or column
 *              alignment so redirected / piped output stays machine-parsable
 *              (the `/b` form). When false, print the aligned report.
 */
void networking_wifi_scan(bool bare);

/**
 * Run a Wi-Fi scan and return up to @p max AP records, sorted strongest first.
 * The ONE scan implementation (`wifi scan` and the captive-portal JSON API
 * both use it). @p records must be at least @p max entries.
 * @return the number of records written (0 when Wi-Fi is not started or the
 *         scan failed).
 */
int networking_wifi_scan_records(wifi_ap_record_t *records, int max);

void networking_wifi_diag(void);
void networking_wifi_disconnect(void);

/**
 * Begin an async STA join to explicit credentials (same path as
 * `wifi connect <ssid>`: runtime init on a worker task, result via the
 * usual events/status). Used by the captive portal after form submission so
 * the user does not wait a reboot. Returns false when a connect is already
 * in progress or the Wi-Fi runtime is disabled.
 */
bool networking_wifi_connect_to(const char *ssid, const char *password);

/**
 * Classic DOS-style `ping <host-or-ip> [count]`.
 *
 * Resolves the target through lwIP DNS, then runs `count` ICMP echo requests
 * (default P4_CONFIG_PING_COUNT_DEFAULT, hard cap P4_CONFIG_PING_COUNT_MAX)
 * on the esp_ping session, printing each reply and a classic statistics
 * summary. The session runs on its own task; this call blocks the caller up
 * to a bounded total (count * (timeout + interval)) and never hangs.
 *
 * Output goes through the transcript appenders, so redirection (`>`) and
 * pipes capture it exactly like any other command. The caller maps the
 * return value onto ERRORLEVEL: ESP_OK = at least one reply (success),
 * anything else = failure.
 *
 * @param host   Hostname or dotted IPv4 address. Must not be NULL/empty.
 * @param count  Number of echo requests. <= 0 selects the configured default;
 *               a value above P4_CONFIG_PING_COUNT_MAX is clamped.
 * @return ESP_OK when at least one reply was received, ESP_ERR_INVALID_STATE
 *         when Wi-Fi is not started/connected, ESP_ERR_INVALID_ARG for a bad
 *         target, ESP_ERR_TIMEOUT when every request timed out or the session
 *         guard fired, otherwise the resolution / session error.
 */
esp_err_t networking_wifi_ping(const char *host, int count);

/**
 * Classic `dns <hostname>` / `nslookup <hostname>` lookup.
 *
 * Resolves A records through lwIP getaddrinfo and prints the resolved IPv4
 * address list (bounded by P4_CONFIG_DNS_RESULT_LIMIT). Redirectable and
 * errorlevel-aware like `ping`.
 *
 * @param hostname  Hostname to resolve. Must not be NULL/empty.
 * @return ESP_OK when at least one A record resolved, ESP_ERR_INVALID_ARG for
 *         a missing argument, ESP_ERR_INVALID_STATE when Wi-Fi is not started,
 *         ESP_ERR_NOT_FOUND when the name did not resolve.
 */
esp_err_t networking_wifi_dns_lookup(const char *hostname);

/**
 * Result of a successful `networking_http_get()` fetch.
 *
 * The body is a heap (PSRAM-preferred) buffer owned by the caller, released
 * with `networking_http_result_free()`. Everything else is a plain copy.
 */
typedef struct {
    int http_status;             /**< HTTP status code (2xx on success). */
    char content_type[64];       /**< Sanitized Content-Type header ("" if none). */
    size_t content_length;       /**< Content-Length header, or 0 when unknown. */
    uint8_t *body;               /**< Heap-allocated body, NULL on failure. */
    size_t body_size;            /**< Actual bytes read into @p body. */
    char etag[128];              /**< ETag response header ("" if none). */
    char location[512];          /**< Location header (last redirect, "" if none). */
    uint64_t last_modified;      /**< Last-Modified as unix timestamp (0 if none). */
    char cache_control[64];      /**< Cache-Control header ("" if none). */
    /* Transport facts the browser needs to decide honestly. Additive fields:
     * every existing caller zeroes the struct and is unaffected. */
    char effective_url[512];     /**< Final URL after redirects (esp_http_client
                                      get_url); the request URL on a direct hit.
                                      The render/link/image base and page-cache
                                      key must use this, never the request URL. */
    char content_encoding[32];   /**< Response Content-Encoding ("" for identity). */
    int redirects;               /**< Number of Location headers observed on the
                                      wire (0 when the client did not redirect). */
} networking_http_result_t;

/**
 * Redirect-chain cap for the single HTTP client. The old hard-coded 3 rejected
 * ordinary article redirects; 6 keeps the chain bounded while accepting real
 * pages. Not a config macro: no Kconfig / p4minishell_config.h change. */
#define NETWORKING_HTTP_MAX_REDIRECTS 6

/**
 * True when an esp_http_client error means the redirect chain exceeded
 * NETWORKING_HTTP_MAX_REDIRECTS. The ESP error enum is probed at compile time
 * so older IDF headers can still build; the name fallback covers the same case.
 */
static inline bool networking_http_is_redirect_limit(esp_err_t err)
{
#ifdef ESP_ERR_HTTP_MAX_REDIRECT
    if (err == ESP_ERR_HTTP_MAX_REDIRECT) return true;
#endif
    return strstr(esp_err_to_name(err), "REDIRECT") != NULL;
}

/**
 * Perform a simple HTTPS (or HTTP) GET for the `httpget` / `wget` command.
 *
 * The only HTTP / TLS code in the firmware lives here (and in c6ota): this is
 * the sole owner of the esp_http_client surface. The request runs on the
 * calling task with a bounded timeout, so the worker task is never hung.
 * Redirects follow P4_CONFIG_HTTP_FOLLOW_REDIRECTS, the body is buffered in
 * PSRAM up to P4_CONFIG_HTTP_MAX_BODY_BYTES (a larger response is refused),
 * and the User-Agent comes from P4_CONFIG_HTTP_USER_AGENT.
 *
 * The response header (status / content-type / size) is printed to the
 * transcript with semantic colours; the body is returned for the command
 * layer to print or save to SD. Output therefore participates in redirection
 * and pipes like every other command, and the caller maps the return value
 * onto ERRORLEVEL (0 = HTTP 2xx, non-zero otherwise).
 *
 * @param url      http:// or https:// URL. Must not be NULL/empty.
 * @param result   Receives the result. Must not be NULL; zeroed on entry.
 * @return ESP_OK when an HTTP 2xx body was read (caller frees result->body),
 *         ESP_ERR_INVALID_ARG for a NULL argument or unsupported scheme,
 *         ESP_ERR_INVALID_STATE when Wi-Fi is not connected,
 *         ESP_ERR_INVALID_SIZE when the body exceeds the configured cap,
 *         ESP_ERR_TIMEOUT on a network timeout, ESP_ERR_NOT_FOUND on a
 *         non-2xx status, or the esp_http_client error otherwise.
 */
esp_err_t networking_http_get(const char *url, networking_http_result_t *result);

/** GET with a caller-supplied body cap (used by the browser's bounded image fetch). */
esp_err_t networking_http_get_bounded(const char *url, size_t max_bytes,
                                      networking_http_result_t *result);

/** Free a body returned by `networking_http_get()`. Safe on a zeroed result. */
void networking_http_result_free(networking_http_result_t *result);

/** One caller-supplied request header for networking_http_get_ex(). */
typedef struct {
    const char *name;   /**< Header name, e.g. "If-None-Match". */
    const char *value;  /**< Header value. Empty entries are ignored. */
} networking_http_header_t;

/** Maximum extra request headers networking_http_get_ex() accepts. */
#define NETWORKING_HTTP_MAX_EXTRA_HEADERS  4

/** Upper bound on a "Bearer <token>" Authorization value built internally. */
#define NETWORKING_HTTP_BEARER_MAX_BYTES   (128 + 8)

/**
 * Conditional-GET capable GET for library consumers (the RSS reader).
 *
 * Additive extension of networking_http_get(): the existing entry point and
 * networking_http_request() keep their exact signatures and behaviour, so
 * `httpget` / `wget` / CardDAV / timezone detection cannot regress.
 *
 * Adds the two things a feed fetch needs and the plain GET cannot express:
 * arbitrary request headers (If-None-Match, If-Modified-Since) and a bearer
 * token. A 304 Not Modified is reported as SUCCESS with
 * `result->http_status == 304` and no body, which is the correct answer to a
 * conditional GET and is otherwise indistinguishable from a hard error.
 *
 * Always quiet (no transcript chatter); the caller reports and maps onto
 * ERRORLEVEL.
 *
 * @param url            http:// or https:// URL.
 * @param headers        Optional extra request headers (may be NULL when
 *                       @p header_count is 0).
 * @param header_count   Number of entries in @p headers, at most
 *                       NETWORKING_HTTP_MAX_EXTRA_HEADERS (plus one when
 *                       @p bearer_token is set, else ESP_ERR_INVALID_SIZE).
 * @param bearer_token   Optional bearer token sent as
 *                       "Authorization: Bearer <token>". NULL for none. When
 *                       Basic credentials are also supplied, Basic wins and
 *                       the caller's Authorization header is skipped rather
 *                       than emitting a conflicting header.
 * @param auth_user      Optional Basic-auth username (NULL for none).
 * @param auth_pass      Basic-auth password ("" when NULL).
 * @param result         Receives status/body; caller frees the body.
 * @return ESP_OK on 2xx, 207, or (conditional GET) 304 with no body;
 *         ESP_ERR_INVALID_ARG for a NULL URL/result or a NULL @p headers with
 *         a non-zero count; ESP_ERR_INVALID_SIZE for too many headers;
 *         ESP_ERR_INVALID_STATE when Wi-Fi is not connected;
 *         ESP_ERR_INVALID_SIZE when the body exceeds the configured cap;
 *         ESP_ERR_NOT_FOUND for other non-2xx statuses.
 */
esp_err_t networking_http_get_ex(const char *url,
                                 const networking_http_header_t *headers,
                                 size_t header_count,
                                 const char *auth_user,
                                 const char *auth_pass,
                                 const char *bearer_token,
                                 networking_http_result_t *result);

/**
 * General HTTP request for in-firmware clients (CardDAV PROPFIND/GET/PUT).
 *
 * Same TLS policy (global CA store when loaded, Mozilla bundle otherwise),
 * timeout, redirect, body-cap, and User-Agent as the GET core; WebDAV 207
 * Multi-Status counts as success alongside 2xx. Always quiet (no transcript
 * chatter); the caller reports and maps onto ERRORLEVEL.
 *
 * @param method            esp_http_client method (GET/PUT/PROPFIND/...).
 * @param url               http:// or https:// URL.
 * @param req_content_type  Content-Type header, or NULL for none.
 * @param req_body          Request body, or NULL when @p req_len is 0.
 * @param req_len           Request body length in bytes.
 * @param depth             Depth header value ("0"/"1"), or NULL for none.
 * @param auth_user         Basic-auth username, or NULL for none. Password
 *                          travels only inside the encoded header, never in
 *                          the URL (which would leak into history).
 * @param auth_pass         Basic-auth password ("" when NULL).
 * @param result            Receives status/body; caller frees the body.
 * @return ESP_OK on 2xx/207 with the body buffered, ESP_ERR_INVALID_ARG,
 *         ESP_ERR_INVALID_STATE (no Wi-Fi), ESP_ERR_INVALID_SIZE,
 *         ESP_ERR_TIMEOUT, ESP_ERR_NOT_FOUND (other statuses), or the
 *         esp_http_client error otherwise.
 */
esp_err_t networking_http_request(esp_http_client_method_t method, const char *url,
                                  const char *req_content_type,
                                  const uint8_t *req_body, size_t req_len,
                                  const char *depth,
                                  const char *auth_user, const char *auth_pass,
                                  networking_http_result_t *result);

/** Same request core with caller-supplied headers (v1.7). This is the additive
 *  seam MCP uses to send one `Authorization: Bearer ...` header on a POST;
 *  `networking_http_request()` remains the NULL-headers form of the SAME core.
 *  Basic auth still wins over a caller Authorization header inside the core. */
esp_err_t networking_http_request_ex(esp_http_client_method_t method,
                                     const char *url,
                                     const char *req_content_type,
                                     const uint8_t *req_body, size_t req_len,
                                     const char *depth,
                                     const char *auth_user, const char *auth_pass,
                                     const networking_http_header_t *headers,
                                     size_t header_count,
                                     networking_http_result_t *result);

/* ========================================================================
 * COOKIE JAR
 * ======================================================================== */

/** One stored cookie. */
typedef struct {
    char name[64];       /**< Cookie name. */
    char value[256];      /**< Cookie value. */
    char domain[128];     /**< Domain scope (lower-case, no leading dot). */
    uint32_t expires_ts;  /**< Expiry unix timestamp (0 = session cookie). */
} networking_cookie_t;

/**
 * The cookie jar is filled automatically: every request registers an
 * HTTP_EVENT_ON_HEADER hook that stores `Set-Cookie` values scoped to the
 * request host, and applies the matching stored cookies as a `Cookie` header.
 * No caller action is required for the normal request path.
 */

/** Drop every stored cookie. */
void networking_http_cookie_clear(void);

/** Number of cookies currently stored (0 when the jar is empty). */
int networking_http_cookie_count(void);

/** Copy the cookie at @p index into @p out. False when out of range. */
bool networking_http_cookie_at(int index, networking_cookie_t *out);

/**
 * True when @p cookie has an expiry at or before @p now. A 0 expiry is a
 * session cookie and never expires. Pure: no jar access, so it is testable
 * without a request.
 */
bool networking_cookie_is_expired(const networking_cookie_t *cookie,
                                  uint32_t now);

/**
 * Add (or replace) a cookie for @p domain. @p expires_ts is a unix
 * timestamp, or 0 for a session cookie. Returns false on OOM/bad input.
 */
bool networking_http_cookie_add(const char *domain, const char *name,
                                const char *value, uint32_t expires_ts);

/** Delete the cookie matching @p domain and @p name. False when absent. */
bool networking_http_cookie_remove(const char *domain, const char *name);

/**
 * Parse and store one raw `Set-Cookie` header value scoped to @p host, using
 * the same rules as the live capture path (so a persisted jar reloads
 * identically). Returns true when stored, false when ignored or deleted.
 */
bool networking_http_cookie_store_header(const char *host, const char *header);

/** Enable/disable live Set-Cookie capture (default enabled). */
void networking_http_cookie_set_capture(bool on);

/** True once since the last call if the jar changed (add/remove/clear), so the
 *  caller can persist it lazily. Clears the flag. */
bool networking_http_cookie_take_dirty(void);

/* ========================================================================
 * FORM SUBMISSION
 * ======================================================================== */

/** One form field for urlencoded POST. */
typedef struct {
    const char *name;
    const char *value;
} networking_form_field_t;

/**
 * POST with application/x-www-form-urlencoded body.
 * @param fields       Array of form fields (may be NULL when @p field_count is 0).
 * @param field_count  Number of fields (0 for an empty POST, max
 *                     P4_CONFIG_HTTP_FORM_FIELDS_MAX).
 * @param result       Receives response; caller frees body.
 * @return ESP_OK on success.
 */
esp_err_t networking_http_post_form(const char *url,
                                     const networking_form_field_t *fields,
                                     size_t field_count,
                                     networking_http_result_t *result);

/* ========================================================================
 * STREAMING HTTP
 * ======================================================================== */

/**
 * Callback for streaming HTTP responses. Called once per chunk.
 * @param chunk     Pointer to chunk data (valid only during the call).
 * @param len       Bytes in this chunk.
 * @param total     Total content-length if known, else 0.
 * @param ctx       User context pointer.
 * @return ESP_OK to continue, any other to abort.
 */
typedef esp_err_t (*networking_stream_cb)(const uint8_t *chunk, size_t len,
                                           size_t total, void *ctx);

/**
 * GET with callback-based streaming (no body cap, no full buffering).
 * @param url  http:// or https:// URL.
 * @param cb   Callback for each received chunk.
 * @param ctx  User context passed to the callback.
 * @return ESP_OK on completion.
 */
esp_err_t networking_http_get_stream(const char *url, networking_stream_cb cb,
                                      void *ctx);

/**
 * GET with callback-based streaming plus caller-supplied request headers
 * (additive: `networking_http_get_stream` keeps its exact signature).
 * @param url            http:// or https:// URL.
 * @param headers        Optional extra request headers (may be NULL when
 *                       @p header_count is 0).
 * @param header_count   Number of entries, at most
 *                       NETWORKING_HTTP_MAX_EXTRA_HEADERS.
 * @param cb             Callback for each received chunk.
 * @param ctx            User context passed to the callback.
 * @return ESP_OK on completion (an HTTP error status is ESP_ERR_NOT_FOUND).
 */
esp_err_t networking_http_get_stream_ex(const char *url,
                                         const networking_http_header_t *headers,
                                         size_t header_count,
                                         networking_stream_cb cb, void *ctx);

/**
 * One-shot TCP request/response terminal (`tcpterm`, tcpterm.c).
 *
 * Resolves @p host, connects with a hard budget, sends @p tx (may be NULL
 * for a bare probe), half-closes, and prints the sanitized reply (remote
 * SGR colours pass through; other control bytes become dots). The idle
 * deadline refreshes per received byte; @p idle_timeout_ms <= 0 selects
 * P4_CONFIG_TCP_IDLE_TIMEOUT_MS.
 *
 * @return ESP_OK after a complete session (caller maps to ERRORLEVEL 0),
 *         ESP_ERR_INVALID_ARG/SIZE for bad arguments, ESP_ERR_INVALID_STATE
 *         when Wi-Fi is not connected, ESP_ERR_NOT_FOUND when the host did
 *         not resolve, ESP_ERR_TIMEOUT on connect timeout, ESP_FAIL or
 *         ESP_ERR_NO_MEM otherwise.
 */
esp_err_t networking_tcp_term(const char *host, int port,
                              const uint8_t *tx, size_t tx_len,
                              int idle_timeout_ms);

/**
 * Validate a `tcpterm` target (pure, unit-tested): non-empty host and a
 * decimal @p port_str in 1..65535. @return true with @p port_out filled.
 */
bool networking_tcp_parse_target(const char *host, const char *port_str, int *port_out);

/**
 * Expand `\r` `\n` `\t` `\\` escapes (pure, unit-tested). Unknown escapes
 * pass through literally. @return bytes written excluding NUL.
 */
size_t networking_tcp_unescape(const char *in, char *out, size_t out_size);

/**
 * Sanitize a reply for the transcript (pure, unit-tested): printable ASCII
 * plus newline/CR/tab plus ESC survive, every other byte becomes '.'.
 * @return bytes written excluding NUL.
 */
size_t networking_tcp_sanitize(const uint8_t *in, size_t len, char *out, size_t out_size);

/**
 * Auto-detect the local timezone over the network (no hardcoded zone).
 *
 * Fetches P4_CONFIG_TIMEZONE_URL quietly (no transcript output) on the calling
 * task and parses the timezone name + UTC offset. The caller must ensure Wi-Fi
 * is connected and must NOT run this on the LVGL task (it blocks up to the HTTP
 * timeout).
 *
 * @param offset_seconds_out  Receives the current UTC offset in seconds
 *                            (positive = east of UTC). Must not be NULL.
 * @param iana_out            Optional buffer for the IANA name (may be NULL).
 * @param iana_size           Size of @p iana_out.
 * @return ESP_OK on a parsed offset, ESP_ERR_NOT_FOUND when the response had no
 *         usable offset, or another error from the HTTP fetch.
 */
esp_err_t networking_time_detect(int *offset_seconds_out, char *iana_out, size_t iana_size);

/**
 * Store the target SSID/password for auto-connect and the boot policy.
 *
 * Used by the CONFIG.SYS `WIFI_SSID=` / `WIFI_PASSWORD=` directives. The
 * password is never echoed to the transcript, history, or debug log; it is
 * stored masked the same way the interactive `wifi connect` path does.
 *
 * @param ssid      Target SSID (empty string clears the target).
 * @param password  Target password (may be NULL/empty).
 */
void networking_wifi_set_boot_credentials(const char *ssid, const char *password);

/**
 * Control whether the Wi-Fi watchdog retries a connection to the stored
 * target SSID (the CONFIG.SYS `WIFI_AUTOCONNECT=` policy).
 *
 * @param enabled  true to allow the watchdog to retry, false to suppress it.
 */
void networking_wifi_set_boot_autoconnect(bool enabled);

/**
 * Read whether the Wi-Fi watchdog retries a connection to the stored target
 * SSID (the CONFIG.SYS `WIFI_AUTOCONNECT=` policy).
 *
 * @return true when watchdog retry is allowed, false when suppressed.
 */
bool networking_wifi_get_boot_autoconnect(void);

// ---- Status helpers ----
const char *networking_wifi_state_string(void);
networking_wifi_state_t networking_wifi_state(void);
esp_err_t networking_wifi_last_error(void);
bool networking_wifi_is_connected(void);
/**
 * Try to claim the Wi-Fi/Netif initialization task for a caller that is about
 * to mutate netif/Wi-Fi state (captive portal, chat host AP, and any future
 * SoftAP or APSTA consumer).
 *
 * This module owns the claim (mirroring the captive portal's
 * `wifi setup on|off` pattern), so higher layers must serialize through it
 * rather than calling esp_wifi_* or esp_netif_* directly.
 *
 * Every successful claim MUST be paired with exactly one
 * networking_wifi_release_init_task() on every return path.
 *
 * @return true when the claim was taken, false when an initialization is
 *         already in progress.
 */
bool networking_wifi_try_claim_init_task(void);

/**
 * Release a claim previously taken by networking_wifi_try_claim_init_task().
 */
void networking_wifi_release_init_task(void);

void networking_append_sysinfo_summary(void);

/**
 * Read the RSSI of the currently associated access point.
 *
 * Exists so the header status bar and any other consumer can report signal
 * strength without calling esp_wifi_* directly. Every ESP-Hosted and
 * esp_wifi_remote call in the firmware stays inside this module.
 *
 * @param rssi_out  Receives the RSSI in dBm. Untouched on failure.
 * @return true when a value was read, false when not associated or the
 *         query failed.
 */
bool networking_wifi_get_rssi(int *rssi_out);

// ---- OTA support hooks (consumed by components/c6ota) ----
esp_err_t networking_wifi_wait_for_ota(void);
bool networking_wifi_is_starting(void);
void networking_wifi_capture_restore_state(networking_wifi_restore_state_t *restore_state);
esp_err_t networking_wifi_shutdown(void);
esp_err_t networking_wifi_restore_after_ota_failure(const networking_wifi_restore_state_t *restore_state);
void networking_wifi_request_post_ota_restore(const networking_wifi_restore_state_t *restore_state);

/**
 * Re-establish Wi-Fi after light sleep shut it down (line-current palmtop
 * behaviour: the radio comes back without a manual `wifi connect`). Captures
 * the prior runtime/connection intent with `networking_wifi_capture_restore_state`
 * before sleeping, then queues a background restore on wake. Reuses the same
 * request shape as the post-OTA path.
 */
void networking_wifi_request_wake_restore(const networking_wifi_restore_state_t *restore_state);

#endif