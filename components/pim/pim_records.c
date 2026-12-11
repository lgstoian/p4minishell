/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file pim_records.c
 * @module pim
 * @layer leaf
 * @domain data
 * @provides db-backed contacts / tasks / notes CRUD on the one PIM store
 * @status stable
 * @test tools/host_pim_gate.py
 * @hard-rule ai-context.md#module-layering-rules
 * @brief Personal records on the ONE db store, behind the `pim` verb.
 *
 * Contacts, tasks and notes are categories of a single named database
 * (PIM.DB): 0 contacts, 1 tasks, 2 notes. Payloads follow the shared
 * `k=v;k=v` convention read by db_field_get(); list capacities are supplied
 * by the caller and overflow is an explicit ESP_ERR_NO_MEM. This file only
 * delegates to db_* (a leaf below storage) - it never prints, never parses
 * commands and never opens a second store.
 */

#include "pim.h"
#include "db.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef P4_CONFIG_DB_RECORD_MAX_BYTES
#define P4_CONFIG_DB_RECORD_MAX_BYTES 4096
#endif

#ifndef P4_CONFIG_DB_KEY_BYTES
#define P4_CONFIG_DB_KEY_BYTES 32
#endif

/* ------------------------------------------------------------------------
 * Field sanitising / payload codecs (shared k=v convention)
 * ------------------------------------------------------------------------ */

/** Copy a value into @p out, replacing the k=v delimiters with spaces. */
static void pim_rec_clean(const char *value, char *out, size_t out_size)
{
    size_t i;

    if (out_size == 0) {
        return;
    }
    for (i = 0; value != NULL && value[i] != '\0' && i + 1 < out_size; i++) {
        char ch = value[i];
        out[i] = (ch == ';' || ch == '\n' || ch == '\r' || ch == '|' ||
                  ch == '=') ? ' ' : ch;
    }
    out[i] = '\0';
}

/**
 * Build an index-safe record key. INDEX.TXT stores `id cat flags key size`
 * space-separated, so a space in a key would split the line: the `k=v`
 * delimiters are replaced with spaces and runs of whitespace with '_'
 * (the payload keeps the original value). Public (pim.h) because every PIM
 * db write path must use it - a vCard FN containing a space used to land in
 * the index verbatim and vanish from count/find (bugs.md V29).
 */
void pim_db_key(const char *value, char *out, size_t out_size)
{
    size_t i;

    pim_rec_clean(value, out, out_size);
    for (i = 0; out[i] != '\0'; i++) {
        if (out[i] == ' ') {
            out[i] = '_';
        }
    }
}

/** Build a contact payload. The scratch buffers keep snprintf arguments clean. */
static void pim_contact_payload(const pim_contact_t *c, char *buf, size_t cap)
{
    char name[PIM_CONTACT_NAME_BYTES];
    char phone[PIM_CONTACT_PHONE_BYTES];
    char mail[PIM_CONTACT_MAIL_BYTES];
    char org[PIM_CONTACT_ORG_BYTES];
    char note[PIM_CONTACT_NOTE_BYTES];

    pim_rec_clean(c->name, name, sizeof(name));
    pim_rec_clean(c->phone, phone, sizeof(phone));
    pim_rec_clean(c->email, mail, sizeof(mail));
    pim_rec_clean(c->org, org, sizeof(org));
    pim_rec_clean(c->note, note, sizeof(note));
    snprintf(buf, cap, "name=%s;phone=%s;email=%s;org=%s;note=%s",
             name, phone, mail, org, note);
}

/** Parse a contact payload (missing fields stay empty). */
static void pim_contact_from_payload(pim_contact_t *c, const char *payload)
{
    memset(c, 0, sizeof(*c));
    (void)db_field_get(payload, "name", c->name, sizeof(c->name));
    (void)db_field_get(payload, "phone", c->phone, sizeof(c->phone));
    (void)db_field_get(payload, "email", c->email, sizeof(c->email));
    (void)db_field_get(payload, "org", c->org, sizeof(c->org));
    (void)db_field_get(payload, "note", c->note, sizeof(c->note));
}

/** Build a task payload. */
static void pim_task_payload(const pim_task_t *t, char *buf, size_t cap)
{
    char title[PIM_TASK_TITLE_BYTES];
    char due[PIM_TASK_DUE_BYTES];

    pim_rec_clean(t->title, title, sizeof(title));
    pim_rec_clean(t->due, due, sizeof(due));
    snprintf(buf, cap, "title=%s;due=%s;pri=%u;done=%u",
             title, due, (unsigned)t->priority, t->done ? 1u : 0u);
}

/** Parse a task payload (clamped priority, done from the 0/1 flag). */
static void pim_task_from_payload(pim_task_t *t, const char *payload)
{
    char value[16];

    memset(t, 0, sizeof(*t));
    (void)db_field_get(payload, "title", t->title, sizeof(t->title));
    (void)db_field_get(payload, "due", t->due, sizeof(t->due));
    if (db_field_get(payload, "pri", value, sizeof(value))) {
        unsigned long p = strtoul(value, NULL, 10);
        t->priority = (uint8_t)(p > 9 ? 9 : p);
    }
    if (db_field_get(payload, "done", value, sizeof(value))) {
        t->done = (strcmp(value, "1") == 0);
    }
}

/* ------------------------------------------------------------------------
 * Store lifecycle
 * ------------------------------------------------------------------------ */

esp_err_t pim_store_ensure(void)
{
    db_info_t info;
    esp_err_t error = db_info(PIM_DB_NAME, &info);

    if (error == ESP_OK) {
        return ESP_OK;
    }
    if (error != ESP_ERR_NOT_FOUND) {
        return error;
    }
    error = db_create(PIM_DB_NAME, "PIM", "PIMREC", 1);
    if (error != ESP_OK && error != ESP_ERR_INVALID_STATE) {
        return error;
    }
    (void)db_category_set(PIM_DB_NAME, PIM_CAT_CONTACT, "Contacts");
    (void)db_category_set(PIM_DB_NAME, PIM_CAT_TASK, "Tasks");
    (void)db_category_set(PIM_DB_NAME, PIM_CAT_NOTE, "Notes");
    return ESP_OK;
}

/* ------------------------------------------------------------------------
 * Add / get / update / delete
 * ------------------------------------------------------------------------ */

/* Record-sized payloads are heap-allocated: this runs on the recursive batch
 * command worker, where a 4 KB stack local is the last straw (bugs.md F41). */
#define PIM_REC_PAYLOAD_CAP (P4_CONFIG_DB_RECORD_MAX_BYTES + 1)

static char *pim_rec_payload_alloc(void)
{
    return malloc(PIM_REC_PAYLOAD_CAP);
}

esp_err_t pim_contact_add(const pim_contact_t *c, uint32_t *out_id)
{
    char *payload;
    char key[P4_CONFIG_DB_KEY_BYTES];
    esp_err_t error;

    if (c == NULL || c->name[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    payload = pim_rec_payload_alloc();
    if (payload == NULL) {
        return ESP_ERR_NO_MEM;
    }
    pim_db_key(c->name, key, sizeof(key));
    pim_contact_payload(c, payload, PIM_REC_PAYLOAD_CAP);
    error = db_add(PIM_DB_NAME, PIM_CAT_CONTACT, key, false,
                   payload, strlen(payload), out_id);
    free(payload);
    return error;
}

esp_err_t pim_contact_get(uint32_t id, pim_contact_t *out)
{
    char *payload;
    db_record_info_t info;
    size_t len = PIM_REC_PAYLOAD_CAP - 1;
    esp_err_t error;

    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    payload = pim_rec_payload_alloc();
    if (payload == NULL) {
        return ESP_ERR_NO_MEM;
    }
    error = db_get(PIM_DB_NAME, id, payload, &len, true, &info);
    if (error != ESP_OK || info.category != PIM_CAT_CONTACT) {
        free(payload);
        return error != ESP_OK ? error : ESP_ERR_NOT_FOUND;
    }
    payload[len] = '\0';
    pim_contact_from_payload(out, payload);
    out->id = info.id;
    free(payload);
    return ESP_OK;
}

esp_err_t pim_contact_update(uint32_t id, const pim_contact_t *c)
{
    char *payload;
    char key[P4_CONFIG_DB_KEY_BYTES];
    db_record_info_t info;
    size_t len = 0;
    esp_err_t error;

    if (c == NULL || c->name[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    error = db_get(PIM_DB_NAME, id, NULL, &len, true, &info);
    if (error != ESP_OK || info.category != PIM_CAT_CONTACT) {
        return ESP_ERR_NOT_FOUND;
    }
    payload = pim_rec_payload_alloc();
    if (payload == NULL) {
        return ESP_ERR_NO_MEM;
    }
    pim_db_key(c->name, key, sizeof(key));
    pim_contact_payload(c, payload, PIM_REC_PAYLOAD_CAP);
    error = db_set(PIM_DB_NAME, id, PIM_CAT_CONTACT, key, false,
                   payload, strlen(payload));
    free(payload);
    return error;
}

esp_err_t pim_contact_del(uint32_t id, bool permanent)
{
    return db_del(PIM_DB_NAME, id, permanent);
}

esp_err_t pim_task_add(const pim_task_t *t, uint32_t *out_id)
{
    char *payload;
    char key[P4_CONFIG_DB_KEY_BYTES];
    esp_err_t error;

    if (t == NULL || t->title[0] == '\0' || t->priority > 9) {
        return ESP_ERR_INVALID_ARG;
    }
    payload = pim_rec_payload_alloc();
    if (payload == NULL) {
        return ESP_ERR_NO_MEM;
    }
    pim_db_key(t->title, key, sizeof(key));
    pim_task_payload(t, payload, PIM_REC_PAYLOAD_CAP);
    error = db_add(PIM_DB_NAME, PIM_CAT_TASK, key, false,
                   payload, strlen(payload), out_id);
    free(payload);
    return error;
}

esp_err_t pim_task_get(uint32_t id, pim_task_t *out)
{
    char *payload;
    db_record_info_t info;
    size_t len = PIM_REC_PAYLOAD_CAP - 1;
    esp_err_t error;

    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    payload = pim_rec_payload_alloc();
    if (payload == NULL) {
        return ESP_ERR_NO_MEM;
    }
    error = db_get(PIM_DB_NAME, id, payload, &len, true, &info);
    if (error != ESP_OK || info.category != PIM_CAT_TASK) {
        free(payload);
        return error != ESP_OK ? error : ESP_ERR_NOT_FOUND;
    }
    payload[len] = '\0';
    pim_task_from_payload(out, payload);
    out->id = info.id;
    free(payload);
    return ESP_OK;
}

esp_err_t pim_task_update(uint32_t id, const pim_task_t *t)
{
    char *payload;
    char key[P4_CONFIG_DB_KEY_BYTES];
    db_record_info_t info;
    size_t len = 0;
    esp_err_t error;

    if (t == NULL || t->title[0] == '\0' || t->priority > 9) {
        return ESP_ERR_INVALID_ARG;
    }
    error = db_get(PIM_DB_NAME, id, NULL, &len, true, &info);
    if (error != ESP_OK || info.category != PIM_CAT_TASK) {
        return ESP_ERR_NOT_FOUND;
    }
    payload = pim_rec_payload_alloc();
    if (payload == NULL) {
        return ESP_ERR_NO_MEM;
    }
    pim_db_key(t->title, key, sizeof(key));
    pim_task_payload(t, payload, PIM_REC_PAYLOAD_CAP);
    error = db_set(PIM_DB_NAME, id, PIM_CAT_TASK, key, false,
                   payload, strlen(payload));
    free(payload);
    return error;
}

esp_err_t pim_task_del(uint32_t id, bool permanent)
{
    return db_del(PIM_DB_NAME, id, permanent);
}

/* ------------------------------------------------------------------------
 * Listing (db_find is the one scanner; payload scratch is heap-allocated)
 * ------------------------------------------------------------------------ */

typedef struct {
    void   *items;
    int     cap;
    int     count;
    char   *payload;
    size_t  payload_cap;
    uint8_t category;
    bool    overflow;
} pim_list_ctx_t;

/** Read one record's payload into the shared scratch buffer (NUL-terminated). */
static bool pim_list_load(const pim_list_ctx_t *c, const db_record_info_t *info)
{
    size_t len = c->payload_cap - 1;

    if (db_get(PIM_DB_NAME, info->id, c->payload, &len, true, NULL) != ESP_OK) {
        return false;
    }
    c->payload[len] = '\0';
    return true;
}

static bool pim_contact_list_cb(const db_record_info_t *info, void *ctx)
{
    pim_list_ctx_t *c = (pim_list_ctx_t *)ctx;
    pim_contact_t *items = (pim_contact_t *)c->items;
    pim_contact_t *out;

    if (info->category != c->category || c->overflow) {
        return true;
    }
    if (c->count >= c->cap || !pim_list_load(c, info)) {
        c->overflow = c->count >= c->cap;
        return false;
    }
    out = &items[c->count++];
    pim_contact_from_payload(out, c->payload);
    out->id = info->id;
    return true;
}

esp_err_t pim_contact_list(pim_contact_t *out, int cap, int *out_count)
{
    pim_list_ctx_t ctx;
    char *payload;
    int found = 0;
    esp_err_t error;

    if (out == NULL || cap <= 0 || out_count == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    payload = malloc(P4_CONFIG_DB_RECORD_MAX_BYTES + 1);
    if (payload == NULL) {
        return ESP_ERR_NO_MEM;
    }
    memset(&ctx, 0, sizeof(ctx));
    ctx.items = out;
    ctx.cap = cap;
    ctx.payload = payload;
    ctx.payload_cap = P4_CONFIG_DB_RECORD_MAX_BYTES + 1;
    ctx.category = PIM_CAT_CONTACT;
    error = db_find(PIM_DB_NAME, PIM_CAT_CONTACT, NULL, NULL, false, true,
                    pim_contact_list_cb, &ctx, &found);
    free(payload);
    if (error != ESP_OK) {
        return error;
    }
    if (ctx.overflow) {
        return ESP_ERR_NO_MEM;
    }
    *out_count = ctx.count;
    return ESP_OK;
}

static bool pim_task_list_cb(const db_record_info_t *info, void *ctx)
{
    pim_list_ctx_t *c = (pim_list_ctx_t *)ctx;
    pim_task_t *items = (pim_task_t *)c->items;
    pim_task_t *out;

    if (info->category != c->category || c->overflow) {
        return true;
    }
    if (c->count >= c->cap || !pim_list_load(c, info)) {
        c->overflow = c->count >= c->cap;
        return false;
    }
    out = &items[c->count++];
    pim_task_from_payload(out, c->payload);
    out->id = info->id;
    return true;
}

esp_err_t pim_task_list(pim_task_t *out, int cap, int *out_count)
{
    pim_list_ctx_t ctx;
    char *payload;
    int found = 0;
    esp_err_t error;

    if (out == NULL || cap <= 0 || out_count == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    payload = malloc(P4_CONFIG_DB_RECORD_MAX_BYTES + 1);
    if (payload == NULL) {
        return ESP_ERR_NO_MEM;
    }
    memset(&ctx, 0, sizeof(ctx));
    ctx.items = out;
    ctx.cap = cap;
    ctx.payload = payload;
    ctx.payload_cap = P4_CONFIG_DB_RECORD_MAX_BYTES + 1;
    ctx.category = PIM_CAT_TASK;
    error = db_find(PIM_DB_NAME, PIM_CAT_TASK, NULL, NULL, false, true,
                    pim_task_list_cb, &ctx, &found);
    free(payload);
    if (error != ESP_OK) {
        return error;
    }
    if (ctx.overflow) {
        return ESP_ERR_NO_MEM;
    }
    *out_count = ctx.count;
    return ESP_OK;
}

esp_err_t pim_note_add(const char *text, uint32_t *out_id)
{
    char *payload;
    char clean[PIM_NOTE_TEXT_BYTES];
    esp_err_t error;

    if (text == NULL || text[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    payload = pim_rec_payload_alloc();
    if (payload == NULL) {
        return ESP_ERR_NO_MEM;
    }
    pim_rec_clean(text, clean, sizeof(clean));
    snprintf(payload, PIM_REC_PAYLOAD_CAP, "text=%s", clean);
    error = db_add(PIM_DB_NAME, PIM_CAT_NOTE, "note", false,
                   payload, strlen(payload), out_id);
    free(payload);
    return error;
}

static bool pim_note_list_cb(const db_record_info_t *info, void *ctx)
{
    pim_list_ctx_t *c = (pim_list_ctx_t *)ctx;
    char (*items)[PIM_NOTE_TEXT_BYTES] = (char (*)[PIM_NOTE_TEXT_BYTES])c->items;

    if (info->category != c->category || c->overflow) {
        return true;
    }
    if (c->count >= c->cap || !pim_list_load(c, info)) {
        c->overflow = c->count >= c->cap;
        return false;
    }
    (void)db_field_get(c->payload, "text", items[c->count], PIM_NOTE_TEXT_BYTES);
    c->count++;
    return true;
}

esp_err_t pim_note_list(char (*out)[PIM_NOTE_TEXT_BYTES], int cap, int *out_count)
{
    pim_list_ctx_t ctx;
    char *payload;
    int found = 0;
    esp_err_t error;

    if (out == NULL || cap <= 0 || out_count == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    payload = malloc(P4_CONFIG_DB_RECORD_MAX_BYTES + 1);
    if (payload == NULL) {
        return ESP_ERR_NO_MEM;
    }
    memset(&ctx, 0, sizeof(ctx));
    ctx.items = out;
    ctx.cap = cap;
    ctx.payload = payload;
    ctx.payload_cap = P4_CONFIG_DB_RECORD_MAX_BYTES + 1;
    ctx.category = PIM_CAT_NOTE;
    error = db_find(PIM_DB_NAME, PIM_CAT_NOTE, NULL, NULL, false, true,
                    pim_note_list_cb, &ctx, &found);
    free(payload);
    if (error != ESP_OK) {
        return error;
    }
    if (ctx.overflow) {
        return ESP_ERR_NO_MEM;
    }
    *out_count = ctx.count;
    return ESP_OK;
}

esp_err_t pim_note_del(uint32_t id, bool permanent)
{
    return db_del(PIM_DB_NAME, id, permanent);
}
