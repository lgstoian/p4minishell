/* GATE-ONLY stub of the shell raw-input surface: same types and contract as
 * components/shell/shell.h, with the real slot/dispatch logic in shell_stub.c.
 * The shipped shell.c/tui_pane.c are static-audited against this shape. */
#ifndef GAMEPAD_GATE_SHELL_H
#define GAMEPAD_GATE_SHELL_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    TUI_RAW_KEY = 0,
    TUI_RAW_MOUSE,
    TUI_RAW_TOUCH,
    TUI_RAW_HID,
    TUI_RAW_KIND_COUNT
} tui_raw_input_kind_t;

enum {
    TUI_RAW_SRC_UART = 0,
    TUI_RAW_SRC_USB,
    TUI_RAW_SRC_BLE,
    TUI_RAW_SRC_TOUCH,
    TUI_RAW_SRC_GAMEPAD,
    TUI_RAW_SRC_SYNTHETIC,
};

typedef struct {
    uint8_t kind;
    uint8_t source;
    uint16_t code;
    uint8_t modifiers;
    bool pressed;
    int16_t x;
    int16_t y;
    int16_t dx;
    int16_t dy;
} tui_raw_input_event_t;

typedef void (*tui_raw_input_cb_t)(const tui_raw_input_event_t *event, void *ctx);

#define TUI_RAW_INPUT_SUBSCRIBERS 4u

void shell_raw_input_set_sink(tui_raw_input_cb_t sink, void *ctx);
void shell_raw_input_publish(const tui_raw_input_event_t *event);
bool shell_key_poll(char *key_out);
bool shell_event_poll(tui_raw_input_event_t *out);
bool tui_raw_input_subscribe(tui_raw_input_cb_t cb, void *ctx);
void tui_raw_input_unsubscribe(tui_raw_input_cb_t cb);

/* Gate introspection, not part of the firmware API. */
int gate_raw_delivered(const tui_raw_input_event_t *event);
int gate_raw_event_count(void);
int gate_raw_last(tui_raw_input_event_t *out);
void gate_raw_reset(void);

#endif
