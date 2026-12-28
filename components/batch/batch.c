/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file batch.c
 * @brief Batch engine, environment variables, and batch language commands.
 *
 * Owns the `.bat` interpreter: file execution with nesting, label scanning,
 * `goto`, `for` loops, the multi-stage `|` pipe operator, the RAM-only
 * environment variable table, PATH, variable expansion, errorlevel tracking,
 * `setlocal`/`endlocal` environment scoping, and every batch language
 * command. All transcript output and debug logging go through shell.c; all SD
 * access goes through storage.c; interactive keypress waits go through the
 * shell core's key queue.
 *
 * State owned here:
 *   - Environment variables and PATH (RAM-only, 24 slots)
 *   - The setlocal snapshot stack
 *   - Active batch frame stack, errorlevel, pending goto target, stop mode
 */

#include "batch.h"
#include "batch_env_internal.h"
#include "batch_io.h"
#include "error_strings.h"
/* The batch verbs need the guarded-session and service prototypes but never
 * touch a FATFS FRESULT. Hiding that one FATFS-typed declaration keeps the
 * interpreter host-compilable without changing any firmware behaviour. */
#define P4_STORAGE_NO_FATFS_TYPES 1
#include "storage.h"
#include "filetype.h"
#include "modal_surf.h"
#include "shell.h"
#include "shell_debug.h"
#include "markdown.h"
#include "ansi_palette.h"
#include "p4minishell_config.h"
#include "clock.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_mac.h"
/* The only BSP fact the verbs use is the SD mount point, which lives in the
 * hardware-free board_identity.h (staged by every build, including the host
 * lane). Including esp-bsp.h here would drag the whole board BSP — LVGL, I2S,
 * SDMMC — into a component that needs none of it. */
#include "board_identity.h"
#define BSP_SD_MOUNT_POINT BOARD_CFG_SD_MOUNT_POINT
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "p4heap.h"
#include "tui.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <ctype.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/param.h>
#include <sys/stat.h>
#include <unistd.h>

/* The optional I/O backend can remap the SD mount onto a host fixture root.
 * With no backend installed these are exactly the plain C calls the firmware
 * has always used; the seam adds no second filesystem implementation. */
static FILE *batch_file_open(const char *path, const char *mode)
{
    const batch_io_ops_t *ops = batch_io_ops_get();
    return (ops != NULL && ops->file_open != NULL) ? ops->file_open(path, mode)
                                                   : fopen(path, mode);
}

static esp_err_t batch_stat_path(const char *path, struct stat *st)
{
    const batch_io_ops_t *ops = batch_io_ops_get();
    return (ops != NULL && ops->stat_path != NULL) ? ops->stat_path(path, st)
                                                   : shell_sd_stat_path(path, st);
}

/* Backward-compatibility aliases */
#define BATCH_TAG                       P4_CONFIG_SHELL_TAG
#define SHELL_PROMPT                    P4_CONFIG_SHELL_PROMPT
#define SHELL_COMMAND_BYTES             P4_CONFIG_COMMAND_BYTES
#define SHELL_SD_PATH_BYTES             P4_CONFIG_SD_PATH_BYTES
#define SHELL_ENV_VAR_MAX               P4_CONFIG_ENV_VAR_MAX
#define SHELL_ENV_NAME_BYTES            P4_CONFIG_ENV_NAME_BYTES
#define SHELL_ENV_VALUE_BYTES           P4_CONFIG_ENV_VALUE_BYTES
#define SHELL_ALIAS_MAX                 P4_CONFIG_ALIAS_MAX
#define SHELL_ALIAS_NAME_BYTES          P4_CONFIG_ALIAS_NAME_BYTES
#define SHELL_ALIAS_VALUE_BYTES         P4_CONFIG_ALIAS_VALUE_BYTES
#define SHELL_ALIAS_PROFILE             P4_CONFIG_ALIAS_PROFILE
#define SHELL_BIND_MAX                    P4_CONFIG_BIND_MAX
#define SHELL_BIND_VALUE_BYTES            P4_CONFIG_BIND_VALUE_BYTES
#define SHELL_BIND_PROFILE                P4_CONFIG_BIND_PROFILE
#define SHELL_MACRO_BYTES                 P4_CONFIG_MACRO_BYTES
#define SHELL_MACRO_DEFAULT_FILE          P4_CONFIG_MACRO_DEFAULT_FILE
#define SHELL_BATCH_LINE_BYTES          P4_CONFIG_BATCH_LINE_BYTES
#define SHELL_BATCH_ARGS_MAX            P4_CONFIG_BATCH_ARGS_MAX
#define SHELL_BATCH_DEPTH_MAX           P4_CONFIG_BATCH_DEPTH_MAX
#define SHELL_BATCH_LABEL_MAX           P4_CONFIG_BATCH_LABEL_MAX
#define SHELL_BATCH_LABEL_BYTES         P4_CONFIG_BATCH_LABEL_BYTES
#define SHELL_PAUSE_DELAY_MS            P4_CONFIG_PAUSE_DELAY_MS
#define SHELL_PIPE_SETTLE_DELAY_MS      P4_CONFIG_PIPE_SETTLE_DELAY_MS
#define SHELL_PIPE_STAGE_MAX            P4_CONFIG_PIPE_STAGE_MAX
#define SHELL_SETLOCAL_DEPTH_MAX        P4_CONFIG_SETLOCAL_DEPTH_MAX
#define SHELL_KEY_WAIT_TIMEOUT_MS       P4_CONFIG_KEY_WAIT_TIMEOUT_MS

/* ========================================================================
 * TYPES
 * ========================================================================
 * The types the environment core also touches (the variable slot, the batch
 * frame, the per-worker context) live in batch_env_internal.h, so both
 * translation units see one definition.
 */


/* ========================================================================
 * INTERNAL STATE
 * ======================================================================== */

static bool s_initialized = false;

/* Command pipeline hooks registered by command_init(). The table itself is
 * defined in batch_env.c next to batch_run_nested(), its consumer. */

/* ---- Aliases (DOSKEY-style macros, RAM-only until /save) ---- */

/** One RAM-only alias slot. */
typedef struct {
    bool used;
    char name[SHELL_ALIAS_NAME_BYTES];
    char value[SHELL_ALIAS_VALUE_BYTES];
} shell_alias_t;

static shell_alias_t s_aliases[SHELL_ALIAS_MAX];

/* ---- Key binds (F1..F12 command lines, RAM-only until /save) ---- */

/** USB HID codes for F1..F12 (standard HID usage table). */
#define SHELL_BIND_F1_CODE 0x3A
#define SHELL_BIND_F12_CODE 0x45

/** Ctrl+letter chord codes: 0x80 | HID letter (a=0x04..z=0x1D). */
#define SHELL_BIND_CHORD_FLAG 0x80
#define SHELL_BIND_LETTER_MIN 0x04
#define SHELL_BIND_LETTER_MAX 0x1D
/** Reserved chord: ^C is the foreground break, never bindable. */
#define SHELL_BIND_CHORD_C 0x06

/** USB HID Ctrl modifier bits (mirrored from components/usb/usb.h;
 *  batch cannot include usb.h, same as shell.c). */
#define SHELL_BIND_MOD_LCTRL 0x01
#define SHELL_BIND_MOD_RCTRL 0x10

/** True for bindable F-key and chord codes (^C excluded). */
static bool shell_bind_code_valid(uint8_t code)
{
    if (code >= SHELL_BIND_F1_CODE && code <= SHELL_BIND_F12_CODE) {
        return true;
    }
    if ((code & SHELL_BIND_CHORD_FLAG) != 0) {
        uint8_t hid = code & (uint8_t)~SHELL_BIND_CHORD_FLAG;
        return hid >= SHELL_BIND_LETTER_MIN && hid <= SHELL_BIND_LETTER_MAX &&
               hid != SHELL_BIND_CHORD_C;
    }
    return false;
}

/** One bound function key. */
typedef struct {
    bool used;
    uint8_t key;
    char value[SHELL_BIND_VALUE_BYTES];
} shell_bind_t;

static shell_bind_t s_binds[SHELL_BIND_MAX];

/* The per-worker batch execution state (slot 0 + the `start` pool) lives in
 * batch_env.c with the environment table it snapshot-scopes; the `s_*` names
 * below are its accessor macros, declared in batch_env_internal.h. */
static bool s_default_echo = true;   /* CONFIG.SYS ECHO ON|OFF sets this; batch frames inherit it */

/**
 * setlocal environment scope stack.
 *
 * Each entry is a full snapshot of the variable table taken when `setlocal`
 * ran. `endlocal` restores the top snapshot, and any scope a batch file
 * leaves open is unwound automatically when that frame returns — exactly the
 * COMMAND.COM contract. Snapshots are heap-allocated because the table is
 * large enough that a static stack would waste RAM on a board that mostly
 * never uses setlocal.
 */

/* ========================================================================
 * FORWARD DECLARATIONS
 * ======================================================================== */

static void shell_env_print_all(void);
static bool shell_in_label_call(const shell_batch_frame_t *frame);
static bool shell_setlocal_push(void);
static bool shell_setlocal_pop(void);
static void shell_setlocal_unwind_to(int depth);
static bool shell_is_label(const char *line);
static void shell_extract_label_name(const char *line, char *name, size_t name_size);
static long shell_find_label_pos(shell_batch_frame_t *frame, const char *label_name);
static void shell_scan_batch_labels(shell_batch_frame_t *frame, FILE *file);
static void shell_execute_for_loop(shell_batch_frame_t *frame, char *command_line);
static void shell_execute_for_loop_body(shell_batch_frame_t *frame, char *command_line);
static char *shell_frame_fgets(shell_batch_frame_t *frame, char *buf, int size);
static long shell_frame_tell(shell_batch_frame_t *frame);
static void shell_frame_seek(shell_batch_frame_t *frame, long pos);
static void shell_frame_load(shell_batch_frame_t *frame, FILE *file);
static void shell_execute_label_block(const char *verb, const char *label,
                                      int argc, char **argv);
static esp_err_t shell_batch_run_internal(const char *path, const char *start_label,
                                          int argc, char **argv);

/* ========================================================================
 * COMMAND MODULE HOOKS
 * ======================================================================== */

void batch_register_command_ops(const batch_command_ops_t *ops)
{
    if (ops == NULL) {
        memset(&s_command_ops, 0, sizeof(s_command_ops));
        return;
    }

    s_command_ops = *ops;
}

/* ========================================================================
 * ENVIRONMENT TABLE REPORT
 * ========================================================================
 * The table itself lives in batch_env.c (hardware-free); only the `set`
 * listing stays here because it writes to the transcript.
 */

static void shell_env_print_all(void)
{
    size_t index;
    bool any = false;

    /* Pass 1: globals with overlay overrides (a background task sees its
     * private values; shadow-cleared names are skipped). Copy out under
     * lock, print after: never hold the shared lock across transcript
     * calls. Scan only the global class range of the pool. */
    for (index = s_class_start[SHELL_CLASS_GLOBAL];
         index < s_class_start[SHELL_CLASS_GLOBAL] + s_class_budget[SHELL_CLASS_GLOBAL];
         index++) {
        bool used = false;
        char name[SHELL_ENV_NAME_BYTES];
        char value[SHELL_ENV_VALUE_BYTES];
        batch_shared_take();
        used = s_shell_env_vars[index].used;
        if (used) {
            snprintf(name, sizeof(name), "%s", s_shell_env_vars[index].name);
            (void)shell_env_effective(s_shell_env_vars[index].name, value, sizeof(value));
        }
        batch_shared_give();
        if (!used || value[0] == '\0') {
            continue;
        }
        shell_transcript_appendf_ansi(SH_LBL "%s" SH_RST "=" SH_VAL "%s" SH_RST "\n", name, value);
        any = true;
    }
    /* Pass 2: overlay-only names (a job's private vars invisible globally). */
    {
        shell_env_var_t *overlay = batch_bg_overlay(false);

        if (overlay != NULL) {
            for (index = 0; index < P4_CONFIG_BG_ENV_SLOTS; index++) {
                if (overlay[index].used && overlay[index].value[0] != '\0' &&
                    shell_env_find_slot(overlay[index].name) == NULL) {
                    shell_transcript_appendf_ansi(SH_LBL "%s" SH_RST "=" SH_VAL "%s" SH_RST "\n",
                                                  overlay[index].name, overlay[index].value);
                    any = true;
                }
            }
        }
    }

    if (!any) {
        shell_print_muted("No environment variables defined");
    }
}

/* ========================================================================
 * ALIASES (alias / unalias, DOSKEY-style macros)
 * ========================================================================
 * A small RAM-only macro table. When a command is typed at the prompt, the
 * leading word is expanded to the alias value before parsing (DOSKEY
 * behaviour), so `alias ll=dir /s` makes `ll` run `dir /s`. Aliases are NOT
 * expanded inside batch files, so an alias can never shadow a batch verb.
 *
 * Persistence: `alias /save` writes `alias name="value"` lines to the SD
 * profile (P4_CONFIG_ALIAS_PROFILE); boot.c auto-runs that batch file after
 * CONFIG.SYS, and `alias /load` reloads it manually.
 */

static void shell_alias_normalize_name(const char *name, char *output, size_t output_size)
{
    size_t index = 0;

    if (output == NULL || output_size == 0) {
        return;
    }
    output[0] = '\0';
    if (name == NULL) {
        return;
    }
    while (name[index] != '\0' && index + 1 < output_size) {
        output[index] = (char)toupper((unsigned char)name[index]);
        index++;
    }
    output[index] = '\0';
}

static bool shell_alias_name_is_valid(const char *name)
{
    size_t index;

    if (name == NULL || name[0] == '\0') {
        return false;
    }
    for (index = 0; name[index] != '\0'; index++) {
        if (!(isalnum((unsigned char)name[index]) || name[index] == '_')) {
            return false;
        }
    }
    return true;
}

static shell_alias_t *shell_alias_find_slot(const char *name)
{
    char normalized[SHELL_ALIAS_NAME_BYTES];
    size_t index;

    shell_alias_normalize_name(name, normalized, sizeof(normalized));
    for (index = 0; index < SHELL_ALIAS_MAX; index++) {
        if (s_aliases[index].used && strcmp(s_aliases[index].name, normalized) == 0) {
            return &s_aliases[index];
        }
    }
    return NULL;
}

const char *shell_alias_get(const char *name)
{
    shell_alias_t *slot = shell_alias_find_slot(name);

    return slot != NULL ? slot->value : NULL;
}

esp_err_t shell_alias_set(const char *name, const char *value)
{
    char normalized[SHELL_ALIAS_NAME_BYTES];
    shell_alias_t *slot;
    esp_err_t result = ESP_OK;

    shell_alias_normalize_name(name, normalized, sizeof(normalized));
    if (!shell_alias_name_is_valid(normalized)) {
        return ESP_ERR_INVALID_ARG;
    }

    batch_shared_take();
    slot = shell_alias_find_slot(normalized);
    if (value == NULL || value[0] == '\0') {
        if (slot != NULL) {
            memset(slot, 0, sizeof(*slot));
        }
        batch_shared_give();
        return ESP_OK;
    }

    if (slot == NULL) {
        size_t index;

        for (index = 0; index < SHELL_ALIAS_MAX; index++) {
            if (!s_aliases[index].used) {
                slot = &s_aliases[index];
                break;
            }
        }
        if (slot == NULL) {
            result = ESP_ERR_NO_MEM;
        }
    }

    if (result == ESP_OK) {
        slot->used = true;
        snprintf(slot->name, sizeof(slot->name), "%s", normalized);
        snprintf(slot->value, sizeof(slot->value), "%s", value);
    }
    batch_shared_give();
    return result;
}

int shell_alias_count(void)
{
    size_t index;
    int count = 0;

    for (index = 0; index < SHELL_ALIAS_MAX; index++) {
        if (s_aliases[index].used) {
            count++;
        }
    }
    return count;
}

bool shell_alias_get_by_index(int index, char *name_out, size_t name_size,
                              char *value_out, size_t value_size)
{
    size_t cursor = 0;
    int seen = 0;

    if (name_out == NULL || value_out == NULL) {
        return false;
    }
    for (cursor = 0; cursor < SHELL_ALIAS_MAX; cursor++) {
        if (!s_aliases[cursor].used) {
            continue;
        }
        if (seen == index) {
            snprintf(name_out, name_size, "%s", s_aliases[cursor].name);
            snprintf(value_out, value_size, "%s", s_aliases[cursor].value);
            return true;
        }
        seen++;
    }
    return false;
}


/* ========================================================================
 * ALIAS EXPANSION
 * ========================================================================
 * The alias table itself lives in batch.c (with the `alias` / `unalias`
 * commands and their SD persistence); this is only the prompt-time
 * first-word expansion, which needs the shared variable/context state above.
 */

bool batch_alias_expand_command(const char *command, char *out, size_t out_size)
{
    char first_word[SHELL_ALIAS_NAME_BYTES];
    const char *cursor;
    const char *rest;
    size_t first_len = 0;
    size_t value_len;
    size_t rest_len;
    const char *value;
    size_t pos = 0;

    if (command == NULL || out == NULL || out_size == 0) {
        return false;
    }
    /* DOSKEY macros expand only at the interactive prompt, never inside a
     * batch file, so an alias cannot shadow a batch verb. */
    if (s_active_batch_frame != NULL) {
        return false;
    }

    cursor = command;
    while (*cursor == ' ' || *cursor == '\t') {
        cursor++;
    }
    while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t' &&
           first_len + 1 < sizeof(first_word)) {
        first_word[first_len++] = *cursor;
        cursor++;
    }
    first_word[first_len] = '\0';
    if (first_len == 0) {
        return false;
    }

    value = shell_alias_get(first_word);
    if (value == NULL) {
        return false;
    }

    rest = cursor;
    while (*rest == ' ' || *rest == '\t') {
        rest++;
    }
    value_len = strlen(value);
    rest_len = strlen(rest);

    if (value_len + (rest_len > 0 ? rest_len + 1 : 0) + 1 > out_size) {
        return false;
    }

    memcpy(out, value, value_len);
    pos = value_len;
    if (rest_len > 0) {
        out[pos++] = ' ';
        memcpy(out + pos, rest, rest_len);
        pos += rest_len;
    }
    out[pos] = '\0';
    return true;
}

/** Write the alias table to the given resolved SD path as `alias` lines. */
static esp_err_t shell_alias_save_to(const char *resolved_path)
{
    shell_sd_session_t session;
    char tmp[SHELL_SD_PATH_BYTES + 8];
    FILE *file = NULL;
    int index;

    if (shell_sd_begin(&session) != ESP_OK) {
        return ESP_ERR_NOT_FOUND;
    }

    snprintf(tmp, sizeof(tmp), "%s.tmp", resolved_path);

    {
        uint64_t needed = (uint64_t)SHELL_ALIAS_MAX *
                          (SHELL_ALIAS_NAME_BYTES + SHELL_ALIAS_VALUE_BYTES + 16) + 256;
        uint64_t reclaim = storage_get_file_size(resolved_path);
        if (!storage_check_free_space(needed, reclaim, "alias save")) {
            shell_sd_end(&session, "alias");
            return ESP_ERR_INVALID_STATE;
        }
    }

    file = batch_file_open(tmp, "w");
    if (file == NULL) {
        shell_sd_end(&session, "alias");
        return ESP_ERR_NOT_FOUND;
    }

    for (index = 0; index < SHELL_ALIAS_MAX; index++) {
        bool used;
        char name[SHELL_ALIAS_NAME_BYTES];
        char value[SHELL_ALIAS_VALUE_BYTES];

        /* Copy out under lock, print/write after: never hold the shared
         * lock across transcript or filesystem calls. */
        batch_shared_take();
        used = s_aliases[index].used;
        if (used) {
            snprintf(name, sizeof(name), "%s", s_aliases[index].name);
            snprintf(value, sizeof(value), "%s", s_aliases[index].value);
        }
        batch_shared_give();
        if (!used) {
            continue;
        }
        /* Values containing a double quote cannot round-trip through the
         * batch quoting used by the profile; skip them rather than write a
         * line that would load wrong. */
        if (strchr(value, '"') != NULL) {
            shell_print_warning("alias: skipped %s (value contains a double quote)",
                                name);
            continue;
        }
        fprintf(file, "alias %s=\"%s\"\n", name, value);
    }

    if (fflush(file) != 0 || fclose(file) != 0) {
        remove(tmp);
        shell_sd_end(&session, "alias");
        return ESP_ERR_INVALID_RESPONSE;
    }

    /* FATFS f_rename refuses to overwrite an existing target: remove it first. */
    if (rename(tmp, resolved_path) != 0) {
        remove(resolved_path);
        if (rename(tmp, resolved_path) != 0) {
            remove(tmp);
            shell_sd_end(&session, "alias");
            return ESP_ERR_INVALID_RESPONSE;
        }
    }

    shell_sd_end(&session, "alias");
    return ESP_OK;
}

/** Resolve an alias-profile path (argument or the configured default). */
static esp_err_t shell_alias_resolve_profile(const char *arg, char *out, size_t out_size)
{
    if (arg != NULL && arg[0] != '\0') {
        return shell_fs_resolve_path(arg, out, out_size);
    }
    return shell_fs_resolve_path(SHELL_ALIAS_PROFILE, out, out_size);
}

void shell_command_alias(int argc, char **argv)
{
    int index;

    if (argc == 1) {
        int slot;
        bool any = false;

        if (shell_alias_count() == 0) {
            shell_print_muted("No aliases defined");
            return;
        }
        for (slot = 0; slot < SHELL_ALIAS_MAX; slot++) {
            bool used = false;
            char name[SHELL_ALIAS_NAME_BYTES];
            char value[SHELL_ALIAS_VALUE_BYTES];
            batch_shared_take();
            used = s_aliases[slot].used;
            if (used) {
                snprintf(name, sizeof(name), "%s", s_aliases[slot].name);
                snprintf(value, sizeof(value), "%s", s_aliases[slot].value);
            }
            batch_shared_give();
            if (!used) {
                continue;
            }
            shell_transcript_appendf_ansi(SH_LBL "%s" SH_RST "=" SH_VAL "%s" SH_RST "\n",
                                          name, value);
            any = true;
        }
        if (!any) {
            shell_print_muted("No aliases defined");
        }
        return;
    }

    /* Flags. */
    if (argv[1][0] == '/') {
        if (shell_text_equals_ignore_case(argv[1], "/save")) {
            char resolved[SHELL_SD_PATH_BYTES];
            const char *file_arg = (argc >= 3) ? argv[2] : NULL;
            esp_err_t error;

            if (argc > 3) {
                shell_print_usage("Usage: alias /save [file]");
                return;
            }
            if (shell_alias_resolve_profile(file_arg, resolved, sizeof(resolved)) != ESP_OK) {
                shell_print_error("alias: invalid profile path");
                return;
            }
            error = shell_alias_save_to(resolved);
            if (error != ESP_OK) {
                shell_print_error("alias: could not save the profile (%s)", esp_err_to_name(error));
                return;
            }
            shell_print_ok("alias: saved %d alias(es) to %s", shell_alias_count(), resolved);
            return;
        }

        if (shell_text_equals_ignore_case(argv[1], "/load")) {
            char resolved[SHELL_SD_PATH_BYTES];
            const char *file_arg = (argc >= 3) ? argv[2] : NULL;
            esp_err_t error;

            if (argc > 3) {
                shell_print_usage("Usage: alias /load [file]");
                return;
            }
            if (shell_alias_resolve_profile(file_arg, resolved, sizeof(resolved)) != ESP_OK) {
                shell_print_error("alias: invalid profile path");
                return;
            }
            /* The profile is a batch file of `alias` lines; run it through the
             * batch pipeline. Alias expansion is suppressed inside it, so the
             * `alias` commands define the table. */
            error = shell_execute_batch_file(resolved, 0, NULL);
            if (error != ESP_OK) {
                shell_print_error("alias: could not load the profile (%s)", esp_err_to_name(error));
                return;
            }
            shell_print_ok("alias: loaded %d alias(es) from %s", shell_alias_count(), resolved);
            return;
        }

        if (shell_text_equals_ignore_case(argv[1], "/clear")) {
            if (argc != 2) {
                shell_print_usage("Usage: alias /clear");
                return;
            }
            batch_shared_take();
            for (index = 0; index < SHELL_ALIAS_MAX; index++) {
                memset(&s_aliases[index], 0, sizeof(s_aliases[index]));
            }
            batch_shared_give();
            shell_print_ok("alias: all aliases cleared");
            return;
        }

        shell_print_error("alias: unknown option %s", argv[1]);
        shell_print_usage("Usage: alias [name[=value]] | alias /save [/load] [file] | alias /clear");
        return;
    }

    /* `alias name` or `alias name=value`. The value may be quoted with spaces. */
    {
        char *equals = strchr(argv[1], '=');

        if (equals == NULL) {
            const char *value = shell_alias_get(argv[1]);
            if (value == NULL) {
                shell_print_error("alias: %s is not defined", argv[1]);
                return;
            }
            shell_transcript_appendf_ansi(SH_LBL "%s" SH_RST "=" SH_VAL "%s" SH_RST "\n",
                                          argv[1], value);
            return;
        }

        *equals = '\0';
        /* The value is the text after `=`. Unquoted multi-word values are
         * joined from the remaining tokens (like `echo`/`set`) instead of
         * silently dropping everything after the first word. */
        {
            char *value = malloc(SHELL_ALIAS_VALUE_BYTES);
            bool truncated = false;

            if (value == NULL) {
                shell_print_error("alias: out of memory");
                return;
            }
            snprintf(value, SHELL_ALIAS_VALUE_BYTES, "%s", equals + 1);
            for (index = 2; index < argc; index++) {
                size_t used = strlen(value);

                if (used + 1 >= SHELL_ALIAS_VALUE_BYTES) {
                    truncated = true;
                    break;
                }
                value[used++] = ' ';
                value[used] = '\0';
                strncat(value, argv[index], SHELL_ALIAS_VALUE_BYTES - used - 1);
            }
            if (shell_alias_set(argv[1], value) != ESP_OK) {
                free(value);
                shell_print_error("alias: invalid alias name or the table is full");
                return;
            }
            if (truncated) {
                shell_print_warning("alias: value truncated to %d bytes",
                                    SHELL_ALIAS_VALUE_BYTES - 1);
            }
            free(value);
        }
        shell_print_ok("alias: %s set", argv[1]);
    }
}

void shell_command_unalias(int argc, char **argv)
{
    if (argc != 2) {
        shell_print_usage("Usage: unalias <name>");
        return;
    }
    (void)shell_alias_set(argv[1], "");
    shell_print_ok("unalias: %s removed", argv[1]);
}

/* ========================================================================
 * KEY BINDS (bind F1..F12, USB function keys)
 * ========================================================================
 * A small RAM-only table mapping USB HID function keys to command lines.
 * A bound key fires its line onto the command worker while the prompt is
 * idle (the shell checks the table in the non-printable-key path, after
 * the modal and key-wait guards, and submits via execute_command_async).
 *
 * Persistence mirrors aliases: `bind /save` writes `bind Fx <line>` lines
 * to the SD profile (P4_CONFIG_BIND_PROFILE); boot.c auto-runs that batch
 * file after the alias profile, and `bind /load` reloads it manually.
 */

/** Parse a key name (F1..F12 or ^<letter>, case-insensitive). */
static bool shell_bind_parse_key(const char *name, uint8_t *code_out)
{
    long number;
    char *end = NULL;

    if (name == NULL || code_out == NULL) {
        return false;
    }
    /* Chord form first: ^<letter>. ^C parses (so the verb can name the
     * reservation); shell_bind_code_valid() still rejects it for storage. */
    if (name[0] == '^' && name[1] != '\0' && name[2] == '\0' &&
        isalpha((unsigned char)name[1])) {
        uint8_t hid = (uint8_t)(SHELL_BIND_LETTER_MIN +
                                (tolower((unsigned char)name[1]) - 'a'));
        *code_out = (uint8_t)(SHELL_BIND_CHORD_FLAG | hid);
        return true;
    }
    if ((name[0] != 'F' && name[0] != 'f') || name[1] == '\0' || strlen(name) > 3) {
        return false;
    }
    number = strtol(name + 1, &end, 10);
    if (end == name + 1 || *end != '\0' || number < 1 || number > 12) {
        return false;
    }
    *code_out = (uint8_t)(SHELL_BIND_F1_CODE + number - 1);
    return true;
}

/** Format a code back to its name (F1..F12, ^X for chords). */
static void shell_bind_format_key(uint8_t code, char *out, size_t out_size)
{
    if (out == NULL || out_size == 0) {
        return;
    }
    if ((code & SHELL_BIND_CHORD_FLAG) != 0) {
        uint8_t hid = code & (uint8_t)~SHELL_BIND_CHORD_FLAG;
        if (hid >= SHELL_BIND_LETTER_MIN && hid <= SHELL_BIND_LETTER_MAX) {
            snprintf(out, out_size, "^%c", (char)('A' + (hid - SHELL_BIND_LETTER_MIN)));
            return;
        }
    }
    if (code < SHELL_BIND_F1_CODE || code > SHELL_BIND_F12_CODE) {
        snprintf(out, out_size, "0x%02X", code);
        return;
    }
    snprintf(out, out_size, "F%u", (unsigned)(code - SHELL_BIND_F1_CODE + 1));
}

static shell_bind_t *shell_bind_find_slot(uint8_t code)
{
    size_t index;
    for (index = 0; index < SHELL_BIND_MAX; index++) {
        if (s_binds[index].used && s_binds[index].key == code) {
            return &s_binds[index];
        }
    }
    return NULL;
}

esp_err_t shell_bind_set(uint8_t code, const char *line)
{
    shell_bind_t *slot;

    if (!shell_bind_code_valid(code)) {
        return ESP_ERR_INVALID_ARG;
    }
    batch_shared_take();
    slot = shell_bind_find_slot(code);
    if (line == NULL || line[0] == '\0') {
        if (slot != NULL) {
            memset(slot, 0, sizeof(*slot));
        }
        batch_shared_give();
        return ESP_OK;
    }
    if (slot == NULL) {
        size_t index;
        for (index = 0; index < SHELL_BIND_MAX; index++) {
            if (!s_binds[index].used) {
                slot = &s_binds[index];
                break;
            }
        }
        if (slot == NULL) {
            batch_shared_give();
            return ESP_ERR_NO_MEM;
        }
    }
    slot->used = true;
    slot->key = code;
    snprintf(slot->value, sizeof(slot->value), "%s", line);
    batch_shared_give();
    return ESP_OK;
}

bool shell_bind_lookup_fkey(uint8_t code, char *out, size_t out_size)
{
    shell_bind_t *slot;
    bool found = false;

    if (out == NULL || out_size == 0) {
        return false;
    }
    out[0] = '\0';
    if (!shell_bind_code_valid(code)) {
        return false;
    }
    batch_shared_take();
    slot = shell_bind_find_slot(code);
    if (slot != NULL) {
        snprintf(out, out_size, "%s", slot->value);
        found = true;
    }
    batch_shared_give();
    return found;
}

bool shell_bind_lookup_chord(uint8_t key_code, uint8_t modifiers,
                             char *out, size_t out_size)
{
    shell_bind_t *slot;
    uint8_t code;
    bool found = false;

    if (out == NULL || out_size == 0) {
        return false;
    }
    out[0] = '\0';
    /* Ctrl held with a letter key; ^C never matches (foreground break). */
    if ((modifiers & (SHELL_BIND_MOD_LCTRL | SHELL_BIND_MOD_RCTRL)) == 0 ||
        key_code < SHELL_BIND_LETTER_MIN || key_code > SHELL_BIND_LETTER_MAX ||
        key_code == SHELL_BIND_CHORD_C) {
        return false;
    }
    code = (uint8_t)(SHELL_BIND_CHORD_FLAG | key_code);
    batch_shared_take();
    slot = shell_bind_find_slot(code);
    if (slot != NULL) {
        snprintf(out, out_size, "%s", slot->value);
        found = true;
    }
    batch_shared_give();
    return found;
}

int shell_bind_count(void)
{
    size_t index;
    int count = 0;

    for (index = 0; index < SHELL_BIND_MAX; index++) {
        if (s_binds[index].used) {
            count++;
        }
    }
    return count;
}

bool shell_bind_get_by_index(int index, uint8_t *code_out, char *value_out, size_t value_size)
{
    size_t cursor = 0;
    int seen = 0;

    if (code_out == NULL || value_out == NULL) {
        return false;
    }
    for (cursor = 0; cursor < SHELL_BIND_MAX; cursor++) {
        if (!s_binds[cursor].used) {
            continue;
        }
        if (seen == index) {
            *code_out = s_binds[cursor].key;
            snprintf(value_out, value_size, "%s", s_binds[cursor].value);
            return true;
        }
        seen++;
    }
    return false;
}

/** Write the bind table to the given resolved SD path as `bind` lines. */
static esp_err_t shell_bind_save_to(const char *resolved_path)
{
    shell_sd_session_t session;
    char tmp[SHELL_SD_PATH_BYTES + 8];
    FILE *file = NULL;
    int index;

    if (shell_sd_begin(&session) != ESP_OK) {
        return ESP_ERR_NOT_FOUND;
    }
    snprintf(tmp, sizeof(tmp), "%s.tmp", resolved_path);
    {
        uint64_t needed = (uint64_t)SHELL_BIND_MAX *
                          (SHELL_BIND_VALUE_BYTES + 16) + 256;
        uint64_t reclaim = storage_get_file_size(resolved_path);
        if (!storage_check_free_space(needed, reclaim, "bind save")) {
            shell_sd_end(&session, "bind");
            return ESP_ERR_INVALID_STATE;
        }
    }
    file = batch_file_open(tmp, "w");
    if (file == NULL) {
        shell_sd_end(&session, "bind");
        return ESP_ERR_NOT_FOUND;
    }
    for (index = 0; index < SHELL_BIND_MAX; index++) {
        bool used;
        uint8_t code = 0;
        char value[SHELL_BIND_VALUE_BYTES];
        char keyname[8];

        /* Copy out under lock, print/write after: never hold the shared
         * lock across transcript or filesystem calls. */
        batch_shared_take();
        used = s_binds[index].used;
        if (used) {
            code = s_binds[index].key;
            snprintf(value, sizeof(value), "%s", s_binds[index].value);
        }
        batch_shared_give();
        if (!used) {
            continue;
        }
        /* Values containing a double quote cannot round-trip through the
         * batch quoting used by the profile; skip them rather than write a
         * line that would load wrong (same policy as aliases). */
        if (strchr(value, '"') != NULL) {
            shell_bind_format_key(code, keyname, sizeof(keyname));
            shell_print_warning("bind: skipped %s (line contains a double quote)",
                                keyname);
            continue;
        }
        shell_bind_format_key(code, keyname, sizeof(keyname));
        fprintf(file, "bind %s %s\n", keyname, value);
    }
    if (fflush(file) != 0 || fclose(file) != 0) {
        remove(tmp);
        shell_sd_end(&session, "bind");
        return ESP_ERR_INVALID_RESPONSE;
    }
    /* FATFS f_rename refuses to overwrite an existing target: remove it first. */
    if (rename(tmp, resolved_path) != 0) {
        remove(resolved_path);
        if (rename(tmp, resolved_path) != 0) {
            remove(tmp);
            shell_sd_end(&session, "bind");
            return ESP_ERR_INVALID_RESPONSE;
        }
    }
    shell_sd_end(&session, "bind");
    return ESP_OK;
}

/** Resolve a bind-profile path (argument or the configured default). */
static esp_err_t shell_bind_resolve_profile(const char *arg, char *out, size_t out_size)
{
    if (arg != NULL && arg[0] != '\0') {
        return shell_fs_resolve_path(arg, out, out_size);
    }
    return shell_fs_resolve_path(SHELL_BIND_PROFILE, out, out_size);
}

/** Join argv[from..argc) with single spaces into a heap line. */
static char *shell_bind_join_line(int argc, char **argv, int from)
{
    size_t cap = SHELL_COMMAND_BYTES;
    size_t used = 0;
    char *buf;
    int i;

    buf = malloc(cap);
    if (buf == NULL) {
        return NULL;
    }
    buf[0] = '\0';
    for (i = from; i < argc; i++) {
        size_t len = strlen(argv[i]);
        if (used > 0) {
            if (used + 1 >= cap) {
                break;
            }
            buf[used++] = ' ';
        }
        if (used + len >= cap) {
            len = cap - used - 1;
        }
        memcpy(buf + used, argv[i], len);
        used += len;
        buf[used] = '\0';
    }
    return buf;
}

void shell_command_bind(int argc, char **argv)
{
    if (argc == 1) {
        int slot;
        bool any = false;

        if (shell_bind_count() == 0) {
            shell_print_muted("No keys bound (bind F1 <line> or bind ^G <line> to bind one)");
            return;
        }
        for (slot = 0; slot < SHELL_BIND_MAX; slot++) {
            bool used = false;
            uint8_t code = 0;
            char value[SHELL_BIND_VALUE_BYTES];
            char keyname[8];
            batch_shared_take();
            used = s_binds[slot].used;
            if (used) {
                code = s_binds[slot].key;
                snprintf(value, sizeof(value), "%s", s_binds[slot].value);
            }
            batch_shared_give();
            if (!used) {
                continue;
            }
            shell_bind_format_key(code, keyname, sizeof(keyname));
            shell_transcript_appendf_ansi(SH_LBL "%s" SH_RST "=" SH_VAL "%s" SH_RST "\n",
                                          keyname, value);
            any = true;
        }
        if (!any) {
            shell_print_muted("No keys bound (bind F1 <line> or bind ^G <line> to bind one)");
        }
        return;
    }

    /* Flags. */
    if (argv[1][0] == '/') {
        if (shell_text_equals_ignore_case(argv[1], "/save")) {
            char resolved[SHELL_SD_PATH_BYTES];
            const char *file_arg = (argc >= 3) ? argv[2] : NULL;
            esp_err_t error;

            if (argc > 3) {
                shell_print_usage("Usage: bind /save [file]");
                return;
            }
            if (shell_bind_resolve_profile(file_arg, resolved, sizeof(resolved)) != ESP_OK) {
                shell_print_error("bind: invalid profile path");
                return;
            }
            error = shell_bind_save_to(resolved);
            if (error != ESP_OK) {
                shell_print_error("bind: could not save the profile (%s)", esp_err_to_name(error));
                return;
            }
            shell_print_ok("bind: saved %d bind(s) to %s", shell_bind_count(), resolved);
            return;
        }
        if (shell_text_equals_ignore_case(argv[1], "/load")) {
            char resolved[SHELL_SD_PATH_BYTES];
            const char *file_arg = (argc >= 3) ? argv[2] : NULL;
            esp_err_t error;

            if (argc > 3) {
                shell_print_usage("Usage: bind /load [file]");
                return;
            }
            if (shell_bind_resolve_profile(file_arg, resolved, sizeof(resolved)) != ESP_OK) {
                shell_print_error("bind: invalid profile path");
                return;
            }
            error = shell_execute_batch_file(resolved, 0, NULL);
            if (error != ESP_OK) {
                shell_print_error("bind: could not load the profile (%s)", esp_err_to_name(error));
                return;
            }
            shell_print_ok("bind: loaded %d bind(s) from %s", shell_bind_count(), resolved);
            return;
        }
        if (shell_text_equals_ignore_case(argv[1], "/clear")) {
            int index;
            if (argc != 2) {
                shell_print_usage("Usage: bind /clear");
                return;
            }
            batch_shared_take();
            for (index = 0; index < SHELL_BIND_MAX; index++) {
                memset(&s_binds[index], 0, sizeof(s_binds[index]));
            }
            batch_shared_give();
            shell_print_ok("bind: all binds cleared");
            return;
        }
        shell_print_error("bind: unknown option %s", argv[1]);
        shell_print_usage("Usage: bind [F1..F12|^A..^Z <line>] | bind unbind <F1..F12|^A..^Z> | bind /save [/load] [file] | bind /clear");
        return;
    }

    /* `bind unbind <key>` clears one slot (^C is never bound: reserved). */
    if (shell_text_equals_ignore_case(argv[1], "unbind")) {
        uint8_t code;
        if (argc != 3 || !shell_bind_parse_key(argv[2], &code)) {
            shell_print_usage("Usage: bind unbind <F1..F12|^A..^Z>");
            return;
        }
        if (code == (uint8_t)(SHELL_BIND_CHORD_FLAG | SHELL_BIND_CHORD_C)) {
            shell_print_error("bind: ^C is reserved for break and cannot be bound");
            return;
        }
        (void)shell_bind_set(code, "");
        shell_print_ok("bind: %s cleared", argv[2]);
        return;
    }

    /* `bind <key> <line...>` binds the rest of the line. */
    {
        uint8_t code;
        char *line;

        if (argc < 3 || !shell_bind_parse_key(argv[1], &code)) {
            shell_print_usage("Usage: bind [F1..F12|^A..^Z <line>] | bind unbind <F1..F12|^A..^Z> | bind /save [/load] [file] | bind /clear");
            return;
        }
        if (code == (uint8_t)(SHELL_BIND_CHORD_FLAG | SHELL_BIND_CHORD_C)) {
            shell_print_error("bind: ^C is reserved for break and cannot be bound");
            return;
        }
        line = shell_bind_join_line(argc, argv, 2);
        if (line == NULL) {
            shell_print_error("bind: out of memory");
            return;
        }
        if (shell_bind_set(code, line) != ESP_OK) {
            free(line);
            shell_print_error("bind: the table is full");
            return;
        }
        free(line);
        shell_print_ok("bind: %s set", argv[1]);
    }
}

/* ========================================================================
 * MACRO RECORDER (macro record/stop/play/status)
 * ========================================================================
 * Captures submitted command lines into a heap buffer for later replay as
 * a batch file. The hook (batch_macro_record_line) runs in the async
 * submit path, so both typed surfaces and touch-tap actions are captured
 * while `macro ...` control lines are never recorded. Short lock holds
 * only (never across transcript or filesystem calls).
 */

typedef struct {
    bool active;
    bool overflowed;
    char file[SHELL_SD_PATH_BYTES];
    char *buf;
    size_t used;
    size_t cap;
} shell_macro_t;

static shell_macro_t s_macro;

void batch_macro_record_line(const char *line)
{
    const char *p;
    size_t len;

    if (line == NULL) {
        return;
    }
    batch_shared_take();
    if (!s_macro.active || s_macro.buf == NULL) {
        batch_shared_give();
        return;
    }
    p = line;
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    if (*p == '\0' ||
        (strncasecmp(p, "macro", 5) == 0 &&
         (p[5] == '\0' || isspace((unsigned char)p[5])))) {
        batch_shared_give();
        return;
    }
    len = strlen(line);
    if (s_macro.used + len + 1 >= s_macro.cap) {
        /* Buffer full: auto-stop with the overflow mark (reported by stop
         * and status on the worker, where printing is safe). */
        s_macro.active = false;
        s_macro.overflowed = true;
        batch_shared_give();
        return;
    }
    memcpy(s_macro.buf + s_macro.used, line, len);
    s_macro.used += len;
    s_macro.buf[s_macro.used++] = '\n';
    s_macro.buf[s_macro.used] = '\0';
    batch_shared_give();
}

void batch_macro_status(batch_macro_status_t *out)
{
    if (out == NULL) {
        return;
    }
    batch_shared_take();
    out->active = s_macro.active;
    out->overflowed = s_macro.overflowed;
    out->used = s_macro.used;
    out->capacity = s_macro.cap;
    snprintf(out->file, sizeof(out->file), "%s", s_macro.file);
    batch_shared_give();
}

const char *batch_macro_text(void)
{
    /* Single-word read; the buffer is NUL-terminated under the lock at
     * every mutation, so a lock-free peek is safe for tests and status. */
    if (!s_macro.active && s_macro.buf == NULL) {
        return "";
    }
    return (s_macro.buf != NULL) ? s_macro.buf : "";
}

void batch_macro_discard(void)
{
    batch_shared_take();
    if (s_macro.buf != NULL) {
        free(s_macro.buf);
        s_macro.buf = NULL;
    }
    memset(&s_macro, 0, sizeof(s_macro));
    batch_shared_give();
}

void shell_command_macro(int argc, char **argv)
{
    if (argc < 2) {
        shell_print_usage("Usage: macro record [file] | macro stop | macro play <file> | macro status");
        return;
    }
    if (shell_text_equals_ignore_case(argv[1], "record")) {
        char resolved[SHELL_SD_PATH_BYTES];
        char *buf;
        const char *file_arg = (argc >= 3) ? argv[2] : SHELL_MACRO_DEFAULT_FILE;

        if (argc > 3) {
            shell_print_usage("Usage: macro record [file]");
            return;
        }
        batch_shared_take();
        if (s_macro.active) {
            batch_shared_give();
            shell_print_error("macro: already recording (macro stop first)");
            return;
        }
        batch_shared_give();
        if (shell_fs_resolve_path(file_arg, resolved, sizeof(resolved)) != ESP_OK) {
            shell_print_error("macro: invalid path %s", file_arg);
            return;
        }
        buf = malloc(SHELL_MACRO_BYTES);
        if (buf == NULL) {
            shell_print_error("macro: out of memory");
            return;
        }
        batch_shared_take();
        if (s_macro.active) {
            /* Won a race with another recorder start; keep the first. */
            batch_shared_give();
            free(buf);
            shell_print_error("macro: already recording (macro stop first)");
            return;
        }
        memset(&s_macro, 0, sizeof(s_macro));
        s_macro.active = true;
        snprintf(s_macro.file, sizeof(s_macro.file), "%s", resolved);
        s_macro.buf = buf;
        s_macro.used = 0;
        s_macro.cap = SHELL_MACRO_BYTES;
        s_macro.buf[0] = '\0';
        batch_shared_give();
        shell_print_ok("macro: recording to %s", resolved);
        return;
    }
    if (shell_text_equals_ignore_case(argv[1], "stop")) {
        char file[SHELL_SD_PATH_BYTES];
        char *buf;
        size_t used;
        bool overflowed;
        int lines = 0;

        if (argc != 2) {
            shell_print_usage("Usage: macro stop");
            return;
        }
        batch_shared_take();
        if (!s_macro.active && s_macro.buf == NULL) {
            batch_shared_give();
            shell_print_error("macro: not recording");
            return;
        }
        snprintf(file, sizeof(file), "%s", s_macro.file);
        buf = s_macro.buf;
        used = s_macro.used;
        overflowed = s_macro.overflowed;
        memset(&s_macro, 0, sizeof(s_macro));
        batch_shared_give();
        if (buf == NULL || used == 0) {
            free(buf);
            shell_print_muted("macro: nothing recorded");
            return;
        }
        for (size_t i = 0; i < used; i++) {
            if (buf[i] == '\n') {
                lines++;
            }
        }
        if (storage_write_text_file(file, buf) != ESP_OK) {
            free(buf);
            shell_print_error("macro: cannot write %s", file);
            return;
        }
        free(buf);
        if (overflowed) {
            shell_print_warning("macro: buffer filled and recording auto-stopped; %d line(s) -> %s",
                                lines, file);
            return;
        }
        shell_print_ok("macro: %d line(s) -> %s", lines, file);
        return;
    }
    if (shell_text_equals_ignore_case(argv[1], "play")) {
        char resolved[SHELL_SD_PATH_BYTES];

        if (argc != 3) {
            shell_print_usage("Usage: macro play <file>");
            return;
        }
        if (shell_fs_resolve_path(argv[2], resolved, sizeof(resolved)) != ESP_OK) {
            shell_print_error("macro: invalid path %s", argv[2]);
            return;
        }
        if (shell_execute_batch_file(resolved, 0, NULL) != ESP_OK) {
            shell_print_error("macro: cannot play %s", resolved);
            return;
        }
        shell_print_ok("macro: played %s", resolved);
        return;
    }
    if (shell_text_equals_ignore_case(argv[1], "status")) {
        batch_macro_status_t st;

        if (argc != 2) {
            shell_print_usage("Usage: macro status");
            return;
        }
        batch_macro_status(&st);
        if (st.active) {
            shell_transcript_appendf_ansi(SH_LBL "macro" SH_RST "=" SH_VAL "recording" SH_RST "  "
                                          SH_LBL "file" SH_RST "=" SH_VAL "%s" SH_RST "  "
                                          SH_LBL "used" SH_RST "=" SH_NUM "%u/%u" SH_RST "%s\n",
                                          st.file, (unsigned)st.used, (unsigned)st.capacity,
                                          st.overflowed ? "  (overflowed)" : "");
        } else if (st.overflowed) {
            shell_transcript_appendf_ansi(SH_LBL "macro" SH_RST "=" SH_VAL "stopped (overflow)" SH_RST "  "
                                          SH_LBL "file" SH_RST "=" SH_VAL "%s" SH_RST "\n",
                                          st.file);
        } else {
            shell_print_muted("macro: idle (macro record [file] to start)");
        }
        return;
    }
    shell_print_usage("Usage: macro record [file] | macro stop | macro play <file> | macro status");
}

/* ========================================================================
 * SETLOCAL / ENDLOCAL ENVIRONMENT SCOPING
 * ========================================================================
 * `setlocal` snapshots the whole variable table; `endlocal` restores it.
 * Snapshotting the table wholesale is the honest implementation here: the
 * table is a fixed-size array, so a copy is a single memcpy and restoring it
 * correctly reverts creations, modifications, and deletions in one step.
 */

/**
 * Push a snapshot of the environment onto the setlocal stack.
 * @return true on success, false when the stack is full or out of memory.
 */
static bool shell_setlocal_push(void)
{
    shell_env_var_t *snapshot;

    if (s_setlocal_depth >= SHELL_SETLOCAL_DEPTH_MAX) {
        return false;
    }

    snapshot = malloc(SHELL_POOL_BYTES);
    if (snapshot == NULL) {
        return false;
    }

    batch_shared_take();
    memcpy(snapshot, s_shell_env_vars, SHELL_POOL_BYTES);
    batch_shared_give();
    s_delayed_stack[s_setlocal_depth] = s_delayed_expansion;
    s_setlocal_stack[s_setlocal_depth++] = snapshot;
    return true;
}

/**
 * Restore and release the most recent setlocal snapshot.
 * @return true when a scope was popped, false when none was open.
 */
static bool shell_setlocal_pop(void)
{
    shell_env_var_t *snapshot;

    if (s_setlocal_depth <= 0) {
        return false;
    }

    snapshot = s_setlocal_stack[--s_setlocal_depth];
    s_setlocal_stack[s_setlocal_depth] = NULL;
    s_delayed_expansion = s_delayed_stack[s_setlocal_depth];

    if (snapshot == NULL) {
        return false;
    }

    batch_shared_take();
    memcpy(s_shell_env_vars, snapshot, SHELL_POOL_BYTES);
    batch_shared_give();
    free(snapshot);
    return true;
}

/**
 * Unwind the setlocal stack down to @p depth.
 *
 * Called when a batch frame returns so a file that opened a scope and never
 * called `endlocal` cannot leak its changes into the caller, and so the
 * snapshot allocations are always released.
 */
static void shell_setlocal_unwind_to(int depth)
{
    if (depth < 0) {
        depth = 0;
    }

    while (s_setlocal_depth > depth) {
        (void)shell_setlocal_pop();
    }
}

/* ========================================================================
 * ENVIRONMENT COMMANDS: set, path, echo
 * ======================================================================== */

void shell_command_local(int argc, char **argv)
{
    if (argc < 2 || (argv[1][0] == '/' && argv[1][1] != '\0')) {
        shell_print_usage("Usage: local NAME=value  (inside call :label / gosub scope)");
        batch_set_errorlevel(2);
        return;
    }
    if (s_active_batch_frame == NULL ||
        !shell_in_label_call(s_active_batch_frame)) {
        shell_print_error("local: only valid inside a call :label / gosub scope");
        batch_set_errorlevel(2);
        return;
    }
    /* The env core routes a new slot to SHELL_CLASS_FRAME_LOCAL while this
     * call scope is active; reuse the one set implementation. */
    shell_command_set(argc, argv);
}

void shell_command_set(int argc, char **argv)
{
    char *assignment = NULL;
    char *equals;

    if (argc == 1) {
        shell_env_print_all();
        return;
    }

    /* /a and /p change the meaning of the rest of the line, so they are
     * dispatched before the plain NAME=VALUE handling. */
    if (argv[1][0] == '/' && argv[1][1] != '\0' && argv[1][2] == '\0') {
        char flag = (char)toupper((unsigned char)argv[1][1]);

        if (flag == 'A') {
            shell_command_set_arithmetic(argc, argv);
            return;
        }

        if (flag == 'P') {
            shell_command_set_prompt(argc, argv);
            return;
        }
    }

    /* The joined statement is env-sized and `set` runs on the recursive
     * batch path, so it is heap-allocated and freed on every exit. */
    assignment = malloc(SHELL_ENV_NAME_BYTES + SHELL_ENV_VALUE_BYTES);
    if (assignment == NULL) {
        shell_print_error("set: out of memory");
        return;
    }

    shell_join_args(argv, 1, argc, assignment, SHELL_ENV_NAME_BYTES + SHELL_ENV_VALUE_BYTES);
    equals = strchr(assignment, '=');
    if (equals == NULL) {
        const char *value = shell_env_get(assignment);
        if (value == NULL) {
            shell_print_warning("%s is not defined", assignment);
            free(assignment);
            return;
        }
        shell_transcript_appendf_ansi(SH_LBL "%s" SH_RST "=" SH_VAL "%s" SH_RST "\n", assignment, value);
        free(assignment);
        return;
    }

    *equals = '\0';
    equals++;
    {
        esp_err_t err = shell_env_set(assignment, equals);
        if (err != ESP_OK) {
            if (err == ESP_ERR_NOT_SUPPORTED) {
                shell_print_error("set: '%s' is a read-only system variable", assignment);
            } else if (err == ESP_ERR_INVALID_ARG) {
                shell_print_error("set: invalid variable name");
            } else {
                /* Per-class exhaustion message. */
                shell_env_class_t routed = shell_env_route_class(assignment);
                const char *class_name = "globals";
                if (routed == SHELL_CLASS_ARRAY) {
                    class_name = "arrays";
                } else if (routed == SHELL_CLASS_FRAME_LOCAL) {
                    class_name = "frame-locals";
                } else if (routed == SHELL_CLASS_MAP) {
                    class_name = "maps";
                }
                shell_print_error("set: %s budget exhausted", class_name);
            }
            free(assignment);
            return;
        }
    }

    /* DOS is silent for an assignment. The interactive prompt still shows
     * the result, but a batch file must not: every app's redraw loop does a
     * dozen `set NAME=...` writes, and echoing each one into the transcript
     * shreds the TUI serial mirror (the display keeps them behind the app). */
    if (!shell_is_batch_active()) {
        if (equals[0] == '\0') {
            shell_print_ok("Cleared %s", assignment);
        } else {
            shell_transcript_appendf_ansi(SH_LBL "%s" SH_RST "=" SH_VAL "%s" SH_RST "\n", assignment, equals);
        }
    }
    free(assignment);
}

void shell_command_path(int argc, char **argv)
{
    const char *current;
    char *value = NULL;

    if (argc == 1) {
        current = shell_env_get("PATH");
        shell_transcript_appendf_ansi(SH_LBL "PATH" SH_RST "=" SH_PATH "%s" SH_RST "\n", current != NULL ? current : "");
        return;
    }

    /* The value is env-sized and `path` runs on the recursive batch path. */
    value = malloc(SHELL_ENV_VALUE_BYTES);
    if (value == NULL) {
        shell_print_error("path: out of memory");
        return;
    }

    shell_join_args(argv, 1, argc, value, SHELL_ENV_VALUE_BYTES);
    if (shell_env_set("PATH", value) != ESP_OK) {
        free(value);
        shell_print_error("path: failed to update PATH");
        return;
    }

    shell_transcript_appendf_ansi(SH_LBL "PATH" SH_RST "=" SH_PATH "%s" SH_RST "\n", value);
    free(value);
}

/* Forward declaration (defined below shell_command_echo). */
static void shell_echo_emit_rendered(const char *text);

void shell_command_echo(int argc, char **argv)
{
    /* The joined text can be a full interactive command line (up to
     * P4_CONFIG_COMMAND_BYTES), so the buffer is command-sized and
     * heap-allocated — `echo` runs on the recursive batch path (every batch
     * line dispatches through it), and a fixed stack buffer of this size
     * would overflow the worker task's stack when nested. */
    char *text = NULL;

    if (argc == 1) {
        shell_transcript_appendf_ansi(SH_LBL "ECHO is" SH_RST " " SH_VAL "%s" SH_RST "\n",
                                 (s_active_batch_frame != NULL && !s_active_batch_frame->echo_enabled) ? "off" : "on");
        return;
    }

    if (s_active_batch_frame != NULL && argc == 2) {
        if (shell_text_equals_ignore_case(argv[1], "on")) {
            s_active_batch_frame->echo_enabled = true;
            return;
        }
        if (shell_text_equals_ignore_case(argv[1], "off")) {
            s_active_batch_frame->echo_enabled = false;
            return;
        }
    }

    text = malloc(SHELL_COMMAND_BYTES);
    if (text == NULL) {
        shell_transcript_append_text("echo: out of memory\n");
        return;
    }

    /* `echo /raw ...` bypasses Markdown auto-render (documented). */
    if (argc > 2 && shell_text_equals_ignore_case(argv[1], "/raw")) {
        shell_join_args(argv, 2, argc, text, SHELL_COMMAND_BYTES);
        shell_transcript_appendf("%s\n", text);
        free(text);
        return;
    }
    shell_join_args(argv, 1, argc, text, SHELL_COMMAND_BYTES);
    shell_echo_emit_rendered(text);
    free(text);
}

/** Emit echo output with per-line Markdown auto-render (unless off or the
 * line came from `echo /raw`). Rendered lines go through the ANSI path so
 * spans and serial terminals style them; untouched lines stay verbatim. */
static void shell_echo_emit_rendered(const char *text)
{
    if (text == NULL) {
        return;
    }
    if (!markdown_get_auto()) {
        shell_transcript_appendf("%s\n", text);
        return;
    }
    {
        char *rendered = malloc(SHELL_COMMAND_BYTES * 2);
        const char *p = text;
        if (rendered == NULL) {
            shell_transcript_appendf("%s\n", text);
            return;
        }
        /* Echo text is one logical line, but split defensively: any embedded
         * newline renders per line so a block can never leak across. */
        while (*p != '\0') {
            const char *e = p;
            while (*e != '\0' && *e != '\n' && *e != '\r') {
                e++;
            }
            {
                size_t linelen = (size_t)(e - p);
                /* Line-sized copy: echo text itself is command-sized, so a
                 * line never exceeds the buffer. */
                char *line = malloc(linelen + 1);
                if (line == NULL) {
                    break;
                }
                memcpy(line, p, linelen);
                line[linelen] = '\0';
                if (markdown_render_line(line, rendered, SHELL_COMMAND_BYTES * 2)) {
                    shell_transcript_append_ansi(rendered);
                } else {
                    shell_transcript_appendf("%s\n", line);
                }
                free(line);
            }
            while (*e == '\n' || *e == '\r') {
                e++;
            }
            p = e;
        }
        free(rendered);
    }
}

bool shell_command_echo_glued(const char *word, char *sep_out, const char **rest_out)
{
    if (word == NULL) {
        return false;
    }
    if (strncasecmp(word, "echo", 4) != 0 || word[4] == '\0') {
        return false;
    }
    if (word[4] != '.' && word[4] != '/' && word[4] != '(' && word[4] != ':') {
        return false;
    }
    if (sep_out != NULL) {
        *sep_out = word[4];
    }
    if (rest_out != NULL) {
        *rest_out = word + 5;
    }
    return true;
}

void shell_command_echo_text(char *line)
{
    char *p;
    char *text;
    bool glued;

    if (line == NULL) {
        return;
    }

    /* A DOS glued separator (`.`, `/`, `(`, `:`) glued to `echo` makes the
     * word remainder literal text: `echo.` is a blank line, `echo.Hello` is
     * `Hello`, and `echo.on` prints `on` (it must NOT toggle batch echo). */
    glued = shell_command_echo_glued(line, NULL, NULL);

    /* Skip the leading "echo" word, then the glued separator, then one space. */
    p = line + 4;
    if (glued) {
        p = line + 5;
    }
    if (*p != '\0' && isspace((unsigned char)*p)) {
        p++;
    }
    p = shell_trim(p);

    /* Bare `echo` reports the current batch-echo state. A glued form never
     * does (`echo.` is a blank line, handled below). */
    if (!glued && *p == '\0') {
        shell_transcript_appendf_ansi(SH_LBL "ECHO is" SH_RST " " SH_VAL "%s" SH_RST "\n",
                 (s_active_batch_frame != NULL && !s_active_batch_frame->echo_enabled) ? "off" : "on");
        return;
    }

    /* `echo on` / `echo off` toggle the batch echo state (exact word only, so
     * `echo.on` prints the literal text). Checked on the raw value (before
     * caret-unescaping) so `echo ^on` prints "on" literally too. */
    if (!glued && s_active_batch_frame != NULL &&
        (shell_text_equals_ignore_case(p, "on") || shell_text_equals_ignore_case(p, "off"))) {
        s_active_batch_frame->echo_enabled = shell_text_equals_ignore_case(p, "on");
        return;
    }

    /* Glued with an empty remainder prints one blank line. */
    if (glued && *p == '\0') {
        shell_transcript_append_text("\n");
        return;
    }

    /* The remainder is printed verbatim, but caret escapes are consumed
     * (`echo a^&b` -> `a&b`), matching DOS. Quotes are preserved. It can be a
     * full interactive command line (up to P4_CONFIG_COMMAND_BYTES), and
     * `echo` runs on the recursive batch path, so the copy is heap-allocated. */
    shell_unescape_carets_in_place(p);
    /* `echo /raw ...` bypasses Markdown auto-render (documented). The
     * space-separated form only; a glued `echo./raw` is literal text. */
    if (!glued && (shell_text_equals_ignore_case(p, "/raw") ||
                   strncasecmp(p, "/raw ", 5) == 0)) {
        const char *raw = p + 4;
        if (*raw != '\0') {
            raw++;
        }
        text = malloc(SHELL_COMMAND_BYTES);
        if (text == NULL) {
            shell_transcript_append_text("echo: out of memory\n");
            return;
        }
        snprintf(text, SHELL_COMMAND_BYTES, "%s", raw);
        shell_transcript_appendf("%s\n", text);
        free(text);
        return;
    }
    text = malloc(SHELL_COMMAND_BYTES);
    if (text == NULL) {
        shell_transcript_append_text("echo: out of memory\n");
        return;
    }
    snprintf(text, SHELL_COMMAND_BYTES, "%s", p);
    shell_echo_emit_rendered(text);
    free(text);
}

/* ========================================================================
 * BATCH FILE RESOLUTION
 * ======================================================================== */

bool shell_resolve_batch_path(const char *command_name, char *resolved_path, size_t resolved_path_size)
{
    char *candidate = NULL;
    char *path_copy = NULL;
    char *dir_path = NULL;
    char *with_ext = NULL;
    char *entry;
    char *context = NULL;
    struct stat st;
    shell_sd_session_t session;
    esp_err_t error;
    bool found = false;
    const char *path_env = shell_env_get("PATH");

    if (command_name == NULL || command_name[0] == '\0' || resolved_path == NULL || resolved_path_size == 0) {
        return false;
    }

    /* The path buffers are SD-path sized, and this function runs on the
     * recursive batch path (a nested `call` dispatches through it, so it
     * stacks with the nested dispatch frames). They are heap-allocated and
     * released at the single exit, keeping the stack frame small. */
    candidate = malloc(SHELL_SD_PATH_BYTES);
    path_copy = malloc(SHELL_ENV_VALUE_BYTES);
    dir_path = malloc(SHELL_SD_PATH_BYTES);
    with_ext = malloc(SHELL_SD_PATH_BYTES);
    if (candidate == NULL || path_copy == NULL || dir_path == NULL || with_ext == NULL) {
        free(candidate);
        free(path_copy);
        free(dir_path);
        free(with_ext);
        return false;
    }

    error = shell_sd_begin(&session);
    if (error != ESP_OK) {
        free(candidate);
        free(path_copy);
        free(dir_path);
        free(with_ext);
        return false;
    }

    error = shell_fs_resolve_path(command_name, candidate, SHELL_SD_PATH_BYTES);
    if (error == ESP_OK && batch_stat_path(candidate, &st) == ESP_OK && S_ISREG(st.st_mode)) {
        snprintf(resolved_path, resolved_path_size, "%s", candidate);
        found = true;
        goto done;
    }

    if (!filetype_is_executable(filetype_of(command_name))) {
        static const char *const script_exts[] = { ".bat", ".cmd" };
        size_t e;

        /* DOS parity: an extensionless name also probes the sibling script
         * type, so .cmd files run exactly like .bat ones. */
        for (e = 0; e < 2 && !found; e++) {
            snprintf(with_ext, SHELL_SD_PATH_BYTES, "%s%s", command_name, script_exts[e]);
            error = shell_fs_resolve_path(with_ext, candidate, SHELL_SD_PATH_BYTES);
            if (error == ESP_OK && batch_stat_path(candidate, &st) == ESP_OK && S_ISREG(st.st_mode)) {
                snprintf(resolved_path, resolved_path_size, "%s", candidate);
                found = true;
                goto done;
            }
        }
    }

    if (path_env != NULL && path_env[0] != '\0' && !shell_path_has_directory_component(command_name)) {
        snprintf(path_copy, SHELL_ENV_VALUE_BYTES, "%s", path_env);
        entry = strtok_r(path_copy, ";", &context);
        while (entry != NULL) {
            if (shell_fs_resolve_path(entry, dir_path, SHELL_SD_PATH_BYTES) == ESP_OK) {
                int written = snprintf(candidate, SHELL_SD_PATH_BYTES, "%s/%s", dir_path, command_name);
                if (written > 0 && (size_t)written < SHELL_SD_PATH_BYTES &&
                    batch_stat_path(candidate, &st) == ESP_OK && S_ISREG(st.st_mode)) {
                    snprintf(resolved_path, resolved_path_size, "%s", candidate);
                    found = true;
                    goto done;
                }

                if (!filetype_is_executable(filetype_of(command_name))) {
                    static const char *const script_exts[] = { ".bat", ".cmd" };
                    size_t e;

                    for (e = 0; e < 2 && !found; e++) {
                        written = snprintf(candidate, SHELL_SD_PATH_BYTES, "%s/%s%s", dir_path, command_name, script_exts[e]);
                        if (written > 0 && (size_t)written < SHELL_SD_PATH_BYTES &&
                            batch_stat_path(candidate, &st) == ESP_OK && S_ISREG(st.st_mode)) {
                            snprintf(resolved_path, resolved_path_size, "%s", candidate);
                            found = true;
                            goto done;
                        }
                    }
                }
            }

            entry = strtok_r(NULL, ";", &context);
        }
    }

done:
    shell_sd_end(&session, "call");
    free(candidate);
    free(path_copy);
    free(dir_path);
    free(with_ext);
    return found;
}

/* ========================================================================
 * BATCH CONTROL FLOW: call, goto, shift, if
 * ======================================================================== */

/** True while the frame is executing inside a `call :label` block. */
static bool shell_in_label_call(const shell_batch_frame_t *frame)
{
    return frame != NULL && frame->label_call_depth > 0;
}

/**
 * Enter a `call :label` block: save the caller's arguments so they can be
 * restored on return, then bind the subroutine's own argument set. `%0` stays
 * the script name; the caller's arguments (`argv[0..argc-1]`) become
 * `%1..%9`. Returns false when the scope stack is full or allocation fails.
 */
static bool shell_label_call_enter(shell_batch_frame_t *frame, long resume_pos,
                                   int argc, char **argv)
{
    shell_label_call_t *slot;
    int index;

    if (frame == NULL ||
        frame->label_call_depth >= (int)(sizeof(frame->label_calls) / sizeof(frame->label_calls[0]))) {
        return false;
    }

    slot = &frame->label_calls[frame->label_call_depth];
    slot->args = malloc(sizeof(*slot->args) * SHELL_BATCH_ARGS_MAX);
    if (slot->args == NULL) {
        return false;
    }
    memcpy(slot->args, frame->args, sizeof(*slot->args) * SHELL_BATCH_ARGS_MAX);
    slot->argc = frame->argc;
    slot->resume_pos = resume_pos;
    frame->label_call_depth++;

    frame->argc = MIN(argc + 1, SHELL_BATCH_ARGS_MAX);
    for (index = 0; index < argc && index + 1 < SHELL_BATCH_ARGS_MAX; index++) {
        snprintf(frame->args[index + 1], SHELL_COMMAND_BYTES, "%s", argv[index]);
    }
    for (index = argc + 1; index < SHELL_BATCH_ARGS_MAX; index++) {
        frame->args[index][0] = '\0';
    }
    return true;
}

/**
 * Leave the innermost `call :label` block, restoring the caller's arguments.
 * Returns the position to resume at, or -1 when no scope is active.
 */
static long shell_label_call_leave(shell_batch_frame_t *frame)
{
    shell_label_call_t *slot;
    long resume;

    if (!shell_in_label_call(frame)) {
        return -1;
    }
    frame->label_call_depth--;
    slot = &frame->label_calls[frame->label_call_depth];
    resume = slot->resume_pos;
    memcpy(frame->args, slot->args, sizeof(*slot->args) * SHELL_BATCH_ARGS_MAX);
    frame->argc = slot->argc;
    free(slot->args);
    slot->args = NULL;
    return resume;
}

/** Store a jump target normalised (leading `:` stripped) and length-capped to
 *  the same width the label scanner stores, so a long target can still match a
 *  truncated label-table name instead of never being found. */
static void shell_store_goto_target(const char *label)
{
    if (label != NULL && label[0] == ':') {
        label++;
    }
    snprintf(s_goto_label, sizeof(s_goto_label), "%.*s",
             (int)(SHELL_BATCH_LABEL_BYTES - 1), (label != NULL) ? label : "");
}

/**
 * Shared by `call :label`, `gosub :label`, and `on … gosub`/`on … call`:
 * verify the target exists in the current frame, push a `call :label` scope
 * with the given arguments, and arm the jump. Prints the cmd.exe-parity error
 * and sets ERRORLEVEL 1 on failure (a missing label is fatal to the jump, not
 * to the frame, for the `call`-family verbs). `verb` names the caller for the
 * diagnostics.
 */
static bool shell_local_subroutine_begin(const char *verb, const char *label,
                                         int argc, char **argv)
{
    shell_batch_frame_t *frame = s_active_batch_frame;

    if (frame == NULL) {
        shell_transcript_appendf("%s: :label is only valid inside batch files\n", verb);
        batch_set_errorlevel(1);
        return false;
    }
    if (shell_find_label_pos(frame, label) < 0) {
        shell_transcript_appendf("The system cannot find the batch label specified - %s\n", label);
        batch_set_errorlevel(1);
        return false;
    }
    if (!shell_label_call_enter(frame, shell_frame_tell(frame), argc, argv)) {
        shell_print_error("%s: too many nested label calls", verb);
        batch_set_errorlevel(1);
        return false;
    }
    shell_store_goto_target(label);
    s_goto_pending = true;
    return true;
}

/**
 * Shared by `call` and `gosub`: run `file.bat::routine [args]` in an isolated
 * scope that starts at the routine label. Returns false when @p argv[1] is not
 * the `file::routine` form (so the caller can handle other forms).
 */
static bool shell_library_routine_call(const char *verb, int argc, char **argv)
{
    const char *double_colon = strstr(argv[1], "::");
    char lib_path[SHELL_SD_PATH_BYTES];
    char batch_path[SHELL_SD_PATH_BYTES];
    char routine[SHELL_BATCH_LABEL_BYTES];
    size_t path_len;

    if (double_colon == NULL) {
        return false;
    }
    path_len = (size_t)(double_colon - argv[1]);
    if (path_len == 0 || path_len >= sizeof(lib_path) ||
        snprintf(routine, sizeof(routine), "%s", double_colon + 2) >= (int)sizeof(routine) ||
        routine[0] == '\0') {
        shell_print_usage("Usage: %s <file.bat>::<routine> [args]", verb);
        batch_set_errorlevel(2);
        return true;
    }
    memcpy(lib_path, argv[1], path_len);
    lib_path[path_len] = '\0';

    if (!shell_resolve_batch_path(lib_path, batch_path, sizeof(batch_path))) {
        shell_transcript_appendf("%s: library not found %s\n", verb, lib_path);
        batch_set_errorlevel(1);
        return true;
    }
    shell_batch_run_internal(batch_path, routine, argc - 2, &argv[2]);
    return true;
}

void shell_command_call(int argc, char **argv)
{
    char batch_path[SHELL_SD_PATH_BYTES];

    if (argc < 2) {
        shell_print_usage("Usage: call <file.bat> [args] | call <file.bat>::<routine> [args] | call :label [args]");
        batch_set_errorlevel(2);
        return;
    }

    /* `call <file.bat>::<routine> [args]` invokes a labelled routine from a
     * shared library of batch routines: the external file is loaded and
     * execution starts at `:routine`, isolated from the caller's variables
     * (the routine's scope is unwound when it returns). */
    if (shell_library_routine_call("call", argc, argv)) {
        return;
    }

    /* `call :label` runs a labelled block in the current batch file as a
     * subroutine: the block runs until `return` / `exit /b` / `goto :eof` (or
     * end of file) and then execution resumes at the line after the call. */
    if (argv[1][0] == ':') {
        if (s_loop_body_depth > 0) {
            /* Inside a for/while body the goto-based dispatch cannot work, so
             * run the labelled block inline (with its arguments). */
            shell_execute_label_block("call", argv[1] + 1, argc - 2, &argv[2]);
        } else {
            (void)shell_local_subroutine_begin("call", argv[1] + 1, argc - 2, &argv[2]);
        }
        return;
    }

    if (!shell_resolve_batch_path(argv[1], batch_path, sizeof(batch_path))) {
        shell_transcript_appendf("call: batch file not found %s\n", argv[1]);
        batch_set_errorlevel(1);
        return;
    }

    shell_execute_batch_file(batch_path, argc - 2, &argv[2]);
}

/** `gosub` — BASIC-named sibling of `call :label` / `call file::routine`. */
void shell_command_gosub(int argc, char **argv)
{
    if (argc < 2) {
        shell_print_usage("Usage: gosub :label [args] | gosub <file.bat>::<routine> [args]");
        batch_set_errorlevel(2);
        return;
    }
    if (shell_library_routine_call("gosub", argc, argv)) {
        return;
    }
    if (argv[1][0] == ':') {
        if (s_loop_body_depth > 0) {
            shell_execute_label_block("gosub", argv[1] + 1, argc - 2, &argv[2]);
        } else {
            (void)shell_local_subroutine_begin("gosub", argv[1] + 1, argc - 2, &argv[2]);
        }
        return;
    }
    shell_print_usage("Usage: gosub :label [args] | gosub <file.bat>::<routine> [args]");
    batch_set_errorlevel(2);
}

/**
 * `func NAME [args]` — a named local routine with parameters and a result.
 *
 * Deliberately a thin front door over `call :label`: the same label-call slot
 * saves the caller's arguments and binds NAME's arguments to `%1..%9`, and
 * the same pending-goto slot jumps to `:NAME`. A `return <expr>` publishes
 * `%RESULT%` into the frame-local class (the env core already routes names
 * created inside a call scope there). No second dispatcher or frame stack.
 */
void shell_command_func(int argc, char **argv)
{
    const char *label;

    if (argc < 2 || argv[1][0] == '\0') {
        shell_print_usage("Usage: func NAME [args]   (returns a value in %%RESULT%%)");
        batch_set_errorlevel(2);
        return;
    }

    /* The name may be written `:NAME` (like `call :label`) or bare NAME. */
    label = argv[1];
    if (label[0] == ':') {
        label++;
    }
    if (label[0] == '\0') {
        shell_print_usage("Usage: func NAME [args]");
        batch_set_errorlevel(2);
        return;
    }

    if (s_loop_body_depth > 0) {
        /* Same inline path `call`/`gosub` use inside a for/while body. */
        shell_execute_label_block("func", label, argc - 2, &argv[2]);
    } else {
        (void)shell_local_subroutine_begin("func", label, argc - 2, &argv[2]);
    }
}

bool batch_return_eval(const char *expr, char *out, size_t out_size,
                       int *level_out)
{
    int32_t value = 0;
    const char *error = NULL;
    const char *cursor;

    if (out == NULL || out_size == 0) {
        return false;
    }
    out[0] = '\0';
    if (level_out != NULL) {
        *level_out = 0;
    }
    if (expr == NULL || expr[0] == '\0') {
        return false;
    }

    /* A bare name that is not a defined variable is a string result, not the
     * `set /a` rule that an undefined identifier reads as 0. Defined names
     * still evaluate numerically (e.g. `return COUNT` after `set /a COUNT=5`). */
    if (isalpha((unsigned char)expr[0]) || expr[0] == '_') {
        bool bare_name = true;

        for (cursor = expr; *cursor != '\0'; cursor++) {
            if (!(isalnum((unsigned char)*cursor) || *cursor == '_' ||
                  *cursor == '[' || *cursor == ']')) {
                bare_name = false;
                break;
            }
        }
        if (bare_name && shell_env_get(expr) == NULL) {
            snprintf(out, out_size, "%s", expr);
            if (level_out != NULL) {
                *level_out = 0;
            }
            return true;
        }
    }

    if (shell_expr_evaluate(expr, &value, &error)) {
        snprintf(out, out_size, "%ld", (long)value);
        if (level_out != NULL) {
            *level_out = (int)value;
        }
        return true;
    }

    /* Not a complete arithmetic expression: keep ERRORLEVEL parity with the
     * old `return N` (a leading integer is still a code) and publish the
     * whole expanded text as a string result. */
    cursor = expr;
    if (*cursor == '+' || *cursor == '-') {
        cursor++;
    }
    if (*cursor >= '0' && *cursor <= '9') {
        long code = strtol(expr, NULL, 10);

        if (level_out != NULL) {
            *level_out = (int)code;
        }
    }
    snprintf(out, out_size, "%s", expr);
    return true;
}

/**
 * `return [code|expr]` — BASIC-named sibling of `goto :eof`. Inside a
 * `call :label` / `gosub` / `func` scope it returns to the caller; at the top
 * level it ends the frame. An expression is evaluated by the one `set /a`
 * engine and published in `%RESULT%` (a frame-local slot while a call scope
 * is active); plain `return N` keeps its exact ERRORLEVEL contract.
 */
void shell_command_return(int argc, char **argv)
{
    if (s_active_batch_frame == NULL) {
        shell_transcript_append_text("return: only valid inside batch files\n");
        batch_set_errorlevel(1);
        return;
    }
    if (argc >= 2) {
        char *statement = malloc(SHELL_ENV_NAME_BYTES + SHELL_ENV_VALUE_BYTES);

        if (statement != NULL) {
            shell_join_args(argv, 1, argc, statement,
                            SHELL_ENV_NAME_BYTES + SHELL_ENV_VALUE_BYTES);
            {
                char result[SHELL_ENV_VALUE_BYTES];
                int level = 0;

                if (batch_return_eval(statement, result, sizeof(result), &level)) {
                    (void)shell_env_set("RESULT", result);
                    batch_set_errorlevel(level);
                } else {
                    batch_set_errorlevel(0);
                }
            }
            free(statement);
        } else {
            batch_set_errorlevel(0);
        }
    }
    s_goto_eof = true;
    s_goto_pending = true;
    s_goto_label[0] = '\0';
}

/**
 * Parse `on <expr> goto|gosub|call <label>[,<label>...]` into @p expr (the
 * expression tokens joined by spaces) and @p targets (the raw target list).
 * Sets @p is_gosub_out for the `gosub`/`call` form. Pure; returns false on a
 * malformed command (missing expression or targets). Shared by the executor and
 * the unit tests (via `batch_on_parse`).
 */
static bool shell_on_parse(int argc, char **argv, char *expr, size_t expr_size,
                           bool *is_gosub_out, char *targets, size_t targets_size)
{
    int kw = -1;
    bool is_gosub = false;
    int i;

    if (argv == NULL || expr == NULL || targets == NULL || expr_size == 0 || targets_size == 0) {
        return false;
    }
    for (i = 1; i < argc; i++) {
        if (shell_text_equals_ignore_case(argv[i], "goto") ||
            shell_text_equals_ignore_case(argv[i], "gosub") ||
            shell_text_equals_ignore_case(argv[i], "call")) {
            kw = i;
            is_gosub = !shell_text_equals_ignore_case(argv[i], "goto");
            break;
        }
    }
    if (kw < 2 || kw + 1 >= argc) {
        return false;
    }
    expr[0] = '\0';
    for (i = 1; i < kw; i++) {
        snprintf(expr + strlen(expr), expr_size - strlen(expr), "%s%s",
                 (i > 1) ? " " : "", argv[i]);
    }
    targets[0] = '\0';
    for (i = kw + 1; i < argc; i++) {
        snprintf(targets + strlen(targets), targets_size - strlen(targets), "%s%s",
                 (i > kw + 1) ? " " : "", argv[i]);
    }
    if (is_gosub_out != NULL) {
        *is_gosub_out = is_gosub;
    }
    return true;
}

/**
 * Select the 1-based @p index entry of a comma-separated @p targets list,
 * splitting @p targets in place (commas and surrounding whitespace). Returns a
 * pointer to the entry, or NULL when @p index is out of range (BASIC: fall
 * through). Pure; only touches the caller's buffer.
 */
static const char *shell_on_select(char *targets, int index)
{
    char *seg = targets;
    char *selected = NULL;
    int count = 0;

    while (seg != NULL) {
        char *comma = strchr(seg, ',');
        char *s = seg;
        char *end;

        if (comma != NULL) {
            *comma = '\0';
        }
        while (*s == ' ' || *s == '\t') {
            s++;
        }
        end = s + strlen(s);
        while (end > s && (end[-1] == ' ' || end[-1] == '\t')) {
            *--end = '\0';
        }
        count++;
        if (count == index) {
            selected = s;
        }
        seg = (comma != NULL) ? comma + 1 : NULL;
    }
    if (index < 1 || index > count) {
        return NULL;
    }
    return selected;
}

void shell_command_on(int argc, char **argv)
{
    char expr[SHELL_COMMAND_BYTES];
    char targets[SHELL_COMMAND_BYTES];
    const char *err = NULL;
    const char *selected;
    int32_t index = 0;
    bool is_gosub = false;

    if (s_active_batch_frame == NULL) {
        shell_transcript_append_text("on: only valid inside batch files\n");
        batch_set_errorlevel(1);
        return;
    }
    if (!shell_on_parse(argc, argv, expr, sizeof(expr), &is_gosub, targets, sizeof(targets))) {
        shell_print_usage("Usage: on <expr> goto|gosub <label>[,<label>...]");
        batch_set_errorlevel(2);
        return;
    }
    if (!shell_expr_evaluate(expr, &index, &err)) {
        shell_transcript_appendf("on: %s\n", (err != NULL) ? err : "invalid expression");
        batch_set_errorlevel(1);
        return;
    }
    selected = shell_on_select(targets, (int)index);
    if (selected == NULL) {
        /* Out of range: fall through without jumping (BASIC). */
        batch_set_errorlevel(0);
        return;
    }
    if (selected[0] == ':') {
        selected++;
    }
    if (selected[0] == '\0') {
        shell_print_error("on: empty dispatch target");
        batch_set_errorlevel(1);
        return;
    }
    if (is_gosub) {
        if (s_loop_body_depth > 0) {
            shell_execute_label_block("on", selected, 0, NULL);
        } else {
            (void)shell_local_subroutine_begin("on", selected, 0, NULL);
        }
    } else {
        shell_store_goto_target(selected);
        s_goto_pending = true;
    }
}

/**
 * `switch <value> <match>:<label> [...] [/d:<label>]` — string-match dispatch
 * to a batch label (the string twin of `on ... goto`, which dispatches on a
 * 1-based number). The first case-insensitive match jumps; otherwise the
 * `/d:` default jumps; otherwise the line falls through with ERRORLEVEL 1.
 * A missing label behaves exactly like `goto` to a missing label (the frame
 * aborts at the jump). Only valid inside batch files.
 */
void shell_command_switch(int argc, char **argv)
{
    const char *def = NULL;
    const char *target = NULL;
    char **cases = NULL;
    int ncases = 0;
    int i;

    if (s_active_batch_frame == NULL) {
        shell_transcript_append_text("switch: only valid inside batch files\n");
        batch_set_errorlevel(1);
        return;
    }
    if (argc < 3) {
        shell_print_usage("Usage: switch <value> <match>:<label> [...] [/d:<label>]");
        batch_set_errorlevel(2);
        return;
    }
    /* Split off the /d: default first so it never competes as a case (a match
     * containing a colon splits on its LAST colon, so `C:\\x:lbl` works). */
    cases = malloc(sizeof(char *) * (size_t)(argc - 2));
    if (cases == NULL) {
        shell_transcript_append_text("switch: out of memory\n");
        batch_set_errorlevel(1);
        return;
    }
    for (i = 2; i < argc; i++) {
        if (strncasecmp(argv[i], "/d:", 3) == 0 && argv[i][3] != '\0') {
            def = argv[i] + 3;
        } else {
            cases[ncases++] = argv[i];
        }
    }
    target = shell_switch_select(argv[1], cases, ncases);
    if (target == NULL) {
        target = def;
    }
    free(cases);
    if (target == NULL) {
        batch_set_errorlevel(1);
        return;
    }
    if (target[0] == '\0') {
        shell_print_error("switch: empty dispatch target");
        batch_set_errorlevel(1);
        return;
    }
    /* Same jump machinery as `goto` (leading `:` accepted, length-capped, the
     * executor aborts the frame on a missing label). */
    shell_store_goto_target(target);
    s_goto_pending = true;
    batch_set_errorlevel(0);
}

void batch_goto_label(const char *label)
{
    if (label == NULL || label[0] == '\0') {
        return;
    }
    shell_store_goto_target(label);
    s_goto_pending = true;
    s_goto_eof = false;
}

void shell_command_goto(int argc, char **argv)
{
    if (argc < 2) {
        shell_print_usage("Usage: goto <label>");
        return;
    }
    if (s_active_batch_frame == NULL) {
        shell_transcript_append_text("goto: only valid inside batch files\n");
        return;
    }
    /* :eof is an implicit end-of-file label: jump to the end of the current
     * batch frame, unwinding any open setlocal scopes — exactly like reaching
     * the end of the file. Compared case-insensitively like every other
     * batch label, so `goto :EOF` works too. */
    if (strcasecmp(argv[1], ":eof") == 0 || strcasecmp(argv[1], "eof") == 0) {
        s_goto_eof = true;
        s_goto_pending = true;
        s_goto_label[0] = '\0';
        return;
    }
    /* Normalize the label: accept both `goto skip` and `goto :skip` (the
     * documented form), length-capped to the label-table width. */
    shell_store_goto_target(argv[1]);
    s_goto_pending = true;
}

void shell_command_shift(int argc, char **argv)
{
    int start = 0;
    int frame_argc;

    (void)argc;
    if (s_active_batch_frame == NULL) {
        shell_transcript_append_text("shift: only valid inside batch files\n");
        return;
    }
    frame_argc = s_active_batch_frame->argc;
    if (argc >= 2 && argv != NULL && argv[1] != NULL &&
        (argv[1][0] == '/' || argv[1][0] == '\\')) {
        /* DOS `shift /n`: slide only `%n` onward. Anything else in switch
         * position (or an out-of-range index) is a usage error. */
        if (!shell_shift_parse_start(argv[1], frame_argc, &start)) {
            shell_print_usage("Usage: shift [/n]");
            return;
        }
    }
    if (frame_argc <= 1) {
        return;
    }
    if (start < 0 || start >= frame_argc) {
        return;
    }
    for (int i = start; i < frame_argc - 1; i++) {
        memmove(s_active_batch_frame->args[i], s_active_batch_frame->args[i + 1], SHELL_COMMAND_BYTES);
    }
    s_active_batch_frame->args[frame_argc - 1][0] = '\0';
    s_active_batch_frame->argc--;
}

/**
 * Parse the `shift /n` switch: `/` or `\` followed by decimal digits naming
 * the first slot to slide. Mirrors the DOS range (`0` behaves like a plain
 * `shift`); anything past the last argument is out of range. Pure.
 */
bool shell_shift_parse_start(const char *arg, int frame_argc, int *start_out)
{
    long value = 0;

    if (arg == NULL || start_out == NULL || frame_argc < 0) {
        return false;
    }
    if (arg[0] != '/' && arg[0] != '\\') {
        return false;
    }
    if (arg[1] == '\0') {
        return false;
    }
    for (size_t i = 1; arg[i] != '\0'; i++) {
        if (!isdigit((unsigned char)arg[i])) {
            return false;
        }
        value = value * 10 + (arg[i] - '0');
        if (value >= frame_argc) {
            return false;
        }
    }
    *start_out = (int)value;
    return true;
}

/** Rebuild a command line from tokenizer args for re-parsing (if/for/while
 *  bodies). Args whose original quoting was stripped must be re-quoted, or a
 *  nested `draw text ... "Score 0  Length 3"` / `dialog "Title" "text"` is
 *  split at its spaces (v1.7.3 SNAKE clipped every HUD string to its first
 *  word under an `if`). */
static void batch_join_command_quoted(char **argv, int start, int argc,
                                      char *out, size_t out_size)
{
    size_t pos = 0;

    if (out == NULL || out_size == 0) return;
    out[0] = '\0';
    for (int i = start; i < argc && pos + 1 < out_size; i++) {
        const char *arg = argv[i] != NULL ? argv[i] : "";
        bool quote = (arg[0] == '\0');

        for (const char *p = arg; *p != '\0'; p++) {
            if (*p == ' ' || *p == '\t' || *p == '"') {
                quote = true;
                break;
            }
        }
        if (i > start && pos + 1 < out_size) out[pos++] = ' ';
        if (quote && pos + 1 < out_size) out[pos++] = '"';
        for (const char *p = arg; *p != '\0' && pos + 1 < out_size; p++) {
            if (*p == '"' && pos + 2 < out_size) {
                out[pos++] = '\\';
            }
            out[pos++] = *p;
        }
        if (quote && pos + 1 < out_size) out[pos++] = '"';
    }
    out[pos] = '\0';
}

void shell_command_if(int argc, char **argv)
{
    /* Supports: if errorlevel N command, if exist file command, if NOT ...,
     * and the numeric keyword comparisons (EQU NEQ LSS LEQ GTR GEQ). */
    if (argc < 3) {
        shell_print_usage("Usage: if [/i] [not] errorlevel N cmd | if [/i] [not] exist file cmd | if [/i] [not] \"a\"==\"b\" cmd | if [not] a EQU|NEQ|LSS|LEQ|GTR|GEQ b cmd");
        return;
    }

    int arg_idx = 1;
    bool not_flag = false;
    bool ignore_case = false;

    /* Consume the optional `/i` (case-insensitive) and `not` flags in either
     * order: `if /i not X cmd`, `if not /i X cmd`, `if /i X cmd`, etc. */
    for (int i = 0; i < 2 && arg_idx < argc; i++) {
        if (shell_text_equals_ignore_case(argv[arg_idx], "/i")) {
            ignore_case = true;
            arg_idx++;
        } else if (shell_text_equals_ignore_case(argv[arg_idx], "not")) {
            not_flag = true;
            arg_idx++;
        } else {
            break;
        }
    }

    if (arg_idx >= argc) {
        shell_transcript_append_text("if: expected condition\n");
        return;
    }

    bool condition = false;

    if (shell_text_equals_ignore_case(argv[arg_idx], "errorlevel")) {
        arg_idx++;
        if (arg_idx >= argc) {
            shell_transcript_append_text("if: expected number after errorlevel\n");
            return;
        }
        int level = atoi(argv[arg_idx]);
        condition = (s_errorlevel >= level);
        arg_idx++;
    } else if (shell_text_equals_ignore_case(argv[arg_idx], "exist")) {
        arg_idx++;
        if (arg_idx >= argc) {
            shell_transcript_append_text("if: expected filename after exist\n");
            return;
        }
        {
            /* Resolve against the current directory and inside a guarded SD
             * session, the same as every other filesystem command. A bare
             * stat() on the raw argument fails for any relative path. The
             * path buffer is SD-path sized and `if` runs on the recursive
             * batch path, so it is heap-allocated. */
            char *resolved = malloc(SHELL_SD_PATH_BYTES);
            shell_sd_session_t session;
            struct stat st;

            condition = false;
            if (resolved == NULL) {
                shell_transcript_append_text("if: out of memory\n");
                return;
            }
            if (shell_fs_resolve_path(argv[arg_idx], resolved, SHELL_SD_PATH_BYTES) == ESP_OK &&
                shell_sd_begin(&session) == ESP_OK) {
                condition = (batch_stat_path(resolved, &st) == ESP_OK);
                shell_sd_end(&session, "if exist");
            }
            free(resolved);
        }
        arg_idx++;
    } else if (shell_text_equals_ignore_case(argv[arg_idx], "defined")) {
        arg_idx++;
        if (arg_idx >= argc) {
            shell_transcript_append_text("if: expected variable name after defined\n");
            return;
        }
        condition = (shell_env_get(argv[arg_idx]) != NULL);
        arg_idx++;
    } else {
        /* Numeric comparison via the cmd.exe keywords, or a string
         * comparison with `==`. The numeric form is
         * `if [not] [/i] <operand1> <OP> <operand2> <command>` where OP is
         * EQU, NEQ, LSS, LEQ, GTR or GEQ. Operands are parsed as decimal
         * integers; a non-numeric operand reads as 0, matching cmd.exe. */
        if (arg_idx + 2 < argc &&
            (shell_text_equals_ignore_case(argv[arg_idx + 1], "EQU") ||
             shell_text_equals_ignore_case(argv[arg_idx + 1], "NEQ") ||
             shell_text_equals_ignore_case(argv[arg_idx + 1], "LSS") ||
             shell_text_equals_ignore_case(argv[arg_idx + 1], "LEQ") ||
             shell_text_equals_ignore_case(argv[arg_idx + 1], "GTR") ||
             shell_text_equals_ignore_case(argv[arg_idx + 1], "GEQ"))) {
            const char *op = argv[arg_idx + 1];
            long left = strtol(argv[arg_idx], NULL, 10);
            long right = strtol(argv[arg_idx + 2], NULL, 10);

            if (shell_text_equals_ignore_case(op, "EQU")) {
                condition = (left == right);
            } else if (shell_text_equals_ignore_case(op, "NEQ")) {
                condition = (left != right);
            } else if (shell_text_equals_ignore_case(op, "LSS")) {
                condition = (left < right);
            } else if (shell_text_equals_ignore_case(op, "LEQ")) {
                condition = (left <= right);
            } else if (shell_text_equals_ignore_case(op, "GTR")) {
                condition = (left > right);
            } else {
                condition = (left >= right);
            }
            arg_idx += 3;
        } else {
            /* String comparison. The tokenizer already removed the quoting, so
             * `if "%VAR%"=="yes"` arrives as a single argument `<value>==yes`
             * and `if a == b` arrives as three. Handle both spellings.
             *
             * Quoting still matters to the user: it is what keeps an empty or
             * space-containing value from collapsing the comparison into a
             * malformed expression before it reaches here.
             *
             * `/i` selects case-insensitive comparison (strcasecmp). */
            int (*cmp)(const char *, const char *) = ignore_case ? strcasecmp : strcmp;
            char *eq = strstr(argv[arg_idx], "==");

            if (eq != NULL) {
                /* Joined form: left==right in one argument. */
                *eq = '\0';
                const char *left = argv[arg_idx];
                const char *right = eq + 2;
                condition = (cmp(left, right) == 0);
                arg_idx++;
            } else if (arg_idx + 2 < argc && strcmp(argv[arg_idx + 1], "==") == 0) {
                /* Spaced form: left == right as three arguments. */
                condition = (cmp(argv[arg_idx], argv[arg_idx + 2]) == 0);
                arg_idx += 3;
            } else if (arg_idx + 1 < argc && strncmp(argv[arg_idx + 1], "==", 2) == 0) {
                /* Half-spaced form: left ==right. */
                condition = (cmp(argv[arg_idx], argv[arg_idx + 1] + 2) == 0);
                arg_idx += 2;
            } else {
                shell_print_error("if: unsupported condition");
                return;
            }
        }
    }

    if (not_flag) condition = !condition;

    if (arg_idx < argc) {
        /* Execute the command part. This may be a bare command (the whole
         * remainder) or the parenthesized block form
         * `(true-cmd) else (false-cmd)`. The joined text is line-width and
         * `if` re-enters the pipeline (recursive batch path), so the buffer is
         * heap-allocated and freed after the nested run. */
        char *cmd = malloc(SHELL_COMMAND_BYTES);
        char *true_cmd = NULL;
        char *false_cmd = NULL;
        bool paren_form = false;
        char *run = NULL;

        if (cmd == NULL) {
            shell_transcript_append_text("if: out of memory\n");
            return;
        }
        batch_join_command_quoted(argv, arg_idx, argc, cmd, SHELL_COMMAND_BYTES);

        {
            char *p = cmd;

            while (*p == ' ' || *p == '\t') {
                p++;
            }
            if (*p == '(') {
                /* Balanced-paren scan: extract (true-cmd), then an optional
                 * `else (false-cmd)`. */
                int depth = 0;
                char *q;
                char *close_true = NULL;

                paren_form = true;
                true_cmd = p + 1;
                for (q = true_cmd; *q != '\0'; q++) {
                    if (*q == '(') {
                        depth++;
                    } else if (*q == ')') {
                        if (depth == 0) {
                            close_true = q;
                            break;
                        }
                        depth--;
                    }
                }
                if (close_true != NULL) {
                    *close_true = '\0';
                    q = close_true + 1;
                    while (*q == ' ' || *q == '\t') {
                        q++;
                    }
                    if (strncmp(q, "else", 4) == 0 &&
                        (q[4] == '\0' || isspace((unsigned char)q[4]))) {
                        char *s2;

                        q += 4;
                        while (*q == ' ' || *q == '\t') {
                            q++;
                        }
                        if (*q == '(') {
                            char *scan = q + 1;

                            s2 = scan;
                            depth = 0;
                            for (; *scan != '\0'; scan++) {
                                if (*scan == '(') {
                                    depth++;
                                } else if (*scan == ')') {
                                    if (depth == 0) {
                                        *scan = '\0';
                                        break;
                                    }
                                    depth--;
                                }
                            }
                            false_cmd = s2;
                        }
                    }
                }
            }
        }

        if (paren_form) {
            run = condition ? true_cmd : false_cmd;
        } else if (condition) {
            run = cmd;
        }

        if (run != NULL && run[0] != '\0') {
            batch_run_nested(run);
        }
        free(cmd);
    }
}

/* ========================================================================
 * BUILT-IN COMMANDS: pause, choice, setlocal, endlocal, exit
 * ======================================================================== */

void shell_command_pause(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    /* A headless board (no UART console, no USB keyboard) has no way to
     * deliver a key, so fall back to the bounded delay rather than stalling
     * a batch file until the wait times out. */
    if (!shell_key_input_available()) {
        shell_transcript_appendf_ansi(SH_MUTE "Press any key to continue . . . " SH_RST "\n");
        vTaskDelay(pdMS_TO_TICKS(SHELL_PAUSE_DELAY_MS));
        return;
    }

    /* Arm the key wait BEFORE the prompt is printed. The prompt text is queued
     * for the UART console task, so a key typed as soon as the prompt appears
     * can reach the console reader before shell_key_wait_begin() would have
     * run if it came after the print - and would then be dispatched as a
     * command instead of answering the wait. */
    shell_key_wait_begin();
    shell_transcript_appendf_ansi(SH_MUTE "Press any key to continue . . . " SH_RST "\n");

    if (!shell_wait_for_key(SHELL_KEY_WAIT_TIMEOUT_MS, NULL)) {
        /* A bounded timeout is normal (headless/batch use); report it in the
         * transcript and debug history, never as a warning. */
        shell_transcript_append_text("pause: timed out waiting for a key\n");
        shell_record_infof("pause", "Timed out waiting for a keypress");
    }
    shell_key_wait_end();
}

void shell_command_choice(int argc, char **argv)
{
    /* The key list holds only single-char keys (/C:YNC), so it is a small
     * stack buffer — never command-sized. */
    char options[P4_CONFIG_CHOICE_KEY_MAX];
    char *message = NULL;
    const char *default_key = NULL;
    char timeout_key[2] = {'\0', '\0'}; /* /T default key (stack: two tasks
                                         * may parse choice concurrently) */
    bool show_list = true;
    bool case_sensitive = false;
    uint32_t timeout_ms = SHELL_KEY_WAIT_TIMEOUT_MS;
    bool has_timeout_default = false;
    size_t option_count;
    size_t index;
    int chosen = -1;

    snprintf(options, sizeof(options), "YN");

    /* The prompt text is line-sized and `choice` runs on the recursive batch
     * path, so it is heap-allocated and freed at the single exit. */
    message = malloc(SHELL_BATCH_LINE_BYTES);
    if (message == NULL) {
        shell_transcript_append_text("choice: out of memory\n");
        return;
    }
    message[0] = '\0';

    /* Parse the DOS switch set. Anything that is not a switch becomes the
     * prompt text, joined with spaces. */
    for (int arg = 1; arg < argc; arg++) {
        const char *token = argv[arg];

        if (token[0] == '/' && token[1] != '\0') {
            char flag = (char)toupper((unsigned char)token[1]);
            const char *value = token + 2;

            if (*value == ':' || *value == '=') {
                value++;
            }

            switch (flag) {
            case 'C':
                if (*value == '\0') {
                    shell_transcript_append_text("choice: /C needs a key list, for example /C:YNC\n");
                    goto done;
                }
                snprintf(options, sizeof(options), "%s", value);
                continue;
            case 'N':
                show_list = false;
                continue;
            case 'S':
                case_sensitive = true;
                continue;
            case 'T': {
                /* /T:c,secs — default to key c after secs seconds. */
                const char *comma = strchr(value, ',');

                if (value[0] == '\0' || comma == NULL || comma == value) {
                    shell_transcript_append_text("choice: /T needs a key and seconds, for example /T:Y,10\n");
                    goto done;
                }

                {
                    long seconds = strtol(comma + 1, NULL, 10);

                    timeout_key[0] = value[0];
                    timeout_key[1] = '\0';
                    default_key = timeout_key;
                    has_timeout_default = true;

                    /* `/T:c,0` is a non-blocking poll, not "no timeout":
                     * pdMS_TO_TICKS(0) makes xQueueReceive return immediately
                     * and we fall through to the /T default key the same tick.
                     * Leaving the 10 s default here froze tight game loops
                     * (BOUNCE) that poll keys once per frame. */
                    timeout_ms = (seconds > 0) ? (uint32_t)seconds * 1000U : 0U;
                }
                continue;
            }
            default:
                shell_print_error("choice: unknown option %s", token);
                shell_print_usage("Usage: choice [/C:list] [/N] [/T:c,secs] [/S] [text]");
                goto done;
            }
        }

        if (message[0] != '\0') {
            strncat(message, " ", SHELL_BATCH_LINE_BYTES - strlen(message) - 1);
        }
        strncat(message, token, SHELL_BATCH_LINE_BYTES - strlen(message) - 1);
    }

    option_count = strlen(options);
    if (option_count == 0) {
        shell_transcript_append_text("choice: the key list is empty\n");
        goto done;
    }

    if (!shell_key_input_available()) {
        /* No interactive source: honor an explicit /T default, otherwise
         * take the first key, and say so instead of pretending to wait. */
        chosen = 0;
        if (has_timeout_default && default_key != NULL) {
            for (index = 0; index < option_count; index++) {
                bool match = case_sensitive
                                 ? (options[index] == default_key[0])
                                 : (toupper((unsigned char)options[index]) ==
                                    toupper((unsigned char)default_key[0]));
                if (match) {
                    chosen = (int)index;
                    break;
                }
            }
        }

        shell_transcript_appendf("%c (no interactive input, using the default)\n", options[chosen]);
        s_errorlevel = chosen + 1;
        goto done;
    }

    /* Arm the key wait BEFORE the prompt is rendered so a key typed as soon
     * as the prompt appears answers the wait instead of being dispatched as a
     * command (the prompt text reaches the console reader asynchronously).
     * A zero-timeout choice is a per-frame game poll: use the persistent poll
     * wait so keys arriving between frames are not dropped. */
    {
        bool poll_mode = (timeout_ms == 0 && shell_is_batch_active());
        if (poll_mode) {
            shell_key_wait_begin_poll();
        } else {
            shell_key_wait_begin();
        }
    }

    /* Render the prompt in DOS form: "text [Y,N]?" */
    if (message[0] != '\0') {
        shell_transcript_appendf("%s ", message);
    }

    if (show_list) {
        shell_transcript_append_text("[");
        for (index = 0; index < option_count; index++) {
            shell_transcript_appendf("%s%c", index > 0 ? "," : "", options[index]);
        }
        shell_transcript_append_text("]? ");
    }

    while (chosen < 0) {
        char key = '\0';

        if (!shell_wait_for_key(timeout_ms, &key)) {
            break;
        }

        for (index = 0; index < option_count; index++) {
            bool match = case_sensitive
                             ? (options[index] == key)
                             : (toupper((unsigned char)options[index]) == toupper((unsigned char)key));
            if (match) {
                chosen = (int)index;
                break;
            }
        }

        /* An unmatched key is ignored, exactly like DOS CHOICE. */
    }
    if (timeout_ms == 0 && shell_is_batch_active()) {
        /* Keep the polling wait alive for the next frame, even after a key was
         * chosen: the game loop calls choice once per frame and keys pressed in
         * the gap must still be queued. The idle poll tick releases it once
         * the batch app stops calling choice. */
        shell_key_wait_poll_keepalive();
    } else {
        shell_key_wait_end();
    }

    if (chosen < 0) {
        /* Timed out: fall back to the /T key when one was given, else the
         * first key in the list. */
        chosen = 0;
        if (has_timeout_default && default_key != NULL) {
            for (index = 0; index < option_count; index++) {
                bool match = case_sensitive
                                 ? (options[index] == default_key[0])
                                 : (toupper((unsigned char)options[index]) ==
                                    toupper((unsigned char)default_key[0]));
                if (match) {
                    chosen = (int)index;
                    break;
                }
            }
        }
        shell_transcript_appendf("%c (timed out)\n", options[chosen]);
    } else {
        shell_transcript_appendf("%c\n", options[chosen]);
    }

    /* DOS reports the 1-based index of the chosen key in errorlevel. */
    s_errorlevel = chosen + 1;

done:
    free(message);
}

/** Delayed `!VAR!` expansion for the current task (see `setlocal`). */

void shell_command_setlocal(int argc, char **argv)
{
    bool want_delayed = s_delayed_expansion;
    bool want_set = false;

    /* Optional switches (cmd.exe parity): `enabledelayedexpansion` /
     * `disabledelayedexpansion` flip the `!VAR!` flag inside the new scope
     * (restored by `endlocal`); `enableextensions` / `disableextensions` are
     * accepted and ignored (extensions are always on here) so portable
     * scripts parse. Anything else is a usage error. */
    for (int i = 1; i < argc; i++) {
        if (shell_text_equals_ignore_case(argv[i], "enabledelayedexpansion")) {
            want_delayed = true;
            want_set = true;
        } else if (shell_text_equals_ignore_case(argv[i], "disabledelayedexpansion")) {
            want_delayed = false;
            want_set = true;
        } else if (shell_text_equals_ignore_case(argv[i], "enableextensions") ||
                   shell_text_equals_ignore_case(argv[i], "disableextensions")) {
            continue;
        } else {
            shell_print_usage("Usage: setlocal [enabledelayedexpansion|disabledelayedexpansion]");
            s_errorlevel = 2;
            return;
        }
    }

    if (!shell_setlocal_push()) {
        shell_print_error("setlocal: cannot nest deeper than %d scopes",
                                 SHELL_SETLOCAL_DEPTH_MAX);
        shell_record_warningf("setlocal", "setlocal nesting limit reached");
        s_errorlevel = 1;
        return;
    }
    if (want_set) {
        s_delayed_expansion = want_delayed;
    }

    /* Track the scope against the running frame so an unmatched setlocal is
     * unwound automatically when the batch file returns. */
    if (s_active_batch_frame != NULL) {
        s_active_batch_frame->setlocal_depth++;
    }
    s_errorlevel = 0;
}

void shell_command_endlocal(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    if (!shell_setlocal_pop()) {
        shell_transcript_append_text("endlocal: no matching setlocal is open\n");
        shell_record_warningf("endlocal", "endlocal without a matching setlocal");
        s_errorlevel = 1;
        return;
    }

    if (s_active_batch_frame != NULL && s_active_batch_frame->setlocal_depth > 0) {
        s_active_batch_frame->setlocal_depth--;
    }
}

void shell_command_exit(int argc, char **argv)
{
    bool frame_only = false;
    int code_index = 1;
    int code;

    /* `exit /b [code]` leaves only the current batch file. */
    if (argc >= 2 && argv[1][0] == '/' && toupper((unsigned char)argv[1][1]) == 'B' && argv[1][2] == '\0') {
        frame_only = true;
        code_index = 2;
    }

    code = (argc > code_index) ? atoi(argv[code_index]) : s_errorlevel;

    if (s_active_batch_frame == NULL) {
        if (frame_only) {
            shell_transcript_append_text("exit: /b is only valid inside batch files\n");
            return;
        }
        shell_transcript_append_text("exit: use reboot to restart the board\n");
        return;
    }

    s_errorlevel = code;
    s_stop_mode = frame_only ? BATCH_STOP_FRAME : BATCH_STOP_ALL;

    /* A pending goto would otherwise be re-evaluated after this line. */
    s_goto_pending = false;
    s_goto_label[0] = '\0';

    shell_transcript_appendf("exit: leaving %s (errorlevel %d)\n",
                             frame_only ? "this batch file" : "all batch files",
                             code);
}

/* ========================================================================
 * PROCESS ABSTRACTION (proc)
 * ========================================================================
 * A batch file runs as a "process" on a worker task: it has an
 * argument frame (%0..%9 / %*), its own environment scope (setlocal), the
 * caller's cwd, an exit code (errorlevel, expandable as %ERRORLEVEL%), and
 * stdin/stdout through the pipe and redirection layer. `proc` is the
 * introspection view of that process stack, so a batch file can report (or
 * branch on) its own depth, name, arguments, echo state, and exit code, and
 * a shell user can see which scripts are nested and what the pipe input
 * source is. Each worker task (`start` background tasks included) sees its
 * own process stack.
 */

/** Render a frame's caller arguments (args[1]..) joined with spaces. Uses
 * the per-task `%*` scratch (same buffer, same lifetime rules). */
static const char *shell_frame_args_string(const shell_batch_frame_t *frame)
{
    char *all_args = batch_ctx_current()->all_args;
    int index;

    all_args[0] = '\0';
    if (frame == NULL || frame->argc <= 1) {
        return all_args;
    }
    for (index = 1; index < frame->argc; index++) {
        if (index > 1) {
            strncat(all_args, " ", SHELL_BATCH_LINE_BYTES - strlen(all_args) - 1);
        }
        strncat(all_args, frame->args[index], SHELL_BATCH_LINE_BYTES - strlen(all_args) - 1);
    }
    return all_args;
}

/**
 * `proc` — introspect the active batch process stack.
 *
 *   proc               list every nested batch process (script, depth, args, echo)
 *   proc /args         print the current process's %* (all arguments from %1)
 *   proc /name         print the current script name (%0)
 *   proc /depth        print the current nesting depth
 *   proc /errorlevel   print the current exit code
 *   proc /echo         print the current batch echo state
 *   proc /stdin        print the active input source (a pipe stage's spool file
 *                      or a `< file`), or "none"
 */
void shell_command_proc(int argc, char **argv)
{
    shell_batch_frame_t *frame = s_active_batch_frame;

    if (frame == NULL) {
        shell_print_muted("proc: no batch process is running");
        batch_set_errorlevel(0);
        return;
    }

    if (argc >= 2) {
        if (shell_text_equals_ignore_case(argv[1], "/args")) {
            shell_transcript_appendf_ansi(SH_LBL "proc.args" SH_RST "=" SH_VAL "%s" SH_RST "\n",
                                          shell_frame_args_string(frame));
        } else if (shell_text_equals_ignore_case(argv[1], "/name")) {
            shell_transcript_appendf_ansi(SH_LBL "proc.name" SH_RST "=" SH_PATH "%s" SH_RST "\n",
                                          frame->args[0]);
        } else if (shell_text_equals_ignore_case(argv[1], "/depth")) {
            shell_print_field_num("proc.depth", frame->depth);
        } else if (shell_text_equals_ignore_case(argv[1], "/errorlevel")) {
            shell_print_field_num("proc.errorlevel", s_errorlevel);
        } else if (shell_text_equals_ignore_case(argv[1], "/echo")) {
            shell_transcript_appendf_ansi(SH_LBL "proc.echo" SH_RST "=" SH_VAL "%s" SH_RST "\n",
                                          frame->echo_enabled ? "on" : "off");
        } else if (shell_text_equals_ignore_case(argv[1], "/stdin")) {
            const char *source = storage_get_input_redirect();

            if (source != NULL && source[0] != '\0') {
                shell_transcript_appendf_ansi(SH_LBL "proc.stdin" SH_RST "=" SH_PATH "%s" SH_RST "\n",
                                              source);
            } else {
                shell_transcript_appendf_ansi(SH_LBL "proc.stdin" SH_RST "=" SH_MUTE "none" SH_RST "\n");
            }
        } else if (shell_text_equals_ignore_case(argv[1], "/labels")) {
            int li;

            shell_print_field_num("proc.labels", frame->label_count);
            for (li = 0; li < frame->label_count; li++) {
                shell_transcript_appendf_ansi("  " SH_NUM "[%ld]" SH_RST " " SH_PATH "%s" SH_RST "\n",
                                              frame->labels[li].file_pos, frame->labels[li].name);
            }
        } else if (shell_text_equals_ignore_case(argv[1], "/goto")) {
            if (s_goto_pending && s_goto_eof) {
                shell_print_field("proc.goto", "eof");
            } else if (s_goto_pending) {
                shell_print_field("proc.goto", "%s", s_goto_label);
            } else {
                shell_transcript_appendf_ansi(SH_LBL "proc.goto" SH_RST "=" SH_MUTE "none" SH_RST "\n");
            }
        } else {
            shell_print_usage("Usage: proc [/args | /name | /depth | /errorlevel | /echo | /stdin | /labels | /goto]");
            batch_set_errorlevel(2);
            return;
        }
        batch_set_errorlevel(0);
        return;
    }

    /* Full process-stack view, caller first. */
    {
        shell_batch_frame_t *stack[SHELL_BATCH_DEPTH_MAX];
        int count = 0;
        int index;

        for (shell_batch_frame_t *walk = frame; walk != NULL && count < SHELL_BATCH_DEPTH_MAX; walk = walk->parent) {
            stack[count++] = walk;
        }

        shell_print_heading("Batch process stack");
        shell_print_field_num("proc.depth", frame->depth);
        shell_transcript_appendf_ansi(SH_LBL "proc.echo" SH_RST "=" SH_VAL "%s" SH_RST "\n",
                                      frame->echo_enabled ? "on" : "off");

        for (index = count - 1; index >= 0; index--) {
            shell_batch_frame_t *entry = stack[index];

            shell_transcript_appendf_ansi("  " SH_NUM "[%d]" SH_RST " " SH_PATH "%s" SH_RST,
                                          entry->depth, entry->args[0]);
            if (entry->argc > 1) {
                shell_transcript_appendf_ansi("  args=" SH_VAL "%s" SH_RST,
                                              shell_frame_args_string(entry));
            }
            shell_transcript_append_text("\n");
        }
        batch_set_errorlevel(0);
    }
}

int batch_frame_trail(char *out, size_t out_size)
{
    shell_batch_frame_t *stack[SHELL_BATCH_DEPTH_MAX];
    int count = 0;
    int index;

    if (out == NULL || out_size == 0) {
        return 0;
    }
    out[0] = '\0';
    for (shell_batch_frame_t *walk = s_active_batch_frame;
         walk != NULL && count < SHELL_BATCH_DEPTH_MAX; walk = walk->parent) {
        stack[count++] = walk;
    }
    /* Root first, current last: the web-breadcrumb reading order. */
    for (index = count - 1; index >= 0; index--) {
        size_t used = strlen(out);

        if (used + 1 >= out_size) {
            break;
        }
        if (used > 0) {
            strncat(out, " > ", out_size - used - 1);
            used = strlen(out);
            if (used + 1 >= out_size) {
                break;
            }
        }
        strncat(out, stack[index]->args[0], out_size - used - 1);
    }
    return count;
}

/* ========================================================================
 * PERSISTENT STATE: ini + temp (all storage on the SD card)
 * ========================================================================
 * DOS-like apps kept state in environment variables, temporary files, and
 * simple `KEY=VALUE` INI files. `ini` reads/writes those files (and imports/
 * exports the environment), `temp` manages SD-backed temporary files. The
 * file mechanics live once in components/storage (storage_ini.c) and are
 * shared with applib, so nothing is duplicated.
 */

static bool shell_ini_list_cb(const char *key, const char *value, void *ctx)
{
    (void)ctx;
    shell_transcript_appendf_ansi(SH_LBL "%s" SH_RST "=" SH_VAL "%s" SH_RST "\n", key, value);
    return true;
}

static bool shell_ini_load_cb(const char *key, const char *value, void *ctx)
{
    (void)ctx;
    (void)shell_env_set(key, value);
    return true;
}

/** Export the global class into @p buf as KEY=VALUE lines (ini load/save). */
static bool shell_ini_export_env(char *buf, size_t cap)
{
    size_t index;

    buf[0] = '\0';
    for (index = s_class_start[SHELL_CLASS_GLOBAL];
         index < s_class_start[SHELL_CLASS_GLOBAL] + s_class_budget[SHELL_CLASS_GLOBAL];
         index++) {
        if (s_shell_env_vars[index].used &&
            !storage_ini_upsert(buf, cap, s_shell_env_vars[index].name,
                                s_shell_env_vars[index].value)) {
            return false;
        }
    }
    return true;
}

/* Count existing NAME[i] elements for a dimensioned array (used by dim). */
int shell_env_array_count(const char *name)
{
    char prefixed[SHELL_ENV_NAME_BYTES + 2];
    int count = 0;
    size_t i;

    if (name == NULL || name[0] == '\0') {
        return 0;
    }
    snprintf(prefixed, sizeof(prefixed), "%s[", name);
    size_t plen = strlen(prefixed);

    batch_shared_take();
    size_t start = s_class_start[SHELL_CLASS_ARRAY];
    size_t budget = s_class_budget[SHELL_CLASS_ARRAY];
    for (i = 0; i < budget; i++) {
        shell_env_var_t *slot = &s_shell_env_vars[start + i];
        if (slot->used && strncmp(slot->name, prefixed, plen) == 0) {
            count++;
        }
    }
    batch_shared_give();
    return count;
}

/* `slots` — per-class budget report. */
int shell_env_class_info(shell_env_class_info_t *info)
{
    static const char *names[SHELL_CLASS_COUNT] = {
        "globals", "frame-locals", "arrays", "maps"
    };
    int count = 0;
    int i;

    if (info == NULL) {
        return 0;
    }
    for (i = 0; i < SHELL_CLASS_COUNT; i++) {
        info[count].class_tag = (shell_env_class_t)i;
        info[count].name = names[i];
        info[count].budget = s_class_budget[i];
        info[count].used = shell_env_class_used((shell_env_class_t)i);
        count++;
    }
    return count;
}

void shell_command_slots(int argc, char **argv)
{
    shell_env_class_info_t info[SHELL_CLASS_COUNT];
    int count;
    int i;

    (void)argc;
    (void)argv;

    count = shell_env_class_info(info);
    shell_print_heading("Slot pool");
    for (i = 0; i < count; i++) {
        shell_transcript_appendf_ansi(
            SH_LBL "%-14s" SH_RST " %s%4u / %-4u" SH_RST "\n",
            info[i].name,
            (info[i].used >= info[i].budget) ? SH_ERR : SH_VAL,
            (unsigned)info[i].used,
            (unsigned)info[i].budget);
    }
}

/* ---- Shared file helpers used by both `ini` and `appconfig` ---- */
/* Each prints its own error and returns 0 on success, 1 on an I/O error. */

static int shell_ini_cmd_list(const char *path)
{
    esp_err_t error = storage_ini_file_foreach(path, shell_ini_list_cb, NULL);

    if (error != ESP_OK) {
        shell_print_error("ini: cannot read %s (%s)", path, esp_err_to_name(error));
        return 1;
    }
    return 0;
}

static int shell_ini_cmd_get(const char *path, const char *key)
{
    char value[SHELL_ENV_VALUE_BYTES];
    esp_err_t error = storage_ini_file_get(path, key, value, sizeof(value));

    if (error != ESP_OK) {
        shell_print_error("ini: %s not found in %s", key, path);
        return 1;
    }
    shell_transcript_appendf_ansi(SH_VAL "%s" SH_RST "\n", value);
    return 0;
}

static int shell_ini_cmd_set(const char *path, const char *key, const char *value)
{
    esp_err_t error = storage_ini_file_set(path, key, value);

    if (error != ESP_OK) {
        shell_print_error("ini: could not write %s (%s)", path, esp_err_to_name(error));
        return 1;
    }
    return 0;
}

static int shell_ini_cmd_del(const char *path, const char *key)
{
    esp_err_t error = storage_ini_file_delete(path, key);

    if (error != ESP_OK) {
        shell_print_error("ini: %s not found in %s", key, path);
        return 1;
    }
    return 0;
}

/**
 * `ini` — persistent state in simple KEY=VALUE files on the SD card.
 *
 *   ini list <file>           list every KEY=VALUE line
 *   ini get <file> <key>      print the value of <key>
 *   ini set <file> <key> <value>  create or update <key>
 *   ini del <file> <key>      remove <key> (alias: delete)
 *   ini load <file>           import every KEY=VALUE into the environment
 *   ini save <file>           export the whole environment to <file>
 */
void shell_command_ini(int argc, char **argv)
{
    int result = 0;

    if (argc < 3) {
        shell_print_usage("Usage: ini <list|get|set|del|load|save> <file> [key] [value]");
        batch_set_errorlevel(2);
        return;
    }

    if (shell_text_equals_ignore_case(argv[1], "list")) {
        if (argc != 3) {
            shell_print_usage("Usage: ini list <file>");
            batch_set_errorlevel(2);
            return;
        }
        result = shell_ini_cmd_list(argv[2]);
    } else if (shell_text_equals_ignore_case(argv[1], "get")) {
        if (argc != 4) {
            shell_print_usage("Usage: ini get <file> <key>");
            batch_set_errorlevel(2);
            return;
        }
        result = shell_ini_cmd_get(argv[2], argv[3]);
    } else if (shell_text_equals_ignore_case(argv[1], "set")) {
        char *value;

        if (argc < 5) {
            shell_print_usage("Usage: ini set <file> <key> <value>");
            batch_set_errorlevel(2);
            return;
        }
        value = malloc(SHELL_ENV_VALUE_BYTES);
        if (value == NULL) {
            shell_print_error("ini: out of memory");
            batch_set_errorlevel(1);
            return;
        }
        shell_join_args(argv, 4, argc, value, SHELL_ENV_VALUE_BYTES);
        result = shell_ini_cmd_set(argv[2], argv[3], value);
        free(value);
    } else if (shell_text_equals_ignore_case(argv[1], "del") ||
               shell_text_equals_ignore_case(argv[1], "delete")) {
        if (argc != 4) {
            shell_print_usage("Usage: ini del <file> <key>");
            batch_set_errorlevel(2);
            return;
        }
        result = shell_ini_cmd_del(argv[2], argv[3]);
    } else if (shell_text_equals_ignore_case(argv[1], "load")) {
        esp_err_t error;

        if (argc != 3) {
            shell_print_usage("Usage: ini load <file>");
            batch_set_errorlevel(2);
            return;
        }
        error = storage_ini_file_foreach(argv[2], shell_ini_load_cb, NULL);
        if (error != ESP_OK) {
            shell_print_error("ini: cannot load %s (%s)", argv[2], esp_err_to_name(error));
            batch_set_errorlevel(1);
            return;
        }
    } else if (shell_text_equals_ignore_case(argv[1], "save")) {
        char *text;
        esp_err_t error;

        if (argc != 3) {
            shell_print_usage("Usage: ini save <file>");
            batch_set_errorlevel(2);
            return;
        }
        text = malloc(P4_CONFIG_INI_MAX_BYTES + 1);
        if (text == NULL) {
            shell_print_error("ini: out of memory");
            batch_set_errorlevel(1);
            return;
        }
        if (!shell_ini_export_env(text, P4_CONFIG_INI_MAX_BYTES + 1)) {
            shell_print_error("ini: environment too large to export");
            free(text);
            batch_set_errorlevel(1);
            return;
        }
        error = storage_write_text_file(argv[2], text);
        free(text);
        if (error != ESP_OK) {
            shell_print_error("ini: could not save %s (%s)", argv[2], esp_err_to_name(error));
            batch_set_errorlevel(1);
            return;
        }
    } else {
        shell_print_usage("Usage: ini <list|get|set|del|load|save> <file> [key] [value]");
        batch_set_errorlevel(2);
        return;
    }

    batch_set_errorlevel(result);
}

/**
 * `appconfig` — per-app settings without hand-rolling file parsing.
 *
 * Batch apps get a namespaced `KEY=VALUE` settings file on the SD card
 * (`sd:/APPS/<APP>.INI`) that they read and write through this command; the
 * file mechanics are the shared `ini`/storage core, so no app parses files.
 *
 *   appconfig <app>                list every setting in <APP>.INI
 *   appconfig <app> path           print the settings file path
 *   appconfig <app> get <key>      print the value of <key>
 *   appconfig <app> set <key> <value>  create or update <key>
 *   appconfig <app> del <key>      remove <key> (alias: delete)
 */
void shell_command_appconfig(int argc, char **argv)
{
    char path[P4_CONFIG_SD_PATH_BYTES];
    const char *app;
    int result = 0;

    if (argc < 2) {
        shell_print_usage("Usage: appconfig <app> [path|list|get|set|del] [key] [value]");
        batch_set_errorlevel(2);
        return;
    }
    app = argv[1];

    /* The app name becomes part of a filename: reject separators and dots
     * that could escape the APPS directory. */
    if (app[0] == '\0' || strchr(app, '/') != NULL || strchr(app, '\\') != NULL ||
        strcmp(app, ".") == 0 || strcmp(app, "..") == 0) {
        shell_print_error("appconfig: invalid app name %s", app);
        batch_set_errorlevel(2);
        return;
    }
    snprintf(path, sizeof(path), "%s/APPS/%s.INI", BSP_SD_MOUNT_POINT, app);

    if (argc == 2) {
        result = shell_ini_cmd_list(path);
    } else if (shell_text_equals_ignore_case(argv[2], "list")) {
        if (argc != 3) {
            shell_print_usage("Usage: appconfig <app> list");
            batch_set_errorlevel(2);
            return;
        }
        result = shell_ini_cmd_list(path);
    } else if (shell_text_equals_ignore_case(argv[2], "path")) {
        if (argc != 3) {
            shell_print_usage("Usage: appconfig <app> path");
            batch_set_errorlevel(2);
            return;
        }
        shell_transcript_appendf_ansi(SH_LBL "appconfig.path" SH_RST "=" SH_PATH "%s" SH_RST "\n", path);
    } else if (shell_text_equals_ignore_case(argv[2], "get")) {
        if (argc != 4) {
            shell_print_usage("Usage: appconfig <app> get <key>");
            batch_set_errorlevel(2);
            return;
        }
        result = shell_ini_cmd_get(path, argv[3]);
    } else if (shell_text_equals_ignore_case(argv[2], "set")) {
        char *value;

        if (argc < 5) {
            shell_print_usage("Usage: appconfig <app> set <key> <value>");
            batch_set_errorlevel(2);
            return;
        }
        value = malloc(SHELL_ENV_VALUE_BYTES);
        if (value == NULL) {
            shell_print_error("appconfig: out of memory");
            batch_set_errorlevel(1);
            return;
        }
        shell_join_args(argv, 4, argc, value, SHELL_ENV_VALUE_BYTES);
        result = shell_ini_cmd_set(path, argv[3], value);
        free(value);
    } else if (shell_text_equals_ignore_case(argv[2], "del") ||
               shell_text_equals_ignore_case(argv[2], "delete")) {
        if (argc != 4) {
            shell_print_usage("Usage: appconfig <app> del <key>");
            batch_set_errorlevel(2);
            return;
        }
        result = shell_ini_cmd_del(path, argv[3]);
    } else {
        shell_print_usage("Usage: appconfig <app> [path|list|get|set|del] [key] [value]");
        batch_set_errorlevel(2);
        return;
    }

    batch_set_errorlevel(result);
}

/**
 * `temp` — SD-backed temporary files.
 *
 *   temp             print the temp directory (sd:/tmp)
 *   temp new [ext]   create a unique temp file and print its path
 *   temp clean       delete every temp file
 */
void shell_command_temp(int argc, char **argv)
{
    if (argc == 1) {
        char dir[P4_CONFIG_SD_PATH_BYTES];

        snprintf(dir, sizeof(dir), "%s/%s", BSP_SD_MOUNT_POINT, P4_CONFIG_TEMP_DIR_NAME);
        shell_transcript_appendf_ansi(SH_LBL "temp.dir" SH_RST "=" SH_PATH "%s" SH_RST "\n", dir);
        batch_set_errorlevel(0);
        return;
    }

    if (shell_text_equals_ignore_case(argv[1], "new")) {
        char path[P4_CONFIG_SD_PATH_BYTES];
        const char *ext = (argc >= 3) ? argv[2] : NULL;
        esp_err_t error = storage_temp_path(path, sizeof(path), ext);

        if (error != ESP_OK) {
            shell_print_error("temp: could not create a temp file (%s)", esp_err_to_name(error));
            batch_set_errorlevel(1);
            return;
        }
        shell_transcript_appendf_ansi(SH_LBL "temp.path" SH_RST "=" SH_PATH "%s" SH_RST "\n", path);
        batch_set_errorlevel(0);
        return;
    }

    if (shell_text_equals_ignore_case(argv[1], "clean")) {
        esp_err_t error = storage_temp_cleanup();

        if (error != ESP_OK) {
            shell_print_error("temp: could not clean %s (%s)",
                              P4_CONFIG_TEMP_DIR_NAME, esp_err_to_name(error));
            batch_set_errorlevel(1);
            return;
        }
        shell_print_ok("temp: cleaned the SD temp directory");
        batch_set_errorlevel(0);
        return;
    }

    shell_print_usage("Usage: temp [new [ext] | clean]");
    batch_set_errorlevel(2);
}

/* ========================================================================
 * MENU / FORM PRIMITIVES (ansi + menu; CHOICE + ANSI was the DOS way)
 * ========================================================================
 * Interactive apps were built from CHOICE (single-key selection) plus ANSI
 * escape codes (colors, bold, reverse video). `ansi` lets a batch script emit
 * arbitrary SGR codes for the text that follows, and `menu` renders a numbered
 * form and reads a numeric choice — both rendered in the shell transcript
 * (the display area) and readable from touch, USB keyboard, or serial.
 */

/**
 * `ansi <sgr-codes> [text...]` — emit text styled with the given SGR codes.
 *
 * The codes are the `ESC[<codes>m` parameters (digits and semicolons): `7`
 * reverse video, `1` bold, `31` red, `90` muted, `0` reset, etc. With text the
 * text is wrapped in `ESC[<codes>m text ESC[0m` and rendered in the transcript
 * (and UART); without text only the codes are emitted (for terminal effects).
 */
void shell_command_ansi(int argc, char **argv)
{
    const char *arg;
    char *styled;
    size_t styled_size;

    if (argc < 2) {
        shell_print_usage("Usage: ansi <sgr-codes|@spec> [text...]");
        batch_set_errorlevel(2);
        return;
    }
    arg = argv[1];

    /* The styled line is command-sized and this runs on the recursive batch
     * path, so it is heap-allocated and freed on every exit. */
    styled_size = (argc >= 3 ? SHELL_COMMAND_BYTES : 0) + 64;
    styled = malloc(styled_size);
    if (styled == NULL) {
        shell_print_error("ansi: out of memory");
        batch_set_errorlevel(1);
        return;
    }

    /* Handle @-specifiers (cursor/screen control) */
    if (arg[0] == '@') {
        const char *spec = arg + 1;

        if (strncmp(spec, "POS:", 4) == 0) {
            /* @POS:row;col */
            snprintf(styled, styled_size, "\x1b[%sH", spec + 4);
        } else if (strncmp(spec, "CLEAR", 5) == 0) {
            /* @CLEAR[=mode] - default 2 (entire screen) */
            if (spec[5] == '=') {
                snprintf(styled, styled_size, "\x1b[%sJ", spec + 6);
            } else {
                snprintf(styled, styled_size, "\x1b[2J");
            }
        } else if (strcmp(spec, "SAVE") == 0) {
            /* @SAVE - save cursor position */
            snprintf(styled, styled_size, "\x1b[s");
        } else if (strcmp(spec, "RESTORE") == 0) {
            /* @RESTORE - restore cursor position */
            snprintf(styled, styled_size, "\x1b[u");
        } else if (strcmp(spec, "ALTON") == 0) {
            /* @ALTON - enter alternate screen buffer */
            snprintf(styled, styled_size, "\x1b[?1049h");
        } else if (strcmp(spec, "ALTOFF") == 0) {
            /* @ALTOFF - exit alternate screen buffer */
            snprintf(styled, styled_size, "\x1b[?1049l");
        } else if (strcmp(spec, "CURSON") == 0) {
            /* @CURSON - show cursor */
            snprintf(styled, styled_size, "\x1b[?25h");
        } else if (strcmp(spec, "CURSOFF") == 0) {
            /* @CURSOFF - hide cursor */
            snprintf(styled, styled_size, "\x1b[?25l");
        } else if (strncmp(spec, "SCROLL:", 7) == 0) {
            /* @SCROLL:n - scroll up n lines */
            snprintf(styled, styled_size, "\x1b[%sS", spec + 7);
        } else if (strncmp(spec, "FG256:", 6) == 0) {
            /* @FG256:n - 256-color foreground */
            snprintf(styled, styled_size, "\x1b[38;5;%sm", spec + 6);
        } else if (strncmp(spec, "BG256:", 6) == 0) {
            /* @BG256:n - 256-color background */
            snprintf(styled, styled_size, "\x1b[48;5;%sm", spec + 6);
        } else if (strncmp(spec, "FGRGB:", 6) == 0) {
            /* @FGRGB:r;g;b - 24-bit truecolor foreground */
            snprintf(styled, styled_size, "\x1b[38;2;%sm", spec + 6);
        } else if (strncmp(spec, "BGRGB:", 6) == 0) {
            /* @BGRGB:r;g;b - 24-bit truecolor background */
            snprintf(styled, styled_size, "\x1b[48;2;%sm", spec + 6);
        } else {
            shell_print_error("ansi: unknown @-specifier '%s'", arg);
            free(styled);
            batch_set_errorlevel(2);
            return;
        }

        if (argc >= 3) {
            char *text = malloc(SHELL_COMMAND_BYTES);
            if (text == NULL) {
                free(styled);
                shell_print_error("ansi: out of memory");
                batch_set_errorlevel(1);
                return;
            }
            shell_join_args(argv, 2, argc, text, SHELL_COMMAND_BYTES);
            strncat(styled, text, styled_size - strlen(styled) - 1);
            free(text);
        }

        shell_transcript_append_ansi(styled);
        free(styled);
        batch_set_errorlevel(0);
        return;
    }

    /* Original SGR code path */
    const char *codes_arg = arg;
    char codes[64];
    const char *p;
    size_t codes_len;

    codes_len = strlen(codes_arg);
    if (codes_len >= sizeof(codes)) {
        shell_print_error("ansi: SGR codes too long");
        free(styled);
        batch_set_errorlevel(2);
        return;
    }
    snprintf(codes, sizeof(codes), "%s", codes_arg);
    if (codes_len > 0 && codes[codes_len - 1] == 'm') {
        codes[--codes_len] = '\0';
    }
    for (p = codes; *p != '\0'; p++) {
        if (!isdigit((unsigned char)*p) && *p != ';') {
            shell_print_error("ansi: invalid SGR codes '%s'", argv[1]);
            free(styled);
            batch_set_errorlevel(2);
            return;
        }
    }
    if (codes[0] == '\0') {
        shell_print_error("ansi: invalid SGR codes '%s'", argv[1]);
        free(styled);
        batch_set_errorlevel(2);
        return;
    }

    if (argc >= 3) {
        char *text = malloc(SHELL_COMMAND_BYTES);

        if (text == NULL) {
            free(styled);
            shell_print_error("ansi: out of memory");
            batch_set_errorlevel(1);
            return;
        }
        shell_join_args(argv, 2, argc, text, SHELL_COMMAND_BYTES);
        snprintf(styled, styled_size, "\x1b[%sm%s\x1b[0m", codes, text);
        free(text);
    } else {
        snprintf(styled, styled_size, "\x1b[%sm", codes);
    }

    shell_transcript_append_ansi(styled);
    free(styled);
    batch_set_errorlevel(0);
}

/**
 * `menu <item> [item...]` — render a numbered menu in the transcript and read
 * a numeric choice. ERRORLEVEL becomes the 1-based index of the chosen item
 * (0 on cancel, timeout, or an invalid entry), so a batch app branches on it.
 * `/t:secs` bounds the wait (same parser as the modal verbs); 0 waits with
 * the historical key-wait default.
 */
void shell_command_menu(int argc, char **argv)
{
    char input[P4_CONFIG_SET_PROMPT_INPUT_BYTES];
    uint32_t timeout_ms = 0;
    int first = 1;
    int count;
    int choice;
    int index;

    /* Leading options only (a /t: past the items is an item). */
    while (first < argc && modal_parse_timeout_arg(argv[first], &timeout_ms)) {
        first++;
    }
    count = argc - first;
    if (count < 1) {
        shell_print_usage("Usage: menu [/t:secs] <item> [item...]");
        batch_set_errorlevel(2);
        return;
    }

    shell_transcript_appendf_ansi(SH_SUBHEAD "Menu" SH_RST "\n");
    for (index = 0; index < count; index++) {
        shell_transcript_appendf_ansi("  " SH_NUM "%d." SH_RST " %s\n", index + 1, argv[first + index]);
    }
    shell_transcript_appendf_ansi(SH_LBL "Enter choice (1-%d): " SH_RST, count);

    if (!shell_read_line(input, sizeof(input),
                         timeout_ms > 0 ? timeout_ms : SHELL_KEY_WAIT_TIMEOUT_MS)) {
        shell_transcript_append_text("menu: cancelled or timed out\n");
        batch_set_errorlevel(0);
        return;
    }

    choice = atoi(input);
    if (choice < 1 || choice > count) {
        shell_transcript_append_text("menu: invalid choice\n");
        batch_set_errorlevel(0);
        return;
    }
    batch_set_errorlevel(choice);
}

/* ========================================================================
 * NOTIFY (notify)
 * ========================================================================
 * Shows a short message in the header notification area. A dash as the only
 * argument clears the current notification immediately.
 */

void shell_command_notify(int argc, char **argv)
{
    uint32_t timeout_ms = P4_CONFIG_HEADER_NOTIFY_TIMEOUT_MS;
    int text_start = 1;
    int i;

    /* Leading options only (same /t: parser as the modal verbs — one
     * implementation; a /t: past the text belongs to the message). */
    for (i = 1; i < argc; i++) {
        if (modal_parse_timeout_arg(argv[i], &timeout_ms)) {
            text_start++;
        } else {
            break;
        }
    }

    if (text_start >= argc) {
        shell_print_usage("Usage: notify [/t:secs] <text>");
        batch_set_errorlevel(2);
        return;
    }

    if (text_start == argc - 1 && strcmp(argv[text_start], "-") == 0) {
        shell_header_notify("", 0);
    } else {
        char text[P4_CONFIG_HEADER_NOTIFICATION_BYTES];
        shell_join_args(argv, text_start, argc, text, sizeof(text));
        shell_header_notify(text, timeout_ms);
    }
    batch_set_errorlevel(0);
}

/* ========================================================================
 * APP MODE (appmode)
 * ========================================================================
 * A clean way for a batch app to take over the shell: the current screen
 * (transcript) is saved, optionally the shell input widgets are hidden for a
 * full-screen app surface, and on exit — including an automatic cleanup when
 * the batch file that entered app mode returns via `exit /b` / `goto :eof` /
 * EOF — the saved screen is restored. The mechanics live once in the shell
 * core (shell_screen_* / shell_app_mode_*), shared with the applib
 * `app_mode_enter`/`app_mode_exit`.
 */

static char *s_appmode_saved = NULL;
static bool s_appmode_active = false;

/** Restore the screen and leave full-screen (idempotent). */
static void shell_appmode_restore(void)
{
    if (!s_appmode_active) {
        return;
    }
    shell_app_mode_exit();
    shell_screen_restore(s_appmode_saved);
    shell_screen_discard(s_appmode_saved);
    s_appmode_saved = NULL;
    s_appmode_active = false;
}

/**
 * `appmode` — enter/exit app mode (save/restore screen, optional full-screen).
 *
 *   appmode            show whether app mode is active
 *   appmode status     show whether app mode is active
 *   appmode on [/full] [/clear]  save the screen; hide the shell input widgets
 *                          for a full-screen surface; optionally clear it
 *   appmode off        restore the saved screen and leave full-screen
 */
void shell_command_appmode(int argc, char **argv)
{
    bool full = false;
    bool clear = false;

    if (argc == 1 || (argc == 2 && shell_text_equals_ignore_case(argv[1], "status"))) {
        shell_transcript_appendf_ansi(SH_LBL "appmode" SH_RST "=" SH_VAL "%s" SH_RST "\n",
                                      s_appmode_active ? "on" : "off");
        batch_set_errorlevel(0);
        return;
    }

    if (shell_text_equals_ignore_case(argv[1], "on")) {
        if (batch_bg_is_background()) {
            shell_print_error("appmode: not available to background tasks");
            batch_set_errorlevel(1);
            return;
        }
        if (s_appmode_active) {
            shell_print_error("appmode: already active");
            batch_set_errorlevel(1);
            return;
        }
        for (int index = 2; index < argc; index++) {
            if (shell_text_equals_ignore_case(argv[index], "/full")) {
                full = true;
            } else if (shell_text_equals_ignore_case(argv[index], "/clear")) {
                clear = true;
            } else {
                shell_print_usage("Usage: appmode on [/full] [/clear] | appmode off | appmode status");
                batch_set_errorlevel(2);
                return;
            }
        }

        s_appmode_saved = shell_screen_save();
        shell_app_mode_enter(full);
        if (clear) {
            shell_transcript_reset();
        }
        s_appmode_active = true;
        if (s_active_batch_frame != NULL) {
            s_active_batch_frame->app_mode = true;
        }
        batch_set_errorlevel(0);
        return;
    }

    if (shell_text_equals_ignore_case(argv[1], "off")) {
        if (batch_bg_is_background()) {
            shell_print_error("appmode: not available to background tasks");
            batch_set_errorlevel(1);
            return;
        }
        shell_appmode_restore();
        batch_set_errorlevel(0);
        return;
    }

    shell_print_usage("Usage: appmode on [/full] [/clear] | appmode off | appmode status");
    batch_set_errorlevel(2);
}

/* ========================================================================
 * PIPE SUPPORT
 * ========================================================================
 * DOS-style pipeline: cmd1 | cmd2 | cmd3
 *
 * Like COMMAND.COM, each stage is spooled through a temporary file on the SD
 * card rather than a live stream — the shell runs one command at a time on a
 * single worker task, so there is no second process to stream into. Each
 * stage writes to its own spool file, and the next stage reads it through the
 * storage input-redirection slot, which is the same slot the `<` operator
 * uses. That makes `type f | find "x" | sort` behave correctly and keeps a
 * single code path in the text-processing commands.
 *
 * Every spool file is removed on every exit path, including a stage failure.
 */

/** Build the spool path for pipeline stage @p stage. Per-task names so two
 * workers piping at once never share a spool file. Spools live in the shared
 * SD temp directory (same boot cleanup as every other temp file) under a
 * deterministic per-owner stem; a missing temp directory falls back to the
 * card root so a pipe never fails on a temp-dir diagnostic. */
static void shell_pipe_spool_path(int stage, char *output, size_t output_size)
{
    char stem[32];
    int slot = batch_ctx_slot(batch_ctx_current());

    snprintf(stem, sizeof(stem), "_pipe%d_%d", slot, stage);
    if (storage_temp_path_stem(output, output_size, stem, "tmp") != ESP_OK) {
        snprintf(output, output_size, "%s/_pipe%d_%d.tmp", BSP_SD_MOUNT_POINT, slot, stage);
    }
}

void shell_execute_pipe(char *command)
{
    char *stages[SHELL_PIPE_STAGE_MAX];
    char spool[SHELL_PIPE_STAGE_MAX][64];
    /* A redirected stage can carry a full 4096-byte command plus " > " and
     * the spool path. The buffer is command-sized, and shell_execute_pipe
     * sits on the recursive batch path, so it is heap-allocated and freed at
     * the single exit (a 2x command-sized stack local here would overflow the
     * worker task when a pipe appears in a nested batch file). */
    char *redirected = NULL;
    int stage_count = 0;
    char *cursor;
    char *segment_start;
    int index;

    if (command == NULL) {
        return;
    }

    /* Split on '|' that is neither quoted nor caret-escaped, so a pipe
     * character inside "..." / '...' or written as ^| is treated as data.
     * The scanner lives in the shell core and is shared with redirection
     * parsing and command chaining. */
    segment_start = command;
    cursor = command;
    while (true) {
        char *pipe_pos = shell_find_unquoted_char(cursor, '|');

        if (pipe_pos == NULL) {
            break;
        }

        if (stage_count >= SHELL_PIPE_STAGE_MAX) {
            shell_transcript_appendf("pipe: at most %d stages are supported\n", SHELL_PIPE_STAGE_MAX);
            return;
        }

        *pipe_pos = '\0';
        stages[stage_count++] = shell_trim(segment_start);
        segment_start = pipe_pos + 1;
        cursor = segment_start;
    }

    if (stage_count == 0) {
        /* No unquoted separator after all: run the line as an ordinary
         * command so a quoted '|' cannot be lost. */
        batch_run_nested(command);
        return;
    }

    if (stage_count >= SHELL_PIPE_STAGE_MAX) {
        shell_transcript_appendf("pipe: at most %d stages are supported\n", SHELL_PIPE_STAGE_MAX);
        return;
    }
    stages[stage_count++] = shell_trim(segment_start);

    for (index = 0; index < stage_count; index++) {
        if (stages[index] == NULL || stages[index][0] == '\0') {
            shell_print_error("pipe: invalid pipe syntax, a stage is empty");
            return;
        }
    }

    redirected = malloc(SHELL_COMMAND_BYTES + 128);
    if (redirected == NULL) {
        shell_transcript_append_text("pipe: out of memory redirecting a stage\n");
        shell_record_errorf("pipe", ESP_ERR_NO_MEM, "Out of memory buffering a pipeline stage");
        return;
    }

    /* Every stage but the last spools its output for the next one. */
    for (index = 0; index < stage_count; index++) {
        bool is_last = (index + 1 == stage_count);

        spool[index][0] = '\0';

        if (index > 0) {
            /* Hand the previous stage's spool file to this stage. The
             * text-processing commands pick it up when no filename argument
             * was supplied. */
            storage_set_input_redirect(spool[index - 1]);
        }

        if (is_last) {
            batch_run_nested(stages[index]);
        } else {
            shell_pipe_spool_path(index, spool[index], sizeof(spool[index]));
            snprintf(redirected, SHELL_COMMAND_BYTES + 128, "%s > %s", stages[index], spool[index]);
            batch_run_nested(redirected);

            /* Give the FATFS write cache a moment to settle before the next
             * stage opens the file for reading. */
            vTaskDelay(pdMS_TO_TICKS(SHELL_PIPE_SETTLE_DELAY_MS));
        }

        /* The redirection slot belongs to one stage only. */
        storage_clear_input_redirect();

        if (s_stop_mode != BATCH_STOP_NONE || s_goto_pending) {
            break;
        }
    }

    /* Remove every spool file that was actually created. */
    for (index = 0; index < stage_count; index++) {
        if (spool[index][0] != '\0') {
            (void)unlink(spool[index]);
        }
    }

    free(redirected);
}

/* ========================================================================
 * BATCH ENGINE: FILE EXECUTION, LABELS, FOR LOOPS
 * ======================================================================== */

/**
 * Drain one `try`/`finally` scope at a frame unwind point.
 *
 * The scope stack lives in the existing trap state (see batch_trap.c), so it
 * follows the foreground/background slot automatically. Each call pops one
 * scope LIFO and, when it has a cleanup label, seeks the frame to it through
 * the same label table and frame seek `goto` uses - no second control-flow
 * path. A cleanup cannot swallow the code that caused the unwind: the first
 * call remembers that code and the final call restores it (unless the cleanup
 * explicitly set a non-zero one). Returns true when another pass is needed.
 */
static bool batch_try_unwind_next(shell_batch_frame_t *frame)
{
    batch_try_state_t *state = batch_try_state();
    char cleanup[P4_CONFIG_ENV_NAME_BYTES];
    long label_pos;

    if (state == NULL || state->depth <= 0) {
        if (state != NULL && state->unwinding) {
            batch_set_errorlevel((uint8_t)batch_try_final_errorlevel(
                state->unwind_errorlevel, batch_get_errorlevel()));
            state->unwinding = false;
        }
        return false;
    }
    if (!state->unwinding) {
        state->unwinding = true;
        state->unwind_errorlevel = batch_get_errorlevel();
    }
    (void)batch_try_pop(state, NULL, 0, cleanup, sizeof(cleanup));
    if (cleanup[0] == '\0') {
        return true;
    }
    /* The label table stores names without the leading colon, exactly like
     * the pending-goto slot; reuse that normalisation rather than a new one. */
    if (cleanup[0] == ':') {
        memmove(cleanup, cleanup + 1, strlen(cleanup));
    }
    label_pos = shell_find_label_pos(frame, cleanup);
    if (label_pos < 0) {
        shell_transcript_appendf("finally: label not found - %s\n", cleanup);
        return true;
    }
    shell_frame_seek(frame, label_pos);
    return true;
}

/**
 * Run one batch frame from @p path. When @p start_label is non-NULL the frame
 * begins at that `:routine` in the file (a shared-library call made by
 * `call <file.bat>::<routine>`), with an automatic environment scope so the
 * routine's temporary variables are isolated from the caller (variable
 * isolation beyond `setlocal`). The frame ends at `exit /b`, `goto :eof`, or
 * end of file and returns to the caller like any nested call.
 */
static esp_err_t shell_batch_run_internal(const char *path, const char *start_label,
                                          int argc, char **argv)
{
    /* The frame carries the argument copies and the label table, which
     * together are far larger than the command worker task's stack can hold
     * across nested calls. Allocating it on the heap keeps this recursive
     * function's stack frame small and bounded regardless of nesting depth. */
    shell_batch_frame_t *frame = NULL;
    FILE *file = NULL;
    char *line = NULL;
    shell_sd_session_t session;
    esp_err_t error;
    int setlocal_depth_on_entry;
    int depth;
    int index;
    /* The shell publishes the running app's drive for the app's lifetime, so
     * one helper path (`%APPDRIVE%`) serves SD and USB installs. Saved here and
     * restored when the frame returns. */
    char prev_drive[8] = { 0 };
    char prev_root[128] = { 0 };
    char prev_name[64] = { 0 };
    char prev_cols[8] = { 0 };
    char prev_rows[8] = { 0 };
    bool app_env_saved = false;

    depth = (s_active_batch_frame != NULL) ? s_active_batch_frame->depth + 1 : 1;
    if (depth > SHELL_BATCH_DEPTH_MAX) {
        shell_transcript_append_text("call: maximum batch nesting depth reached\n");
        return ESP_ERR_INVALID_STATE;
    }
    /* One batch seam for the trace model: every script/frame enters here. */
    shell_record_tracef("batch", "run %s depth %d",
                        path != NULL ? path : "-", depth);

    /* Both the frame and the read buffer are heap-allocated. This function
     * recurses once per nesting level and each level also re-enters the
     * command pipeline, so keeping its stack frame small is what makes
     * SHELL_BATCH_DEPTH_MAX levels fit in the worker task's stack. */
    frame = calloc(1, sizeof(*frame));
    line = malloc(SHELL_BATCH_LINE_BYTES);
    if (frame == NULL || line == NULL) {
        free(frame);
        free(line);
        shell_transcript_append_text("call: out of memory starting the batch frame\n");
        shell_record_errorf("call", ESP_ERR_NO_MEM, "Out of memory allocating a batch frame");
        return ESP_ERR_NO_MEM;
    }

    /* A nested frame (a called script or a `file::routine` library call)
     * inherits the caller's echo state. A library routine starts at its
     * label, so its own `@echo off` is skipped; without this every helper
     * line was echoed into the transcript, turning each app page change into
     * a transcript flood (and a full-screen repaint). */
    frame->echo_enabled = (s_active_batch_frame != NULL)
                              ? s_active_batch_frame->echo_enabled
                              : s_default_echo;
    /* Classic DOS: %0 is the script name (path as invoked), and the caller's
     * arguments begin at %1. Store the path in args[0] and shift the passed
     * arguments up by one slot so argv[0] -> args[1], etc. */
    frame->argc = MIN(argc + 1, SHELL_BATCH_ARGS_MAX);
    snprintf(frame->args[0], sizeof(frame->args[0]), "%s", path);
    for (index = 0; index < argc && index + 1 < SHELL_BATCH_ARGS_MAX; index++) {
        snprintf(frame->args[index + 1], sizeof(frame->args[index + 1]), "%s", argv[index]);
    }
    frame->depth = depth;
    frame->parent = s_active_batch_frame;
    frame->label_count = 0;
    frame->batch_file = NULL;
    frame->ram = NULL;
    frame->ram_len = 0;
    frame->ram_pos = 0;
    frame->setlocal_depth = 0;
    frame->frame_slots_on_entry = 0u;

    error = shell_sd_begin(&session);
    if (error != ESP_OK) {
        shell_print_error("call: SD card not present - insert and retry");
        free(frame);
        free(line);
        return error;
    }

    file = batch_file_open(path, "rb");
    if (file == NULL) {
        shell_sd_end(&session, "call");
        free(frame);
        free(line);
        return ESP_ERR_NOT_FOUND;
    }

    frame->batch_file = file;

    /* Publish the app's location (APPDRIVE/APPROOT/APPNAME) for a top-level
     * script. A library call (`call lib.bat::routine`) keeps the app's values:
     * the routine belongs to the app that is running. */
    if (start_label == NULL) {
        char shell_path[128] = { 0 };
        char drive[8] = "sd:";
        char root[128] = { 0 };
        char name[64] = { 0 };
        const char *old;

        storage_shell_path(path, shell_path, sizeof(shell_path));
        snprintf(root, sizeof(root), "%s", shell_path);
        {
            char *slash = strrchr(root, '/');

            if (slash != NULL) {
                snprintf(name, sizeof(name), "%.63s", slash + 1);
                *slash = '\0';
            } else {
                snprintf(name, sizeof(name), "%.63s", root);
                root[0] = '\0';
            }
        }
        {
            char *dot = strrchr(name, '.');

            if (dot != NULL) *dot = '\0';
        }
        if (strncmp(shell_path, "usb:", 4) == 0) {
            snprintf(drive, sizeof(drive), "usb:");
        }
        old = shell_env_get("APPDRIVE");
        snprintf(prev_drive, sizeof(prev_drive), "%s", old ? old : "");
        old = shell_env_get("APPROOT");
        snprintf(prev_root, sizeof(prev_root), "%s", old ? old : "");
        old = shell_env_get("APPNAME");
        snprintf(prev_name, sizeof(prev_name), "%s", old ? old : "");
        old = shell_env_get("TUICOLS");
        snprintf(prev_cols, sizeof(prev_cols), "%s", old ? old : "");
        old = shell_env_get("TUIROWS");
        snprintf(prev_rows, sizeof(prev_rows), "%s", old ? old : "");
        app_env_saved = true;
        (void)shell_env_set("APPDRIVE", drive);
        (void)shell_env_set("APPROOT", root);
        (void)shell_env_set("APPNAME", name);
        /* Publish the logical grid the app surface lays out against, in the
         * same %APPDRIVE%-style envelope: 80x25 on the landscape reference
         * board, the extra rows of a portrait panel (80x97 on 720x1280).
         * Resolved by tui_app_grid(), so the reference app scripts size their
         * frame to the live grid instead of a hard-coded 80x25.
         *
         * Apps keep the documented 25-row DOS frame whenever the grid is
         * landscape-shaped: an app launched from a full-screen parent (a
         * sub-app of COMPANION) sees 30 rows there, and growing its authored
         * 25-row screens would move every classic landscape layout. A tall
         * (portrait) grid keeps all of its rows. */
        /* Whatever the previous app left on the TUI page is stale: this app
         * owns the screen now (and the panel may have been rotated since).
         *
         * Tear the old surface down first. A rotated panel left the previous
         * surface's metrics bound, and the first app launched against them
         * drew its panes at the old pitch/origin (the split frame); the next
         * app, starting from a fresh surface, was correct. Doing the teardown
         * here gives every app the fresh-surface path. */
        if (tui_is_active()) {
            tui_deinit();
        }
        tui_new_app_session();
        {
            int cols = 0;
            int rows = 0;
            int cell_w = 0;
            int cell_h = 0;
            char cols_text[8];
            char rows_text[8];

            tui_app_grid(&cols, &rows, &cell_w, &cell_h);
            /* Landscape-shaped means physically wider than tall, not just
             * cols >= rows: the 600x1024 JC1060 portrait resolves to 48x38
             * with 12x24 cells (576x912 px, portrait), so its apps must keep
             * all 38 rows; capping it to 25 left SNAKE and every TUIROWS app
             * in a thin strip at the top of the screen. */
            {
                bool landscape = (cell_w > 0 && cell_h > 0)
                                     ? (cols * cell_w) > (rows * cell_h)
                                     : (cols > rows * 2);

                if (landscape && rows > P4_CONFIG_TUI_ROWS) {
                    rows = P4_CONFIG_TUI_ROWS;
                }
            }
            snprintf(cols_text, sizeof(cols_text), "%d", cols);
            snprintf(rows_text, sizeof(rows_text), "%d", rows);
            (void)shell_env_set("TUICOLS", cols_text);
            (void)shell_env_set("TUIROWS", rows_text);
        }
    }

    /* Load the whole file into RAM when it fits, so the line loop and every
     * `goto`/`call` seek run from memory rather than the SD card. Behavior is
     * identical (the reader mirrors fgets); larger files stream as before. */
    shell_frame_load(frame, file);
    if (frame->ram != NULL) {
        fclose(file);
        file = NULL;
        frame->batch_file = NULL;
    }

    /* args[0] already holds the script path; the caller's arguments were
     * copied into args[1..] above, so no further copying is needed here. */

    /* Scan for labels first */
    shell_scan_batch_labels(frame, file);

    /* Remember the caller's setlocal depth so any scope this file opens and
     * forgets to close is unwound when the frame returns. */
    setlocal_depth_on_entry = s_setlocal_depth;
    frame->frame_slots_on_entry = shell_env_frame_local_used_mask();

    /* A library call (`call file.bat::routine`) starts at a labelled routine
     * in an external file. Seek to the label so the frame loop begins there;
     * the routine ends at `exit /b` / `goto :eof` / EOF and returns to the
     * caller like any nested call. The pushed environment scope isolates the
     * routine's temporary variables from the caller ("beyond setlocal": the
     * caller does not have to write setlocal/endlocal); the frame-return
     * unwinding below restores the caller's environment. */
    if (start_label != NULL && start_label[0] != '\0') {
        long label_pos = shell_find_label_pos(frame, start_label);

        if (label_pos < 0) {
            shell_transcript_appendf("call: library routine not found: %s\n", start_label);
            if (file != NULL) fclose(file);
            if (frame->ram != NULL) free(frame->ram);
            shell_sd_end(&session, "call");
            free(frame);
            free(line);
            return ESP_ERR_NOT_FOUND;
        }
        shell_frame_seek(frame, label_pos);
        (void)shell_setlocal_push();
    }

    s_active_batch_frame = frame;
    shell_set_batch_active(true);

    while (true) {
        char *trimmed;
        bool suppress_echo = false;
        size_t line_len;
        int continuations = 0;

        /* Cooperative stop for `taskkill`: a background batch unwinds at
         * the next line boundary (frames unwind normally below). */
        if (batch_bg_kill_requested()) {
            s_stop_mode = BATCH_STOP_ALL;
            break;
        }
        /* Auto-kill deadline (`start /t:secs`): enforced at the same poll
         * point, unwinding exactly like a kill. */
        batch_bg_poll_timeout();

        /* Foreground break (Ctrl+C / Stop button): the same unwind, with a
         * `^C` echo. Consume-on-fire so one press prints exactly once. */
        if (shell_abort_requested()) {
            shell_mark_foreground_break();
            shell_clear_abort();
            shell_transcript_append_text("^C\n");
            /* `trap /on int` turns a break into a jump to the handler via the
             * one pending-goto slot instead of unwinding the frame. */
            if (batch_trap_fire_event(BATCH_TRAP_INT)) {
                long handler_pos = shell_find_label_pos(frame, s_goto_label);

                if (handler_pos >= 0) {
                    shell_frame_seek(frame, handler_pos);
                    s_goto_pending = false;
                    s_goto_label[0] = '\0';
                    continue;
                }
            }
            s_stop_mode = BATCH_STOP_ALL;
            break;
        }

        if (shell_frame_fgets(frame, line, SHELL_BATCH_LINE_BYTES) == NULL) {
            /* End of file. Inside a called `:label` block this returns to the
             * caller; otherwise the batch frame ends here. */
            if (shell_in_label_call(frame)) {
                shell_frame_seek(frame, shell_label_call_leave(frame));
                continue;
            }
            /* `finally` cleanup runs on end-of-frame unwind; each pass pops
             * one scope and seeks to its label, then EOF is hit again. */
            if (batch_try_unwind_next(frame)) {
                continue;
            }
            break;
        }

        trimmed = shell_trim(line);

        line_len = strlen(trimmed);
        while (line_len > 0 && (trimmed[line_len - 1] == '\n' || trimmed[line_len - 1] == '\r')) {
            trimmed[--line_len] = '\0';
        }

        /* Line continuation: a trailing caret joins the next physical line.
         * The caret is consumed and the lines are concatenated, so a long
         * command can be split for readability the way DOS allows.
         *
         * A doubled `^^` at the end is an escaped literal caret, not a
         * continuation, so it is left alone. The chain is bounded by
         * P4_CONFIG_LINE_CONTINUATION_MAX so a malformed file cannot loop. */
        while (line_len > 0 && trimmed[line_len - 1] == P4_CONFIG_ESCAPE_CHAR &&
               continuations < P4_CONFIG_LINE_CONTINUATION_MAX) {
            char *next_start;
            size_t next_len;
            size_t available;

            /* Count the run of trailing carets. An even count means they are
             * escaped pairs and this line does not continue. */
            {
                size_t carets = 0;
                size_t scan = line_len;

                while (scan > 0 && trimmed[scan - 1] == P4_CONFIG_ESCAPE_CHAR) {
                    carets++;
                    scan--;
                }
                if ((carets % 2) == 0) {
                    break;
                }
            }

            /* Drop the continuation caret. */
            trimmed[--line_len] = '\0';

            /* Append the next physical line into the space left in the
             * buffer, which is bounded by SHELL_BATCH_LINE_BYTES. */
            next_start = trimmed + line_len;
            available = SHELL_BATCH_LINE_BYTES - (size_t)(next_start - line) - 1;
            if (available == 0) {
                shell_transcript_append_text("call: continued line is too long\n");
                shell_record_warningf("call", "Continued batch line exceeded %d bytes",
                                      SHELL_BATCH_LINE_BYTES);
                break;
            }

            if (shell_frame_fgets(frame, next_start, (int)available + 1) == NULL) {
                /* A trailing caret on the final line has nothing to join. */
                break;
            }

            next_len = strlen(next_start);
            while (next_len > 0 &&
                   (next_start[next_len - 1] == '\n' || next_start[next_len - 1] == '\r')) {
                next_start[--next_len] = '\0';
            }

            line_len += next_len;
            continuations++;
        }

        if (continuations >= P4_CONFIG_LINE_CONTINUATION_MAX) {
            shell_transcript_appendf("call: stopped after %d line continuations\n",
                                     P4_CONFIG_LINE_CONTINUATION_MAX);
            shell_record_warningf("call", "Line continuation limit reached");
        }

        if (trimmed[0] == '@') {
            suppress_echo = true;
            trimmed = shell_trim(trimmed + 1);
        }

        if (trimmed[0] == '\0') {
            continue;
        }

        /* Check for label - skip execution */
        if (shell_is_label(trimmed)) {
            continue;
        }

        /* Check for for loop */
        if (strncasecmp(trimmed, "for ", 4) == 0) {
            shell_execute_for_loop(frame, trimmed);
            if (s_stop_mode != BATCH_STOP_NONE || s_goto_pending) break;
            continue;
        }

        if (!suppress_echo && frame->echo_enabled) {
            shell_transcript_appendf_ansi(SH_PROMPT "%s" SH_RST SH_DESC "%s" SH_RST "\n", SHELL_PROMPT, trimmed);
        }

        batch_run_nested(trimmed);

        /* `exit /b N` with a nonzero code can be caught by `trap /on exit`.
         * Firing consumes the stop request, so control reaches the handler
         * through the same pending-goto slot as every other trap. */
        if (s_stop_mode == BATCH_STOP_FRAME && batch_get_errorlevel() != 0 &&
            batch_trap_fire_event(BATCH_TRAP_EXIT)) {
            s_stop_mode = BATCH_STOP_NONE;
        }

        /* `exit` or `exit /b` asked this file to stop. A frame-stop inside a
         * called `:label` block returns to the caller instead. */
        if (s_stop_mode == BATCH_STOP_FRAME && shell_in_label_call(frame)) {
            s_stop_mode = BATCH_STOP_NONE;
            s_goto_pending = false;
            s_goto_eof = false;
            shell_frame_seek(frame, shell_label_call_leave(frame));
            continue;
        }
        if (s_stop_mode != BATCH_STOP_NONE) {
            /* `exit /b` also unwinds the frame: drain any `finally` scopes
             * before the frame returns, preserving the exit ERRORLEVEL. */
            if (batch_try_unwind_next(frame)) {
                s_stop_mode = BATCH_STOP_NONE;
                continue;
            }
            break;
        }

        /* Structured error handling: a failing line with an installed trap
         * jumps to its handler through the existing pending-goto slot. This
         * is the one place the trap engine hook is consumed; no second
         * dispatcher and no separate control-flow path. */
        (void)batch_trap_maybe_fire();

        /* `goto :eof` jumps to the end of the current batch frame. Inside a
         * called `:label` block it returns to the caller instead. */
        if (s_goto_eof) {
            s_goto_eof = false;
            s_goto_pending = false;
            if (shell_in_label_call(frame)) {
                shell_frame_seek(frame, shell_label_call_leave(frame));
                continue;
            }
            if (batch_try_unwind_next(frame)) {
                continue;
            }
            break;
        }

        /* Check for goto or call :label that may have changed execution flow */
        if (s_goto_pending) {
            long label_pos = shell_find_label_pos(frame, s_goto_label);
            if (label_pos >= 0) {
                shell_frame_seek(frame, label_pos);
                s_goto_pending = false;
                s_goto_label[0] = '\0';
                /* Continue from the label position - the label line will be skipped */
                continue;
            } else {
                /* cmd.exe parity: a `goto` to a missing label prints this and
                 * aborts the current batch file. The `call`-family verbs
                 * already validate the target before arming, so only a `goto`
                 * (or `on … goto`) can reach here. */
                shell_transcript_appendf("The system cannot find the batch label specified - %s\n",
                                         s_goto_label);
                batch_set_errorlevel(1);
                s_goto_pending = false;
                s_goto_label[0] = '\0';
                break;
            }
        }
    }

    s_active_batch_frame = frame->parent;
    shell_set_batch_active(frame->parent != NULL);

    /* Discard any setlocal scope this file left open, restoring the caller's
     * environment and releasing the snapshots. */
    shell_setlocal_unwind_to(setlocal_depth_on_entry);
    /* Frame-local names are scoped to this batch file, not to the worker for
     * ever. Release everything this file created so a long sweep of apps
     * cannot exhaust the fixed 32-slot class pool. Variables set by `call
     * :label` / `func` stay visible until the file returns. */
    shell_env_release_new_frame_locals(frame->frame_slots_on_entry);

    /* A pending `goto` / `goto :eof` belongs to this frame only: labels are
     * resolved against this file's label table. Once the frame returns the
     * flags are stale and must not leak into the caller, which would
     * otherwise break out of its own line loop. `exit` already clears them;
     * this also covers a goto issued from inside a `for` or `if` body that
     * ended the loop early. */
    s_goto_pending = false;
    s_goto_eof = false;
    s_goto_label[0] = '\0';

    /* `exit /b` stops only this file; the caller keeps running. A bare
     * `exit` keeps unwinding until no batch frame is left. */
    if (s_stop_mode == BATCH_STOP_FRAME) {
        s_stop_mode = BATCH_STOP_NONE;
    } else if (s_stop_mode == BATCH_STOP_ALL && frame->parent == NULL) {
        s_stop_mode = BATCH_STOP_NONE;
    }

    /* Cleanup on exit: if this frame entered app mode (`appmode on`) and did
     * not already restore it, restore the saved screen and leave full-screen,
     * so a batch app that ends via `exit /b` / `goto :eof` / EOF never leaves
     * the shell in app mode. */
    if (frame->app_mode) {
        shell_appmode_restore();
        frame->app_mode = false;
    }

    /* Any `call :label` scope left open (a subroutine that never returned)
     * owns a heap copy of the caller's arguments; release it with the frame. */
    while (shell_in_label_call(frame)) {
        (void)shell_label_call_leave(frame);
    }

    if (file != NULL) fclose(file);
    if (frame->ram != NULL) free(frame->ram);
    shell_sd_end(&session, "call");
    if (app_env_saved) {
        (void)shell_env_set("APPDRIVE", prev_drive);
        (void)shell_env_set("APPROOT", prev_root);
        (void)shell_env_set("APPNAME", prev_name);
        (void)shell_env_set("TUICOLS", prev_cols);
        (void)shell_env_set("TUIROWS", prev_rows);
    }
    free(frame);
    free(line);
    return ESP_OK;
}

/* Public entry point: run a batch file from its first line. */
esp_err_t shell_execute_batch_file(const char *path, int argc, char **argv)
{
    return shell_batch_run_internal(path, NULL, argc, argv);
}

/* Helper: check if a line is a label (starts with :) */
static bool shell_is_label(const char *line)
{
    if (line == NULL) return false;
    while (*line && isspace((unsigned char)*line)) line++;
    return *line == ':';
}

/* Helper: extract label name from a label line */
static void shell_extract_label_name(const char *line, char *name, size_t name_size)
{
    if (line == NULL || name == NULL || name_size == 0) return;
    while (*line && isspace((unsigned char)*line)) line++;
    if (*line == ':') line++;
    size_t i = 0;
    while (*line && !isspace((unsigned char)*line) && i + 1 < name_size) {
        name[i++] = *line++;
    }
    name[i] = '\0';
}

/* ---- Test-only wrappers for the pure control-flow helpers ----
 * These expose the exact parser the executor uses so the unit suite can cover
 * it without duplicating logic. */
bool batch_label_is_line(const char *line)
{
    return shell_is_label(line);
}

void batch_label_extract(const char *line, char *name, size_t name_size)
{
    shell_extract_label_name(line, name, name_size);
}

bool batch_on_parse(int argc, char **argv, char *expr, size_t expr_size,
                    bool *is_gosub_out, char *targets, size_t targets_size)
{
    return shell_on_parse(argc, argv, expr, expr_size, is_gosub_out, targets, targets_size);
}

const char *batch_on_select(char *targets, int index)
{
    return shell_on_select(targets, index);
}

/* Helper: find a label in the current batch frame */
static long shell_find_label_pos(shell_batch_frame_t *frame, const char *label_name)
{
    if (frame == NULL || label_name == NULL) return -1;
    for (int i = 0; i < frame->label_count; i++) {
        if (strcasecmp(frame->labels[i].name, label_name) == 0) {
            return frame->labels[i].file_pos;
        }
    }
    return -1;
}

/* ---- Frame input: RAM image with a streaming fallback ----
 * A batch file at or below P4_CONFIG_BATCH_FILE_MAX_BYTES is read once into a
 * PSRAM buffer (shell_frame_load), so the line loop and every `goto`/`call`
 * seek run from memory instead of hitting the SD card mid-loop. The reader
 * mirrors fgets() byte-for-byte (stop after size-1 bytes, a newline, or EOF)
 * and tell/seek are byte offsets, so behavior matches the streaming path. */
static char *shell_frame_fgets(shell_batch_frame_t *frame, char *buf, int size)
{
    size_t i = 0;

    if (frame == NULL || buf == NULL || size <= 0) return NULL;
    if (frame->ram != NULL) {
        while (i < (size_t)(size - 1) && frame->ram_pos < frame->ram_len) {
            char c = frame->ram[frame->ram_pos++];
            buf[i++] = c;
            if (c == '\n') break;
        }
        buf[i] = '\0';
        return (i > 0) ? buf : NULL;
    }
    return (frame->batch_file != NULL) ? fgets(buf, size, frame->batch_file) : NULL;
}

static long shell_frame_tell(shell_batch_frame_t *frame)
{
    if (frame == NULL) return 0;
    if (frame->ram != NULL) return (long)frame->ram_pos;
    return frame->batch_file != NULL ? ftell(frame->batch_file) : 0;
}

static void shell_frame_seek(shell_batch_frame_t *frame, long pos)
{
    if (frame == NULL) return;
    if (frame->ram != NULL) {
        if (pos < 0) pos = 0;
        if ((size_t)pos > frame->ram_len) pos = (long)frame->ram_len;
        frame->ram_pos = (size_t)pos;
        return;
    }
    if (frame->batch_file != NULL) {
        fseek(frame->batch_file, pos, SEEK_SET);
    }
}

/** Read the whole file into frame->ram when it fits the cap; otherwise leave
 *  frame->ram NULL so the caller streams from the FILE. */
static void shell_frame_load(shell_batch_frame_t *frame, FILE *file)
{
    long size;

    if (frame == NULL) return;
    frame->ram = NULL;
    frame->ram_len = 0;
    frame->ram_pos = 0;
    if (file == NULL) return;
    if (fseek(file, 0, SEEK_END) != 0) return;
    size = ftell(file);
    if (size <= 0 || (unsigned long)size > (unsigned long)P4_CONFIG_BATCH_FILE_MAX_BYTES) {
        fseek(file, 0, SEEK_SET);
        return;
    }
    frame->ram = p4heap_alloc_psram((size_t)size + 1);
    if (frame->ram == NULL) {
        fseek(file, 0, SEEK_SET);
        return;
    }
    fseek(file, 0, SEEK_SET);
    if (fread(frame->ram, 1, (size_t)size, file) != (size_t)size) {
        free(frame->ram);
        frame->ram = NULL;
        fseek(file, 0, SEEK_SET);
        return;
    }
    frame->ram[size] = '\0';
    frame->ram_len = (size_t)size;
    frame->ram_pos = 0;
}

/* Helper: scan batch file for labels and build label table */
static void shell_scan_batch_labels(shell_batch_frame_t *frame, FILE *file)
{
    if (frame == NULL) return;
    long current_pos = shell_frame_tell(frame);
    long line_pos = 0;
    bool previous_continues = false;
    /* Set on the first label past the table so the overflow warns exactly
     * once per file instead of once per extra label. */
    bool warned = false;

    /* The read buffer is line-sized, so it lives on the heap: this function
     * runs from shell_execute_batch_file(), which is on the recursive batch
     * path, and a line-sized stack buffer there would stack up across nesting
     * levels. */
    char *line = malloc(SHELL_BATCH_LINE_BYTES);
    if (line == NULL) {
        return;
    }

    shell_frame_seek(frame, 0);
    frame->label_count = 0;

    /* Tracks whether the previous physical line ended with an unescaped
     * continuation caret. A line that is the tail of a continuation is part
     * of the command above it, so a ':' at its start is data, not a label. */
    while (shell_frame_fgets(frame, line, SHELL_BATCH_LINE_BYTES) != NULL) {
        line_pos = shell_frame_tell(frame);
        {
            /* Raw byte count read by fgets (including the trailing newline),
             * captured before shell_trim() shortens the buffer so the label
             * file position points at the line START, not a byte into it. */
            size_t raw_len = strlen(line);
            char *trimmed = shell_trim(line);
            bool this_continues;
            size_t length;

            /* Determine whether THIS line continues, using the same odd-caret
             * rule the executor applies, so both agree on line boundaries. */
            length = strlen(trimmed);
            while (length > 0 && (trimmed[length - 1] == '\n' || trimmed[length - 1] == '\r')) {
                trimmed[--length] = '\0';
            }

            {
                size_t carets = 0;
                size_t scan = length;

                while (scan > 0 && trimmed[scan - 1] == P4_CONFIG_ESCAPE_CHAR) {
                    carets++;
                    scan--;
                }
                this_continues = ((carets % 2) == 1);
            }

            if (!previous_continues && shell_is_label(trimmed)) {
                if (frame->label_count < SHELL_BATCH_LABEL_MAX) {
                    shell_extract_label_name(trimmed, frame->labels[frame->label_count].name,
                                             sizeof(frame->labels[frame->label_count].name));
                    frame->labels[frame->label_count].file_pos = line_pos - (long)raw_len;
                    frame->label_count++;
                } else if (!warned) {
                    /* The table is full: extra goto targets would vanish
                     * silently (a 33-label game loses its quit path with no
                     * hint), so warn loudly, once per file. */
                    warned = true;
                    shell_print_warning("batch: too many labels (max %d); extra labels ignored",
                                        SHELL_BATCH_LABEL_MAX);
                    shell_record_warningf("batch", "Label table full (%d); extra labels ignored",
                                          SHELL_BATCH_LABEL_MAX);
                }
            }

            previous_continues = this_continues;
        }
    }

    shell_frame_seek(frame, current_pos);
    free(line);
}

/* ========================================================================
 * FOR LOOP EXECUTION
 * ======================================================================== */

/**
 * Internal token-split cap for `for /f` source lines. The `tokens=` spec is
 * bounded separately by P4_CONFIG_FORF_TOKEN_MAX; this only bounds how many
 * leading tokens are recorded, so a `*` capture (which slices the original
 * line from an offset) is still correct for longer lines.
 */
#define SHELL_FORF_SPLIT_MAX 32

/** One `for` variable binding substituted into a loop body. */
typedef struct {
    char var;             /**< Loop-variable letter (a..z). */
    const char *text;     /**< Replacement text (may be "", never NULL). */
    size_t len;           /**< Bytes of @p text to copy. */
} shell_for_binding_t;

/**
 * Substitute every `%%var` / `%var` occurrence in the body with its binding
 * and run the result through the command pipeline. Runs from the recursive
 * batch path, so the expanded body is heap-allocated.
 */
static void shell_for_substitute_and_run_bindings(const char *do_command,
                                                  const shell_for_binding_t *bindings,
                                                  int binding_count)
{
    const size_t cmd_size = SHELL_BATCH_LINE_BYTES * 2;
    char *expanded_cmd = malloc(cmd_size);
    const char *src;
    char *dst;
    size_t remaining;

    /* Foreground break: skip this body and unwind. Every `for` form funnels
     * through here, so one check covers classic, wildcard, and /f loops;
     * the per-iteration callers break on the stop mode they already test. */
    if (shell_abort_requested()) {
        shell_mark_foreground_break();
        shell_clear_abort();
        shell_transcript_append_text("^C\n");
        s_stop_mode = BATCH_STOP_ALL;
        return;
    }

    if (expanded_cmd == NULL) {
        shell_transcript_append_text("for: out of memory expanding the loop body\n");
        return;
    }

    src = do_command;
    dst = expanded_cmd;
    remaining = cmd_size - 1;

    while (*src != '\0' && remaining > 0) {
        bool replaced = false;

        for (int b = 0; b < binding_count; b++) {
            char var = bindings[b].var;

            /* Batch files write `%%var` (the doubled percent is the batch-file
             * escape for a literal `%`); the prompt writes `%var`. */
            if (*src == '%' && *(src + 1) == '%' && *(src + 2) == var) {
                for (size_t i = 0; i < bindings[b].len && remaining > 0; i++) {
                    *dst++ = bindings[b].text[i];
                    remaining--;
                }
                src += 3;
                replaced = true;
                break;
            }
            if (*src == '%' && *(src + 1) == var) {
                for (size_t i = 0; i < bindings[b].len && remaining > 0; i++) {
                    *dst++ = bindings[b].text[i];
                    remaining--;
                }
                src += 2;
                replaced = true;
                break;
            }
        }

        if (!replaced) {
            *dst++ = *src++;
            remaining--;
        }
    }
    *dst = '\0';

    /* Mark the loop-body context so `call :label`/`gosub :label` inside run
     * the labelled block inline (a goto from a loop body cannot be processed
     * until the loop returns). */
    s_loop_body_depth++;
    s_break_requested = false;
    s_continue_requested = false;
    batch_run_nested(expanded_cmd);
    s_loop_body_depth--;
    free(expanded_cmd);
}

/** Check for break/continue in for loop iteration. Returns true to break. */
static bool for_check_break(void)
{
    if (s_break_requested) {
        s_break_requested = false;
        return true;
    }
    if (s_goto_pending) {
        return true;
    }
    if (s_stop_mode != BATCH_STOP_NONE) {
        return true;
    }
    return false;
}

/** Check for continue in for loop iteration. Returns true to break inner
 *  loop and continue the outer for loop. */
static bool for_check_continue(void)
{
    if (s_continue_requested) {
        s_continue_requested = false;
        return true;
    }
    return false;
}

/** Single-binding wrapper used by the classic token / wildcard `for`. */
static void shell_for_substitute_and_run(const char *do_command, char var_name, const char *value)
{
    shell_for_binding_t binding;

    binding.var = var_name;
    binding.text = value != NULL ? value : "";
    binding.len = value != NULL ? strlen(value) : 0;
    shell_for_substitute_and_run_bindings(do_command, &binding, 1);
}

/* `for /A` prefix collector: copy every variable name shaped `PREFIX[...]`
 * (case-insensitive prefix, non-empty index) into @p names. Slot (creation)
 * order, which is the only stable order the table has. Pure over the shared
 * table (copy-out discipline: names are copied, values are re-read live per
 * iteration so a body that stores stays coherent). */
int shell_fora_collect(const char *prefix, char names[][SHELL_ENV_NAME_BYTES], int max)
{
    size_t prefix_len;
    size_t index = 0;
    int count = 0;

    if (prefix == NULL || prefix[0] == '\0' || names == NULL || max <= 0) {
        return 0;
    }
    prefix_len = strlen(prefix);
    batch_shared_take();
    /* Array elements now live in their own class slab. */
    {
        size_t start = s_class_start[SHELL_CLASS_ARRAY];
        size_t end = start + s_class_budget[SHELL_CLASS_ARRAY];
        if (start >= SHELL_POOL_TOTAL) {
            start = 0;
            end = 0;
        } else if (end > SHELL_POOL_TOTAL) {
            end = SHELL_POOL_TOTAL;
        }
        for (index = start; index < end && count < max; index++) {
            const char *name;
            size_t name_len;
            const char *open;
            const char *close;

            if (!s_shell_env_vars[index].used) {
                continue;
            }
            name = s_shell_env_vars[index].name;
            name_len = strlen(name);
            if (name_len <= prefix_len + 2) {
                continue;
            }
            if (strncasecmp(name, prefix, prefix_len) != 0) {
                continue;
            }
            open = name + prefix_len;
            if (*open != '[') {
                continue;
            }
            close = name + name_len - 1;
            if (*close != ']' || close == open + 1) {
                continue;
            }
            snprintf(names[count], SHELL_ENV_NAME_BYTES, "%s", name);
            count++;
        }
    }
    /* A background job's private array variables live in its overlay:
     * collect matching overlay names not already seen (shadow-cleared
     * entries, like empty globals, still count as names — values re-read
     * live per iteration through shell_env_get). */
    {
        shell_env_var_t *overlay = batch_bg_overlay(false);

        if (overlay != NULL) {
            for (index = 0; index < P4_CONFIG_BG_ENV_SLOTS && count < max; index++) {
                const char *name;
                size_t name_len;
                const char *open;
                const char *close;
                int seen;

                if (!overlay[index].used) {
                    continue;
                }
                name = overlay[index].name;
                name_len = strlen(name);
                if (name_len <= prefix_len + 2) {
                    continue;
                }
                if (strncasecmp(name, prefix, prefix_len) != 0) {
                    continue;
                }
                open = name + prefix_len;
                if (*open != '[') {
                    continue;
                }
                close = name + name_len - 1;
                if (*close != ']' || close == open + 1) {
                    continue;
                }
                seen = 0;
                for (int k = 0; k < count; k++) {
                    if (strcasecmp(names[k], name) == 0) {
                        seen = 1;
                        break;
                    }
                }
                if (seen) {
                    continue;
                }
                snprintf(names[count], SHELL_ENV_NAME_BYTES, "%s", name);
                count++;
            }
        }
    }
    batch_shared_give();
    return count;
}

/* `switch` case matcher (pure, unit-tested): first case-insensitive match
 * wins. Each case is `match:label`, split on the LAST colon so a match
 * containing `:` (such as a path) survives. Entries without a colon never
 * match. Returns the label (possibly empty), or NULL when nothing matches. */
const char *shell_switch_select(const char *value, char **cases, int count)
{
    int i;

    if (value == NULL || cases == NULL || count <= 0) {
        return NULL;
    }
    for (i = 0; i < count; i++) {
        const char *arg = cases[i];
        const char *split;
        size_t match_len;

        if (arg == NULL) {
            continue;
        }
        split = strrchr(arg, ':');
        if (split == NULL || split == arg) {
            continue;
        }
        match_len = (size_t)(split - arg);
        if (strlen(value) == match_len && strncasecmp(value, arg, match_len) == 0) {
            return split + 1;
        }
    }
    return NULL;
}

/* `for /L` (start,step,end) set parser: three comma-separated integers with
 * optional whitespace, nothing else. Pure so the unit tests drive it
 * directly; the loop body below reuses the classic substitution runner. */
bool shell_forl_parse(const char *set, int32_t *start_out, int32_t *step_out,
                      int32_t *end_out)
{
    long values[3];
    const char *cursor;
    int index;

    if (set == NULL || start_out == NULL || step_out == NULL || end_out == NULL) {
        return false;
    }
    cursor = set;
    for (index = 0; index < 3; index++) {
        char *num_end = NULL;
        long value;

        while (*cursor == ' ' || *cursor == '\t') {
            cursor++;
        }
        if (*cursor == '\0') {
            return false;
        }
        value = strtol(cursor, &num_end, 10);
        if (num_end == cursor) {
            return false;
        }
        if (value < INT32_MIN || value > INT32_MAX) {
            return false;
        }
        values[index] = value;
        cursor = num_end;
        while (*cursor == ' ' || *cursor == '\t') {
            cursor++;
        }
        if (index < 2) {
            if (*cursor != ',') {
                return false;
            }
            cursor++;
        }
    }
    if (*cursor != '\0') {
        return false;
    }
    if (values[1] == 0) {
        return false;
    }
    *start_out = (int32_t)values[0];
    *step_out = (int32_t)values[1];
    *end_out = (int32_t)values[2];
    return true;
}

/* ========================================================================
 * `for /f` — FILE-LINE LOOPS
 * ======================================================================== */

/**
 * Process one `for /f` source line: apply eol/skip filters, split on delims,
 * bind the requested token indices to consecutive loop-variable letters (with
 * `*` capturing the rest of the line), and run the substituted body.
 */
static void shell_forf_process_line(char *line, const char *do_command, char var_name,
                                    const shell_forf_options_t *opts)
{
    shell_forf_tok_t tokens[SHELL_FORF_SPLIT_MAX];
    shell_for_binding_t bindings[P4_CONFIG_FORF_TOKEN_MAX + 1];
    int count;
    int binding_count = 0;
    size_t len = strlen(line);

    while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
        line[--len] = '\0';
    }

    if (opts->eol != 0 && line[0] == opts->eol) {
        return;
    }

    count = shell_forf_split_line(line, opts->delims, tokens, SHELL_FORF_SPLIT_MAX);
    if (count == 0) {
        return;
    }

    for (int i = 0; i < opts->token_count &&
                    binding_count < (int)(sizeof(bindings) / sizeof(bindings[0])); i++) {
        int idx = opts->token_list[i];
        shell_for_binding_t *b = &bindings[binding_count++];

        b->var = (char)(var_name + i);
        if (idx >= 1 && idx <= count) {
            b->text = tokens[idx - 1].start;
            b->len = tokens[idx - 1].len;
        } else {
            b->text = "";
            b->len = 0;
        }
    }

    /* `tokens=...*` binds the remainder after the last explicit index. The
     * split keeps offsets into the line, so the slice is correct even when
     * the line holds more tokens than the split cap recorded. */
    if (opts->star && binding_count < (int)(sizeof(bindings) / sizeof(bindings[0]))) {
        int rest0 = (opts->token_count > 0) ? opts->token_list[opts->token_count - 1] : 0;
        shell_for_binding_t *b = &bindings[binding_count];

        b->var = (char)(var_name + binding_count);
        if (rest0 >= 0 && rest0 < count) {
            const char *rest = tokens[rest0].start;
            size_t rlen = strlen(rest);

            while (rlen > 0 && strchr(opts->delims, rest[rlen - 1]) != NULL) {
                rlen--;
            }
            b->text = rest;
            b->len = rlen;
        } else {
            b->text = "";
            b->len = 0;
        }
        binding_count++;
    }

    shell_for_substitute_and_run_bindings(do_command, bindings, binding_count);
}

/**
 * Iterate the lines of one `for /f` source file, honoring the skip/eol options
 * and breaking on goto/exit conditions exactly like the token loop.
 */
static void shell_forf_run_source(const char *spec, const char *do_command,
                                  char var_name, const shell_forf_options_t *opts)
{
    char *resolved = malloc(SHELL_SD_PATH_BYTES);
    char *line = malloc(SHELL_BATCH_LINE_BYTES);
    FILE *file = NULL;
    int line_count = 0;

    if (resolved == NULL || line == NULL) {
        free(resolved);
        free(line);
        shell_transcript_append_text("for /f: out of memory\n");
        return;
    }

    if (shell_fs_resolve_path(spec, resolved, SHELL_SD_PATH_BYTES) != ESP_OK) {
        free(resolved);
        free(line);
        shell_print_warning("for /f: invalid path %s", spec);
        return;
    }

    file = batch_file_open(resolved, "r");
    free(resolved);
    if (file == NULL) {
        free(line);
        shell_print_warning("for /f: cannot open %s", spec);
        return;
    }

    while (fgets(line, SHELL_BATCH_LINE_BYTES, file) != NULL) {
        line_count++;
        if (line_count <= opts->skip) {
            continue;
        }
        if (line_count > P4_CONFIG_FORF_LINE_MAX) {
            break;
        }
        shell_forf_process_line(line, do_command, var_name, opts);
        if (for_check_break() || for_check_continue()) {
            break;
        }
    }

    fclose(file);
    free(line);
}

/**
 * Run a `for /f` loop over the captured output of a command.
 *
 * `for /f ... %%v in ('command') do ...` runs the inner command through the
 * full pipeline and iterates its stdout line by line — the cmd.exe mechanism
 * for parsing command output. The capture is the same re-entrant
 * output-redirection capture the `>`/`>>` layer uses, so an inner command
 * with its own redirect nests correctly; like pipe stages, the inner output
 * also remains visible on the transcript. Skip/eol/delims/tokens handling is
 * the shared per-line processor, so file and command forms cannot disagree.
 * Every buffer is heap-allocated: this runs on the recursive batch path.
 */
static void shell_forf_run_command(const char *inner, const char *do_command,
                                   char var_name, const shell_forf_options_t *opts)
{
    char *cmd_copy = NULL;
    const char *captured = NULL;
    size_t cap_len = 0;
    bool truncated = false;
    char *text = NULL;
    char *line = NULL;
    int line_count = 0;

    if (inner == NULL || inner[0] == '\0') {
        shell_print_warning("for /f: empty command");
        return;
    }

    cmd_copy = strdup(inner);
    if (cmd_copy == NULL) {
        shell_transcript_append_text("for /f: out of memory\n");
        return;
    }

    shell_redirect_capture_begin();
    batch_run_nested(cmd_copy);
    free(cmd_copy);
    shell_redirect_capture_end();

    captured = shell_redirect_capture_get(&cap_len);
    truncated = shell_redirect_capture_was_truncated();
    if (captured == NULL || cap_len == 0) {
        shell_redirect_capture_reset();
        return;
    }

    text = malloc(cap_len + 1);
    line = malloc(SHELL_BATCH_LINE_BYTES);
    if (text == NULL || line == NULL) {
        free(text);
        free(line);
        shell_redirect_capture_reset();
        shell_transcript_append_text("for /f: out of memory\n");
        return;
    }
    memcpy(text, captured, cap_len);
    text[cap_len] = '\0';
    shell_redirect_capture_reset();
    if (truncated) {
        shell_print_warning("for /f: command output exceeded %d bytes and was truncated",
                            P4_CONFIG_REDIRECT_CAPTURE_MAX_BYTES);
    }

    /* Walk the captured output one raw line at a time. Skip counts raw lines
     * (like the file form's fgets loop); eol/delims/tokens go through the
     * shared processor. A final unterminated chunk still counts as a line. */
    {
        char *cursor = text;

        while (*cursor != '\0') {
            size_t chunk = strcspn(cursor, "\n");
            size_t copy_len = chunk;

            if (copy_len >= (size_t)SHELL_BATCH_LINE_BYTES) {
                copy_len = (size_t)SHELL_BATCH_LINE_BYTES - 1;
            }
            memcpy(line, cursor, copy_len);
            line[copy_len] = '\0';
            cursor += chunk;
            if (*cursor == '\n') {
                cursor++;
            }
            line_count++;
            if (line_count <= opts->skip) {
                continue;
            }
            if (line_count > P4_CONFIG_FORF_LINE_MAX) {
                break;
            }
            shell_forf_process_line(line, do_command, var_name, opts);
            if (for_check_break() || for_check_continue()) {
                break;
            }
        }
    }

    free(text);
    free(line);
}

/** Drive a `for /f` loop over its file-set (wildcards, names, or `<>` input). */
static void shell_execute_for_f_loop(const char *set_str, const char *do_command,
                                     char var_name, const shell_forf_options_t *opts)
{
    /* Command form first: `for /f ... %%v in ('command') do ...` (or
     * backquotes with `usebackq`) runs the inner command and iterates its
     * output. File, wildcard, and `<`/pipe-input forms fall through below. */
    {
        char *inner = malloc(SHELL_COMMAND_BYTES);

        if (inner == NULL) {
            shell_transcript_append_text("for /f: out of memory\n");
            return;
        }
        if (shell_forf_is_command_set(set_str, opts->usebackq, inner, SHELL_COMMAND_BYTES)) {
            shell_forf_run_command(inner, do_command, var_name, opts);
            free(inner);
            return;
        }
        free(inner);
    }

    if (set_str[0] == '\0') {
        /* `for /f %%v in () do ...` (or `< file` / a pipe stage): read the
         * active input-redirection source. The slot belongs to this command
         * and is cleared after dispatch. */
        char *resolved = malloc(SHELL_SD_PATH_BYTES);

        if (resolved == NULL) {
            shell_transcript_append_text("for /f: out of memory\n");
            return;
        }
        if (storage_resolve_input_source(NULL, resolved, SHELL_SD_PATH_BYTES) == ESP_OK) {
            shell_forf_run_source(resolved, do_command, var_name, opts);
        } else {
            shell_print_warning("for /f: no input file and no input redirection active");
        }
        free(resolved);
        return;
    }

    {
        char *set_copy = strdup(set_str);
        char *save_ptr = NULL;
        char *token;

        if (set_copy == NULL) {
            shell_transcript_append_text("for /f: out of memory\n");
            return;
        }

        token = strtok_r(set_copy, " \t", &save_ptr);
        while (token != NULL) {
            if (strchr(token, '*') != NULL || strchr(token, '?') != NULL) {
                char **files = NULL;
                int count = 0;
                esp_err_t error = storage_expand_wildcard(token, &files, &count);

                if (error != ESP_OK) {
                    shell_print_warning("for /f: could not expand %s (%s)", token, esp_err_to_name(error));
                } else {
                    for (int i = 0; i < count; i++) {
                        shell_forf_run_source(files[i], do_command, var_name, opts);
                        if (for_check_break() || for_check_continue()) {
                            break;
                        }
                    }
                    storage_free_wildcard_expansion(files, count);
                }
            } else {
                shell_forf_run_source(token, do_command, var_name, opts);
            }

            if (for_check_break() || for_check_continue()) {
                break;
            }
            token = strtok_r(NULL, " \t", &save_ptr);
        }
        free(set_copy);
    }
}

#define SHELL_FOR_SET_TOKENS 32

/**
 * Split a classic `for` set into tokens DOS-style: whitespace separates,
 * double quotes group one token (so a quoted name may contain spaces) and are
 * removed. The function writes NULs into @p text and the token pointers alias
 * it, so the caller must keep @p text alive while iterating.
 *
 * Returns the number of tokens (bounded by @p max).
 */
static int shell_for_set_tokens(char *text, char **tokens, int max)
{
    int count = 0;
    char *p = text;

    while (*p != '\0' && count < max) {
        char *out;
        char sep;

        while (*p == ' ' || *p == '\t') {
            p++;
        }
        if (*p == '\0') {
            break;
        }
        tokens[count++] = p;
        out = p;
        while (*p != '\0' && *p != ' ' && *p != '\t') {
            if (*p == '"') {
                p++;                    /* drop the grouping quote */
                while (*p != '\0' && *p != '"') {
                    *out++ = *p++;
                }
                if (*p == '"') {
                    p++;
                }
            } else {
                *out++ = *p++;
            }
        }
        /* Removing quotes only shrinks the token, so out <= p. Save the
         * separator before terminating the token, because out == p would
         * overwrite it. */
        sep = *p;
        *out = '\0';
        if (sep != '\0') {
            p++;
        }
    }
    return count;
}

/* Helper: execute a for loop command */
static void shell_execute_for_loop(shell_batch_frame_t *frame, char *command_line)
{
    /* Defer transcript label repaints across the WHOLE loop. Each iteration
     * re-enters the command pipeline, which runs its own defer window, so
     * without this the O(buffer) LVGL span rebuild happened once per
     * iteration. One rebuild per loop instead (nested windows are safe:
     * shell_transcript_defer_begin/end are depth-counted and only the
     * outermost end flushes). */
    shell_transcript_defer_begin();
    shell_execute_for_loop_body(frame, command_line);
    shell_transcript_defer_end();
}

static void shell_execute_for_loop_body(shell_batch_frame_t *frame, char *command_line)
{
    char *set_str = NULL;
    char *for_ptr;
    char *do_command;
    char var_name;
    shell_forf_options_t forf_opts;
    bool for_f = false;
    bool for_l = false;
    bool for_a = false;
    bool for_k = false;
    bool for_d = false;
    bool for_r = false;
    char for_root[SHELL_SD_PATH_BYTES];

    (void)frame;
    for_root[0] = '\0';

    /* Parse: for [/f "options" | /L | /A | /D | /R [path]] %%var in (set) do command */
    for_ptr = strstr(command_line, "for ");
    if (for_ptr == NULL) return;

    /* Skip "for " */
    for_ptr += 4;
    while (*for_ptr && isspace((unsigned char)*for_ptr)) for_ptr++;

    /* `for /L` — numeric counting loop (cmd.exe parity). */
    if (*for_ptr == '/' && (for_ptr[1] == 'l' || for_ptr[1] == 'L') &&
        (for_ptr[2] == '\0' || isspace((unsigned char)for_ptr[2]))) {
        for_l = true;
        for_ptr += 2;
        while (*for_ptr && isspace((unsigned char)*for_ptr)) for_ptr++;
    }

    /* `for /A` — associative-array iteration over one `PREFIX[...]`. */
    if (!for_l && *for_ptr == '/' &&
        (for_ptr[1] == 'a' || for_ptr[1] == 'A') &&
        (for_ptr[2] == '\0' || isspace((unsigned char)for_ptr[2]))) {
        for_a = true;
        for_ptr += 2;
        while (*for_ptr && isspace((unsigned char)*for_ptr)) for_ptr++;
    }

    /* `for /K` — iterate the keys of an existing map, binding the key to
     * %%k and its live value to the next letter, exactly like `for /A`
     * binds an array's index and value. The one map key collector supplies
     * the set; no second for-loop implementation. */
    if (!for_l && !for_a && *for_ptr == '/' &&
        (for_ptr[1] == 'k' || for_ptr[1] == 'K') &&
        (for_ptr[2] == '\0' || isspace((unsigned char)for_ptr[2]))) {
        for_k = true;
        for_ptr += 2;
        while (*for_ptr && isspace((unsigned char)*for_ptr)) for_ptr++;
    }

    /* `for /D` — directory names instead of file names (cmd.exe parity). */
    if (!for_l && !for_a && !for_k && *for_ptr == '/' &&
        (for_ptr[1] == 'd' || for_ptr[1] == 'D') &&
        (for_ptr[2] == '\0' || isspace((unsigned char)for_ptr[2]))) {
        for_d = true;
        for_ptr += 2;
        while (*for_ptr && isspace((unsigned char)*for_ptr)) for_ptr++;
    }

    /* `for /R [path]` — recursive file walk (cmd.exe parity). The optional
     * root comes between the flag and the loop variable. */
    if (!for_l && !for_a && !for_d && *for_ptr == '/' &&
        (for_ptr[1] == 'r' || for_ptr[1] == 'R') &&
        (for_ptr[2] == '\0' || isspace((unsigned char)for_ptr[2]))) {
        char *path_end;

        for_r = true;
        for_ptr += 2;
        while (*for_ptr && isspace((unsigned char)*for_ptr)) for_ptr++;
        /* A `%var` next means no root was given (the walk starts at the
         * cwd); anything else up to whitespace is the root. */
        if (*for_ptr != '%' && *for_ptr != '\0') {
            path_end = for_ptr;
            while (*path_end != '\0' && !isspace((unsigned char)*path_end)) {
                path_end++;
            }
            if ((size_t)(path_end - for_ptr) < sizeof(for_root)) {
                memcpy(for_root, for_ptr, (size_t)(path_end - for_ptr));
                for_root[path_end - for_ptr] = '\0';
            }
            for_ptr = path_end;
            while (*for_ptr && isspace((unsigned char)*for_ptr)) for_ptr++;
        }
    }

    /* `for /f` — file-line loops. The DOS options are one quoted string
     * ("delims=, tokens=1,2"); the shell tokenizer has stripped the quotes and
     * the rejoin has left them as space-separated words, so the options region
     * runs from here up to the loop variable. */
    if (*for_ptr == '/' && (for_ptr[1] == 'f' || for_ptr[1] == 'F') &&
        (for_ptr[2] == '\0' || isspace((unsigned char)for_ptr[2]))) {
        char *pct;
        size_t opt_len;

        for_f = true;
        for_ptr += 2;
        while (*for_ptr && isspace((unsigned char)*for_ptr)) for_ptr++;

        /* The interactive tokenizer strips the quotes from the DOS options
         * string and the rejoin leaves space-separated words; the batch path
         * passes the raw line, so the surrounding double quotes survive here.
         * Drop a leading quote and trim a trailing quote/space so both paths
         * feed the parser identical text. */
        if (*for_ptr == '"') {
            for_ptr++;
        }
        pct = strchr(for_ptr, '%');
        opt_len = pct != NULL ? (size_t)(pct - for_ptr) : strlen(for_ptr);
        while (opt_len > 0 && (for_ptr[opt_len - 1] == '"' ||
                               isspace((unsigned char)for_ptr[opt_len - 1]))) {
            opt_len--;
        }
        if (!shell_forf_parse_options(for_ptr, opt_len, &forf_opts)) {
            shell_transcript_append_text("for /f: malformed options\n");
            return;
        }

        /* Advance past the options to the loop variable; the check below
         * rejects a missing `%var` (pct == NULL leaves for_ptr where it is). */
        if (pct != NULL) {
            for_ptr = pct;
        }
    }

    /* Loop variable. Batch files write `%%var` (the doubled percent is the
     * batch-file escape for a literal `%`); the interactive prompt writes
     * `%var`. Accept both. */
    if (*for_ptr != '%') return;
    for_ptr++;
    if (*for_ptr == '%') {
        for_ptr++;
    }

    var_name = *for_ptr;
    if (!isalpha((unsigned char)var_name)) return;
    for_ptr++;
    while (*for_ptr && isspace((unsigned char)*for_ptr)) for_ptr++;

    /* Expect "in" */
    if (strncasecmp(for_ptr, "in", 2) != 0) return;
    for_ptr += 2;
    while (*for_ptr && isspace((unsigned char)*for_ptr)) for_ptr++;

    /* Expect "(" */
    if (*for_ptr != '(') return;
    for_ptr++;

    /* Parse the set - everything until ")". The set is line-sized and this
     * function sits on the recursive batch path, so it is heap-allocated and
     * freed on every exit. */
    set_str = malloc(SHELL_BATCH_LINE_BYTES);
    if (set_str == NULL) {
        shell_transcript_append_text("for: out of memory parsing the set\n");
        return;
    }
    {
        char *set_ptr = set_str;
        int paren_depth = 1;

        while (*for_ptr && paren_depth > 0 && set_ptr - set_str < SHELL_BATCH_LINE_BYTES - 1) {
            if (*for_ptr == '(') paren_depth++;
            else if (*for_ptr == ')') paren_depth--;
            if (paren_depth > 0) {
                *set_ptr++ = *for_ptr;
            }
            for_ptr++;
        }
        *set_ptr = '\0';
    }

    while (*for_ptr && isspace((unsigned char)*for_ptr)) for_ptr++;

    /* Expect "do" */
    if (strncasecmp(for_ptr, "do", 2) != 0) {
        free(set_str);
        return;
    }
    for_ptr += 2;
    while (*for_ptr && isspace((unsigned char)*for_ptr)) for_ptr++;

    if (*for_ptr == '\0') {
        free(set_str);
        return;
    }

    do_command = shell_trim(for_ptr);
    if (*do_command == '\0') {
        free(set_str);
        return;
    }

    /* `for /f` iterates file lines; the classic form iterates tokens or
     * wildcard paths. */
    if (for_f) {
        shell_execute_for_f_loop(set_str, do_command, var_name, &forf_opts);
        free(set_str);
        return;
    }

    /* `for /R` walks the tree for files matching the set pattern (an empty
     * set matches everything, cmd.exe parity). */
    if (for_r) {
        char *pattern = shell_trim(set_str);
        char **tokens = NULL;
        int count = 0;
        esp_err_t error;

        if (*pattern == '\0') {
            pattern = "*";
        }
        error = storage_expand_recursive(for_root[0] != '\0' ? for_root : ".",
                                         pattern, &tokens, &count);
        free(set_str);
        set_str = NULL;
        if (error != ESP_OK) {
            shell_print_warning("for /R: could not walk %s (%s)",
                                for_root[0] != '\0' ? for_root : ".",
                                esp_err_to_name(error));
            shell_record_warningf("for", "Recursive expansion failed");
            return;
        }
        for (int i = 0; i < count; i++) {
            shell_for_substitute_and_run(do_command, var_name, tokens[i]);
            if (for_check_break() || for_check_continue()) {
                break;
            }
        }
        storage_free_wildcard_expansion(tokens, count);
        return;
    }

    /* `for /L` counts from start to end inclusive (a negative step counts
     * down). Values are bound to the loop variable as decimal text through
     * the classic substitution runner, so `%i`/`%%i` work per iteration. */
    if (for_l) {
        int32_t start = 0;
        int32_t step = 0;
        int32_t end = 0;
        int64_t value;
        int iterations = 0;
        char numbuf[12];

        if (!shell_forl_parse(set_str, &start, &step, &end)) {
            shell_transcript_append_text("for /L: needs (start,step,end) with a nonzero step\n");
            free(set_str);
            return;
        }
        free(set_str);
        set_str = NULL;
        for (value = start;
             (step > 0) ? (value <= (int64_t)end) : (value >= (int64_t)end);
             value += step) {
            if (iterations++ >= P4_CONFIG_FORL_ITER_MAX) {
                shell_transcript_append_text("for /L: iteration cap reached, stopping\n");
                break;
            }
            snprintf(numbuf, sizeof(numbuf), "%lld", (long long)value);
            shell_for_substitute_and_run(do_command, var_name, numbuf);
            if (for_check_break() || for_check_continue()) {
                break;
            }
        }
        return;
    }

    /* `for /A` iterates one `PREFIX[...]`: `%%k` binds the index text and
     * the next letter (`%%l`) the live value, mirroring the `for /f`
     * consecutive-letter convention. Values read live per iteration, so a
     * body that stores stays coherent. */
    if (for_a) {
        /* The set names the prefix; surrounding whitespace is trimmed. */
        char *prefix = shell_trim(set_str);
        char (*names)[SHELL_ENV_NAME_BYTES] = NULL;
        int collected = 0;

        if (*prefix == '\0') {
            shell_transcript_append_text("for /A: needs a PREFIX in (prefix)\n");
            free(set_str);
            return;
        }
        size_t for_max = s_class_budget[SHELL_CLASS_ARRAY];
        if (for_max > 1024) {
            for_max = 1024;  /* sanity cap on the scratch buffer */
        }
        names = malloc(sizeof(*names) * for_max);
        if (names == NULL) {
            shell_transcript_append_text("for /A: out of memory\n");
            free(set_str);
            return;
        }
        collected = shell_fora_collect(prefix, names, (int)for_max);
        free(set_str);
        set_str = NULL;
        for (int i = 0; i < collected; i++) {
            /* Index text lives between the brackets of the stored name. */
            char *open = strchr(names[i], '[');
            char *close = strrchr(names[i], ']');
            char index[SHELL_ENV_NAME_BYTES];
            size_t index_len;
            const char *value;
            shell_for_binding_t bindings[2];

            if (open == NULL || close == NULL || close <= open + 1) {
                continue;
            }
            index_len = (size_t)(close - (open + 1));
            if (index_len >= sizeof(index)) {
                index_len = sizeof(index) - 1;
            }
            memcpy(index, open + 1, index_len);
            index[index_len] = '\0';
            value = shell_env_get(names[i]);
            bindings[0].var = var_name;
            bindings[0].text = index;
            bindings[0].len = index_len;
            bindings[1].var = (char)(var_name + 1);
            bindings[1].text = value != NULL ? value : "";
            bindings[1].len = value != NULL ? strlen(value) : 0;
            shell_for_substitute_and_run_bindings(do_command, bindings, 2);
            if (for_check_break() || for_check_continue()) {
                break;
            }
        }
        free(names);
        return;
    }

    /* `for /K` iterates a map's keys through the same binding runner as
     * `for /A`: %%k is the key text, the next letter its live value. */
    if (for_k) {
        char map_name[SHELL_ENV_NAME_BYTES];
        char (*keys)[SHELL_ENV_NAME_BYTES] = NULL;
        int collected;

        /* Copy the name out of the heap set buffer before it is freed: the
         * value lookup below runs once per key, after the free. Scratch key
         * names are heap-allocated: this runs on the recursive batch path. */
        snprintf(map_name, sizeof(map_name), "%s", shell_trim(set_str));
        if (map_name[0] == '\0') {
            shell_transcript_append_text("for /K: needs a MAP name in (map)\n");
            free(set_str);
            return;
        }
        keys = malloc(sizeof(*keys) * (P4_CONFIG_ENV_MAP_SLOTS + 8));
        if (keys == NULL) {
            shell_transcript_append_text("for /K: out of memory\n");
            free(set_str);
            return;
        }
        collected = shell_map_collect_keys(map_name, keys, P4_CONFIG_ENV_MAP_SLOTS + 8);
        free(set_str);
        set_str = NULL;
        for (int i = 0; i < collected; i++) {
            char value[SHELL_ENV_VALUE_BYTES];
            shell_for_binding_t bindings[2];

            if (!shell_map_lookup(map_name, keys[i], value, sizeof(value))) {
                value[0] = '\0';
            }
            bindings[0].var = var_name;
            bindings[0].text = keys[i];
            bindings[0].len = strlen(keys[i]);
            bindings[1].var = (char)(var_name + 1);
            bindings[1].text = value;
            bindings[1].len = strlen(value);
            shell_for_substitute_and_run_bindings(do_command, bindings, 2);
            if (for_check_break() || for_check_continue()) {
                break;
            }
        }
        free(keys);
        return;
    }

    /* `for /D` matches directory names: wildcard tokens expand through the
     * dirs-only matcher, literal tokens pass through untouched (cmd.exe
     * parity — the set is enumerated, not verified). */
    if (for_d) {
        char *save_ptr = NULL;
        char *token = strtok_r(set_str, " \t", &save_ptr);

        while (token != NULL) {
            if (strchr(token, '*') != NULL || strchr(token, '?') != NULL) {
                char **tokens = NULL;
                int count = 0;

                if (storage_expand_dirs(token, &tokens, &count) == ESP_OK) {
                    for (int i = 0; i < count; i++) {
                        shell_for_substitute_and_run(do_command, var_name, tokens[i]);
                        if (for_check_break() || for_check_continue()) {
                            break;
                        }
                    }
                    storage_free_wildcard_expansion(tokens, count);
                } else {
                    shell_print_warning("for /D: could not expand %s", token);
                }
            } else {
                shell_for_substitute_and_run(do_command, var_name, token);
            }
            if (for_check_break() || for_check_continue()) {
                break;
            }
            token = strtok_r(NULL, " \t", &save_ptr);
        }
        free(set_str);
        return;
    }

    /* Classic set: whitespace-separated tokens, with double quotes grouping a
     * token (the quotes are removed). A token that carries `*` or `?` is
     * expanded on its own, so `("*.TXT" "*.BAT")` yields both file lists
     * instead of failing to match the quotes as part of one pattern. */
    {
        char *tokens[SHELL_FOR_SET_TOKENS];
        int count = shell_for_set_tokens(set_str, tokens,
                                         SHELL_FOR_SET_TOKENS);
        bool stopped = false;

        for (int t = 0; t < count && !stopped; t++) {
            if (strchr(tokens[t], '*') != NULL ||
                strchr(tokens[t], '?') != NULL) {
                char **matches = NULL;
                int match_count = 0;

                if (storage_expand_wildcard(tokens[t], &matches,
                                            &match_count) == ESP_OK) {
                    for (int i = 0; i < match_count; i++) {
                        shell_for_substitute_and_run(do_command, var_name,
                                                     matches[i]);
                        if (for_check_break() || for_check_continue()) {
                            stopped = true;
                            break;
                        }
                    }
                    storage_free_wildcard_expansion(matches, match_count);
                } else {
                    shell_print_warning("for: could not expand %s", tokens[t]);
                }
            } else {
                shell_for_substitute_and_run(do_command, var_name, tokens[t]);
                if (for_check_break() || for_check_continue()) {
                    stopped = true;
                }
            }
        }
    }

    free(set_str);
}

/**
 * Interactive `for` entry point: `for %var in (set) do command` at the shell
 * prompt. Runs outside a batch frame; the loop body re-enters the pipeline via
 * batch_run_nested, so variables, pipes, and redirection all work per-iteration.
 */
void shell_command_for(int argc, char **argv)
{
    char *command_line = malloc(SHELL_COMMAND_BYTES);

    if (command_line == NULL) {
        shell_transcript_append_text("for: out of memory\n");
        return;
    }
    batch_join_command_quoted(argv, 0, argc, command_line, SHELL_COMMAND_BYTES);
    shell_execute_for_loop(NULL, command_line);
    free(command_line);
}

/* Translate the DOS numeric-comparison keywords (`if` parity: EQU NEQ LSS
 * LEQ GTR GEQ) in a `while` condition to the `set /a` operators. Keywords
 * must be standalone whitespace-separated words; anything else (including a
 * bare `<`, which the pipeline already claimed as input redirection) is left
 * alone. Pure, so the unit tests drive it directly. */
void shell_while_translate_keywords(const char *cond, char *out, size_t out_size)
{
    const char *cursor;
    size_t used = 0;

    if (out == NULL || out_size == 0) {
        return;
    }
    out[0] = '\0';
    if (cond == NULL) {
        return;
    }
    cursor = cond;
    while (*cursor != '\0') {
        const char *end;
        size_t len;
        const char *op = NULL;

        while (*cursor == ' ' || *cursor == '\t') {
            cursor++;
        }
        if (*cursor == '\0') {
            break;
        }
        end = cursor;
        while (*end != '\0' && *end != ' ' && *end != '\t') {
            end++;
        }
        len = (size_t)(end - cursor);
        if (len == 3 && (strncasecmp(cursor, "EQU", 3) == 0)) {
            op = "==";
        } else if (len == 3 && (strncasecmp(cursor, "NEQ", 3) == 0)) {
            op = "!=";
        } else if (len == 3 && (strncasecmp(cursor, "LSS", 3) == 0)) {
            op = "<";
        } else if (len == 3 && (strncasecmp(cursor, "LEQ", 3) == 0)) {
            op = "<=";
        } else if (len == 3 && (strncasecmp(cursor, "GTR", 3) == 0)) {
            op = ">";
        } else if (len == 3 && (strncasecmp(cursor, "GEQ", 3) == 0)) {
            op = ">=";
        }
        if (used > 0 && used + 1 < out_size) {
            out[used++] = ' ';
        }
        if (op != NULL) {
            size_t oplen = strlen(op);
            if (used + oplen < out_size) {
                memcpy(out + used, op, oplen);
                used += oplen;
            }
        } else {
            size_t take = len;
            if (used + take >= out_size) {
                take = out_size - 1 - used;
            }
            memcpy(out + used, cursor, take);
            used += take;
        }
        out[used] = '\0';
        cursor = end;
    }
}

/* Split a `while` line into its condition and body at the first unquoted
 * `do` surrounded by whitespace (quote/caret rules match the shared
 * scanner: `"..."` groups, `'...'` is literal, `^c` escapes one char). */
static bool shell_while_split(char *line, char **cond_out, char **body_out)
{
    shell_quote_state_t quote = SHELL_QUOTE_NONE;
    char *cursor = line;

    while (*cursor != '\0') {
        if (*cursor == P4_CONFIG_ESCAPE_CHAR && quote != SHELL_QUOTE_SINGLE &&
            cursor[1] != '\0') {
            cursor += 2;
            continue;
        }
        if (*cursor == '"' && quote != SHELL_QUOTE_SINGLE) {
            quote = (quote == SHELL_QUOTE_DOUBLE) ? SHELL_QUOTE_NONE : SHELL_QUOTE_DOUBLE;
            cursor++;
            continue;
        }
        if (*cursor == '\'' && quote != SHELL_QUOTE_DOUBLE) {
            quote = (quote == SHELL_QUOTE_SINGLE) ? SHELL_QUOTE_NONE : SHELL_QUOTE_SINGLE;
            cursor++;
            continue;
        }
        if (quote == SHELL_QUOTE_NONE &&
            (cursor == line || isspace((unsigned char)cursor[-1])) &&
            (strncasecmp(cursor, "do", 2) == 0) &&
            (cursor[2] == '\0' || isspace((unsigned char)cursor[2]))) {
            *cursor = '\0';
            *cond_out = shell_trim(line);
            *body_out = shell_trim(cursor + 2);
            return true;
        }
        cursor++;
    }
    return false;
}

/**
 * Execute a `:label` block inline (bypassing the goto mechanism) with the
 * given arguments.
 *
 * Used for `call :label` / `gosub :label` issued from a for/while loop body:
 * a goto set there is only processed by the enclosing frame after the loop
 * returns, so the label must run directly. Seeks to the label in the current
 * frame, runs lines until `return` / `goto :eof` / EOF, then restores the
 * caller's position and arguments.
 */
static void shell_execute_label_block(const char *verb, const char *label,
                                      int argc, char **argv)
{
    shell_batch_frame_t *frame = s_active_batch_frame;
    long label_pos, resume_pos;
    char *line;

    if (frame == NULL) {
        shell_transcript_appendf("%s: :label is only valid inside batch files\n", verb);
        batch_set_errorlevel(1);
        return;
    }
    if (label == NULL || label[0] == '\0') {
        shell_print_error("%s: empty dispatch target", verb);
        batch_set_errorlevel(1);
        return;
    }
    label_pos = shell_find_label_pos(frame, label);
    if (label_pos < 0) {
        shell_transcript_appendf("call: the system cannot find the batch label specified - %s\n",
                                 label);
        batch_set_errorlevel(1);
        return;
    }

    resume_pos = shell_frame_tell(frame);
    if (!shell_label_call_enter(frame, resume_pos, argc, argv)) {
        shell_print_error("%s: too many nested label calls", verb);
        batch_set_errorlevel(1);
        return;
    }

    shell_frame_seek(frame, label_pos);

    line = malloc(SHELL_BATCH_LINE_BYTES);
    if (line == NULL) {
        (void)shell_label_call_leave(frame);
        shell_frame_seek(frame, resume_pos);
        batch_set_errorlevel(1);
        return;
    }

    while (true) {
        if (shell_frame_fgets(frame, line, SHELL_BATCH_LINE_BYTES) == NULL) {
            break;  /* EOF — implicit return */
        }
        {
            char *trimmed = shell_trim(line);
            size_t len = strlen(trimmed);
            while (len > 0 && (trimmed[len - 1] == '\n' || trimmed[len - 1] == '\r')) {
                trimmed[--len] = '\0';
            }
            if (trimmed[0] == '\0' || shell_is_label(trimmed)) {
                continue;
            }
            batch_run_nested(trimmed);
        }
        /* A `return` / `goto :eof` / `exit /b` ends the block. */
        if (s_goto_eof) {
            s_goto_eof = false;
            s_goto_pending = false;
            s_goto_label[0] = '\0';
            break;
        }
        if (s_stop_mode == BATCH_STOP_FRAME) {
            /* `exit /b` inside the label block — end the block, not the caller. */
            s_stop_mode = BATCH_STOP_NONE;
            s_goto_pending = false;
            s_goto_label[0] = '\0';
            break;
        }
        if (s_stop_mode != BATCH_STOP_NONE) {
            break;  /* `exit` (ALL) — propagate to caller. */
        }
        if (s_goto_pending) {
            /* An inner `goto` inside the label body — process it here. */
            long goto_pos = shell_find_label_pos(frame, s_goto_label);
            if (goto_pos >= 0) {
                shell_frame_seek(frame, goto_pos);
                s_goto_pending = false;
                s_goto_label[0] = '\0';
            } else {
                /* Missing label — let the caller's frame loop handle it. */
                break;
            }
        }
    }

    free(line);

    /* Pop the scope and restore the caller's file position. */
    (void)shell_label_call_leave(frame);
    shell_frame_seek(frame, resume_pos);
}

void shell_command_while(int argc, char **argv)
{
    char *command_line = NULL;
    char *rest = NULL;
    char *cond = NULL;
    char *body = NULL;
    int iterations = 0;

    command_line = malloc(SHELL_COMMAND_BYTES);
    if (command_line == NULL) {
        shell_transcript_append_text("while: out of memory\n");
        batch_set_errorlevel(1);
        return;
    }
    batch_join_command_quoted(argv, 0, argc, command_line, SHELL_COMMAND_BYTES);
    rest = strstr(command_line, "while ");
    if (rest == NULL) {
        shell_print_usage("Usage: while <expr> do <command>");
        batch_set_errorlevel(2);
        free(command_line);
        return;
    }
    rest += 6;
    while (*rest && isspace((unsigned char)*rest)) {
        rest++;
    }
    if (!shell_while_split(rest, &cond, &body) || *cond == '\0' || *body == '\0') {
        shell_print_usage("Usage: while <expr> do <command>");
        batch_set_errorlevel(2);
        free(command_line);
        return;
    }

    /* Per-iteration live values: the pipeline expanded `%VAR%` once before
     * dispatch, so the condition and body re-expand every pass from their
     * pristine text. A batch file writes `while %%n%% LSS 3 do ...` (the
     * pipeline turns `%%` into `%`, each pass resolves the live value); bare
     * names (`while n LSS 3 do ...`) read the table directly through the
     * evaluator. DOS keywords (`LSS`, `EQU`, ...) read like `if` and dodge
     * the `<` input-redirection trap: the pipeline claims a bare `<` before
     * dispatch, so `while %n%<3` can never arrive intact. All scratch is
     * heap-allocated (line-sized, recursive batch path). */
    {
        char *cond_live = malloc(SHELL_BATCH_LINE_BYTES);
        char *cond_eval = malloc(SHELL_BATCH_LINE_BYTES);

        if (cond_live == NULL || cond_eval == NULL) {
            shell_transcript_append_text("while: out of memory\n");
            batch_set_errorlevel(1);
            free(cond_live);
            free(cond_eval);
            free(command_line);
            return;
        }

        /* One repaint per loop (same reasoning as the `for` wrapper): each
         * body re-enters the pipeline with its own defer window. */
        shell_transcript_defer_begin();
        for (iterations = 0; iterations < P4_CONFIG_WHILE_ITER_MAX; iterations++) {
            /* Both scratch buffers are re-filled every pass: the pipeline may
             * mutate the line it runs, so every pass starts from pristine
             * text and the current environment. */
            char *run = malloc(SHELL_BATCH_LINE_BYTES * 2);
            int32_t check = 0;
            const char *error = NULL;

            if (run == NULL) {
                shell_transcript_append_text("while: out of memory\n");
                batch_set_errorlevel(1);
                break;
            }
            shell_expand_variables(cond, cond_live, SHELL_BATCH_LINE_BYTES);
            shell_while_translate_keywords(cond_live, cond_eval, SHELL_BATCH_LINE_BYTES);
            if (!shell_expr_evaluate(cond_eval, &check, &error)) {
                shell_transcript_appendf("while: %s\n", error != NULL ? error : "invalid expression");
                free(run);
                batch_set_errorlevel(1);
                break;
            }
            if (check == 0) {
                free(run);
                batch_set_errorlevel(0);
                break;
            }
            shell_expand_variables(body, run, SHELL_BATCH_LINE_BYTES * 2);
            /* Mark the loop-body context so `call :label`/`gosub :label`
             * inside run the labelled block inline rather than setting a
             * pending goto the frame loop cannot process until we return. */
            s_loop_body_depth++;
            s_break_requested = false;
            s_continue_requested = false;
            batch_run_nested(run);
            s_loop_body_depth--;
            free(run);
            if (s_break_requested || s_stop_mode != BATCH_STOP_NONE) {
                s_break_requested = false;
                batch_set_errorlevel(0);
                break;
            }
            if (s_continue_requested) {
                s_continue_requested = false;
                continue;
            }
            if (s_goto_pending) {
                /* A real `goto` (not `call :label`) should break the loop. */
                batch_set_errorlevel(0);
                break;
            }
            if (iterations + 1 >= P4_CONFIG_WHILE_ITER_MAX) {
                shell_transcript_append_text("while: iteration cap reached, stopping\n");
                batch_set_errorlevel(1);
                break;
            }
        }
        shell_transcript_defer_end();
        free(cond_live);
        free(cond_eval);
    }
    free(command_line);
}

/**
 * Sort an array in-place using stable insertion sort.
 * @return Number of elements sorted, or -1 if not dimensioned.
 */
int shell_sort_array(const char *name, bool numeric, bool descending)
{
    char len_name[SHELL_ENV_NAME_BYTES];
    const char *len_val;
    int len;
    char **values;
    int i, j;

    snprintf(len_name, sizeof(len_name), "%s.__len", name);
    len_val = shell_env_get(len_name);
    if (len_val == NULL) {
        return -1;
    }
    len = (int)strtol(len_val, NULL, 10);
    if (len <= 0) {
        return 0;
    }

    values = malloc(sizeof(char *) * len);
    if (values == NULL) {
        return -1;
    }
    for (i = 0; i < len; i++) {
        char key[SHELL_ENV_NAME_BYTES];
        snprintf(key, sizeof(key), "%s[%d]", name, i);
        const char *val = shell_env_get(key);
        values[i] = strdup(val != NULL ? val : "");
    }

    for (i = 1; i < len; i++) {
        char *key_val = values[i];
        j = i - 1;
        for (; j >= 0; j--) {
            int cmp;
            if (numeric) {
                long a = strtol(key_val, NULL, 10);
                long b = strtol(values[j], NULL, 10);
                cmp = (a < b) ? -1 : (a > b) ? 1 : 0;
            } else {
                cmp = strcmp(key_val, values[j]);
            }
            if (descending) cmp = -cmp;
            if (cmp >= 0) break;
            values[j + 1] = values[j];
        }
        values[j + 1] = key_val;
    }

    for (i = 0; i < len; i++) {
        char key[SHELL_ENV_NAME_BYTES];
        snprintf(key, sizeof(key), "%s[%d]", name, i);
        shell_env_set(key, values[i]);
        free(values[i]);
    }
    free(values);
    return len;
}

/**
 * `until <expr> do <command>` — negated `while`. Runs the body while the
 * expression is zero (DOS `until` / shell `until` parity). Delegates to
 * `while` with the condition inverted by wrapping the expression in `(1 - (expr!=0))`.
 */
void shell_command_until(int argc, char **argv)
{
    if (argc < 4) {
        shell_print_usage("Usage: until <expr> do <command>");
        batch_set_errorlevel(2);
        return;
    }
    /* Rewrite the command line: prefix "while" instead of "until" and invert
     * the condition by wrapping: replace the original argv[0] with a synthetic
     * "while" call using !(expr) as the condition. We do this by manipulating
     * the argument list before calling shell_command_while. */
    char *cmd_line = malloc(SHELL_COMMAND_BYTES);
    if (cmd_line == NULL) {
        shell_transcript_append_text("until: out of memory\n");
        batch_set_errorlevel(1);
        return;
    }
    /* Build "while !(cond) do body" from "until cond do body" */
    batch_join_command_quoted(argv, 0, argc, cmd_line, SHELL_COMMAND_BYTES);
    /* Replace "until " at the start with "while 1 - (" and append ")" before " do" */
    char *until_pos = strstr(cmd_line, "until ");
    if (until_pos != NULL && (until_pos == cmd_line || isspace((unsigned char)until_pos[-1]))) {
        /* Find the " do " separator */
        char *do_pos = strstr(until_pos, " do ");
        if (do_pos != NULL) {
            /* Shift: "while !(<cond>)\0<body>" */
            size_t cond_start = (size_t)(until_pos - cmd_line) + 6; /* skip "until " */
            size_t cond_len = (size_t)(do_pos - (cmd_line + cond_start));
            char *cond_buf = malloc(SHELL_BATCH_LINE_BYTES);
            if (cond_buf == NULL) {
                free(cmd_line);
                batch_set_errorlevel(1);
                return;
            }
            /* Build new line: prefix + "while 1-(" + cond + ")" + " do " + body */
            snprintf(cond_buf, SHELL_BATCH_LINE_BYTES, "%.*s%s%.*s%s%s",
                     (int)(until_pos - cmd_line), cmd_line,
                     "while 1-(",
                     (int)cond_len, cmd_line + cond_start,
                     ")",
                     do_pos);
            /* Parse as a new command line and dispatch */
            char *cmd_copy = malloc(SHELL_COMMAND_BYTES);
            if (cmd_copy == NULL) {
                free(cond_buf);
                free(cmd_line);
                batch_set_errorlevel(1);
                return;
            }
            snprintf(cmd_copy, SHELL_COMMAND_BYTES, "%s", cond_buf);
            free(cond_buf);
            free(cmd_line);
            batch_run_nested(cmd_copy);
            free(cmd_copy);
            return;
        }
    }
    shell_print_usage("Usage: until <expr> do <command>");
    batch_set_errorlevel(2);
    free(cmd_line);
}

/* ========================================================================
 * break / continue (loop control)
 * ======================================================================== */

void shell_command_break(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    s_break_requested = true;
}

void shell_command_continue(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    s_continue_requested = true;
}

/* ========================================================================
 * LIFECYCLE
 * ======================================================================== */

void batch_init(void)
{
    /* Slot-release cleanup owned by the sibling batch modules. Registered
     * before any `start` job can exist; the env core calls them from
     * batch_bg_release() in the original order. */
    static const batch_bg_cleanup_ops_t s_bg_cleanup_ops = {
        .release_sync = sync_release_owned,
        .release_service = svc_slot_released,
    };
    /* The batch verbs' file/console I/O backend: the same calls the verbs
     * made inline before (guarded SD session, input-source resolution, the
     * INI state core, the interactive line reader), handed over as one table
     * so the verbs themselves stay free of FATFS. The host unit-test lane
     * never runs this and leaves the table empty. */
    static const batch_io_ops_t s_io_ops = {
        .sd_begin = shell_sd_begin,
        .sd_end = shell_sd_end,
        .resolve_input_source = storage_resolve_input_source,
        .read_line = shell_read_line,
        .read_line_hidden = shell_read_line_hidden,
        .ini_file_set = storage_ini_file_set,
        .ini_file_delete = storage_ini_file_delete,
        .ini_file_foreach = storage_ini_file_foreach,
    };

    if (s_initialized) {
        return;
    }

    batch_register_bg_cleanup_ops(&s_bg_cleanup_ops);
    batch_register_io_ops(&s_io_ops);

    /* Class boundaries, the variable pool and the `start` slot pool live in
     * the hardware-free environment core (batch_env.c). A failed pool
     * allocation leaves env lookups/sets as no-ops, exactly as before. */
    if (!batch_env_pool_init()) {
        return;
    }

    (void)shell_env_set("PATH", "sd:/");
    memset(s_aliases, 0, sizeof(s_aliases));

    s_active_batch_frame = NULL;
    shell_set_batch_active(false);
    s_errorlevel = 0;
    s_goto_label[0] = '\0';
    s_goto_pending = false;
    s_stop_mode = BATCH_STOP_NONE;
    s_break_requested = false;
    s_continue_requested = false;

    /* Release any setlocal snapshot left over from a previous init. */
    shell_setlocal_unwind_to(0);
    memset(s_setlocal_stack, 0, sizeof(s_setlocal_stack));
    memset(s_delayed_stack, 0, sizeof(s_delayed_stack));
    s_setlocal_depth = 0;
    s_delayed_expansion = false;

    /* Arm the service supervisor (no-ops until the bg ops hook lands). */
    batch_svc_init();

    /* Trap handlers are per-task stacks; reset them (and allocate the bg
     * slot table) exactly once with the rest of the batch state. */
    trap_init();

    s_initialized = true;
    ESP_LOGI(BATCH_TAG, "Batch module initialized");
}

bool batch_is_initialized(void)
{
    return s_initialized;
}

void batch_set_default_echo(bool enabled)
{
    s_default_echo = enabled;
}

void batch_boot_execute_command(const char *command)
{
    char *command_copy;
    size_t command_len;

    if (command == NULL || command[0] == '\0') {
        return;
    }
    if (s_command_ops.execute_command == NULL) {
        return;
    }

    /* The pipeline takes a mutable buffer, and the caller's string may be
     * read-only storage. Copy it on the heap (this may run at boot, outside
     * the worker task's command path) and release it when the command
     * returns. */
    command_len = strlen(command);
    command_copy = malloc(command_len + 1);
    if (command_copy == NULL) {
        shell_transcript_append_text("shell: out of memory executing a boot command\n");
        return;
    }

    snprintf(command_copy, command_len + 1, "%s", command);
    s_command_ops.execute_command(command_copy);
    free(command_copy);
}
