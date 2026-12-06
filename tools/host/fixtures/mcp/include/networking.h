/* SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 * @brief Test-only networking seam declaration for tools/host_mcp_gate.py.
 *
 * This mirrors the public seam requested in .agent/notes/W6-patch-requests.md.
 * The implementation in mock_networking.c is GATE SCAFFOLDING ONLY: it records
 * what the real mcp.c asks the one HTTP client to send. It is never compiled
 * into firmware and never claims a real network result.
 */
#ifndef MCP_GATE_NETWORKING_H
#define MCP_GATE_NETWORKING_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_http_client.h"

typedef struct {
    int http_status;
    char content_type[64];
    size_t content_length;
    uint8_t *body;
    size_t body_size;
} networking_http_result_t;

typedef struct {
    const char *name;
    const char *value;
} networking_http_header_t;

#define NETWORKING_HTTP_MAX_EXTRA_HEADERS 4
#define NETWORKING_HTTP_BEARER_MAX_BYTES  (128 + 8)

esp_err_t networking_http_request_ex(esp_http_client_method_t method,
                                     const char *url,
                                     const char *req_content_type,
                                     const uint8_t *req_body, size_t req_len,
                                     const char *depth,
                                     const char *auth_user, const char *auth_pass,
                                     const networking_http_header_t *headers,
                                     size_t header_count,
                                     networking_http_result_t *result);
#endif
