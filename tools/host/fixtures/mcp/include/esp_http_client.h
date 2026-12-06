/* SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 * @brief Test-only esp_http_client method stub for tools/host_mcp_gate.py.
 */
#ifndef MCP_GATE_ESP_HTTP_CLIENT_H
#define MCP_GATE_ESP_HTTP_CLIENT_H
typedef enum {
    HTTP_METHOD_GET = 0,
    HTTP_METHOD_POST,
    HTTP_METHOD_PUT,
    HTTP_METHOD_PROPFIND,
} esp_http_client_method_t;
#endif
