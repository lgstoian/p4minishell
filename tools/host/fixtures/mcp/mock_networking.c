/* SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 * @brief GATE SCAFFOLDING ONLY - never compiled into firmware.
 *
 * Records the request the shipped mcp.c hands to the ONE HTTP client seam and
 * replays a canned JSON response supplied by the generated harness. It proves
 * header construction only; it never claims a real network result or a board.
 */
#include "mock_networking.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "shell.h"

mcp_mock_request_t g_mcp_mock;
char g_mcp_response[2048];
char g_mcp_transcript[16384];

void mcp_mock_reset(void)
{
    memset(&g_mcp_mock, 0, sizeof(g_mcp_mock));
    g_mcp_response[0] = '\0';
    g_mcp_transcript[0] = '\0';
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
    size_t i;

    (void)depth;
    (void)auth_user;
    (void)auth_pass;
    if (result == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(result, 0, sizeof(*result));

    g_mcp_mock.calls++;
    g_mcp_mock.method = (int)method;
    if (url != NULL) {
        snprintf(g_mcp_mock.url, sizeof(g_mcp_mock.url), "%s", url);
    }
    if (req_content_type != NULL) {
        snprintf(g_mcp_mock.content_type, sizeof(g_mcp_mock.content_type), "%s",
                 req_content_type);
    }
    if (req_body != NULL && req_len > 0) {
        size_t n = req_len < sizeof(g_mcp_mock.body) - 1
                       ? req_len : sizeof(g_mcp_mock.body) - 1;
        memcpy(g_mcp_mock.body, req_body, n);
        g_mcp_mock.body[n] = '\0';
    }
    g_mcp_mock.header_count = header_count;
    if (headers != NULL) {
        for (i = 0; i < header_count && i < NETWORKING_HTTP_MAX_EXTRA_HEADERS; i++) {
            if (headers[i].name != NULL) {
                snprintf(g_mcp_mock.header_names[i],
                         sizeof(g_mcp_mock.header_names[i]), "%s", headers[i].name);
            }
            if (headers[i].value != NULL) {
                snprintf(g_mcp_mock.header_values[i],
                         sizeof(g_mcp_mock.header_values[i]), "%s", headers[i].value);
            }
        }
    }

    result->body = (uint8_t *)malloc(strlen(g_mcp_response) + 1);
    if (result->body == NULL) {
        return ESP_ERR_NO_MEM;
    }
    strcpy((char *)result->body, g_mcp_response);
    result->body_size = strlen(g_mcp_response);
    result->http_status = 200;
    return ESP_OK;
}

const char *esp_err_to_name(esp_err_t error)
{
    (void)error;
    return "mock-error";
}

static void append(const char *text)
{
    size_t used = strlen(g_mcp_transcript);
    size_t room = sizeof(g_mcp_transcript) - used - 1;
    if (room > 0) {
        snprintf(g_mcp_transcript + used, room, "%s", text);
    }
}

static void append_fmt(const char *format, va_list args)
{
    size_t used = strlen(g_mcp_transcript);
    size_t room = sizeof(g_mcp_transcript) - used - 1;
    if (room > 0) {
        (void)vsnprintf(g_mcp_transcript + used, room, format, args);
    }
}

void shell_transcript_append_text(const char *text) { append(text); }
void shell_transcript_appendf_ansi(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    append_fmt(format, args);
    va_end(args);
}
void shell_print_ok(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    append_fmt(format, args);
    va_end(args);
}
void shell_print_error(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    append_fmt(format, args);
    va_end(args);
}
void shell_print_usage(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    append_fmt(format, args);
    va_end(args);
}
