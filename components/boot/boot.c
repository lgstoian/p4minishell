/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file boot.c
 * @brief DOS-style boot scripting: CONFIG.SYS parser and AUTOEXEC.BAT runner.
 *
 * On every boot the firmware looks for CONFIG.SYS and AUTOEXEC.BAT on the SD
 * card root. When either is missing and P4_CONFIG_BOOT_GENERATE_DEFAULTS is
 * set, default files are written once. CONFIG.SYS directives are parsed and
 * applied, then AUTOEXEC.BAT is run through the normal batch pipeline.
 *
 * Hardware directives are applied by executing their command-line equivalent
 * through the batch pipeline, so every existing validation path is reused and
 * no private state is reached into. State-only directives (Wi-Fi target
 * credentials, autoconnect policy, the echo default) use the small set of
 * accessors the owning modules expose.
 */

#include "boot.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "esp_err.h"
#include "esp_vfs_fat.h"
#include "bsp/esp-bsp.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "p4minishell_config.h"
#include "storage.h"
#include "certs.h"
#include "batch.h"
#include "command.h"
#include "font.h"
#include "display.h"
#include "networking.h"
#include "usb.h"
#include "keyboard.h"
#include "header.h"
#include "windows.h"
#include "clock.h"
#include "shell.h"
#include "locale.h"
#include "ansi_palette.h"

/* App requested by the CONFIG.SYS `LAUNCH_APP=` directive; offered to the
 * user once after AUTOEXEC.BAT runs. */
static char s_boot_launch_app[P4_CONFIG_APP_NAME_BYTES];

/* True once CONFIG.SYS/AUTOEXEC.BAT have been applied this boot. The script
 * runs from the eager boot probe or, if that probe loses the SDMMC race with
 * the C6 bring-up, from the first SD mount; this guards against applying it
 * twice. */
static bool s_boot_script_applied;

/* Handle of the running boot-script task, or NULL when none is running. Set by
 * the creator, cleared by the task just before it self-deletes, and observed by
 * boot_wait_script_idle(). */
static TaskHandle_t s_boot_script_handle;

/* ========================================================================
 * DEFAULT TEMPLATES
 * ======================================================================== */

#define BOOT_CFG_HEADER \
    "; P4MiniShell configuration file.\n" \
    "; Lines starting with ; or REM are comments. Keywords are case-insensitive.\n" \
    "; Classic DOS directives:\n" \
    ";   SET name=value            Set an environment variable\n" \
    ";   PATH=dir1;dir2;...        Set the command search PATH\n" \
    ";   PROMPT=template           Set the prompt template ($p $g etc.)\n" \
    ";   ECHO ON|OFF               Set the batch echo default\n" \
    ";   NAME=VALUE                Any other KEY=VALUE sets an environment variable\n"

#define BOOT_CFG_DISPLAY \
    "\n; Display & audio:\n" \
    ";   ROTATE=0|90|180|270       Set display rotation\n" \
    ";   BRIGHTNESS=0-100          Set backlight brightness\n" \
    ";   DISPLAY_POWER=ON|OFF|SLEEP  Set display power state\n" \
    ";   DISPLAY_TIMEOUT=<secs|OFF>  Auto display-off after N idle seconds\n" \
    ";   VOLUME=0-100              Set speaker volume\n" \
    ";   AUDIO_OUTPUT=AUTO|SPEAKER|HEADPHONES  Playback route (auto-mutes on headphone insert)\n" \
    ";   RGB=<r>,<g>,<b>|#RRGGBB|<effect>[,speed]|OFF|AUTO,<ON|OFF>  Set the WS2812 status LED\n" \
    ";   OSK=ON|OFF                Show/hide the on-screen keyboard at boot\n" \
    ";   HEADER=ON|OFF             Show/hide the header status bar at boot\n" \
    ";   HEADER_MODE=AUTO|FULL|COMPACT  Header layout density at boot\n" \

#define BOOT_CFG_UI \
    "\n; UI presentation (single settings store: this file):\n" \
    ";   THEME=<name>              UI theme (default|amber|ice|mono)\n" \
    ";   FONT_TERMINAL=<name> / FONT_UI=<name>   Font roles\n" \
    ";   FONT_TERMINAL_SIZE=<px> / FONT_UI_SIZE=<px>  TTF role sizes\n" \
    ";   CURSOR=BLOCK|BAR          Input cursor style\n" \
    ";   CURSOR_BLINK=<ms|OFF>     Input cursor blink period\n" \
    ";   TIMEZONE=<posix tz>       Override network timezone auto-detect\n" \

#define BOOT_CFG_NETWORK \
    "\n; Wi-Fi (station only):\n" \
    ";   WIFI_SSID=...              Target SSID for auto-connect\n" \
    ";   WIFI_PASSWORD=...          Target password (never echoed/logged)\n" \
    ";   WIFI_AUTOCONNECT=ON|OFF    Control watchdog auto-retry\n" \
    "\n; Bluetooth:\n" \
    ";   BLUETOOTH=ON|OFF           Enable/disable hosted BLE\n" \
    ";   BT_ADVERTISE=ON|OFF        Start/stop advertising\n"

#define BOOT_CFG_USB_GPIO \
    "\n; USB host:\n" \
    ";   USB_KEYBOARD=ON|OFF        Enable/disable HID keyboard\n" \
    ";   USB_MOUSE=ON|OFF           Enable/disable HID mouse echo\n" \
    ";   DEVICE=USB                Automount USB MSC drives at boot (u:/v:/w:/x:)\n" \
    "\n; Apps:\n" \
    ";   LAUNCH_APP=<app>           Offer to run an installed .bat app after boot\n" \
    ";   HOSTNAME=<name>            Device hostname (default p4minishell)\n" \
    "\n; GPIO (output-only, safe pins only):\n" \
    ";   GPIO <n> = OUT [HIGH|LOW]   Set initial level at a safe pin\n" \
    "; Unknown KEY=VALUE lines set an environment variable; unknown keywords\n" \
    "; without a value produce a single muted warning and are skipped.\n"

#define BOOT_CFG_DEFAULT BOOT_CFG_HEADER BOOT_CFG_DISPLAY BOOT_CFG_UI \
    BOOT_CFG_NETWORK BOOT_CFG_USB_GPIO

#define BOOT_BAT_HEADER \
    "@echo off\n" \
    "REM P4MiniShell startup batch file.\n" \
    "REM Runs with full batch power: if/for/goto/call, pipes, redirection.\n"

#define BOOT_BAT_DEFAULT BOOT_BAT_HEADER \
    "echo P4MiniShell boot complete.\n"

/* ========================================================================
 * TAG
 * ======================================================================== */

#define BOOT_TAG    P4_CONFIG_SHELL_TAG

/* ========================================================================
 * HELPERS
 * ======================================================================== */

#define BOOT_CMD_LEN 48

static void boot_warn_unknown(const char *directive)
{
    shell_transcript_appendf_ansi(SH_MUTE "config: unknown directive \"%s\", skipped\n" SH_RST,
                                  directive != NULL ? directive : "(null)");
    shell_record_warningf("boot", "Unknown CONFIG.SYS directive: %s", directive != NULL ? directive : "(null)");
}

/** Trim leading/trailing whitespace in place. */
static char *boot_trim(char *text)
{
    char *end;

    if (text == NULL) {
        return text;
    }

    while (*text != '\0' && isspace((unsigned char)*text)) {
        text++;
    }
    if (*text == '\0') {
        return text;
    }

    end = text + strlen(text) - 1;
    while (end > text && isspace((unsigned char)*end)) {
        end--;
    }
    *(end + 1) = '\0';
    return text;
}

/** Case-insensitive prefix match: does @p text start with @p kw? */
static bool boot_starts_with_ci(const char *text, const char *kw)
{
    size_t i;

    if (text == NULL || kw == NULL) {
        return false;
    }
    for (i = 0; kw[i] != '\0'; i++) {
        if (text[i] == '\0' || tolower((unsigned char)text[i]) != tolower((unsigned char)kw[i])) {
            return false;
        }
    }
    return true;
}

/** Apply a hardware directive by executing its command-line equivalent. */
static void boot_exec(const char *cmd)
{
    if (cmd == NULL || cmd[0] == '\0') {
        return;
    }
    batch_boot_execute_command(cmd);
}

/* ========================================================================
 * FILE EXISTENCE / GENERATION
 * ======================================================================== */

/**
 * Ensure a boot file exists, generating a default when configured to.
 * @return true when the file exists (or was created), false otherwise.
 */
static bool boot_ensure_file(const char *filename, const char *default_contents)
{
    FILE *file;

    if (filename == NULL || default_contents == NULL) {
        return false;
    }

    file = fopen(filename, "r");
    if (file != NULL) {
        fclose(file);
        ESP_LOGI(BOOT_TAG, "Boot file exists: %s", filename);
        return true;
    }

    if (!P4_CONFIG_BOOT_GENERATE_DEFAULTS) {
        ESP_LOGI(BOOT_TAG, "Boot file missing, generation disabled: %s", filename);
        return false;
    }

    if (!storage_check_free_space(strlen(default_contents) + 64, 0, filename)) {
        shell_print_warning("boot: cannot generate %s (storage full or unavailable)", filename);
        shell_record_warningf("boot", "Cannot generate %s (storage issue)", filename);
        return false;
    }

    file = fopen(filename, "w");
    if (file == NULL) {
        shell_print_warning("boot: cannot create %s", filename);
        shell_record_warningf("boot", "Cannot create %s", filename);
        return false;
    }

    if (fwrite(default_contents, 1, strlen(default_contents), file) != strlen(default_contents)) {
        fclose(file);
        shell_print_warning("boot: write failed for %s", filename);
        shell_record_warningf("boot", "Write failed for %s", filename);
        remove(filename);
        return false;
    }

    fclose(file);
    ESP_LOGI(BOOT_TAG, "Generated default boot file: %s", filename);
    return true;
}

/* ========================================================================
 * DIRECTIVE HANDLERS
 * ======================================================================== */

static bool boot_handle_set(char *statement)
{
    char *equals;

    if (statement == NULL || *statement == '\0') {
        boot_warn_unknown("SET");
        return false;
    }

    equals = strchr(statement, '=');
    if (equals == NULL || equals == statement) {
        boot_warn_unknown("SET");
        return false;
    }

    *equals = '\0';
    statement = boot_trim(statement);
    if (statement[0] == '\0') {
        return false;
    }

    shell_env_set(statement, boot_trim(equals + 1));
    return true;
}

static bool boot_handle_path(const char *value)
{
    if (value == NULL || *value == '\0') {
        boot_warn_unknown("PATH");
        return false;
    }
    shell_env_set("PATH", value);
    return true;
}

static bool boot_handle_prompt(const char *value)
{
    if (value == NULL || *value == '\0') {
        boot_warn_unknown("PROMPT");
        return false;
    }
    shell_prompt_set_template(value);
    return true;
}

static bool boot_handle_echo(const char *value)
{
    if (value == NULL || *value == '\0') {
        boot_warn_unknown("ECHO");
        return false;
    }
    if (shell_text_equals_ignore_case(value, "ON")) {
        batch_set_default_echo(true);
        return true;
    }
    if (shell_text_equals_ignore_case(value, "OFF")) {
        batch_set_default_echo(false);
        return true;
    }
    boot_warn_unknown("ECHO");
    return false;
}

static bool boot_handle_rotate(const char *value)
{
    char cmd[BOOT_CMD_LEN];

    if (value == NULL || *value == '\0') {
        boot_warn_unknown("ROTATE");
        return false;
    }
    snprintf(cmd, sizeof(cmd), "rotate %s", value);
    boot_exec(cmd);
    return true;
}

/**
 * Apply the `RGB=` directive: set the WS2812 status LED at boot.
 *
 * The value is passed through to the `rgb` command with commas mapped to
 * argument separators, so all of these work:
 *   RGB=OFF
 *   RGB=255,0,0          (r,g,b)
 *   RGB=#00FF00
 *   RGB=rainbow,5        (effect[,speed])
 *   RGB=AUTO,ON|OFF
 */
static bool boot_handle_rgb(const char *value)
{
    char cmd[BOOT_CMD_LEN];
    char normalized[BOOT_CMD_LEN - 4];
    size_t i;

    if (value == NULL || *value == '\0') {
        boot_warn_unknown("RGB");
        return false;
    }
    for (i = 0; value[i] != '\0' && i < sizeof(normalized) - 1; i++) {
        normalized[i] = (value[i] == ',') ? ' ' : value[i];
    }
    normalized[i] = '\0';

    snprintf(cmd, sizeof(cmd), "rgb %s", normalized);
    boot_exec(cmd);
    return true;
}

static bool boot_handle_brightness(const char *value)
{
    char cmd[BOOT_CMD_LEN];

    if (value == NULL || *value == '\0') {
        boot_warn_unknown("BRIGHTNESS");
        return false;
    }
    snprintf(cmd, sizeof(cmd), "brightness %s", value);
    boot_exec(cmd);
    return true;
}

static bool boot_handle_display_power(const char *value)
{
    char cmd[BOOT_CMD_LEN];
    const char *state;

    if (value == NULL || *value == '\0') {
        boot_warn_unknown("DISPLAY_POWER");
        return false;
    }
    if (shell_text_equals_ignore_case(value, "ON")) {
        state = "on";
    } else if (shell_text_equals_ignore_case(value, "OFF")) {
        state = "off";
    } else if (shell_text_equals_ignore_case(value, "SLEEP")) {
        state = "sleep";
    } else {
        boot_warn_unknown("DISPLAY_POWER");
        return false;
    }
    snprintf(cmd, sizeof(cmd), "display power %s", state);
    boot_exec(cmd);
    return true;
}

/**
 * `DISPLAY_TIMEOUT=<seconds>` — turn the display off (backlight) after this
 * many seconds without user input; `0`/`OFF` disables. Applied through the
 * `power idle` command so validation is shared.
 */
static bool boot_handle_display_timeout(const char *value)
{
    char cmd[BOOT_CMD_LEN];
    char *end;
    long parsed;

    if (value == NULL || *value == '\0') {
        boot_warn_unknown("DISPLAY_TIMEOUT");
        return false;
    }
    if (shell_text_equals_ignore_case(value, "OFF")) {
        parsed = 0;
    } else {
        parsed = strtol(value, &end, 10);
        if (*end != '\0' || parsed < 0) {
            boot_warn_unknown("DISPLAY_TIMEOUT");
            return false;
        }
    }
    snprintf(cmd, sizeof(cmd), "power idle %ld", parsed);
    boot_exec(cmd);
    return true;
}

static bool boot_handle_volume(const char *value)
{
    char cmd[BOOT_CMD_LEN];

    if (value == NULL || *value == '\0') {
        boot_warn_unknown("VOLUME");
        return false;
    }
    snprintf(cmd, sizeof(cmd), "volume %s", value);
    boot_exec(cmd);
    return true;
}

static bool boot_handle_audio_output(const char *value)
{
    char cmd[BOOT_CMD_LEN];

    if (value == NULL || *value == '\0') {
        boot_warn_unknown("AUDIO_OUTPUT");
        return false;
    }
    snprintf(cmd, sizeof(cmd), "audio output %s", value);
    boot_exec(cmd);
    return true;
}

/**
 * CONFIG.SYS loadable-device registry (DOS DEVICE= feel, built-ins only).
 *
 * Binary drivers cannot load on this MCU (no dynamic linking by design), so
 * DEVICE= names a built-in device to bring up at boot. Supported today:
 *   DEVICE=USB   automount USB MSC drives as they arrive (u:/v:/w:/x:)
 * Anything else warns with the supported list; GPIO SPI-SD is deliberately
 * absent (no conflict-free SPI pins on either board - see PORTING.md).
 */
static bool boot_handle_device(const char *value)
{
    int slot;

    if (value == NULL || *value == '\0') {
        boot_warn_unknown("DEVICE");
        return false;
    }
    if (shell_text_equals_ignore_case(value, "USB")) {
        usb_msc_set_automount(true);
        /* Mount whatever is already attached; later arrivals automount on
         * the connect event. Quiet when no drive is present. */
        for (slot = 0; slot < P4_CONFIG_USB_MSC_MAX_DEVICES; slot++) {
            if (usb_msc_slot_connected(slot) && !usb_msc_slot_mounted(slot)) {
                usb_msc_mount_slot(slot);
            }
        }
        return true;
    }
    shell_transcript_append_text("  DEVICE: only DEVICE=USB is supported (u:/v:/w:/x: USB MSC drives)\n");
    /* No generic unknown-directive warning on top: the line above already
     * says exactly what is wrong (the dispatcher stays silent for DEVICE). */
    return false;
}

static bool boot_handle_gpio(char *statement)
{
    /* statement points past the leading "GPIO" whitespace. Format:
     *   "<n> = OUT [HIGH|LOW]"  (input direction is not exposed). */
    char *equals;
    char *end = NULL;
    long gpio_num;
    char *dir_str;
    char *level_str;
    char cmd[BOOT_CMD_LEN];

    while (*statement != '\0' && isspace((unsigned char)*statement)) {
        statement++;
    }
    gpio_num = strtol(statement, &end, 10);
    if (end == statement) {
        boot_warn_unknown("GPIO");
        return false;
    }

    /* The remaining text is " = <DIR> [LEVEL]". Split on '=': the token
     * before it is the pin (already read), the token after is the rest. */
    equals = strchr(end, '=');
    if (equals == NULL) {
        boot_warn_unknown("GPIO");
        return false;
    }
    *equals = '\0';
    level_str = boot_trim(equals + 1);   /* e.g. "OUT HIGH" */

    /* Split the direction expression into keyword + optional level. */
    {
        char *space = strchr(level_str, ' ');
        if (space != NULL) {
            *space = '\0';
            dir_str = level_str;
            level_str = boot_trim(space + 1);
        } else {
            dir_str = level_str;
            level_str = "";
        }
    }

    if (shell_text_equals_ignore_case(dir_str, "OUT") ||
        shell_text_equals_ignore_case(dir_str, "OUTPUT")) {
        int level = 1;
        if (level_str[0] != '\0') {
            if (shell_text_equals_ignore_case(level_str, "LOW") || strcmp(level_str, "0") == 0) {
                level = 0;
            } else if (!shell_text_equals_ignore_case(level_str, "HIGH") && strcmp(level_str, "1") != 0) {
                boot_warn_unknown("GPIO");
                return false;
            }
        }
        snprintf(cmd, sizeof(cmd), "gpio set %ld %d", gpio_num, level);
        boot_exec(cmd);
        return true;
    }

    if (shell_text_equals_ignore_case(dir_str, "IN") || shell_text_equals_ignore_case(dir_str, "INPUT")) {
        shell_print_muted("boot: GPIO %ld input direction not exposed by shell, skipped\n", gpio_num);
        return true;
    }

    boot_warn_unknown("GPIO");
    return false;
}

static bool boot_handle_usb_keyboard(const char *value)
{
    if (value == NULL || *value == '\0') {
        boot_warn_unknown("USB_KEYBOARD");
        return false;
    }
    if (shell_text_equals_ignore_case(value, "ON")) {
        usb_hid_keyboard_enable();
        return true;
    }
    if (shell_text_equals_ignore_case(value, "OFF")) {
        usb_hid_keyboard_disable();
        return true;
    }
    boot_warn_unknown("USB_KEYBOARD");
    return false;
}

static bool boot_handle_usb_mouse(const char *value)
{
    if (value == NULL || *value == '\0') {
        boot_warn_unknown("USB_MOUSE");
        return false;
    }
    if (shell_text_equals_ignore_case(value, "ON")) {
        usb_hid_mouse_enable();
        return true;
    }
    if (shell_text_equals_ignore_case(value, "OFF")) {
        usb_hid_mouse_disable();
        return true;
    }
    boot_warn_unknown("USB_MOUSE");
    return false;
}

static bool boot_handle_osk(const char *value)
{
    if (value == NULL || *value == '\0') {
        boot_warn_unknown("OSK");
        return false;
    }
    if (shell_text_equals_ignore_case(value, "ON")) {
        keyboard_show();
        return true;
    }
    if (shell_text_equals_ignore_case(value, "OFF")) {
        keyboard_hide();
        return true;
    }
    boot_warn_unknown("OSK");
    return false;
}

static bool boot_handle_header(const char *value)
{
    if (value == NULL || *value == '\0') {
        boot_warn_unknown("HEADER");
        return false;
    }
    if (shell_text_equals_ignore_case(value, "ON") ||
        shell_text_equals_ignore_case(value, "OFF")) {
        header_set_visible(shell_text_equals_ignore_case(value, "ON"));
        /* The UI is already built when CONFIG.SYS runs, so relayout now. */
        display_schedule_ui_rebuild();
        return true;
    }
    boot_warn_unknown("HEADER");
    return false;
}

static bool boot_handle_header_mode(const char *value)
{
    header_mode_t mode;

    if (!header_mode_parse(value, &mode)) {
        boot_warn_unknown("HEADER_MODE");
        return false;
    }
    header_set_mode(mode);
    return true;
}

static bool boot_handle_cursor(const char *value)
{
    if (value == NULL || *value == '\0') {
        boot_warn_unknown("CURSOR");
        return false;
    }
    if (shell_text_equals_ignore_case(value, "block")) {
        windows_input_cursor_style(true);
        return true;
    }
    if (shell_text_equals_ignore_case(value, "bar")) {
        windows_input_cursor_style(false);
        return true;
    }
    boot_warn_unknown("CURSOR");
    return false;
}

static bool boot_handle_cursor_blink(const char *value)
{
    char *end = NULL;
    long ms;

    if (value == NULL || *value == '\0') {
        boot_warn_unknown("CURSOR_BLINK");
        return false;
    }
    if (shell_text_equals_ignore_case(value, "off")) {
        windows_input_cursor_blink(0);
        return true;
    }
    ms = strtol(value, &end, 10);
    if (end == NULL || *end != '\0' || ms < 0 || ms > 2000) {
        boot_warn_unknown("CURSOR_BLINK");
        return false;
    }
    windows_input_cursor_blink((uint32_t)ms);
    return true;
}

static bool boot_handle_timezone(const char *value)
{
    if (value == NULL || *value == '\0') {
        return false;   /* empty = leave auto-detection in charge */
    }
    time_set_timezone(value);
    return true;
}

/* CONFIG.SYS `LOCALE=US|UK|DE|FR` (or a numeric country code): restore the
 * persisted locale at boot. The `locale` verb and `config LOCALE=` share the
 * same parser (locale_parse). */
static bool boot_handle_locale(const char *value)
{
    locale_id_t id;

    if (!locale_parse(value, &id)) {
        boot_warn_unknown("LOCALE");
        return false;
    }
    locale_set(id);
    return true;
}

static bool boot_handle_wifi_autoconnect(const char *value)
{
    if (value == NULL || *value == '\0') {
        boot_warn_unknown("WIFI_AUTOCONNECT");
        return false;
    }
    if (shell_text_equals_ignore_case(value, "ON")) {
        networking_wifi_set_boot_autoconnect(true);
        return true;
    }
    if (shell_text_equals_ignore_case(value, "OFF")) {
        networking_wifi_set_boot_autoconnect(false);
        return true;
    }
    boot_warn_unknown("WIFI_AUTOCONNECT");
    return false;
}

static bool boot_handle_bluetooth(const char *value)
{
    if (value == NULL || *value == '\0') {
        boot_warn_unknown("BLUETOOTH");
        return false;
    }
    if (shell_text_equals_ignore_case(value, "ON")) {
        boot_exec("bt enable");
        return true;
    }
    if (shell_text_equals_ignore_case(value, "OFF")) {
        /* No public disable once enabled; report and continue. */
        shell_print_muted("boot: BLUETOOTH=OFF has no effect once BLE is initialized\n");
        return true;
    }
    boot_warn_unknown("BLUETOOTH");
    return false;
}

static bool boot_handle_bt_advertise(const char *value)
{
    char cmd[BOOT_CMD_LEN];

    if (value == NULL || *value == '\0') {
        boot_warn_unknown("BT_ADVERTISE");
        return false;
    }
    snprintf(cmd, sizeof(cmd), "bluetooth advertise %s",
             shell_text_equals_ignore_case(value, "ON") ? "on" : "off");
    boot_exec(cmd);
    return true;
}

/** Apply an RSS directive through the `rss set` command, so the CONFIG.SYS
 *  spelling and the runtime command share one parser and one validation. */
static bool boot_handle_rss_key(const char *key, const char *value)
{
    char cmd[BOOT_CMD_LEN];

    if (value == NULL || *value == '\0') {
        boot_warn_unknown(key);
        return false;
    }
    snprintf(cmd, sizeof(cmd), "rss set %s %s", key, value);
    boot_exec(cmd);
    return true;
}

/* ========================================================================
 * PUBLIC ENTRY POINT
 * ======================================================================== */

/* STARTUP.INI one-shot boot apps: run in file order after AUTOEXEC.BAT
 * (boot privilege, pre-lock — like services, but foreground one-shots, NOT
 * supervised TSRs: no second supervisor, see components/batch/svc.c).
 * Unknown entries are skipped with one muted line (an app removed without
 * `startup remove` must not wedge the boot). */
static bool boot_startup_cb(const char *key, const char *value, void *ctx)
{
    (void)value;
    (void)ctx;
    if (key == NULL || key[0] == '\0') {
        return true;
    }
    if (!shell_app_known(key)) {
        shell_print_muted("boot: startup: no such app '%s' (skipped)\n", key);
        return true;
    }
    shell_transcript_appendf("boot: startup: running %s\n", key);
    (void)shell_launch_app(key);
    return true;
}

/** Run the STARTUP.INI one-shot apps (called from boot_script_apply). */
static void boot_run_startup_apps(void)
{
    (void)storage_ini_file_foreach("sd:/STARTUP.INI", boot_startup_cb, NULL);
}

/* CONFIG.SYS `LAUNCH_APP=` hook: ask once whether to run the app now. */
static void boot_offer_launch(const char *app)
{
    char answer[8];

    shell_transcript_appendf_ansi(SH_LBL "Boot:" SH_RST " run " SH_VAL "%s" SH_RST
                                  " now? (Y/N) ", app);
    if (shell_read_line(answer, sizeof(answer), P4_CONFIG_KEY_WAIT_TIMEOUT_MS) &&
        (shell_text_equals_ignore_case(answer, "y") ||
         shell_text_equals_ignore_case(answer, "yes"))) {
        shell_transcript_appendf_ansi("\n");
        (void)shell_launch_app(app);
    } else {
        shell_transcript_appendf_ansi("\n");
    }
}

/**
 * Apply CONFIG.SYS and run AUTOEXEC.BAT (plus the saved alias profile) with the
 * card mounted. Opens its own guarded session; the persistent mount makes the
 * nested begin a no-op that only re-caches the DMA buffer.
 */
static void boot_script_apply(void)
{
    shell_sd_session_t session;
    char path[64];
    FILE *file = NULL;
    unsigned int directive_count = 0;

    if (shell_sd_begin(&session) != ESP_OK) {
        return;
    }

    ESP_LOGI(BOOT_TAG, "Boot scripting: checking for CONFIG.SYS / AUTOEXEC.BAT");

    (void)boot_ensure_default_files();

    /* ---- Parse and apply CONFIG.SYS ---- */
    snprintf(path, sizeof(path), "%s/%s", BSP_SD_MOUNT_POINT, P4_CONFIG_BOOT_CONFIG_SYS_NAME);
    file = fopen(path, "r");
    if (file == NULL) {
        ESP_LOGI(BOOT_TAG, "No CONFIG.SYS to parse");
        goto run_autoexec;
    }

    char line[P4_CONFIG_BOOT_LINE_BYTES];

    while (fgets(line, sizeof(line), file) != NULL) {
        size_t len = strlen(line);
        char *trimmed;

        /* Strip trailing newline/carriage-return. */
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
            line[--len] = '\0';
        }

        trimmed = boot_trim(line);
        if (trimmed[0] == '\0' || trimmed[0] == ';' || boot_starts_with_ci(trimmed, "REM")) {
            continue;
        }

        if (directive_count >= P4_CONFIG_BOOT_MAX_DIRECTIVES) {
            shell_print_warning("boot: CONFIG.SYS directive limit (%u) reached, ignoring remaining lines",
                                P4_CONFIG_BOOT_MAX_DIRECTIVES);
            shell_record_warningf("boot", "CONFIG.SYS directive limit reached");
            break;
        }
        directive_count++;

        /* GPIO has no '='; dispatch before any '=' split. */
        if (boot_starts_with_ci(trimmed, "GPIO")) {
            char *cursor = trimmed + 4;
            while (*cursor != '\0' && isspace((unsigned char)*cursor)) {
                cursor++;
            }
            (void)boot_handle_gpio(cursor);
            continue;
        }

        /* SET is special: "SET name=value" — the keyword is "SET", the rest is
         * the assignment statement. Dispatch the whole remainder as one. */
        if (boot_starts_with_ci(trimmed, "SET ")) {
            (void)boot_handle_set(boot_trim(trimmed + 4));
            continue;
        }
        if (shell_text_equals_ignore_case(trimmed, "SET")) {
            boot_warn_unknown("SET");
            continue;
        }

        /* ECHO is special: "ECHO ON|OFF" (no '=') or "ECHO message". Dispatch
         * the remainder after "ECHO " so the argument is never lost. */
        if (boot_starts_with_ci(trimmed, "ECHO ")) {
            (void)boot_handle_echo(boot_trim(trimmed + 5));
            continue;
        }
        if (shell_text_equals_ignore_case(trimmed, "ECHO")) {
            batch_set_default_echo(true);   /* bare ECHO == echo on */
            continue;
        }

        /* Split everything else on its first '='. */
        {
            char *equals = strchr(trimmed, '=');
            char *value = NULL;

            if (equals != NULL && equals != trimmed) {
                *equals = '\0';
                value = boot_trim(equals + 1);
            }

            {
                char *keyword = boot_trim(trimmed);

                if (shell_text_equals_ignore_case(keyword, "ECHO")) {
                    (void)boot_handle_echo(value);
                } else if (boot_starts_with_ci(keyword, "PATH") && equals != NULL) {
                    (void)boot_handle_path(value);
                } else if (boot_starts_with_ci(keyword, "PROMPT")) {
                    (void)boot_handle_prompt(value);
                } else if (boot_starts_with_ci(keyword, "ROTATE")) {
                    (void)boot_handle_rotate(value);
                } else if (boot_starts_with_ci(keyword, "BRIGHTNESS")) {
                    (void)boot_handle_brightness(value);
                } else if (boot_starts_with_ci(keyword, "DISPLAY_TIMEOUT")) {
                    (void)boot_handle_display_timeout(value);
                } else if (boot_starts_with_ci(keyword, "DISPLAY_POWER") ||
                           (equals != NULL && strncasecmp(keyword, "DISPLAY", 7) == 0)) {
                    (void)boot_handle_display_power(value);
                } else if (boot_starts_with_ci(keyword, "VOLUME")) {
                    (void)boot_handle_volume(value);
                } else if (boot_starts_with_ci(keyword, "AUDIO_OUTPUT")) {
                    (void)boot_handle_audio_output(value);
                } else if (boot_starts_with_ci(keyword, "RGB")) {
                    (void)boot_handle_rgb(value);
                } else if (boot_starts_with_ci(keyword, "WIFI_SSID")) {
                    networking_wifi_set_boot_credentials(value != NULL ? value : "", "");
                } else if (boot_starts_with_ci(keyword, "WIFI_PASSWORD")) {
                    networking_wifi_set_boot_credentials("", value != NULL ? value : "");
                } else if (shell_text_equals_ignore_case(keyword, "WIFI")) {
                    if (shell_text_equals_ignore_case(value, "ON")) {
                        networking_wifi_set_boot_autoconnect(true);
                    } else if (shell_text_equals_ignore_case(value, "OFF")) {
                        networking_wifi_set_boot_autoconnect(false);
                    } else {
                        boot_warn_unknown("WIFI");
                    }
                } else if (boot_starts_with_ci(keyword, "WIFI_AUTOCONNECT")) {
                    (void)boot_handle_wifi_autoconnect(value);
                } else if (shell_text_equals_ignore_case(keyword, "BLUETOOTH")) {
                    (void)boot_handle_bluetooth(value);
                } else if (boot_starts_with_ci(keyword, "BT_ADVERTISE")) {
                    (void)boot_handle_bt_advertise(value);
                } else if (boot_starts_with_ci(keyword, "RSS_INTERVAL")) {
                    (void)boot_handle_rss_key("interval", value);
                } else if (boot_starts_with_ci(keyword, "RSS_AUTOPOLL")) {
                    (void)boot_handle_rss_key("autopoll", value);
                } else if (boot_starts_with_ci(keyword, "RSS_RETENTION")) {
                    (void)boot_handle_rss_key("retention", value);
                } else if (boot_starts_with_ci(keyword, "RSS_SAVEREAD")) {
                    (void)boot_handle_rss_key("saveread", value);
                } else if (boot_starts_with_ci(keyword, "USB_KEYBOARD")) {
                    (void)boot_handle_usb_keyboard(value);
                } else if (boot_starts_with_ci(keyword, "USB_MOUSE")) {
                    (void)boot_handle_usb_mouse(value);
                } else if (boot_starts_with_ci(keyword, "OSK")) {
                    (void)boot_handle_osk(value);
                } else if (boot_starts_with_ci(keyword, "LAUNCH_APP")) {
                    if (value != NULL && value[0] != '\0') {
                        snprintf(s_boot_launch_app, sizeof(s_boot_launch_app), "%s", value);
                    }
                } else if (boot_starts_with_ci(keyword, "HEADER_MODE")) {
                    (void)boot_handle_header_mode(value);
                } else if (boot_starts_with_ci(keyword, "HEADER")) {
                    (void)boot_handle_header(value);
                } else if (boot_starts_with_ci(keyword, "CURSOR_BLINK")) {
                    (void)boot_handle_cursor_blink(value);
                } else if (boot_starts_with_ci(keyword, "CURSOR")) {
                    (void)boot_handle_cursor(value);
                } else if (boot_starts_with_ci(keyword, "TIMEZONE")) {
                    (void)boot_handle_timezone(value);
                } else if (boot_starts_with_ci(keyword, "LOCALE")) {
                    (void)boot_handle_locale(value);
                } else if (shell_text_equals_ignore_case(keyword, "DEVICE")) {
                    (void)boot_handle_device(value);
                } else if (boot_starts_with_ci(keyword, "FILES") ||
                            boot_starts_with_ci(keyword, "BUFFERS") ||
                            boot_starts_with_ci(keyword, "LASTDRIVE") ||
                            boot_starts_with_ci(keyword, "DOS") ||
                            boot_starts_with_ci(keyword, "SHELL")) {
                    boot_warn_unknown(keyword);
                } else if (equals != NULL) {
                    /* Generic KEY=VALUE fallback: any unrecognized setting is
                     * applied as an environment variable, so CONFIG.SYS can
                     * carry project variables without a separate SET line. */
                    shell_env_set(keyword, value);
                } else {
                    boot_warn_unknown(keyword);
                }
            }
        }
    }

    fclose(file);
    file = NULL;

    ESP_LOGI(BOOT_TAG, "CONFIG.SYS processed (%u directives)", directive_count);

run_autoexec:
    /* ---- Run the alias profile (if present) ----
     * `alias /save` writes the alias table to this batch file, so persisting
     * the current macros and having them restored every boot needs no
     * AUTOEXEC.BAT edit. Safe when the file is absent. */
    snprintf(path, sizeof(path), "%s/%s", BSP_SD_MOUNT_POINT, P4_CONFIG_ALIAS_PROFILE);
    file = fopen(path, "r");
    if (file != NULL) {
        fclose(file);
        file = NULL;
        ESP_LOGI(BOOT_TAG, "Loading alias profile: %s", path);
        (void)shell_execute_batch_file(path, 0, NULL);
    }

    /* ---- Run the bind profile (if present) ----
     * `bind /save` writes the F-key table to this batch file, so persisted
     * bindings are restored every boot with no AUTOEXEC.BAT edit. Safe when
     * the file is absent. */
    snprintf(path, sizeof(path), "%s/%s", BSP_SD_MOUNT_POINT, P4_CONFIG_BIND_PROFILE);
    file = fopen(path, "r");
    if (file != NULL) {
        fclose(file);
        file = NULL;
        ESP_LOGI(BOOT_TAG, "Loading bind profile: %s", path);
        (void)shell_execute_batch_file(path, 0, NULL);
    }

    /* ---- Run AUTOEXEC.BAT ---- */
    snprintf(path, sizeof(path), "%s/%s", BSP_SD_MOUNT_POINT, P4_CONFIG_BOOT_AUTOEXEC_BAT_NAME);
    file = fopen(path, "r");
    if (file == NULL) {
        ESP_LOGI(BOOT_TAG, "No AUTOEXEC.BAT to run");
        goto boot_tail;
    }
    fclose(file);
    file = NULL;

    if (!P4_CONFIG_BOOT_RUN_ON_STARTUP) {
        ESP_LOGI(BOOT_TAG, "AUTOEXEC.BAT skipped (P4_CONFIG_BOOT_RUN_ON_STARTUP=0)");
        goto boot_tail;
    }

    ESP_LOGI(BOOT_TAG, "Running AUTOEXEC.BAT: %s", path);
    shell_transcript_appendf_ansi(SH_HEAD "Boot Script" SH_RST ": running " SH_PATH "%s" SH_RST "\n",
                                  P4_CONFIG_BOOT_AUTOEXEC_BAT_NAME);

    {
        esp_err_t result = shell_execute_batch_file(path, 0, NULL);

        if (result != ESP_OK) {
            shell_print_warning("boot: AUTOEXEC.BAT failed (%s, errorlevel=%d)", esp_err_to_name(result), batch_get_errorlevel());
            shell_record_warningf("boot", "AUTOEXEC.BAT failed: %s (errorlevel=%d)", esp_err_to_name(result), batch_get_errorlevel());
        } else if (batch_get_errorlevel() != 0) {
            shell_print_muted("boot: AUTOEXEC.BAT finished with errorlevel=%d\n", batch_get_errorlevel());
        }
    }

    /* Optional "offer to launch" hook: CONFIG.SYS `LAUNCH_APP=<app>` asks
     * once whether to run that installed .bat app now. */
    if (s_boot_launch_app[0] != '\0') {
        boot_offer_launch(s_boot_launch_app);
        s_boot_launch_app[0] = '\0';
    }

    /* One-shot startup apps (sd:/STARTUP.INI) after AUTOEXEC.BAT and the
     * LAUNCH_APP offer, before services: foreground apps with boot
     * privilege, pre-lock. */
    boot_run_startup_apps();

boot_tail:
    /* This tail runs on EVERY path - AUTOEXEC present or not, RUN_ON_STARTUP
     * on or off. An early return here used to skip the boot lock entirely,
     * so a card without AUTOEXEC.BAT booted unlocked. */

    /* Load the persisted security/owner state now that the card is mounted
     * (security_init left it at defaults so init never mounts the SD ahead of
     * the first-mount hook), then engage the boot lock it feeds. */
    security_load_saved();

    /* Resident services before the lock: autostart entries are boot
     * scripting (like AUTOEXEC.BAT above), so they launch with boot
     * privilege, not under the dispatcher lock. */
    batch_svc_boot();

    /* The interactive session starts locked when a passcode + BOOTLOCK are
     * configured. Boot scripting already ran, so CONFIG.SYS/AUTOEXEC are not
     * affected; recovery is deleting the SECURITY_* lines on the SD card. */
    security_engage_boot_lock();

    shell_sd_end(&session, "boot");
    ESP_LOGI(BOOT_TAG, "Boot scripting complete");
}

/** Short-lived task that applies the boot script off the SD-mounting task (the
 *  Wi-Fi event task), so a slow AUTOEXEC never blocks Wi-Fi event delivery. Its
 *  stack is internal because the script can run commands that touch flash/NVS. */
static void boot_script_task(void *arg)
{
    (void)arg;
    boot_script_apply();
    s_boot_script_handle = NULL;   /* signal boot_wait_script_idle() */
    vTaskDelete(NULL);
}

/**
 * Boot-time entry point: apply CONFIG.SYS / AUTOEXEC.BAT.
 *
 * The card and the ESP-Hosted C6 share the SDMMC controller, its DMA-capable
 * internal buffers, and the on-chip SD-IO LDO. This eager mount usually loses
 * while the C6 background bring-up is claiming them (ESP_ERR_NO_MEM), so the
 * script is deferred to the first SD mount, which the bring-up itself triggers
 * a moment later. Forcing the mount to win (retry/delay) starves the C6
 * bring-up, so the probe is a single attempt.
 */
void boot_run_startup(void)
{
    shell_sd_session_t probe;

    /* The eager mount is expected to lose the SDMMC/DMA/LDO race with the C6
     * bring-up and the card mounts a moment later (boot_on_sd_first_mount).
     * Silence the SDMMC/FATFS error logs for this one attempt and restore them
     * immediately, so the boot log does not show a mount failure that recovers
     * in the same breath. The hosted bring-up logs under different tags
     * (eh_ and sdmmc_common), so its diagnostics stay visible. */
    static const char *const probe_tags[] = {
        "sdmmc_cmd", "sdmmc_sd", "diskio_sdmmc", "vfs_fat_sdmmc",
    };
    esp_log_level_t saved_levels[sizeof(probe_tags) / sizeof(probe_tags[0])];
    size_t i;
    esp_err_t probe_result;

    for (i = 0; i < sizeof(probe_tags) / sizeof(probe_tags[0]); i++) {
        saved_levels[i] = esp_log_level_get(probe_tags[i]);
        esp_log_level_set(probe_tags[i], ESP_LOG_NONE);
    }

    probe_result = shell_sd_begin(&probe);

    for (i = 0; i < sizeof(probe_tags) / sizeof(probe_tags[0]); i++) {
        esp_log_level_set(probe_tags[i], saved_levels[i]);
    }

    if (probe_result == ESP_OK) {
        shell_sd_end(&probe, "boot");
        if (!s_boot_script_applied) {
            s_boot_script_applied = true;
            boot_script_apply();
        }
        return;
    }

    ESP_LOGI(BOOT_TAG, "Boot scripting deferred until the SD card first mounts");
}

void boot_wait_script_idle(void)
{
    /* The boot-script task runs AUTOEXEC.BAT on its own internal-stack task and
     * self-deletes. Its stack (and the internal/DMA it holds) is reclaimed by
     * the idle task only after the delete, which can overlap the C6 bring-up.
     * Wait (bounded) for it to finish so the ESP-Hosted transport starts on a
     * settled heap. Returns at once when no task is running. */
    for (int i = 0; i < 200 && s_boot_script_handle != NULL; i++) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    if (s_boot_script_handle == NULL) {
        /* Let the idle task reclaim the deleted task's stack before returning. */
        vTaskDelay(pdMS_TO_TICKS(30));
    }
}

/** True when a file does not exist (so the defaults should be generated). */
static bool boot_file_missing(const char *path)
{
    FILE *file = fopen(path, "r");

    if (file != NULL) {
        fclose(file);
        return false;
    }
    return true;
}

/**
 * Ensure CONFIG.SYS and AUTOEXEC.BAT exist on the SD card root, generating the
 * documented defaults when either is missing. Idempotent: an existing file is
 * never touched, so a user's own CONFIG.SYS is always preserved.
 *
 * Safe to call whenever the card is mounted (boot startup or after a runtime
 * first mount). Returns true when at least one file was generated.
 */
bool boot_ensure_default_files(void)
{
    char path[64];
    shell_sd_session_t session;
    bool generated = false;

    if (shell_sd_begin(&session) != ESP_OK) {
        return false;
    }

    snprintf(path, sizeof(path), "%s/%s", BSP_SD_MOUNT_POINT, P4_CONFIG_BOOT_CONFIG_SYS_NAME);
    if (boot_file_missing(path)) {
        generated |= boot_ensure_file(path, BOOT_CFG_DEFAULT);
    }

    snprintf(path, sizeof(path), "%s/%s", BSP_SD_MOUNT_POINT, P4_CONFIG_BOOT_AUTOEXEC_BAT_NAME);
    if (boot_file_missing(path)) {
        generated |= boot_ensure_file(path, BOOT_BAT_DEFAULT);
    }

    shell_sd_end(&session, "boot");
    return generated;
}

/**
 * First-mount callback registered by main: runs when the SD card mounts for
 * the first time this boot (at startup or when the user inserts a card and the
 * first SD command mounts it). Generates the default boot files when missing
 * and prints a short "SD card ready" welcome so the device feels intentional.
 */
void boot_on_sd_first_mount(void)
{
    bool generated = boot_ensure_default_files();

    /* The SD card is mounted here (unlike command_init time, when the mount
     * is lazy), so this is where the saved font choice restores. If the card
     * is not readable yet, re-arm the one-shot so the next mount retries
     * instead of skipping the restore for the whole boot. */
    if (!font_restore_saved()) {
        storage_sd_first_mount_reset();
    }

    /* Same moment: attach the CJK fallback tails (best-effort, silent when
     * NotoSansSC is absent). */
    font_attach_cjk();

    /* Restore the shell recall history (auto-save profile) now that the SD is
     * mounted and readable. */
    command_history_autoload();

    /* Load the TLS trust store from sd:/CERTS/ so httpget and c6ota can
     * verify peer certificates against user-provided CAs. Best-effort;
     * errors are logged but never block boot. */
    {
        esp_err_t tls_err = certs_load_sd_store();

        if (tls_err == ESP_OK) {
            shell_transcript_appendf_ansi(SH_LBL "TLS trust store loaded\n" SH_RST);
        }
    }

    if (generated) {
        shell_transcript_appendf_ansi(SH_OK "SD card ready (first run)" SH_RST " - created "
                                      SH_PATH "CONFIG.SYS" SH_RST " and " SH_PATH "AUTOEXEC.BAT" SH_RST ". "
                                      "Try: " SH_EXE "dir" SH_RST " | " SH_EXE "write" SH_RST " <file> <text> | "
                                      SH_EXE "type" SH_RST " <file> | " SH_EXE "edit" SH_RST " <file> | "
                                      SH_EXE "config" SH_RST "\n");
    } else {
        shell_transcript_appendf_ansi(SH_OK "SD card ready" SH_RST "\n");
    }
    shell_header_notify("SD card ready", P4_CONFIG_HEADER_NOTIFY_TIMEOUT_MS);
    shell_record_infof("boot", "SD card mounted for the first time this boot");

    /* If the eager boot probe lost the SDMMC race with the C6 bring-up
     * (expected on this board), this is where CONFIG.SYS/AUTOEXEC.BAT finally
     * run. The guard makes the eager-success path a no-op. By now the mount is
     * complete and the DMA scratch buffer is cached (boot_ensure_default_files
     * opened a nested session above), so a task started here is race-free. */
    if (!s_boot_script_applied) {
        s_boot_script_applied = true;
        if (xTaskCreate(boot_script_task,
                        "bootscript",
                        P4_CONFIG_BOOT_SCRIPT_TASK_STACK,
                        NULL,
                        tskIDLE_PRIORITY + 2,
                        &s_boot_script_handle) != pdPASS) {
            /* Fall back to inline execution on the mounting task. */
            boot_script_apply();
        }
    }
}
