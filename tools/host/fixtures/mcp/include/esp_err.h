/* SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 * @brief Test-only ESP-IDF error stub for tools/host_mcp_gate.py.
 */
#ifndef MCP_GATE_ESP_ERR_H
#define MCP_GATE_ESP_ERR_H
typedef int esp_err_t;
#define ESP_OK               0
#define ESP_FAIL            -1
#define ESP_ERR_INVALID_ARG -2
#define ESP_ERR_INVALID_STATE -3
#define ESP_ERR_INVALID_SIZE -4
#define ESP_ERR_NO_MEM      -5
const char *esp_err_to_name(esp_err_t error);
#endif
