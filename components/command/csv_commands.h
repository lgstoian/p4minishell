/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file csv_commands.h
 * @brief Public `csv` grid surface: verbs plus the ONE bounded recalculation
 *        core shared by the firmware and the hardware-free host gate.
 *
 * @module command
 * @layer command
 * @domain data
 * @provides shell_command_csv, csv_substitute_refs, csv_format_field,
 *            csv_recalc_scratch_bytes, csv_sheet_recalc, csv_cell_error_t
 * @status experimental
 * @test tools/host_spreadsheet_gate.py,test/main/test_csv.c
 * @hard-rule ai-context.md#hard-rules
 *
 * Cell addressing accepts the original R<row>C<col> form and the usual
 * spreadsheet A1 form (A..AF columns, 1-based rows). Both are handled by the
 * single substitution walker in csv_commands.c, so a host probe and the
 * firmware cannot drift into two reference syntaxes.
 */
#ifndef P4MINISHELL_CSV_COMMANDS_H
#define P4MINISHELL_CSV_COMMANDS_H

#include <stdbool.h>
#include <stddef.h>
#include "p4minishell_config.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Per-cell recalculation outcome, copied to the caller's error array. */
typedef enum {
    CSV_CELL_OK = 0,       /**< literal, or a formula resolved to a value. */
    CSV_CELL_ERR_CYCLE,    /**< formula is (or feeds) a reference cycle. */
    CSV_CELL_ERR_VALUE     /**< malformed formula or a bounded pass overrun. */
} csv_cell_error_t;

/** Explicit error-cell text written into the grid on failure. */
#define CSV_CELL_ERR_CYCLE_TEXT "#CYCLE!"
#define CSV_CELL_ERR_VALUE_TEXT "#VALUE!"

/** Writable capacity each cell must provide for in-place recalculation. */
#ifndef CSV_CELL_BYTES
#define CSV_CELL_BYTES (P4_CONFIG_CSV_FIELD_BYTES + 1)
#endif

/** Maximum dependency-walk depth; deeper chains are reported as cycles. */
#ifndef CSV_RECALC_MAX_DEPTH
#define CSV_RECALC_MAX_DEPTH 64
#endif

/**
 * `csv rows|cols|cell|get|set|eval <file>` command entry point.
 * @return ERRORLEVEL: 0 ok, 1 none/error, 2 usage.
 */
int shell_command_csv(int argc, char **argv);

/**
 * Substitute R1C1 / A1 cell references in @p expr with grid numbers.
 * Pure and shared by the command layer and the host gate; @p out is always
 * NUL-terminated when @p out_size is non-zero.
 */
void csv_substitute_refs(const char *expr, char **cells, int rows, int cols,
                         char *out, size_t out_size);

/**
 * RFC-4180 field quoting used by `csv set` and the host save round-trip.
 * With @p out NULL (or @p out_size 0) returns the bytes needed, terminator
 * included. The single quoting implementation is in csv_commands.c.
 */
size_t csv_format_field(const char *text, char *out, size_t out_size);

/**
 * Bytes of caller-owned scratch required by csv_sheet_recalc().
 * The scratch holds one error byte per cell; the pure core never allocates
 * (the firmware caller uses p4heap, the host gate uses malloc).
 * @return 0 for invalid dimensions, otherwise the exact byte count.
 */
size_t csv_recalc_scratch_bytes(int rows, int cols);

/**
 * Bounded, in-place recalculation of an in-memory CSV grid.
 *
 * Every cell whose text starts with '=' is evaluated through the ONE
 * `calc_evaluate()` engine after cell references have been substituted.
 * Reference cycles are detected with a depth-bounded walk and written back as
 * CSV_CELL_ERR_CYCLE_TEXT; malformed formulas and pass overruns become
 * CSV_CELL_ERR_VALUE_TEXT. Literal cells are left untouched.
 *
 * @param cells       Flat rows*cols array of writable texts, each at least
 *                    CSV_CELL_BYTES bytes; updated in place on success/error.
 * @param rows        Row count (1..P4_CONFIG_CSV_ROWS_MAX).
 * @param cols        Column count (1..P4_CONFIG_CSV_MAX_COLS).
 * @param errors_out  Optional rows*cols int array receiving csv_cell_error_t.
 * @param scratch     Caller buffer of at least csv_recalc_scratch_bytes() bytes.
 * @return Number of cells in an error state (0 means every formula resolved),
 *         or -1 for invalid arguments.
 */
int csv_sheet_recalc(char **cells, int rows, int cols, int *errors_out,
                     void *scratch);

#ifdef __cplusplus
}
#endif

#endif /* P4MINISHELL_CSV_COMMANDS_H */
