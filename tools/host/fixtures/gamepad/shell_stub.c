/* GATE-ONLY model of the ONE raw input path: bounded subscribers, one sink,
 * one publish function. Mirrors components/tui/tui_pane.c + shell.c. */
#include "shell.h"

#include <string.h>

static tui_raw_input_cb_t s_subs[TUI_RAW_INPUT_SUBSCRIBERS];
static void *s_ctx[TUI_RAW_INPUT_SUBSCRIBERS];
static bool s_used[TUI_RAW_INPUT_SUBSCRIBERS];
static tui_raw_input_cb_t s_sink;
static void *s_sink_ctx;
static int s_delivered;
static int s_events;
static tui_raw_input_event_t s_last;
static bool s_has_last;

static void dispatch(const tui_raw_input_event_t *event, void *ctx)
{
    (void)ctx;
    s_events++;
    if (event != NULL) {
        s_last = *event;
        s_has_last = true;
    }
    for (unsigned i = 0; i < TUI_RAW_INPUT_SUBSCRIBERS; i++) {
        if (s_used[i] && s_subs[i] != NULL) {
            s_subs[i](event, s_ctx[i]);
            s_delivered++;
        }
    }
}

void shell_raw_input_set_sink(tui_raw_input_cb_t sink, void *ctx)
{
    s_sink = sink;
    s_sink_ctx = (sink != NULL) ? ctx : NULL;
}

void shell_raw_input_publish(const tui_raw_input_event_t *event)
{
    if (event != NULL && s_sink != NULL) {
        s_sink(event, s_sink_ctx);
    }
}

bool shell_key_poll(char *key_out)
{
    (void)key_out;
    return false;
}

bool shell_event_poll(tui_raw_input_event_t *out)
{
    (void)out;
    return false;
}

bool tui_raw_input_subscribe(tui_raw_input_cb_t cb, void *ctx)
{
    if (cb == NULL) return false;
    for (unsigned i = 0; i < TUI_RAW_INPUT_SUBSCRIBERS; i++) {
        if (s_used[i] && s_subs[i] == cb) return false;
    }
    for (unsigned i = 0; i < TUI_RAW_INPUT_SUBSCRIBERS; i++) {
        if (!s_used[i]) {
            s_subs[i] = cb; s_ctx[i] = ctx; s_used[i] = true;
            shell_raw_input_set_sink(dispatch, NULL);
            return true;
        }
    }
    return false;
}

void tui_raw_input_unsubscribe(tui_raw_input_cb_t cb)
{
    unsigned remaining = 0;

    for (unsigned i = 0; i < TUI_RAW_INPUT_SUBSCRIBERS; i++) {
        if (s_used[i] && s_subs[i] == cb) {
            memset(&s_subs[i], 0, sizeof(s_subs[i]));
            s_ctx[i] = NULL;
            s_used[i] = false;
        }
        if (s_used[i]) remaining++;
    }
    if (remaining == 0) shell_raw_input_set_sink(NULL, NULL);
}

int gate_raw_delivered(const tui_raw_input_event_t *event)
{
    (void)event;
    return s_delivered;
}

int gate_raw_event_count(void) { return s_events; }

int gate_raw_last(tui_raw_input_event_t *out)
{
    if (!s_has_last) return 0;
    if (out != NULL) *out = s_last;
    return 1;
}

void gate_raw_reset(void)
{
    s_delivered = 0;
    s_events = 0;
    s_has_last = false;
}
