/* SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 * @brief Test-only transcript stubs for tools/host_mcp_gate.py.
 */
#ifndef MCP_GATE_SHELL_H
#define MCP_GATE_SHELL_H
#include <stdarg.h>
void shell_transcript_append_text(const char *text);
void shell_transcript_appendf_ansi(const char *format, ...);
void shell_print_ok(const char *format, ...);
void shell_print_error(const char *format, ...);
void shell_print_usage(const char *format, ...);
#endif
