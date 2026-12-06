/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file pim_today.c
 * @module pim
 * @layer leaf
 * @domain data
 * @provides merged, ordered agenda "today" panel over alarm + db owners
 * @status stable
 * @test tools/host_pim_gate.py
 * @hard-rule ai-context.md#module-layering-rules
 * @brief The one agenda "today" view: alarms (calendar) + tasks + notes.
 *
 * Collection reads only the existing owners: alarm_list() for calendar and
 * reminder entries, and the one db PIM store for tasks and notes. Rendering is
 * pure text with stable [M-PIM-*] markers, so a host gate can assert order and
 * content without a board. No second store and no second dispatcher.
 */

#include "pim.h"
#include "db.h"
#include "alarm.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------------
 * Row helpers (pure)
 * ------------------------------------------------------------------------ */

static void pim_today_add(pim_today_row_t *rows, int cap, int *count,
                          uint8_t kind, time_t when, uint32_t id,
                          const char *text)
{
    pim_today_row_t *row;

    if (*count >= cap) {
        return;
    }
    row = &rows[*count];
    memset(row, 0, sizeof(*row));
    row->kind = kind;
    row->when = when;
    row->id = id;
    snprintf(row->text, sizeof(row->text), "%s", text != NULL ? text : "");
    (*count)++;
}

/** Sort key: kind, then time (unscheduled last), then text. Stable order. */
static int pim_today_before(const pim_today_row_t *a, const pim_today_row_t *b)
{
    time_t wa = a->when > 0 ? a->when : (time_t)0x7fffffff;
    time_t wb = b->when > 0 ? b->when : (time_t)0x7fffffff;

    if (a->kind != b->kind) {
        return a->kind < b->kind;
    }
    if (wa != wb) {
        return wa < wb;
    }
    return strcmp(a->text, b->text) < 0;
}

static void pim_today_sort(pim_today_row_t *rows, int count)
{
    int i;
    int j;

    for (i = 1; i < count; i++) {
        pim_today_row_t key = rows[i];
        j = i - 1;
        while (j >= 0 && pim_today_before(&key, &rows[j])) {
            rows[j + 1] = rows[j];
            j--;
        }
        rows[j + 1] = key;
    }
}

/* ------------------------------------------------------------------------
 * Collection from the three existing owners
 * ------------------------------------------------------------------------ */

typedef struct {
    pim_today_row_t *rows;
    int cap;
    int count;
} pim_today_alarm_ctx_t;

static bool pim_today_alarm_cb(const alarm_event_t *event, void *ctx)
{
    pim_today_alarm_ctx_t *c = (pim_today_alarm_ctx_t *)ctx;
    char text[PIM_TODAY_TEXT_BYTES];

    if (event->flags & ALARM_FLAG_FIRED) {
        return true;
    }
    snprintf(text, sizeof(text), "%s", event->title);
    pim_today_add(c->rows, c->cap, &c->count, PIM_TODAY_ALARM,
                  event->when, event->id, text);
    return c->count < c->cap;
}

int pim_today_collect(pim_today_row_t *rows, int cap)
{
    pim_today_alarm_ctx_t actx;
    pim_task_t *tasks;
    char (*notes)[PIM_NOTE_TEXT_BYTES];
    int task_count = 0;
    int note_count = 0;
    int count = 0;
    int i;

    if (rows == NULL || cap <= 0) {
        return -1;
    }
    memset(&actx, 0, sizeof(actx));
    actx.rows = rows;
    actx.cap = cap;
    if (alarm_list(pim_today_alarm_cb, &actx) != ESP_OK) {
        return -1;
    }
    count = actx.count;

    tasks = malloc((size_t)cap * sizeof(*tasks));
    if (tasks == NULL) {
        return -1;
    }
    if (count < cap && pim_task_list(tasks, cap - count, &task_count) == ESP_OK) {
        for (i = 0; i < task_count && count < cap; i++) {
            time_t when = 0;
            char title[PIM_TODAY_TEXT_BYTES];

            if (tasks[i].due[0] != '\0') {
                (void)alarm_parse_datetime(tasks[i].due, "00:00", &when);
            }
            snprintf(title, sizeof(title), "%s%s", tasks[i].title,
                     tasks[i].done ? " [x]" : "");
            pim_today_add(rows, cap, &count, PIM_TODAY_TASK, when,
                          tasks[i].id, title);
        }
    }
    free(tasks);

    notes = malloc((size_t)cap * PIM_NOTE_TEXT_BYTES);
    if (notes == NULL) {
        return -1;
    }
    if (count < cap && pim_note_list(notes, cap - count, &note_count) == ESP_OK) {
        for (i = 0; i < note_count && count < cap; i++) {
            pim_today_add(rows, cap, &count, PIM_TODAY_NOTE, 0,
                          0, notes[i]);
        }
    }
    free(notes);

    pim_today_sort(rows, count);
    return count;
}

/* ------------------------------------------------------------------------
 * Pure render (one DOS panel, stable [M-PIM-*] markers)
 * ------------------------------------------------------------------------ */

/** Render a row time as HH:MM, or "-" when unscheduled. */
static void pim_today_when(time_t when, char *out, size_t out_size)
{
    struct tm tmv;

    if (when <= 0 || localtime_r(&when, &tmv) == NULL ||
        strftime(out, out_size, "%H:%M", &tmv) == 0) {
        snprintf(out, out_size, "-");
    }
}

void pim_today_render(const pim_today_row_t *rows, int count,
                      char *out, size_t out_size)
{
    const char *kinds[] = { "alarm", "task", "note" };
    char line[PIM_TODAY_TEXT_BYTES + 96];
    size_t used = 0;
    int i;

    if (out == NULL || out_size == 0) {
        return;
    }
    out[0] = '\0';
    snprintf(line, sizeof(line),
             "[M-PIM-TODAY] screen=TODAY panels=1 head=\"AGENDA / TODAY\" rows=%d\n",
             count);
    strncat(out, line, out_size - used - 1);
    used = strlen(out);
    for (i = 0; i < count && used + 1 < out_size; i++) {
        char when[16];
        const char *kind = (rows[i].kind < 3) ? kinds[rows[i].kind] : "item";

        pim_today_when(rows[i].when, when, sizeof(when));
        snprintf(line, sizeof(line),
                 "[M-PIM-TODAY-ROW] kind=%s when=%s id=%lu text=%s\n",
                 kind, when, (unsigned long)rows[i].id, rows[i].text);
        if (used + strlen(line) + 1 > out_size) {
            break;
        }
        strcat(out, line);
        used += strlen(line);
    }
    snprintf(line, sizeof(line), "[M-PIM-TODAY-END] rows=%d\n", count);
    if (used + strlen(line) + 1 <= out_size) {
        strcat(out, line);
    }
}

esp_err_t pim_today_text(char *out, size_t out_size)
{
    pim_today_row_t *rows;
    int count;

    if (out == NULL || out_size == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    rows = malloc((size_t)PIM_TODAY_MAX_ROWS * sizeof(*rows));
    if (rows == NULL) {
        return ESP_ERR_NO_MEM;
    }
    count = pim_today_collect(rows, PIM_TODAY_MAX_ROWS);
    if (count < 0) {
        free(rows);
        return ESP_FAIL;
    }
    pim_today_render(rows, count, out, out_size);
    free(rows);
    return ESP_OK;
}
