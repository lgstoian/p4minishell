/* SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 * @brief Gate-only recorder for what the real mcp.c sends to the one HTTP client.
 */
#ifndef MCP_GATE_MOCK_NETWORKING_H
#define MCP_GATE_MOCK_NETWORKING_H
#include <stddef.h>
#include "networking.h"

typedef struct {
    int calls;
    int method;
    char url[256];
    char content_type[64];
    size_t header_count;
    char header_names[NETWORKING_HTTP_MAX_EXTRA_HEADERS][64];
    char header_values[NETWORKING_HTTP_MAX_EXTRA_HEADERS][NETWORKING_HTTP_BEARER_MAX_BYTES + 16];
    char body[1024];
} mcp_mock_request_t;

extern mcp_mock_request_t g_mcp_mock;
extern char g_mcp_response[2048];
extern char g_mcp_transcript[16384];
void mcp_mock_reset(void);
#endif
