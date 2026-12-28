/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <wchar.h>

#include "esp_err.h"
#include "strutil.h"
#include "esp_intr_alloc.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "soc/soc_caps.h"
#include "usb/hid_host.h"
#include "usb/hid_usage_keyboard.h"
#include "usb/hid_usage_mouse.h"
#include "usb/msc_host.h"
#include "usb/msc_host_vfs.h"
#include "usb/usb_host.h"

#include "usb.h"
#include "usb_hid_layout.h"
#include "hid_type.h"
/* Leaf -> app is the correct direction (AGENTS.md layer order): the USB host
 * uses the app-owned stable slots after the ONE decoder produced a report. */
#include "../applib/applib_gamepad.h"
#include "../applib/applib_input.h"
#include "ansi.h"
#include "ansi_palette.h"
#include "audio.h"
#include "display.h"
#include "p4minishell_config.h"

/* ---- Backward-compatibility aliases ---- */
#define USB_HOST_LIB_TASK_STACK_BYTES   P4_CONFIG_USB_HOST_LIB_TASK_STACK
#define USB_EVENT_TASK_STACK_BYTES      P4_CONFIG_USB_EVENT_TASK_STACK
#define USB_DRIVER_TASK_STACK_BYTES     P4_CONFIG_USB_DRIVER_TASK_STACK
#define USB_EVENT_QUEUE_DEPTH           P4_CONFIG_USB_EVENT_QUEUE_DEPTH
#define USB_TEXT_BYTES                  P4_CONFIG_USB_TEXT_BYTES
#define USB_PATH_BYTES                  P4_CONFIG_USB_PATH_BYTES
#define USB_MSC_BASE_PATH               P4_CONFIG_USB_MSC_BASE_PATH
/* Tags used by the USB host library (managed espressif__usb sources compiled
 * into this component) for the HCD/hub bring-up errors silenced during the
 * transient boot-time retry window. */
#define USB_HCD_TAG                     "HUB"
#define USB_HOSTLIB_TAG                 "USB HOST"
#define USB_LIST_LIMIT                  P4_CONFIG_USB_LIST_LIMIT
#define USB_HID_REPORT_MAX_BYTES        P4_CONFIG_USB_HID_REPORT_MAX_BYTES
#define USB_KEYBOARD_KEYS               P4_CONFIG_USB_KEYBOARD_KEYS

/* USB HID key codes (standard USB HID usage table — not project-configurable) */
#define USB_HID_KEY_A 0x04
#define USB_HID_KEY_Z 0x1D
#define USB_HID_KEY_1 0x1E
#define USB_HID_KEY_9 0x26
#define USB_HID_KEY_0 0x27
#define USB_HID_KEY_ENTER 0x28
#define USB_HID_KEY_ESC 0x29
#define USB_HID_KEY_BACKSPACE 0x2A
#define USB_HID_KEY_TAB 0x2B
#define USB_HID_KEY_SPACE 0x2C
#define USB_HID_KEY_MINUS 0x2D
#define USB_HID_KEY_EQUAL 0x2E
#define USB_HID_KEY_LEFT_BRACE 0x2F
#define USB_HID_KEY_RIGHT_BRACE 0x30
#define USB_HID_KEY_BACKSLASH 0x31
#define USB_HID_KEY_SEMICOLON 0x33
#define USB_HID_KEY_APOSTROPHE 0x34
#define USB_HID_KEY_GRAVE 0x35
#define USB_HID_KEY_COMMA 0x36
#define USB_HID_KEY_PERIOD 0x37
#define USB_HID_KEY_SLASH 0x38
#define USB_HID_KEY_CAPS_LOCK 0x39
#define USB_HID_KEY_F1 0x3A
#define USB_HID_KEY_F12 0x45
#define USB_HID_KEY_PRINT_SCREEN 0x46
#define USB_HID_KEY_SCROLL_LOCK 0x47
#define USB_HID_KEY_PAUSE 0x48
#define USB_HID_KEY_INSERT 0x49
#define USB_HID_KEY_HOME 0x4A
#define USB_HID_KEY_PAGE_UP 0x4B
#define USB_HID_KEY_DELETE 0x4C
#define USB_HID_KEY_END 0x4D
#define USB_HID_KEY_PAGE_DOWN 0x4E
#define USB_HID_KEY_RIGHT 0x4F
#define USB_HID_KEY_LEFT 0x50
#define USB_HID_KEY_DOWN 0x51
#define USB_HID_KEY_UP 0x52
#define USB_HID_KEY_NUM_LOCK 0x53
#define USB_HID_KEY_KP_SLASH 0x54
#define USB_HID_KEY_KP_ASTERISK 0x55
#define USB_HID_KEY_KP_MINUS 0x56
#define USB_HID_KEY_KP_PLUS 0x57
#define USB_HID_KEY_KP_ENTER 0x58
#define USB_HID_KEY_KP_1 0x59
#define USB_HID_KEY_KP_9 0x61
#define USB_HID_KEY_KP_0 0x62
#define USB_HID_KEY_KP_PERIOD 0x63
#define USB_HID_MOD_LEFT_CTRL  0x01
#define USB_HID_MOD_LEFT_SHIFT 0x02
#define USB_HID_MOD_LEFT_ALT   0x04
#define USB_HID_MOD_LEFT_GUI   0x08
#define USB_HID_MOD_RIGHT_CTRL  0x10
#define USB_HID_MOD_RIGHT_SHIFT 0x20
#define USB_HID_MOD_RIGHT_ALT   0x40
#define USB_HID_MOD_RIGHT_GUI   0x80

typedef enum {
    USB_MODULE_EVENT_MSC_CONNECTED = 0,
    USB_MODULE_EVENT_MSC_DISCONNECTED,
    USB_MODULE_EVENT_HID_CONNECTED,
    USB_MODULE_EVENT_HID_INPUT,
    USB_MODULE_EVENT_HID_DISCONNECTED,
    USB_MODULE_EVENT_HID_TRANSFER_ERROR,
} usb_module_event_kind_t;

typedef struct {
    usb_module_event_kind_t kind;
    union {
        struct {
            uint8_t address;
        } msc_connected;
        struct {
            msc_host_device_handle_t handle;
        } msc_disconnected;
        struct {
            hid_host_device_handle_t handle;
        } hid_connected;
        struct {
            hid_host_device_handle_t handle;
            uint8_t proto;
            uint8_t data[USB_HID_REPORT_MAX_BYTES];
            size_t length;
        } hid_input;
        struct {
            hid_host_device_handle_t handle;
            uint8_t proto;
        } hid_interface;
    } data;
} usb_module_event_t;

typedef struct {
    bool attached;
    bool echo_enabled;
    bool input_seen;   /**< a key report has actually arrived (not just an
                            interface that enumerated, e.g. a gaming mouse's
                            macro-key collection) */
    hid_host_device_handle_t handle;
    hid_host_dev_params_t params;
} usb_hid_slot_t;

typedef struct {
    bool connected;
    bool connecting;   /**< enumeration in progress; keeps a second connect out */
    bool mounted;
    msc_host_device_handle_t device;
    msc_host_vfs_handle_t vfs_handle;
    msc_host_device_info_t info;
} usb_msc_state_t;

static SemaphoreHandle_t s_usb_lock;
static QueueHandle_t s_usb_event_queue;
static bool s_usb_initialized;
static bool s_usb_host_installed;
static bool s_usb_msc_driver_installed;
static bool s_usb_hid_driver_installed;
static TaskHandle_t s_usb_host_lib_task;
static TaskHandle_t s_usb_module_task;
static usb_msc_state_t s_usb_msc[P4_CONFIG_USB_MSC_MAX_DEVICES];
static bool s_usb_msc_automount;
static usb_hid_slot_t s_usb_keyboard;
static usb_hid_slot_t s_usb_mouse;
static usb_hid_slot_t s_usb_consumer;   /* HID consumer/media-key interface */
static usb_hid_slot_t s_usb_gamepad;    /* HID gamepad (report protocol) */
static usb_gamepad_layout_t s_gamepad_layout;
static unsigned s_gamepad_index = APP_GAMEPAD_MAX;
static hid_keyboard_input_report_boot_t s_prev_keyboard_report;
static int s_mouse_x;
static int s_mouse_y;
/* HID report bookkeeping: counters make a physical mouse verifiable from
 * `usb status` without the transcript, and the accumulators let the echo
 * coalesce 1 kHz report streams into at most 10 lines/second. All are
 * written from the USB module task only. */
static uint32_t s_mouse_ev_motion;
static uint32_t s_mouse_ev_left;
static uint32_t s_mouse_ev_right;
static uint32_t s_mouse_ev_wheel;
static int s_mouse_echo_acc_x;
static int s_mouse_echo_acc_y;
static int s_mouse_echo_acc_wheel;
static uint8_t s_mouse_echo_buttons;
static int64_t s_mouse_echo_last_us;
static usb_keyboard_input_cb_t s_keyboard_input_cb;

/** Minimum interval between coalesced motion echo lines (10 Hz). */
#define USB_MOUSE_ECHO_INTERVAL_US 100000

static usb_mouse_layout_t s_mouse_layout;
static usb_consumer_layout_t s_consumer_layout;
static uint16_t s_consumer_last_usage;
static uint32_t s_consumer_reports;
static uint16_t s_consumer_last_active;
static uint16_t s_consumer_history[8];
static int s_consumer_history_pos;
static uint8_t s_consumer_last_raw[8];
static size_t s_consumer_last_len;
static uint8_t s_consumer_desc[256];
static size_t s_consumer_desc_len;
static uint8_t s_mouse_last_buttons;
static int s_consumer_saved_volume = 50;
/* Copy of the connected mouse's report descriptor for the `usb mouse desc`
 * diagnostic (the driver's pointer is only valid while the device is open). */
static uint8_t s_mouse_desc[256];
static size_t s_mouse_desc_len;

static void usb_record_errorf(esp_err_t error, const char *format, ...)
{
    char buffer[USB_TEXT_BYTES];
    va_list args;

    va_start(args, format);
    vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    usb_host_record_error(error, buffer);
}

static void usb_record_warningf(const char *format, ...)
{
    char buffer[USB_TEXT_BYTES];
    va_list args;

    va_start(args, format);
    vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    usb_host_record_warning(buffer);
}

static void usb_record_infof(const char *format, ...)
{
    char buffer[USB_TEXT_BYTES];
    va_list args;

    va_start(args, format);
    vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    usb_host_record_info(buffer);
}

static void usb_emit_syncf(const char *format, ...)
{
    char buffer[512];
    va_list args;

    va_start(args, format);
    /* Route through ansi_vformat so SH_* palette macros in the format string
     * are converted to real SGR escapes — plain vsnprintf would leave the
     * @-specifiers literal on the transcript and UART. */
    ansi_vformat(buffer, sizeof(buffer), format, args);
    va_end(args);
    usb_host_transcript_append_text(buffer);
}

static void usb_emit_asyncf(const char *format, ...)
{
    char buffer[512];
    va_list args;

    va_start(args, format);
    vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    usb_host_schedule_transcript_append_text(buffer);
}

static void usb_notify_headerf(uint32_t timeout_ms, const char *format, ...)
{
    char buffer[160];
    va_list args;

    va_start(args, format);
    vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    usb_host_notify_header(buffer, timeout_ms);
}

static void usb_wide_to_ascii(const wchar_t *input, char *output, size_t output_size)
{
    size_t index = 0;

    if (output == NULL || output_size == 0) {
        return;
    }

    output[0] = '\0';
    if (input == NULL) {
        return;
    }

    while (input[index] != 0 && index + 1 < output_size) {
        wchar_t ch = input[index];
        output[index] = (ch >= 32 && ch <= 126) ? (char)ch : '?';
        index++;
    }

    output[index] = '\0';
}

static void usb_format_size(uint64_t size_bytes, char *output, size_t output_size)
{
    /* Integer-only: float printf pulls in _dtoa_r (see shell_sd_format_size). */
    static const char *units[] = {"B", "KiB", "MiB", "GiB"};
    static const uint64_t divisors[] = {1ULL, 1024ULL, 1024ULL * 1024ULL,
                                        1024ULL * 1024ULL * 1024ULL};
    size_t unit_index = 0;

    if (output == NULL || output_size == 0) {
        return;
    }

    while (unit_index + 1 < sizeof(units) / sizeof(units[0]) &&
           size_bytes >= divisors[unit_index + 1]) {
        unit_index++;
    }

    if (unit_index == 0) {
        snprintf(output, output_size, "%llu %s", (unsigned long long)size_bytes, units[unit_index]);
    } else {
        uint64_t divisor = divisors[unit_index];
        uint64_t whole = size_bytes / divisor;
        uint64_t tenth = ((size_bytes % divisor) * 10ULL + divisor / 2ULL) / divisor;
        if (tenth >= 10ULL) {
            whole += 1ULL;
            tenth = 0ULL;
        }
        snprintf(output, output_size, "%llu.%llu %s",
                 (unsigned long long)whole, (unsigned long long)tenth,
                 units[unit_index]);
    }
}

static const char *usb_entry_type(const struct stat *st)
{
    if (st == NULL) {
        return "UNKNOWN";
    }
    if (S_ISDIR(st->st_mode)) {
        return "DIR";
    }
    if (S_ISREG(st->st_mode)) {
        return "FILE";
    }
    return "OTHER";
}

static bool usb_keyboard_key_present(const uint8_t *keys, uint8_t key)
{
    size_t index;

    for (index = 0; index < USB_KEYBOARD_KEYS; index++) {
        if (keys[index] == key) {
            return true;
        }
    }
    return false;
}

static const char *usb_key_name(uint8_t key_code)
{
    switch (key_code) {
    case USB_HID_KEY_ENTER:      return "ENTER";
    case USB_HID_KEY_ESC:        return "ESC";
    case USB_HID_KEY_BACKSPACE:  return "BACKSPACE";
    case USB_HID_KEY_TAB:        return "TAB";
    case USB_HID_KEY_SPACE:      return "SPACE";
    case USB_HID_KEY_LEFT:       return "LEFT";
    case USB_HID_KEY_RIGHT:      return "RIGHT";
    case USB_HID_KEY_UP:         return "UP";
    case USB_HID_KEY_DOWN:       return "DOWN";
    case USB_HID_KEY_CAPS_LOCK:  return "CAPS";
    case USB_HID_KEY_INSERT:     return "INS";
    case USB_HID_KEY_HOME:       return "HOME";
    case USB_HID_KEY_PAGE_UP:    return "PGUP";
    case USB_HID_KEY_DELETE:     return "DEL";
    case USB_HID_KEY_END:        return "END";
    case USB_HID_KEY_PAGE_DOWN:  return "PGDN";
    case USB_HID_KEY_NUM_LOCK:   return "NUMLK";
    case USB_HID_KEY_PRINT_SCREEN: return "PRTSC";
    case USB_HID_KEY_SCROLL_LOCK:  return "SCRLK";
    case USB_HID_KEY_PAUSE:        return "PAUSE";
    default: return NULL;
    }
}

static bool usb_key_to_ascii(uint8_t key_code, uint8_t modifiers, char *character_out)
{
    const bool shifted = (modifiers & (USB_HID_MOD_LEFT_SHIFT | USB_HID_MOD_RIGHT_SHIFT)) != 0;

    if (character_out == NULL) {
        return false;
    }

    if (key_code >= USB_HID_KEY_A && key_code <= USB_HID_KEY_Z) {
        *character_out = (char)((shifted ? 'A' : 'a') + (key_code - USB_HID_KEY_A));
        return true;
    }

    if (key_code >= USB_HID_KEY_1 && key_code <= USB_HID_KEY_9) {
        if (shifted) {
            static const char shifted_nums[] = "!@#$%^&*(";
            *character_out = shifted_nums[key_code - USB_HID_KEY_1];
        } else {
            *character_out = (char)('1' + (key_code - USB_HID_KEY_1));
        }
        return true;
    }

    if (key_code == USB_HID_KEY_0) {
        *character_out = shifted ? ')' : '0';
        return true;
    }

    if (key_code == USB_HID_KEY_SPACE) {
        *character_out = ' ';
        return true;
    }

    if (key_code == USB_HID_KEY_MINUS) {
        *character_out = shifted ? '_' : '-';
        return true;
    }

    if (key_code == USB_HID_KEY_EQUAL) {
        *character_out = shifted ? '+' : '=';
        return true;
    }

    if (key_code == USB_HID_KEY_LEFT_BRACE) {
        *character_out = shifted ? '{' : '[';
        return true;
    }

    if (key_code == USB_HID_KEY_RIGHT_BRACE) {
        *character_out = shifted ? '}' : ']';
        return true;
    }

    if (key_code == USB_HID_KEY_BACKSLASH) {
        *character_out = shifted ? '|' : '\\';
        return true;
    }

    if (key_code == USB_HID_KEY_SEMICOLON) {
        *character_out = shifted ? ':' : ';';
        return true;
    }

    if (key_code == USB_HID_KEY_APOSTROPHE) {
        *character_out = shifted ? '"' : '\'';
        return true;
    }

    if (key_code == USB_HID_KEY_GRAVE) {
        *character_out = shifted ? '~' : '`';
        return true;
    }

    if (key_code == USB_HID_KEY_COMMA) {
        *character_out = shifted ? '<' : ',';
        return true;
    }

    if (key_code == USB_HID_KEY_PERIOD) {
        *character_out = shifted ? '>' : '.';
        return true;
    }

    if (key_code == USB_HID_KEY_SLASH) {
        *character_out = shifted ? '?' : '/';
        return true;
    }

    /* Keypad number keys */
    if (key_code >= USB_HID_KEY_KP_1 && key_code <= USB_HID_KEY_KP_9) {
        *character_out = (char)('1' + (key_code - USB_HID_KEY_KP_1));
        return true;
    }

    if (key_code == USB_HID_KEY_KP_0) {
        *character_out = '0';
        return true;
    }

    if (key_code == USB_HID_KEY_KP_PERIOD) {
        *character_out = '.';
        return true;
    }

    if (key_code == USB_HID_KEY_KP_SLASH) {
        *character_out = '/';
        return true;
    }

    if (key_code == USB_HID_KEY_KP_ASTERISK) {
        *character_out = '*';
        return true;
    }

    if (key_code == USB_HID_KEY_KP_MINUS) {
        *character_out = '-';
        return true;
    }

    if (key_code == USB_HID_KEY_KP_PLUS) {
        *character_out = '+';
        return true;
    }

    if (key_code == USB_HID_KEY_KP_ENTER) {
        *character_out = '\n';
        return true;
    }

    if (key_code == USB_HID_KEY_ENTER) {
        *character_out = '\n';
        return true;
    }

    if (key_code == USB_HID_KEY_TAB) {
        *character_out = '\t';
        return true;
    }

    if (key_code == USB_HID_KEY_BACKSPACE) {
        *character_out = '\b';
        return true;
    }

    if (key_code == USB_HID_KEY_ESC) {
        *character_out = 0x1B;  /* ESC */
        return true;
    }

    return false;
}

/* ---- Public API: full key mapping (exported for shell use) ---- */

const char *usb_key_name_full(uint8_t key_code)
{
    /* Check F1-F12 range */
    if (key_code >= USB_HID_KEY_F1 && key_code <= USB_HID_KEY_F12) {
        static char fname[4];
        snprintf(fname, sizeof(fname), "F%d", (int)(key_code - USB_HID_KEY_F1 + 1));
        return fname;
    }
    return usb_key_name(key_code);
}

bool usb_key_to_ascii_full(uint8_t key_code, uint8_t modifiers, char *out)
{
    return usb_key_to_ascii(key_code, modifiers, out);
}

static usb_hid_slot_t *usb_slot_for_proto(uint8_t proto)
{
    if (proto == HID_PROTOCOL_KEYBOARD) {
        return &s_usb_keyboard;
    }
    if (proto == HID_PROTOCOL_MOUSE) {
        return &s_usb_mouse;
    }
    return NULL;
}

static void usb_print_usage(void)
{
    usb_emit_syncf("Usage:\n");
    usb_emit_syncf("  usb status\n");
    usb_emit_syncf("  usb mount [N]\n");
    usb_emit_syncf("  usb ls [path]\n");
    usb_emit_syncf("  usb keyboard <on|off>\n");
    usb_emit_syncf("  usb mouse <on|off>\n");
    usb_emit_syncf("  usb mouse cursor <on|off>\n");
    usb_emit_syncf("  usb mouse click <on|off>\n");
    usb_emit_syncf("  usb mouse move <x> <y>\n");
    usb_emit_syncf("  usb mouse desc | layout\n");
    usb_emit_syncf("  usb media layout | desc\n");
    usb_emit_syncf("  usb mouse click [ms]\n");
    usb_emit_syncf("Paths: usb:/file.txt, usbN:/file.txt, /usbN/file.txt, or relative-to-/usb0\n");
}

static esp_err_t usb_resolve_path(const char *input, char *output, size_t output_size);
static void usb_msc_slot_base_path(int slot, char *out, size_t out_size);
static bool usb_msc_slot_valid(int slot);

static esp_err_t usb_resolve_path(const char *input, char *output, size_t output_size)
{
    int written;
    const char *source = input;

    if (output == NULL || output_size == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    if (source == NULL || source[0] == '\0') {
        source = USB_MSC_BASE_PATH;
    }

    if (strncmp(source, "usb:/", 5) == 0) {
        written = snprintf(output, output_size, "%s%s", USB_MSC_BASE_PATH, source + 4);
    } else if (strncmp(source, "usb", 3) == 0 && source[3] >= '0' && source[3] <= '9' &&
               source[4] == ':' && source[5] == '/') {
        /* usbN:/... selects slot N explicitly. */
        char base[32];
        int slot = source[3] - '0';

        if (!usb_msc_slot_valid(slot)) {
            output[0] = '\0';
            return ESP_ERR_INVALID_ARG;
        }
        usb_msc_slot_base_path(slot, base, sizeof(base));
        written = snprintf(output, output_size, "%s%s", base, source + 5);
    } else if (strcmp(source, USB_MSC_BASE_PATH) == 0 ||
               strncmp(source, USB_MSC_BASE_PATH "/", strlen(USB_MSC_BASE_PATH) + 1) == 0) {
        written = snprintf(output, output_size, "%s", source);
    } else if (source[0] == '/') {
        written = snprintf(output, output_size, "%s", source);
    } else {
        written = snprintf(output, output_size, "%s/%s", USB_MSC_BASE_PATH, source);
    }

    if (written < 0) {
        output[0] = '\0';
        return ESP_FAIL;
    }
    if ((size_t)written >= output_size) {
        output[0] = '\0';
        return ESP_ERR_INVALID_SIZE;
    }
    return ESP_OK;
}

static void usb_clear_hid_slot(usb_hid_slot_t *slot)
{
    if (slot != NULL) {
        memset(slot, 0, sizeof(*slot));
    }
}

/** VFS base path for an MSC slot: slot 0 is the configured base, later
 *  slots bump a trailing digit (/usb0 -> /usb1) so a retargeted base keeps
 *  working. */
static void usb_msc_slot_base_path(int slot, char *out, size_t out_size)
{
    size_t len;

    if (out == NULL || out_size == 0) {
        return;
    }
    snprintf(out, out_size, "%s", USB_MSC_BASE_PATH);
    if (slot <= 0) {
        return;
    }
    len = strlen(out);
    if (len > 0 && out[len - 1] >= '0' && out[len - 1] <= '9' &&
        slot >= 0 && slot <= 9) {
        out[len - 1] = (char)('0' + slot);
    } else if (slot >= 0 && slot <= 9) {
        snprintf(out, out_size, "%s%d", USB_MSC_BASE_PATH, slot);
    }
}

/** Slot index for a VFS path (/usbN/...), or -1. */
static int usb_msc_slot_for_vfs_path(const char *vfs_path)
{
    char base[32];
    int slot;

    if (vfs_path == NULL) {
        return -1;
    }
    for (slot = 0; slot < P4_CONFIG_USB_MSC_MAX_DEVICES; slot++) {
        size_t len;

        usb_msc_slot_base_path(slot, base, sizeof(base));
        len = strlen(base);
        if (strncmp(vfs_path, base, len) == 0 &&
            (vfs_path[len] == '\0' || vfs_path[len] == '/')) {
            return slot;
        }
    }
    return -1;
}

static bool usb_msc_slot_valid(int slot)
{
    return slot >= 0 && slot < P4_CONFIG_USB_MSC_MAX_DEVICES;
}

static void usb_msc_unmount_locked(usb_msc_state_t *slot_state)
{
    if (slot_state != NULL && slot_state->mounted && slot_state->vfs_handle != NULL) {
        esp_err_t error = msc_host_vfs_unregister(slot_state->vfs_handle);
        if (error != ESP_OK) {
            usb_record_warningf("USB MSC unmount warning: %s", esp_err_to_name(error));
        }
        slot_state->vfs_handle = NULL;
        slot_state->mounted = false;
    }
}

static void usb_queue_event(const usb_module_event_t *event)
{
    if (event == NULL || s_usb_event_queue == NULL) {
        return;
    }

    if (xQueueSend(s_usb_event_queue, event, 0) != pdTRUE) {
        usb_host_record_warning("USB event queue full");
    }
}

static void usb_hid_interface_callback(hid_host_device_handle_t hid_device_handle,
                                       const hid_host_interface_event_t event,
                                       void *arg)
{
    usb_module_event_t queued = { 0 };
    hid_host_dev_params_t params;

    (void)arg;
    if (hid_host_device_get_params(hid_device_handle, &params) != ESP_OK) {
        return;
    }

    if (event == HID_HOST_INTERFACE_EVENT_INPUT_REPORT) {
        size_t length = 0;

        queued.kind = USB_MODULE_EVENT_HID_INPUT;
        queued.data.hid_input.handle = hid_device_handle;
        queued.data.hid_input.proto = params.proto;
        if (hid_host_device_get_raw_input_report_data(hid_device_handle,
                                                      queued.data.hid_input.data,
                                                      sizeof(queued.data.hid_input.data),
                                                      &length) != ESP_OK) {
            return;
        }
        queued.data.hid_input.length = length;
        usb_queue_event(&queued);
        return;
    }

    if (event == HID_HOST_INTERFACE_EVENT_DISCONNECTED || event == HID_HOST_INTERFACE_EVENT_TRANSFER_ERROR) {
        queued.kind = event == HID_HOST_INTERFACE_EVENT_DISCONNECTED ?
            USB_MODULE_EVENT_HID_DISCONNECTED : USB_MODULE_EVENT_HID_TRANSFER_ERROR;
        queued.data.hid_interface.handle = hid_device_handle;
        queued.data.hid_interface.proto = params.proto;
        usb_queue_event(&queued);
    }
}

static void usb_msc_event_callback(const msc_host_event_t *event, void *arg)
{
    usb_module_event_t queued = { 0 };

    (void)arg;
    if (event == NULL) {
        return;
    }

    if (event->event == MSC_DEVICE_CONNECTED) {
        queued.kind = USB_MODULE_EVENT_MSC_CONNECTED;
        queued.data.msc_connected.address = event->device.address;
        usb_queue_event(&queued);
    } else if (event->event == MSC_DEVICE_DISCONNECTED) {
        queued.kind = USB_MODULE_EVENT_MSC_DISCONNECTED;
        queued.data.msc_disconnected.handle = event->device.handle;
        usb_queue_event(&queued);
    }
}

static void usb_hid_driver_callback(hid_host_device_handle_t hid_device_handle,
                                    const hid_host_driver_event_t event,
                                    void *arg)
{
    usb_module_event_t queued = { 0 };

    (void)arg;
    if (event != HID_HOST_DRIVER_EVENT_CONNECTED) {
        return;
    }

    queued.kind = USB_MODULE_EVENT_HID_CONNECTED;
    queued.data.hid_connected.handle = hid_device_handle;
    usb_queue_event(&queued);
}

static void usb_handle_keyboard_input_locked(const usb_module_event_t *event)
{
    hid_keyboard_input_report_boot_t report = { 0 };
    size_t index;

    if (event->data.hid_input.length < sizeof(report)) {
        return;
    }

    memcpy(&report, event->data.hid_input.data, sizeof(report));

    /* Route new key presses to the registered input callback (shell CLI injection).
     * Also detect key releases (keys in prev report but not current). */
    for (index = 0; index < USB_KEYBOARD_KEYS; index++) {
        uint8_t key_code = report.key[index];

        if (key_code == 0) {
            continue;
        }
        /* A key report, not just an enumerated interface: composite mice expose
         * a macro-key collection that never types, and it must not hide the
         * on-screen keyboard. Idle reports (all zeros) do not count either. */
        s_usb_keyboard.input_seen = true;

        /* New key press (not in previous report) */
        if (!usb_keyboard_key_present(s_prev_keyboard_report.key, key_code)) {
            if (s_keyboard_input_cb != NULL) {
                s_keyboard_input_cb(key_code, report.modifier.val, USB_KEY_EVENT_PRESS);
            }
        }
    }

    /* Detect key releases (in previous report but not current) */
    for (index = 0; index < USB_KEYBOARD_KEYS; index++) {
        uint8_t key_code = s_prev_keyboard_report.key[index];

        if (key_code == 0) {
            continue;
        }

        if (!usb_keyboard_key_present(report.key, key_code)) {
            if (s_keyboard_input_cb != NULL) {
                s_keyboard_input_cb(key_code, s_prev_keyboard_report.modifier.val, USB_KEY_EVENT_RELEASE);
            }
        }
    }

    /* Echo mode: print key names to transcript for debug */
    if (s_usb_keyboard.echo_enabled) {
        for (index = 0; index < USB_KEYBOARD_KEYS; index++) {
            uint8_t key_code = report.key[index];
            char character = '\0';
            const char *name;

            if (key_code == 0 || usb_keyboard_key_present(s_prev_keyboard_report.key, key_code)) {
                continue;
            }

            name = usb_key_name(key_code);
            if (usb_key_to_ascii(key_code, report.modifier.val, &character)) {
                usb_emit_asyncf("usb keyboard: %c\n", character);
            } else if (name != NULL) {
                usb_emit_asyncf("usb keyboard: %s\n", name);
            } else {
                usb_emit_asyncf("usb keyboard: key 0x%02X\n", key_code);
            }
        }
    }

    memcpy(&s_prev_keyboard_report, &report, sizeof(report));
}

static void usb_handle_mouse_input_locked(const usb_module_event_t *event)
{
    const uint8_t *data = event->data.hid_input.data;
    size_t length = event->data.hid_input.length;
    int dx = 0;
    int dy = 0;
    int wheel = 0;
    uint8_t buttons = 0;
    uint8_t report_id = 0;

    if (s_mouse_layout.valid) {
        if (length == 0) {
            return;
        }
        report_id = s_mouse_layout.has_report_id ? data[0] : 0u;
        if (!s_mouse_layout.has_report_id ||
            s_mouse_layout.x.report_id == report_id) {
            dx = (int)usb_hid_field_value(data, length, &s_mouse_layout.x);
            dy = (int)usb_hid_field_value(data, length, &s_mouse_layout.y);
        }
        if (!s_mouse_layout.has_report_id ||
            s_mouse_layout.buttons.report_id == report_id) {
            buttons = (uint8_t)(usb_hid_field_value(data, length,
                                                    &s_mouse_layout.buttons) & 0xFF);
        }
        if (s_mouse_layout.wheel.valid &&
            (!s_mouse_layout.has_report_id ||
             s_mouse_layout.wheel.report_id == report_id)) {
            wheel = (int)usb_hid_field_value(data, length, &s_mouse_layout.wheel);
        }
    } else {
        /* Boot protocol: buttons(1) + x(1) + y(1), optional wheel(1). */
        hid_mouse_input_report_boot_t report = { 0 };

        if (length < sizeof(report)) {
            return;
        }
        memcpy(&report, data, sizeof(report));
        dx = (int)report.x_displacement;
        dy = (int)report.y_displacement;
        buttons = report.buttons.val;
        s_mouse_last_buttons = buttons;
        if (length >= sizeof(report) + 1) {
            wheel = (int)(int8_t)data[sizeof(report)];
        }
    }
    s_mouse_last_buttons = buttons;

    /* Raw mouse events use the same one path as keys/touch/gamepads. */
    {
        tui_raw_input_event_t raw = {
            .kind = TUI_RAW_MOUSE,.source = TUI_RAW_SRC_USB,
            .code = buttons,.modifiers = (uint8_t)buttons,
            .pressed = (buttons & 0x01u) != 0,
            .dx = (int16_t)dx,.dy = (int16_t)dy,
        };
        app_raw_input_publish(&raw);
    }

    /* Scroll the transcript regardless of echo mode: one wheel notch moves the
     * view by the configured step, positive wheel scrolling up (negative delta
     * in the transcript convention). Routed through the app bridge so the LVGL
     * scroll runs on the LVGL task. */
    if (wheel != 0) {
        usb_host_scroll_transcript(-(int32_t)wheel * P4_CONFIG_TRANSCRIPT_SCROLL_STEP);
    }

    /* Shared cursor: motion + buttons feed the display pointer indev, which
     * self-gates (ignored unless cursor/click tracking is opted in). */
    display_mouse_report(dx, dy, buttons);

    /* Report counters: physical verification without the transcript (the echo
     * can be off and a 1 kHz stream is coalesced). Press edges, not levels, so
     * holding a button does not inflate the count. */
    {
        bool left_edge = (buttons & 0x01u) != 0 &&
                         !(s_mouse_echo_buttons & 0x01u);
        bool right_edge = (buttons & 0x02u) != 0 &&
                          !(s_mouse_echo_buttons & 0x02u);

        if (dx != 0 || dy != 0) {
            s_mouse_ev_motion++;
        }
        if (left_edge) {
            s_mouse_ev_left++;
        }
        if (right_edge) {
            s_mouse_ev_right++;
        }
        if (wheel != 0) {
            s_mouse_ev_wheel++;
        }
    }

    if (!s_usb_mouse.echo_enabled) {
        s_mouse_x += dx;
        s_mouse_y += dy;
        s_mouse_echo_buttons = buttons;
        return;
    }

    s_mouse_x += dx;
    s_mouse_y += dy;
    /* Coalesce: a 1 kHz gaming mouse used to append ~1000 transcript lines
     * per second, which buried the UI and could stall it. Motion is echoed at
     * most every 100 ms; button edges and wheel notches are immediate because
     * they are discrete events. */
    s_mouse_echo_acc_x += dx;
    s_mouse_echo_acc_y += dy;
    s_mouse_echo_acc_wheel += wheel;
    {
        bool button_change = buttons != s_mouse_echo_buttons;
        bool has_delta = s_mouse_echo_acc_x != 0 || s_mouse_echo_acc_y != 0 ||
                         s_mouse_echo_acc_wheel != 0;
        int64_t now = esp_timer_get_time();
        bool due = (now - s_mouse_echo_last_us) >= USB_MOUSE_ECHO_INTERVAL_US;

        s_mouse_echo_buttons = buttons;
        if (button_change || wheel != 0 || (due && has_delta)) {
            usb_emit_asyncf("usb mouse: X=%06d Y=%06d dx=%+d dy=%+d |%c|%c| wheel=%+d\n",
                            s_mouse_x,
                            s_mouse_y,
                            s_mouse_echo_acc_x,
                            s_mouse_echo_acc_y,
                            (buttons & 0x01u) ? 'o' : ' ',
                            (buttons & 0x02u) ? 'o' : ' ',
                            s_mouse_echo_acc_wheel);
            s_mouse_echo_acc_x = 0;
            s_mouse_echo_acc_y = 0;
            s_mouse_echo_acc_wheel = 0;
            s_mouse_echo_last_us = now;
        }
    }
}

/** Media keys (Consumer Page): volume, mute and transport. An array report
 *  carries the usage code; variable reports set one bit per usage. Act on the
 *  press edge only (the release reports 0), so holding a key does not spin. */
static void usb_handle_consumer_input_locked(const usb_module_event_t *event)
{
    uint16_t usage = usb_consumer_report_usage(event->data.hid_input.data,
                                               event->data.hid_input.length,
                                               &s_consumer_layout);
    int volume;

    s_consumer_reports++;
    s_consumer_last_len = event->data.hid_input.length < sizeof(s_consumer_last_raw)
                             ? event->data.hid_input.length
                             : sizeof(s_consumer_last_raw);
    memcpy(s_consumer_last_raw, event->data.hid_input.data, s_consumer_last_len);
    if (usage == s_consumer_last_usage) {
        return;
    }
    s_consumer_last_usage = usage;
    if (usage == 0) {
        return;
    }
    s_consumer_last_active = usage;
    s_consumer_history[s_consumer_history_pos++ % 8] = usage;

    switch (usage) {
    case 0x00E9:   /* Volume Increment */
    case 0x00EA:   /* Volume Decrement */
        volume = audio_get_volume() + (usage == 0x00E9 ? 5 : -5);
        if (volume < 0) volume = 0;
        if (volume > 100) volume = 100;
        (void)audio_set_volume(volume);
        usb_emit_asyncf("usb keyboard: volume %d%%\n", volume);
        usb_notify_headerf(2000, "Volume %d%%", volume);
        break;
    case 0x00E2:   /* Mute */
        volume = audio_get_volume();
        if (volume > 0) {
            s_consumer_saved_volume = volume;
            (void)audio_set_volume(0);
            usb_emit_asyncf("usb keyboard: mute\n");
            usb_notify_headerf(2000, "Mute");
        } else {
            int restored = s_consumer_saved_volume > 0
                               ? s_consumer_saved_volume : 50;

            (void)audio_set_volume(restored);
            usb_emit_asyncf("usb keyboard: unmute %d%%\n", restored);
            usb_notify_headerf(2000, "Volume %d%%", restored);
        }
        break;
    case 0x00CD:   /* Play/Pause */
        if (audio_busy()) {
            audio_stop();
            usb_emit_asyncf("usb keyboard: pause\n");
            usb_notify_headerf(2000, "Pause");
        } else {
            usb_emit_asyncf("usb keyboard: play (no media loaded)\n");
            usb_notify_headerf(2000, "Play: no media loaded");
        }
        break;
    case 0x00B0:
    case 0x00B3:
    case 0x00B4:
    case 0x00B5:
    case 0x00B6:
        usb_emit_asyncf("usb keyboard: media 0x%04X\n", (unsigned)usage);
        break;
    default:
        usb_emit_asyncf("usb keyboard: media 0x%04X\n", (unsigned)usage);
        break;
    }
}

/** One gamepad report path: the SAME decoder BLE uses, then the app-owned
 *  stable slot. A malformed report never creates a connected controller. */
static void usb_handle_gamepad_input_locked(const usb_module_event_t *event)
{
    app_gamepad_t state;
    uint8_t report_id = 0;

    if (s_gamepad_index >= APP_GAMEPAD_MAX) {
        return;
    }
    if (s_gamepad_layout.has_report_id) {
        if (event->data.hid_input.length == 0) {
            return;
        }
        report_id = event->data.hid_input.data[0];
        if (report_id != s_gamepad_layout.axis[0].report_id) {
            return;
        }
    }
    if (usb_gamepad_decode_report(event->data.hid_input.data,
                                  event->data.hid_input.length,
                                  &s_gamepad_layout, &state)) {
        app_gamepad_update(s_gamepad_index, &state);
    }
}

static void usb_module_task(void *arg)
{
    usb_module_event_t event;

    (void)arg;
    while (xQueueReceive(s_usb_event_queue, &event, portMAX_DELAY) == pdTRUE) {
        switch (event.kind) {
        case USB_MODULE_EVENT_MSC_CONNECTED: {
            char manufacturer[64];
            char product[64];
            char serial[64];
            char base[32];
            esp_err_t error;
            usb_msc_state_t *slot_state = NULL;
            int slot;

            if (xSemaphoreTake(s_usb_lock, portMAX_DELAY) != pdTRUE) {
                break;
            }

            /* Take the first free slot so several drives can mount at once
             * (/usb0..N). A reconnect installs fresh into whatever is free.
             * The lock is released before enumeration: msc_host_install_device()
             * does blocking SCSI transfers, and holding the module lock across
             * them would stall every other USB operation behind one slow stick. */
            for (slot = 0; slot < P4_CONFIG_USB_MSC_MAX_DEVICES; slot++) {
                if (s_usb_msc[slot].connected && s_usb_msc[slot].device != NULL) {
                    continue;
                }
                if (slot_state == NULL) {
                    slot_state = &s_usb_msc[slot];
                }
            }
            if (slot_state == NULL) {
                xSemaphoreGive(s_usb_lock);
                usb_record_warningf("USB MSC connect refused: all %d slots busy",
                                    (int)P4_CONFIG_USB_MSC_MAX_DEVICES);
                break;
            }
            if (slot_state->connecting) {
                xSemaphoreGive(s_usb_lock);
                break;
            }
            slot_state->connecting = true;
            slot = (int)(slot_state - s_usb_msc);
            xSemaphoreGive(s_usb_lock);

            error = msc_host_install_device(event.data.msc_connected.address, &slot_state->device);

            /* Re-take the lock: header_notify_queue is not internally locked,
             * so the notification and transcript paths stay serialized. */
            if (xSemaphoreTake(s_usb_lock, portMAX_DELAY) != pdTRUE) {
                break;
            }
            if (!slot_state->connecting) {
                /* Unplugged while enumerating; drop the result. */
                xSemaphoreGive(s_usb_lock);
                break;
            }
            if (error == ESP_OK) {
                slot_state->connected = true;
                slot_state->connecting = false;
                if (msc_host_get_device_info(slot_state->device, &slot_state->info) == ESP_OK) {
                    usb_wide_to_ascii(slot_state->info.iManufacturer, manufacturer, sizeof(manufacturer));
                    usb_wide_to_ascii(slot_state->info.iProduct, product, sizeof(product));
                    usb_wide_to_ascii(slot_state->info.iSerialNumber, serial, sizeof(serial));
                    usb_msc_slot_base_path(slot, base, sizeof(base));
                    usb_emit_asyncf("usb: MSC device connected VID=0x%04X PID=0x%04X %s %s%s%s at %s\n",
                                    slot_state->info.idVendor,
                                    slot_state->info.idProduct,
                                    manufacturer[0] != '\0' ? manufacturer : "<unknown>",
                                    product[0] != '\0' ? product : "<unnamed>",
                                    serial[0] != '\0' ? " sn=" : "",
                                    serial, base);
                    usb_notify_headerf(4500, "USB MSC connected");
                } else {
                    usb_msc_slot_base_path(slot, base, sizeof(base));
                    usb_emit_asyncf("usb: MSC device connected at %s\n", base);
                    usb_notify_headerf(4500, "USB MSC connected");
                }
                if (s_usb_msc_automount && !slot_state->mounted) {
                    xSemaphoreGive(s_usb_lock);
                    usb_msc_mount_slot(slot);
                    break;
                }
            } else {
                usb_record_errorf(error, "USB MSC install_device failed for address %u", (unsigned int)event.data.msc_connected.address);
                slot_state->connecting = false;
            }

            xSemaphoreGive(s_usb_lock);
            break;
        }
        case USB_MODULE_EVENT_MSC_DISCONNECTED: {
            int slot;

            if (xSemaphoreTake(s_usb_lock, portMAX_DELAY) != pdTRUE) {
                break;
            }
            for (slot = 0; slot < P4_CONFIG_USB_MSC_MAX_DEVICES; slot++) {
                if (s_usb_msc[slot].device == event.data.msc_disconnected.handle) {
                    usb_msc_unmount_locked(&s_usb_msc[slot]);
                    (void)msc_host_uninstall_device(s_usb_msc[slot].device);
                    memset(&s_usb_msc[slot], 0, sizeof(s_usb_msc[slot]));
                    usb_emit_asyncf("usb: MSC device disconnected\n");
                    usb_notify_headerf(4500, "USB MSC disconnected");
                    break;
                }
            }
            xSemaphoreGive(s_usb_lock);
            break;
        }
        case USB_MODULE_EVENT_HID_CONNECTED: {
            hid_host_device_config_t config = {
                .callback = usb_hid_interface_callback,
                .callback_arg = NULL,
            };
            hid_host_dev_params_t params;
            usb_hid_slot_t *slot;
            esp_err_t error;

            memset(&params, 0, sizeof(params));
            error = hid_host_device_get_params(event.data.hid_connected.handle, &params);
            if (error != ESP_OK) {
                usb_record_errorf(error, "USB HID get_params failed");
                break;
            }

            slot = usb_slot_for_proto(params.proto);
            if (slot == NULL && params.proto == HID_PROTOCOL_NONE) {
                /* Consumer-control interfaces (media keys) have no boot
                 * protocol, so their bInterfaceProtocol is 0. */
                slot = &s_usb_consumer;
            }
            if (slot == NULL) {
                usb_record_infof("USB HID interface connected with unsupported protocol %u", (unsigned int)params.proto);
                break;
            }
            /* Composite keyboards expose several interfaces (typing, media,
             * system control, NKRO). Claim one of each kind: opening every
             * interface exhausts the DWC endpoint/FIFO budget and one failure
             * can take the whole keyboard down. */
            if ((slot == &s_usb_keyboard && s_usb_keyboard.attached) ||
                (slot == &s_usb_mouse && s_usb_mouse.attached) ||
                (slot == &s_usb_consumer && s_usb_consumer.attached)) {
                usb_record_infof("USB HID duplicate interface ignored (protocol %u)",
                                 (unsigned int)params.proto);
                break;
            }

            error = hid_host_device_open(event.data.hid_connected.handle, &config);
            if (error != ESP_OK) {
                usb_record_errorf(error, "USB HID open failed for protocol %u", (unsigned int)params.proto);
                break;
            }

            /* Classify from the descriptor before starting: a media-key
             * interface can also advertise protocol KEYBOARD (1), and then it
             * would otherwise steal the typing keyboard's slot. */
            {
                size_t desc_len = 0;
                uint8_t *desc = hid_host_get_report_descriptor(
                    event.data.hid_connected.handle, &desc_len);
                usb_consumer_layout_t consumer;
                usb_gamepad_layout_t gamepad;

                usb_consumer_parse_layout(desc, desc_len, &consumer);
                usb_gamepad_parse_layout(desc, desc_len, &gamepad);
                if (slot == &s_usb_keyboard && s_usb_keyboard.attached &&
                    consumer.valid) {
                    slot = &s_usb_consumer;
                } else if (slot == &s_usb_consumer && !consumer.valid &&
                           gamepad.valid) {
                    /* Game pads declare no boot protocol; the ONE decoder says
                     * whether this is really a controller before we claim it.
                     * One USB slot is tracked here; BLE has its own path. */
                    unsigned index;

                    if (s_usb_gamepad.attached) {
                        usb_record_infof("USB gamepad interface already attached");
                        (void)hid_host_device_close(event.data.hid_connected.handle);
                        break;
                    }
                    index = app_gamepad_attach();

                    if (index >= APP_GAMEPAD_MAX) {
                        usb_record_warningf("USB gamepad refused: all %u slots busy",
                                            (unsigned)APP_GAMEPAD_MAX);
                        (void)hid_host_device_close(event.data.hid_connected.handle);
                        break;
                    }
                    s_gamepad_index = index;
                    s_gamepad_layout = gamepad;
                    slot = &s_usb_gamepad;
                } else if (params.proto == HID_PROTOCOL_NONE && !consumer.valid) {
                    usb_record_infof("USB HID interface with no known map (protocol 0 ignored)");
                    (void)hid_host_device_close(event.data.hid_connected.handle);
                    break;
                }
                if (slot == &s_usb_consumer) {
                    s_consumer_layout = consumer;
                    s_consumer_desc_len = desc_len < sizeof(s_consumer_desc)
                                              ? desc_len : sizeof(s_consumer_desc);
                    if (desc != NULL && s_consumer_desc_len > 0) {
                        memcpy(s_consumer_desc, desc, s_consumer_desc_len);
                    }
                    if (!consumer.valid) {
                        usb_record_warningf("USB media interface: consumer report map not decoded");
                    }
                }
            }

            if (params.sub_class == HID_SUBCLASS_BOOT_INTERFACE) {
                /* Boot protocol has no wheel byte and no report IDs. A mouse
                 * therefore runs report protocol and is decoded through its
                 * report descriptor; a media-key interface is not a boot device
                 * either. A keyboard keeps the boot layout, which is what its
                 * parser expects and is identical on every boot-capable
                 * keyboard. */
                hid_report_protocol_t requested =
                    (params.proto == HID_PROTOCOL_MOUSE ||
                     slot == &s_usb_consumer || slot == &s_usb_gamepad)
                        ? HID_REPORT_PROTOCOL_REPORT
                        : HID_REPORT_PROTOCOL_BOOT;

                error = hid_class_request_set_protocol(event.data.hid_connected.handle,
                                                       requested);
                if (error != ESP_OK) {
                    usb_record_warningf("USB HID protocol request failed for protocol %u: %s",
                                        (unsigned int)params.proto,
                                        esp_err_to_name(error));
                }
            }

            if (params.proto == HID_PROTOCOL_MOUSE) {
                size_t desc_len = 0;
                uint8_t *desc = hid_host_get_report_descriptor(
                    event.data.hid_connected.handle, &desc_len);

                usb_mouse_parse_layout(desc, desc_len, &s_mouse_layout);
                s_mouse_desc_len = desc_len < sizeof(s_mouse_desc)
                                       ? desc_len
                                       : sizeof(s_mouse_desc);
                if (desc != NULL && s_mouse_desc_len > 0) {
                    memcpy(s_mouse_desc, desc, s_mouse_desc_len);
                }
                if (!s_mouse_layout.valid) {
                    usb_record_warningf("USB mouse: report descriptor not decoded; "
                                        "using the boot layout (wheel unavailable)");
                } else {
                    usb_record_infof("USB mouse: descriptor decoded (report id=%u, wheel %u bits)",
                                     (unsigned int)s_mouse_layout.x.report_id,
                                     s_mouse_layout.wheel.valid
                                         ? (unsigned int)s_mouse_layout.wheel.bits
                                         : 0u);
                }
            }

            error = hid_host_device_start(event.data.hid_connected.handle);
            if (error != ESP_OK) {
                usb_record_errorf(error, "USB HID start failed for protocol %u", (unsigned int)params.proto);
                if (slot == &s_usb_gamepad && s_gamepad_index < APP_GAMEPAD_MAX) {
                    app_gamepad_detach(s_gamepad_index);
                    s_gamepad_index = APP_GAMEPAD_MAX;
                }
                (void)hid_host_device_close(event.data.hid_connected.handle);
                break;
            }

            /* A plugged mouse should work without commands. Motion tracking and
             * button-1 tap delivery are on by default; `usb mouse cursor off` /
             * `usb mouse click off` still turn either off for the session. */
            if (slot == &s_usb_mouse) {
                if (display_mouse_cursor_enable() == ESP_OK) {
                    usb_record_infof("USB mouse: cursor tracking enabled on attach");
                }
                if (display_mouse_click_enable() == ESP_OK) {
                    usb_record_infof("USB mouse: click delivery enabled on attach");
                }
            }

            if (xSemaphoreTake(s_usb_lock, portMAX_DELAY) != pdTRUE) {
                /* No handle recorded, so close it here or it leaks. */
                if (slot == &s_usb_gamepad && s_gamepad_index < APP_GAMEPAD_MAX) {
                    app_gamepad_detach(s_gamepad_index);
                    s_gamepad_index = APP_GAMEPAD_MAX;
                }
                (void)hid_host_device_stop(event.data.hid_connected.handle);
                (void)hid_host_device_close(event.data.hid_connected.handle);
                break;
            }
            slot->attached = true;
            slot->handle = event.data.hid_connected.handle;
            slot->params = params;
            if (slot == &s_usb_keyboard) {
                memset(&s_prev_keyboard_report, 0, sizeof(s_prev_keyboard_report));
            } else if (slot == &s_usb_mouse) {
                s_mouse_x = 0;
                s_mouse_y = 0;
            } else if (slot == &s_usb_gamepad) {
                s_consumer_last_usage = 0;
            } else {
                s_consumer_last_usage = 0;
            }
            usb_emit_asyncf("usb: HID %s connected%s\n",
                            slot == &s_usb_keyboard ? "keyboard"
                            : slot == &s_usb_mouse ? "mouse"
                            : slot == &s_usb_gamepad ? "gamepad"
                                                     : "media keys",
                            slot == &s_usb_gamepad ? " (report map decoded)" : "");
            usb_notify_headerf(3500,
                               slot == &s_usb_keyboard ? "USB keyboard connected"
                               : slot == &s_usb_mouse ? "USB mouse connected"
                               : slot == &s_usb_gamepad ? "USB gamepad connected"
                                                        : "USB media keys connected");
            xSemaphoreGive(s_usb_lock);
            break;
        }
        case USB_MODULE_EVENT_HID_INPUT:
            if (xSemaphoreTake(s_usb_lock, portMAX_DELAY) != pdTRUE) {
                break;
            }
            if (s_usb_consumer.attached &&
                event.data.hid_input.handle == s_usb_consumer.handle) {
                usb_handle_consumer_input_locked(&event);
            } else if (s_usb_keyboard.attached &&
                       event.data.hid_input.handle == s_usb_keyboard.handle) {
                usb_handle_keyboard_input_locked(&event);
            } else if (s_usb_mouse.attached &&
                       event.data.hid_input.handle == s_usb_mouse.handle) {
                usb_handle_mouse_input_locked(&event);
            } else if (s_usb_gamepad.attached &&
                       event.data.hid_input.handle == s_usb_gamepad.handle) {
                usb_handle_gamepad_input_locked(&event);
            }
            xSemaphoreGive(s_usb_lock);
            break;
        case USB_MODULE_EVENT_HID_DISCONNECTED:
            if (xSemaphoreTake(s_usb_lock, portMAX_DELAY) != pdTRUE) {
                break;
            }
            if (s_usb_keyboard.handle == event.data.hid_interface.handle) {
                (void)hid_host_device_stop(s_usb_keyboard.handle);
                (void)hid_host_device_close(s_usb_keyboard.handle);
                usb_clear_hid_slot(&s_usb_keyboard);
                memset(&s_prev_keyboard_report, 0, sizeof(s_prev_keyboard_report));
                usb_emit_asyncf("usb: HID keyboard disconnected\n");
                usb_notify_headerf(3500, "USB keyboard disconnected");
            }
            if (s_usb_mouse.handle == event.data.hid_interface.handle) {
                (void)hid_host_device_stop(s_usb_mouse.handle);
                (void)hid_host_device_close(s_usb_mouse.handle);
                usb_clear_hid_slot(&s_usb_mouse);
                memset(&s_mouse_layout, 0, sizeof(s_mouse_layout));
                s_mouse_desc_len = 0;
                s_mouse_x = 0;
                s_mouse_y = 0;
                usb_emit_asyncf("usb: HID mouse disconnected\n");
                usb_notify_headerf(3500, "USB mouse disconnected");
            }
            if (s_usb_gamepad.handle == event.data.hid_interface.handle) {
                (void)hid_host_device_stop(s_usb_gamepad.handle);
                (void)hid_host_device_close(s_usb_gamepad.handle);
                usb_clear_hid_slot(&s_usb_gamepad);
                memset(&s_gamepad_layout, 0, sizeof(s_gamepad_layout));
                if (s_gamepad_index < APP_GAMEPAD_MAX) {
                    app_gamepad_detach(s_gamepad_index);
                    s_gamepad_index = APP_GAMEPAD_MAX;
                }
                usb_emit_asyncf("usb: HID gamepad disconnected\n");
                usb_notify_headerf(3500, "USB gamepad disconnected");
            }
            if (s_usb_consumer.handle == event.data.hid_interface.handle) {
                (void)hid_host_device_stop(s_usb_consumer.handle);
                (void)hid_host_device_close(s_usb_consumer.handle);
                usb_clear_hid_slot(&s_usb_consumer);
                memset(&s_consumer_layout, 0, sizeof(s_consumer_layout));
                s_consumer_last_usage = 0;
                usb_emit_asyncf("usb: HID media keys disconnected\n");
                usb_notify_headerf(3500, "USB media keys disconnected");
            }
            xSemaphoreGive(s_usb_lock);
            break;
        case USB_MODULE_EVENT_HID_TRANSFER_ERROR:
            usb_record_warningf("USB HID transfer error on %s",
                                event.data.hid_interface.handle == s_usb_keyboard.handle
                                    ? "keyboard"
                                : event.data.hid_interface.handle == s_usb_mouse.handle
                                    ? "mouse"
                                    : "media keys");
            break;
        default:
            break;
        }
    }

    vTaskDeleteWithCaps(NULL);
}

static void usb_host_lib_task(void *arg)
{
    uint32_t event_flags;

    (void)arg;
    while (s_usb_host_installed) {
        if (usb_host_lib_handle_events(portMAX_DELAY, &event_flags) != ESP_OK) {
            continue;
        }
        if (event_flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) {
            usb_record_infof("USB host library reports no clients");
        }
        if (event_flags & USB_HOST_LIB_EVENT_FLAGS_ALL_FREE) {
            usb_record_infof("USB host library reports all devices freed");
        }
    }

    vTaskDeleteWithCaps(NULL);
}

static esp_err_t usb_install_host_stack(void)
{
#if SOC_USB_OTG_SUPPORTED
    const usb_host_config_t host_config = {
        .skip_phy_setup = false,
        .root_port_unpowered = false,
        .intr_flags = ESP_INTR_FLAG_LOWMED,
        .enum_filter_cb = NULL,
    };
    const msc_host_driver_config_t msc_config = {
        .create_backround_task = true,
        .task_priority = 5,
        .stack_size = USB_DRIVER_TASK_STACK_BYTES,
        .core_id = 0,
        .callback = usb_msc_event_callback,
        .callback_arg = NULL,
    };
    const hid_host_driver_config_t hid_config = {
        .create_background_task = true,
        .task_priority = 5,
        .stack_size = USB_DRIVER_TASK_STACK_BYTES,
        .core_id = 0,
        .callback = usb_hid_driver_callback,
        .callback_arg = NULL,
    };
    esp_err_t error;

    /* Idempotent per stage: a NO_MEM failure mid-way (the HCD root-hub install
     * needs a contiguous internal block that the boot-time Wi-Fi/ESP-Hosted
     * burst can transiently exhaust) leaves the earlier stages installed, so a
     * retry must resume rather than re-install them. */
    if (!s_usb_host_installed) {
        error = usb_host_install(&host_config);
        if (error != ESP_OK) {
            return error;
        }
        s_usb_host_installed = true;
    }

    if (!s_usb_msc_driver_installed) {
        error = msc_host_install(&msc_config);
        if (error != ESP_OK) {
            return error;
        }
        s_usb_msc_driver_installed = true;
    }

    if (!s_usb_hid_driver_installed) {
        error = hid_host_install(&hid_config);
        if (error != ESP_OK) {
            return error;
        }
        s_usb_hid_driver_installed = true;
    }

    /* The CDC-ACM serial driver (`usb userial`) is installed LAZILY on first
     * use, not here: a third class driver at boot adds a task stack plus
     * internal buffers that pushed the boot-time hosted-SDIO bring-up into
     * `sdmmc_allocate_aligned_buf: not enough mem` (the M38/O8 pattern).
     * userial_install_driver() is idempotent and the host stack is already up
     * by the time a `usb userial` command can run. */
    return ESP_OK;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

// USB module owns the full host stack bring-up and keeps main/main.c limited to orchestration plus shell dispatch.
// Existing boot, SD, Wi-Fi, Bluetooth, and c6ota behavior must remain unchanged; this module only adds new USB command-family behavior.
/* USB HID *device* typing is not wired on these boards: the USB-C port is
 * the USB-Serial/JTAG console and the USB-A port is the OTG host, so neither
 * can enumerate as a HID device. The sink is registered so the shared typing
 * API and `hid status` stay honest; a board with a USB OTG device port can
 * replace this function with a TinyUSB device keyboard. */
static esp_err_t usb_hid_type_text(const char *text)
{
    (void)text;
    return ESP_ERR_NOT_SUPPORTED;
}

void usb_init(void)
{
    esp_err_t error;

    hid_type_register("usb", usb_hid_type_text);
    if (s_usb_initialized) {
        return;
    }

    s_usb_lock = xSemaphoreCreateMutex();
    s_usb_event_queue = xQueueCreate(USB_EVENT_QUEUE_DEPTH, sizeof(usb_module_event_t));
    if (s_usb_lock == NULL || s_usb_event_queue == NULL) {
        usb_record_errorf(ESP_ERR_NO_MEM, "USB module initialization failed: queue or mutex allocation");
        /* Do not leak whichever handle did get created; a later usb_init()
         * must start from a clean slate. */
        if (s_usb_lock != NULL) {
            vSemaphoreDelete(s_usb_lock);
            s_usb_lock = NULL;
        }
        if (s_usb_event_queue != NULL) {
            vQueueDelete(s_usb_event_queue);
            s_usb_event_queue = NULL;
        }
        return;
    }

    /* Bring the stack and both tasks up, retrying as a unit: the HCD root-hub
     * install and the task stacks all need contiguous internal RAM that the
     * boot-time Wi-Fi/ESP-Hosted burst can transiently exhaust. Each stage is
     * idempotent, so a retry resumes where the previous attempt stopped. The
     * expected first-attempt failure is silenced for the retry window only and
     * the levels are restored afterwards, so a genuine HCD fault later still
     * reaches the log (and our own "install failed" report). */
    esp_log_level_t hub_level = esp_log_level_get(USB_HCD_TAG);
    esp_log_level_t host_level = esp_log_level_get(USB_HOSTLIB_TAG);
    esp_log_level_set(USB_HCD_TAG, ESP_LOG_NONE);
    esp_log_level_set(USB_HOSTLIB_TAG, ESP_LOG_NONE);

    for (int attempt = 0; ; attempt++) {
        error = usb_install_host_stack();

        if (error == ESP_OK && s_usb_host_lib_task == NULL) {
            /* PSRAM stack: keeps the boot-time internal-RAM peak lower (the USB
             * tasks never run with the flash cache disabled). */
            if (xTaskCreatePinnedToCoreWithCaps(usb_host_lib_task,
                                                "usb_host_lib",
                                                USB_HOST_LIB_TASK_STACK_BYTES,
                                                NULL,
                                                4,
                                                &s_usb_host_lib_task,
                                                0,
                                                MALLOC_CAP_SPIRAM) != pdPASS) {
                error = ESP_ERR_NO_MEM;
            }
        }

        if (error == ESP_OK && s_usb_module_task == NULL) {
            if (xTaskCreatePinnedToCoreWithCaps(usb_module_task,
                                                "usb_module",
                                                USB_EVENT_TASK_STACK_BYTES,
                                                NULL,
                                                4,
                                                &s_usb_module_task,
                                                0,
                                                MALLOC_CAP_SPIRAM) != pdPASS) {
                error = ESP_ERR_NO_MEM;
            }
        }

        if (error == ESP_OK) {
            break;
        }
        if (attempt >= P4_CONFIG_USB_INIT_RETRIES) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(P4_CONFIG_USB_INIT_RETRY_DELAY_MS));
    }

    esp_log_level_set(USB_HCD_TAG, hub_level);
    esp_log_level_set(USB_HOSTLIB_TAG, host_level);

    if (error != ESP_OK) {
        usb_record_errorf(error, "USB host stack install failed");
        return;
    }

    s_usb_initialized = true;
    usb_record_infof("USB host module initialized");
}

void usb_status(void)
{
    char capacity[32];
    char manufacturer[64];
    char product[64];
    char serial[64];

    if (!s_usb_initialized) {
        usb_emit_syncf("usb: host stack unavailable\n");
        return;
    }

    if (xSemaphoreTake(s_usb_lock, portMAX_DELAY) != pdTRUE) {
        usb_emit_syncf("usb: state unavailable\n");
        return;
    }

    usb_emit_syncf(SH_LBL "usb.host:" SH_RST " %s" SH_RST "\n", s_usb_host_installed ? "ready" : "not_ready");
    /* Values coloured inline so @-specifiers stay in the format string instead
     * of being passed as %s arguments (where they would render literally).
     * Slot 0 keeps the historical field names the suites assert on; extra
     * slots append numbered detail lines below. */
    usb_emit_syncf(SH_LBL "usb.msc:" SH_RST " " SH_LBL "connected=" SH_RST);
    if (s_usb_msc[0].connected) {
        usb_emit_syncf(SH_USB_UP "yes" SH_RST);
    } else {
        usb_emit_syncf(SH_USB_DOWN "no" SH_RST);
    }
    usb_emit_syncf(" " SH_LBL "mounted=" SH_RST);
    if (s_usb_msc[0].mounted) {
        usb_emit_syncf(SH_USB_UP "yes" SH_RST);
    } else {
        usb_emit_syncf(SH_USB_DOWN "no" SH_RST);
    }
    usb_emit_syncf(" " SH_LBL "path=" SH_RST SH_PATH "%s" SH_RST "\n", USB_MSC_BASE_PATH);
    if (s_usb_msc[0].connected) {
        usb_wide_to_ascii(s_usb_msc[0].info.iManufacturer, manufacturer, sizeof(manufacturer));
        usb_wide_to_ascii(s_usb_msc[0].info.iProduct, product, sizeof(product));
        usb_wide_to_ascii(s_usb_msc[0].info.iSerialNumber, serial, sizeof(serial));
        usb_format_size((uint64_t)s_usb_msc[0].info.sector_size * (uint64_t)s_usb_msc[0].info.sector_count,
                        capacity,
                        sizeof(capacity));
        usb_emit_syncf("usb.msc.vendor: 0x%04X\n", s_usb_msc[0].info.idVendor);
        usb_emit_syncf("usb.msc.product: 0x%04X\n", s_usb_msc[0].info.idProduct);
        usb_emit_syncf("usb.msc.name: %s %s\n",
                       manufacturer[0] != '\0' ? manufacturer : "<unknown>",
                       product[0] != '\0' ? product : "<unnamed>");
        if (serial[0] != '\0') {
            usb_emit_syncf("usb.msc.serial: %s\n", serial);
        }
        usb_emit_syncf("usb.msc.capacity: %s\n", capacity);
        usb_emit_syncf("usb.msc.sector_size: %u\n", (unsigned int)s_usb_msc[0].info.sector_size);
        usb_emit_syncf("usb.msc.sector_count: %u\n", (unsigned int)s_usb_msc[0].info.sector_count);
    }
    {
        int slot;

        for (slot = 1; slot < P4_CONFIG_USB_MSC_MAX_DEVICES; slot++) {
            if (s_usb_msc[slot].connected || s_usb_msc[slot].mounted) {
                char base[32];

                usb_msc_slot_base_path(slot, base, sizeof(base));
                usb_wide_to_ascii(s_usb_msc[slot].info.iManufacturer, manufacturer, sizeof(manufacturer));
                usb_wide_to_ascii(s_usb_msc[slot].info.iProduct, product, sizeof(product));
                usb_format_size((uint64_t)s_usb_msc[slot].info.sector_size *
                                (uint64_t)s_usb_msc[slot].info.sector_count,
                                capacity, sizeof(capacity));
                usb_emit_syncf("usb.msc%d: connected=%s mounted=%s path=%s %s %s %s\n",
                               slot,
                               s_usb_msc[slot].connected ? "yes" : "no",
                               s_usb_msc[slot].mounted ? "yes" : "no",
                               base,
                               manufacturer[0] != '\0' ? manufacturer : "<unknown>",
                               product[0] != '\0' ? product : "<unnamed>",
                               capacity);
            }
        }
    }
    /* Automount flag (CONFIG.SYS DEVICE=USB): additive line, the historical
     * usb.msc:/usb.hid.* field names above stay byte-identical for the suites. */
    usb_emit_syncf("usb.msc.automount: %s\n", s_usb_msc_automount ? "on" : "off");
    usb_emit_syncf("usb.hid.keyboard: attached=%s echo=%s\n",
                   s_usb_keyboard.attached ? "yes" : "no",
                   s_usb_keyboard.echo_enabled ? "on" : "off");
    usb_emit_syncf("usb.hid.keyboard.typed: %s\n",
                   (s_usb_keyboard.attached && s_usb_keyboard.input_seen)
                       ? "yes"
                       : "no");
    usb_emit_syncf("usb.hid.mouse: attached=%s echo=%s\n",
                   s_usb_mouse.attached ? "yes" : "no",
                   s_usb_mouse.echo_enabled ? "on" : "off");
    usb_emit_syncf("usb.hid.gamepad: attached=%s slot=%u axes=%u buttons=%s\n",
                   s_usb_gamepad.attached ? "yes" : "no",
                   s_gamepad_index < APP_GAMEPAD_MAX ? (unsigned)s_gamepad_index : 0u,
                   (unsigned)(s_gamepad_layout.valid ? 4u : 0u),
                   s_gamepad_layout.buttons.valid ? "yes" : "no");
    usb_emit_syncf("usb.hid.consumer: attached=%s map=%s last=0x%04X reports=%lu\n",
                   s_usb_consumer.attached ? "yes" : "no",
                   s_consumer_layout.valid
                       ? (s_consumer_layout.is_array ? "array" : "variable")
                       : "none",
                   (unsigned)s_consumer_last_usage,
                   (unsigned long)s_consumer_reports);
    {
        char raw[8 * 3 + 1];
        size_t used = 0;

        raw[0] = '\0';
        for (size_t i = 0; i < s_consumer_last_len && used + 4 < sizeof(raw); i++) {
            used = strutil_appendf(raw, sizeof(raw), used, "%02X ",
                                   s_consumer_last_raw[i]);
        }
        usb_emit_syncf("usb.hid.consumer.raw: len=%u %s\n",
                       (unsigned)s_consumer_last_len, raw);
        usb_emit_syncf("usb.hid.consumer.active: last=0x%04X history=",
                       (unsigned)s_consumer_last_active);
        for (int i = 0; i < 8; i++) {
            if (s_consumer_history[i] != 0) {
                usb_emit_syncf("0x%04X ", (unsigned)s_consumer_history[i]);
            }
        }
        usb_emit_syncf("\n");
    }
    /* Shared display pointer state (same switches as `bluetooth mouse
     * cursor|click`); position in native panel pixels. */
    {
        int32_t cursor_x = 0;
        int32_t cursor_y = 0;

        display_mouse_position(&cursor_x, &cursor_y);
        usb_emit_syncf("usb.hid.mouse.events: motion=%lu left=%lu right=%lu wheel=%lu\n",
                       (unsigned long)s_mouse_ev_motion,
                       (unsigned long)s_mouse_ev_left,
                       (unsigned long)s_mouse_ev_right,
                       (unsigned long)s_mouse_ev_wheel);
        usb_emit_syncf("usb.hid.mouse.ptr: cursor=%s click=%s x=%d y=%d last=0x%02X\n",
                       display_mouse_cursor_enabled() ? "on" : "off",
                       display_mouse_click_enabled() ? "on" : "off",
                       (int)cursor_x, (int)cursor_y, s_mouse_last_buttons);
    }

    xSemaphoreGive(s_usb_lock);
}

void usb_msc_mount_slot(int slot)
{
    esp_vfs_fat_mount_config_t mount_config = {
        .format_if_mount_failed = false,
        .max_files = 5,
        .allocation_unit_size = 0,
    };
    char base[32];
    esp_err_t error;

    if (!s_usb_initialized) {
        usb_emit_syncf("usb: host stack unavailable\n");
        return;
    }
    if (!usb_msc_slot_valid(slot)) {
        usb_emit_syncf("usb: no such device slot %d\n", slot);
        return;
    }

    if (xSemaphoreTake(s_usb_lock, portMAX_DELAY) != pdTRUE) {
        usb_emit_syncf("usb: state unavailable\n");
        return;
    }

    if (!s_usb_msc[slot].connected || s_usb_msc[slot].device == NULL) {
        xSemaphoreGive(s_usb_lock);
        usb_emit_syncf("usb: MSC drive %d not connected - insert and retry\n", slot);
        return;
    }

    usb_msc_slot_base_path(slot, base, sizeof(base));
    if (s_usb_msc[slot].mounted) {
        xSemaphoreGive(s_usb_lock);
        usb_emit_syncf("usb: MSC already mounted at %s\n", base);
        return;
    }

    error = msc_host_vfs_register(s_usb_msc[slot].device, base, &mount_config,
                                  &s_usb_msc[slot].vfs_handle);
    if (error == ESP_OK) {
        s_usb_msc[slot].mounted = true;
        xSemaphoreGive(s_usb_lock);
        usb_emit_syncf("usb: mounted %s\n", base);
        usb_notify_headerf(3500, "USB storage mounted");
        return;
    }

    xSemaphoreGive(s_usb_lock);
    usb_emit_syncf("usb: mount failed (%s)\n", esp_err_to_name(error));
    usb_record_errorf(error, "USB MSC mount failed");
}

void usb_msc_mount(void)
{
    usb_msc_mount_slot(0);
}

bool usb_msc_slot_connected(int slot)
{
    bool connected = false;

    if (!s_usb_initialized || !usb_msc_slot_valid(slot)) {
        return false;
    }
    if (xSemaphoreTake(s_usb_lock, portMAX_DELAY) == pdTRUE) {
        connected = s_usb_msc[slot].connected;
        xSemaphoreGive(s_usb_lock);
    }
    return connected;
}

bool usb_msc_slot_mounted(int slot)
{
    bool mounted = false;

    if (!s_usb_initialized || !usb_msc_slot_valid(slot)) {
        return false;
    }
    if (xSemaphoreTake(s_usb_lock, portMAX_DELAY) == pdTRUE) {
        mounted = s_usb_msc[slot].mounted;
        xSemaphoreGive(s_usb_lock);
    }
    return mounted;
}

bool usb_msc_get_geometry(int slot, uint32_t *sector_size_out,
                          uint32_t *sector_count_out, char *label_out,
                          size_t label_size)
{
    bool ok = false;

    if (sector_size_out != NULL) {
        *sector_size_out = 0;
    }
    if (sector_count_out != NULL) {
        *sector_count_out = 0;
    }
    if (label_out != NULL && label_size > 0) {
        label_out[0] = '\0';
    }
    if (!s_usb_initialized || !usb_msc_slot_valid(slot)) {
        return false;
    }
    if (xSemaphoreTake(s_usb_lock, portMAX_DELAY) == pdTRUE) {
        if (s_usb_msc[slot].connected && s_usb_msc[slot].info.sector_size != 0 &&
            s_usb_msc[slot].info.sector_count != 0) {
            char manufacturer[64];
            char product[64];

            if (sector_size_out != NULL) {
                *sector_size_out = s_usb_msc[slot].info.sector_size;
            }
            if (sector_count_out != NULL) {
                *sector_count_out = s_usb_msc[slot].info.sector_count;
            }
            if (label_out != NULL && label_size > 0) {
                usb_wide_to_ascii(s_usb_msc[slot].info.iManufacturer,
                                  manufacturer, sizeof(manufacturer));
                usb_wide_to_ascii(s_usb_msc[slot].info.iProduct,
                                  product, sizeof(product));
                snprintf(label_out, label_size, "%s %s",
                         manufacturer[0] != '\0' ? manufacturer : "USB",
                         product[0] != '\0' ? product : "disk");
            }
            ok = true;
        }
        xSemaphoreGive(s_usb_lock);
    }
    return ok;
}

const char *usb_msc_slot_path(int slot)
{
    static char bases[P4_CONFIG_USB_MSC_MAX_DEVICES][32];
    static bool ready[P4_CONFIG_USB_MSC_MAX_DEVICES];

    if (!usb_msc_slot_valid(slot)) {
        return NULL;
    }
    if (!ready[slot]) {
        usb_msc_slot_base_path(slot, bases[slot], sizeof(bases[slot]));
        ready[slot] = true;
    }
    return bases[slot];
}

void usb_msc_set_automount(bool enable)
{
    s_usb_msc_automount = enable;
}

bool usb_msc_get_automount(void)
{
    return s_usb_msc_automount;
}

void usb_msc_ls(const char *path)
{
    char resolved_path[USB_PATH_BYTES];
    struct stat st;
    DIR *dir;
    struct dirent *entry;
    esp_err_t error;
    size_t count = 0;

    if (!s_usb_initialized) {
        usb_emit_syncf("usb: host stack unavailable\n");
        return;
    }

    /* Automount the path's own slot so `usb ls v:/...` just works. */
    {
        char pre_path[USB_PATH_BYTES];
        int slot = -1;

        if (path != NULL) {
            if (usb_resolve_path(path, pre_path, sizeof(pre_path)) == ESP_OK) {
                slot = usb_msc_slot_for_vfs_path(pre_path);
            }
        }
        if (slot < 0) {
            slot = 0;
        }
        if (xSemaphoreTake(s_usb_lock, portMAX_DELAY) == pdTRUE) {
            bool needs_mount = usb_msc_slot_valid(slot) &&
                               s_usb_msc[slot].connected && !s_usb_msc[slot].mounted;
            xSemaphoreGive(s_usb_lock);
            if (needs_mount) {
                usb_msc_mount_slot(slot);
            }
        }
    }

    if (xSemaphoreTake(s_usb_lock, portMAX_DELAY) != pdTRUE) {
        usb_emit_syncf("usb: state unavailable\n");
        return;
    }
    {
        char slot_path[USB_PATH_BYTES];
        int slot = 0;

        /* Listings address one slot: resolve first so the mount check below
         * tests the same device the listing reads. */
        if (usb_resolve_path(path, slot_path, sizeof(slot_path)) == ESP_OK) {
            int found = usb_msc_slot_for_vfs_path(slot_path);

            if (found >= 0) {
                slot = found;
            }
        }
        if (!usb_msc_slot_valid(slot) || !s_usb_msc[slot].mounted) {
            xSemaphoreGive(s_usb_lock);
            usb_emit_syncf("usb: MSC drive not mounted\n");
            return;
        }
    }
    xSemaphoreGive(s_usb_lock);

    error = usb_resolve_path(path, resolved_path, sizeof(resolved_path));
    if (error != ESP_OK) {
        usb_emit_syncf("usb: invalid path\n");
        return;
    }

    if (stat(resolved_path, &st) != 0) {
        usb_emit_syncf("usb: path not found %s\n", resolved_path);
        return;
    }

    if (S_ISREG(st.st_mode)) {
        char size_text[32];

        usb_format_size((uint64_t)st.st_size, size_text, sizeof(size_text));
        usb_emit_syncf("usb: FILE %s (%s)\n", resolved_path, size_text);
        return;
    }

    dir = opendir(resolved_path);
    if (dir == NULL) {
        usb_emit_syncf("usb: failed to open %s (%s)\n", resolved_path, strerror(errno));
        return;
    }

    usb_emit_syncf("usb: listing %s\n", resolved_path);
    while ((entry = readdir(dir)) != NULL) {
        char child_path[USB_PATH_BYTES];
        struct stat child_stat;
        char size_text[32];

        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }

        if (++count > USB_LIST_LIMIT) {
            usb_emit_syncf("usb: listing truncated after %u entries\n", (unsigned int)USB_LIST_LIMIT);
            break;
        }

        if (snprintf(child_path, sizeof(child_path), "%s/%s", resolved_path, entry->d_name) >= (int)sizeof(child_path)) {
            usb_emit_syncf("usb: path too long for %s\n", entry->d_name);
            continue;
        }

        if (stat(child_path, &child_stat) != 0) {
            usb_emit_syncf("usb: OTHER %s\n", entry->d_name);
            continue;
        }

        if (S_ISDIR(child_stat.st_mode)) {
            usb_emit_syncf("usb: %s  %s (-)\n", usb_entry_type(&child_stat), entry->d_name);
        } else {
            usb_format_size((uint64_t)child_stat.st_size, size_text, sizeof(size_text));
            usb_emit_syncf("usb: %s %s (%s)\n", usb_entry_type(&child_stat), entry->d_name, size_text);
        }
    }

    closedir(dir);
}

void usb_hid_keyboard_enable(void)
{
    if (xSemaphoreTake(s_usb_lock, portMAX_DELAY) != pdTRUE) {
        usb_emit_syncf("usb: state unavailable\n");
        return;
    }

    s_usb_keyboard.echo_enabled = true;
    xSemaphoreGive(s_usb_lock);
    usb_emit_syncf("usb: keyboard echo on\n");
}

void usb_hid_keyboard_disable(void)
{
    if (xSemaphoreTake(s_usb_lock, portMAX_DELAY) != pdTRUE) {
        usb_emit_syncf("usb: state unavailable\n");
        return;
    }

    s_usb_keyboard.echo_enabled = false;
    xSemaphoreGive(s_usb_lock);
    usb_emit_syncf("usb: keyboard echo off\n");
}

void usb_hid_mouse_enable(void)
{
    if (xSemaphoreTake(s_usb_lock, portMAX_DELAY) != pdTRUE) {
        usb_emit_syncf("usb: state unavailable\n");
        return;
    }

    s_usb_mouse.echo_enabled = true;
    xSemaphoreGive(s_usb_lock);
    usb_emit_syncf("usb: mouse echo on\n");
}

void usb_hid_mouse_disable(void)
{
    if (xSemaphoreTake(s_usb_lock, portMAX_DELAY) != pdTRUE) {
        usb_emit_syncf("usb: state unavailable\n");
        return;
    }

    s_usb_mouse.echo_enabled = false;
    xSemaphoreGive(s_usb_lock);
    usb_emit_syncf("usb: mouse echo off\n");
}

/* Cursor/click switches are thin confirmations over the shared display
 * pointer state (single implementation in components/display, shared with
 * BLE): enabling without a mouse attached is allowed so the mode is ready
 * when one is plugged in. */
void usb_mouse_cursor_enable(void)
{
    if (display_mouse_cursor_enable() == ESP_OK) {
        usb_emit_syncf("usb: mouse cursor on\n");
    } else {
        usb_emit_syncf("usb: mouse cursor unavailable (display not ready)\n");
    }
}

void usb_mouse_cursor_disable(void)
{
    if (display_mouse_cursor_disable() == ESP_OK) {
        usb_emit_syncf("usb: mouse cursor off\n");
    } else {
        usb_emit_syncf("usb: mouse cursor unavailable (display not ready)\n");
    }
}

void usb_mouse_click_enable(void)
{
    if (display_mouse_click_enable() == ESP_OK) {
        usb_emit_syncf("usb: mouse click on\n");
    } else {
        usb_emit_syncf("usb: mouse click unavailable (display not ready)\n");
    }
}

void usb_mouse_click_disable(void)
{
    if (display_mouse_click_disable() == ESP_OK) {
        usb_emit_syncf("usb: mouse click off\n");
    } else {
        usb_emit_syncf("usb: mouse click unavailable (display not ready)\n");
    }
}

bool usb_is_connected(void)
{
    bool connected = false;

    if (!s_usb_initialized) {
        return false;
    }

    if (xSemaphoreTake(s_usb_lock, portMAX_DELAY) != pdTRUE) {
        return false;
    }

    connected = s_usb_keyboard.attached || s_usb_mouse.attached;
    if (!connected) {
        int slot;

        for (slot = 0; slot < P4_CONFIG_USB_MSC_MAX_DEVICES; slot++) {
            if (s_usb_msc[slot].connected) {
                connected = true;
                break;
            }
        }
    }
    xSemaphoreGive(s_usb_lock);
    return connected;
}

bool usb_is_mounted(void)
{
    bool mounted = false;

    if (!s_usb_initialized) {
        return false;
    }

    if (xSemaphoreTake(s_usb_lock, portMAX_DELAY) != pdTRUE) {
        return false;
    }

    {
        int slot;

        for (slot = 0; slot < P4_CONFIG_USB_MSC_MAX_DEVICES; slot++) {
            if (s_usb_msc[slot].mounted) {
                mounted = true;
                break;
            }
        }
    }
    xSemaphoreGive(s_usb_lock);
    return mounted;
}

bool usb_is_keyboard_attached(void)
{
    bool attached = false;

    if (!s_usb_initialized) {
        return false;
    }

    if (xSemaphoreTake(s_usb_lock, portMAX_DELAY) != pdTRUE) {
        return false;
    }

    attached = s_usb_keyboard.attached;
    xSemaphoreGive(s_usb_lock);
    return attached;
}

bool usb_is_mouse_attached(void)
{
    bool attached = false;

    if (!s_usb_initialized) {
        return false;
    }

    if (xSemaphoreTake(s_usb_lock, portMAX_DELAY) != pdTRUE) {
        return false;
    }

    attached = s_usb_mouse.attached;
    xSemaphoreGive(s_usb_lock);
    return attached;
}

bool usb_keyboard_input_seen(void)
{
    bool seen = false;

    if (!s_usb_initialized) {
        return false;
    }
    if (xSemaphoreTake(s_usb_lock, portMAX_DELAY) != pdTRUE) {
        return false;
    }
    seen = s_usb_keyboard.attached && s_usb_keyboard.input_seen;
    xSemaphoreGive(s_usb_lock);
    return seen;
}

void usb_register_keyboard_input_callback(usb_keyboard_input_cb_t cb)
{
    if (xSemaphoreTake(s_usb_lock, portMAX_DELAY) != pdTRUE) {
        return;
    }
    s_keyboard_input_cb = cb;
    xSemaphoreGive(s_usb_lock);
}

static void usb_mouse_print_layout(void)
{
    usb_emit_syncf("usb.mouse.layout: valid=%d has_report_id=%d desc_bytes=%u\n",
                   s_mouse_layout.valid ? 1 : 0,
                   s_mouse_layout.has_report_id ? 1 : 0,
                   (unsigned int)s_mouse_desc_len);
    usb_emit_syncf("  buttons: byte=%u bit=%u bits=%u rid=%u valid=%d\n",
                   (unsigned int)s_mouse_layout.buttons.byte,
                   (unsigned int)s_mouse_layout.buttons.bit,
                   (unsigned int)s_mouse_layout.buttons.bits,
                   (unsigned int)s_mouse_layout.buttons.report_id,
                   s_mouse_layout.buttons.valid ? 1 : 0);
    usb_emit_syncf("  x: byte=%u bit=%u bits=%u rid=%u valid=%d\n",
                   (unsigned int)s_mouse_layout.x.byte,
                   (unsigned int)s_mouse_layout.x.bit,
                   (unsigned int)s_mouse_layout.x.bits,
                   (unsigned int)s_mouse_layout.x.report_id,
                   s_mouse_layout.x.valid ? 1 : 0);
    usb_emit_syncf("  y: byte=%u bit=%u bits=%u rid=%u valid=%d\n",
                   (unsigned int)s_mouse_layout.y.byte,
                   (unsigned int)s_mouse_layout.y.bit,
                   (unsigned int)s_mouse_layout.y.bits,
                   (unsigned int)s_mouse_layout.y.report_id,
                   s_mouse_layout.y.valid ? 1 : 0);
    usb_emit_syncf("  wheel: byte=%u bit=%u bits=%u rid=%u valid=%d\n",
                   (unsigned int)s_mouse_layout.wheel.byte,
                   (unsigned int)s_mouse_layout.wheel.bit,
                   (unsigned int)s_mouse_layout.wheel.bits,
                   (unsigned int)s_mouse_layout.wheel.report_id,
                   s_mouse_layout.wheel.valid ? 1 : 0);
}

static void usb_mouse_print_descriptor(void)
{
    size_t pos;

    if (s_mouse_desc_len == 0) {
        usb_emit_syncf("usb.mouse.desc: no descriptor captured\n");
        return;
    }
    usb_emit_syncf("usb.mouse.desc: %u bytes\n", (unsigned int)s_mouse_desc_len);
    for (pos = 0; pos < s_mouse_desc_len; pos += 16) {
        char line[16 * 3 + 1];
        size_t used = 0;

        for (size_t i = 0; i < 16 && pos + i < s_mouse_desc_len; i++) {
            used = strutil_appendf(line, sizeof(line), used, "%02X ",
                                   s_mouse_desc[pos + i]);
        }
        usb_emit_syncf("  %s\n", line);
    }
}

static void usb_media_print_layout(void)
{
    usb_emit_syncf("usb.media.layout: attached=%d map=%s fields=%d reports=%lu last=0x%04X\n",
                   s_usb_consumer.attached ? 1 : 0,
                   s_consumer_layout.valid
                       ? (s_consumer_layout.is_array ? "array" : "variable")
                       : "none",
                   s_consumer_layout.count,
                   (unsigned long)s_consumer_reports,
                   (unsigned)s_consumer_last_usage);
    for (int i = 0; i < s_consumer_layout.count; i++) {
        const usb_consumer_field_t *f = &s_consumer_layout.fields[i];

        usb_emit_syncf("  f%d usage=0x%04X byte=%u bit=%u bits=%u rid=%u\n",
                       i, (unsigned)f->usage, (unsigned)f->byte, (unsigned)f->bit,
                       (unsigned)f->bits, (unsigned)f->report_id);
    }
}

static void usb_media_print_descriptor(void)
{
    if (s_consumer_desc_len == 0) {
        usb_emit_syncf("usb.media.desc: no descriptor captured\n");
        return;
    }
    usb_emit_syncf("usb.media.desc: %u bytes\n", (unsigned)s_consumer_desc_len);
    for (size_t pos = 0; pos < s_consumer_desc_len; pos += 16) {
        char line[16 * 3 + 1];
        size_t used = 0;

        for (size_t i = 0; i < 16 && pos + i < s_consumer_desc_len; i++) {
            used = strutil_appendf(line, sizeof(line), used, "%02X ",
                                   s_consumer_desc[pos + i]);
        }
        usb_emit_syncf("  %s\n", line);
    }
}

void usb_handle_command(char *command)
{
    char buffer[USB_PATH_BYTES];
    char *argv[6];
    int argc;

    if (command == NULL) {
        usb_print_usage();
        return;
    }

    snprintf(buffer, sizeof(buffer), "%s", command);
    argc = strutil_split_args(buffer, argv, 6);
    if (argc <= 1) {
        usb_status();
        usb_print_usage();
        return;
    }

    if (strutil_text_equals_ignore_case(argv[1], "status")) {
        usb_status();
        return;
    }

    if (strutil_text_equals_ignore_case(argv[1], "media")) {
        if (argc >= 3 && strutil_text_equals_ignore_case(argv[2], "desc")) {
            usb_media_print_descriptor();
        } else {
            usb_media_print_layout();
        }
        return;
    }

    if (strutil_text_equals_ignore_case(argv[1], "ls")) {
        usb_msc_ls(argc >= 3 ? argv[2] : NULL);
        return;
    }

    if (strutil_text_equals_ignore_case(argv[1], "mount")) {
        int slot = 0;

        if (argc >= 3) {
            char *end;
            long value = strtol(argv[2], &end, 10);

            if (end == argv[2] || *end != '\0' || !usb_msc_slot_valid((int)value)) {
                usb_emit_syncf("usb mount: device number must be 0-%d\n",
                               (int)P4_CONFIG_USB_MSC_MAX_DEVICES - 1);
                return;
            }
            slot = (int)value;
        }
        usb_msc_mount_slot(slot);
        return;
    }

    if (strutil_text_equals_ignore_case(argv[1], "keyboard")) {
        if (argc >= 3 && strutil_text_equals_ignore_case(argv[2], "on")) {
            usb_hid_keyboard_enable();
            return;
        }
        if (argc >= 3 && strutil_text_equals_ignore_case(argv[2], "off")) {
            usb_hid_keyboard_disable();
            return;
        }
        usb_print_usage();
        return;
    }

    if (strutil_text_equals_ignore_case(argv[1], "mouse")) {
        if (argc >= 3 && strutil_text_equals_ignore_case(argv[2], "desc")) {
            usb_mouse_print_descriptor();
            return;
        }
        if (argc >= 3 && strutil_text_equals_ignore_case(argv[2], "layout")) {
            usb_mouse_print_layout();
            return;
        }
        if (argc >= 3 && strutil_text_equals_ignore_case(argv[2], "on")) {
            usb_hid_mouse_enable();
            return;
        }
        if (argc >= 3 && strutil_text_equals_ignore_case(argv[2], "off")) {
            usb_hid_mouse_disable();
            return;
        }
        /* Cursor/click tracking shares one display-owned pointer indev
         * with BLE (`bluetooth mouse cursor|click` toggles the same
         * switches); both default off, wheel scroll always works. */
        if (argc >= 4 && strutil_text_equals_ignore_case(argv[2], "cursor")) {
            if (strutil_text_equals_ignore_case(argv[3], "on")) {
                usb_mouse_cursor_enable();
                return;
            }
            if (strutil_text_equals_ignore_case(argv[3], "off")) {
                usb_mouse_cursor_disable();
                return;
            }
        }
        if (argc >= 4 && strutil_text_equals_ignore_case(argv[2], "click")) {
            if (strutil_text_equals_ignore_case(argv[3], "on")) {
                usb_mouse_click_enable();
                return;
            }
            if (strutil_text_equals_ignore_case(argv[3], "off")) {
                usb_mouse_click_disable();
                return;
            }
        }
        /* Serial-harness cursor simulation: absolute placement plus a
         * synthesized click at the tracked position, driving the same
         * shared pointer indev (and transcript link hit-testing) as a real
         * HID mouse. Coordinates are native panel pixels, top-left origin. */
        if (argc >= 5 && strutil_text_equals_ignore_case(argv[2], "move")) {
            char *end_x = NULL;
            char *end_y = NULL;
            long x = strtol(argv[3], &end_x, 10);
            long y = strtol(argv[4], &end_y, 10);

            if (end_x == NULL || *end_x != '\0' || end_y == NULL ||
                *end_y != '\0' || x < 0 || y < 0) {
                usb_emit_syncf("usb: mouse move <x> <y> (native panel pixels)\n");
                return;
            }
            if (display_mouse_place((int32_t)x, (int32_t)y) == ESP_OK) {
                usb_emit_syncf("usb: mouse move %ld %ld\n", x, y);
            } else {
                usb_emit_syncf("usb: mouse move refused (turn `usb mouse cursor on` on first)\n");
            }
            return;
        }
        if (argc >= 3 && strutil_text_equals_ignore_case(argv[2], "click")) {
            /* `usb mouse click [ms]`: one synthesized click at the cursor
             * (`on`/`off` returned above, so anything left is a hold time
             * or a bare click defaulting to 80 ms). */
            char *end_ms = NULL;
            unsigned long ms = 80u;

            if (argc >= 4) {
                if (argv[3][0] == '\0') {
                    usb_emit_syncf("usb: mouse click [ms]\n");
                    return;
                }
                ms = strtoul(argv[3], &end_ms, 10);
                if (end_ms == NULL || *end_ms != '\0') {
                    usb_emit_syncf("usb: mouse click [ms]\n");
                    return;
                }
            }
            if (display_mouse_click_pulse((uint32_t)ms) == ESP_OK) {
                usb_emit_syncf("usb: mouse click\n");
            } else {
                usb_emit_syncf("usb: mouse click refused (turn `usb mouse click on` on first)\n");
            }
            return;
        }
        usb_print_usage();
        return;
    }

    usb_print_usage();
}