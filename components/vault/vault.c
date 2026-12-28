/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file vault.c
 * @brief Encrypted credential vault (v1). Secrets encrypted at rest on SD.
 */

#include "vault.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "mbedtls/md.h"

#include "p4crypto.h"
#include "p4minishell_config.h"
#include "shell.h"
#include "storage.h"
#include "storage_commands.h"

#define VAULT_TAG "vault"
#define VAULT_MAGIC "P4V1"
#define VAULT_VERSION 1
#define VAULT_KEY_BYTES P4CRYPTO_AES256_KEY_BYTES
#define VAULT_NONCE_BYTES P4CRYPTO_GCM_NONCE_BYTES
#define VAULT_TAG_BYTES P4CRYPTO_GCM_TAG_BYTES
#define VAULT_SALT_BYTES P4_CONFIG_VAULT_SALT_BYTES
#define VAULT_NAME_BYTES P4_CONFIG_VAULT_NAME_BYTES
#define VAULT_PATH_BYTES P4_CONFIG_SD_PATH_BYTES

typedef struct __attribute__((packed)) {
    char magic[4];
    uint8_t version;
    uint8_t reserved[3];
    uint32_t pbkdf2_iters;
    uint8_t salt[VAULT_SALT_BYTES];
    uint8_t dek_nonce[VAULT_NONCE_BYTES];
    uint8_t wrapped_dek[VAULT_KEY_BYTES];
    uint8_t dek_tag[VAULT_TAG_BYTES];
    uint32_t record_count;
    uint32_t flags;
    uint8_t index_hash[P4CRYPTO_SHA256_BYTES];
    uint8_t header_mac[P4CRYPTO_SHA256_BYTES];
} vault_header_t;

typedef struct __attribute__((packed)) {
    uint32_t id;
    uint32_t flags;
    uint32_t version;
    char name[VAULT_NAME_BYTES];
    uint8_t ct_hash[P4CRYPTO_SHA256_BYTES];
    uint32_t payload_len; /* ciphertext+tag length */
    uint32_t reserved;
} vault_index_entry_t;

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint16_t version;
    uint16_t reserved;
    char name[P4_CONFIG_VAULT_NAME_BYTES];
    char username[P4_CONFIG_VAULT_USER_BYTES];
    char password[P4_CONFIG_VAULT_PASS_BYTES];
    char url[P4_CONFIG_VAULT_URL_BYTES];
    char notes[P4_CONFIG_VAULT_NOTES_BYTES];
    char totp[P4_CONFIG_VAULT_TOTP_BYTES];
} vault_payload_t;

#define VAULT_PAYLOAD_MAGIC 0x50565231u /* PVR1 */

static SemaphoreHandle_t s_mu;
static bool s_open;
static uint8_t s_dek[VAULT_KEY_BYTES];
static uint8_t s_mak[VAULT_KEY_BYTES];
static uint32_t s_record_count;
static int64_t s_last_activity_us;

/* Named vault: empty means the default root sd:/VAULT; otherwise the vault
 * lives in sd:/VAULT/<name>. The active name is RAM-only (it resets to the
 * default on reboot) so the on-disk format stays a plain directory. */
static char s_vault_name[VAULT_NAME_BYTES];

/* Runtime auto-lock (starts at the compile-time default). */
static uint32_t s_autolock_secs = (uint32_t)P4_CONFIG_VAULT_AUTOLOCK_SECS;

/* Failed-open throttling (RAM-only; resets on reboot). */
static uint32_t s_failed_opens;
static int64_t s_lockout_until_us;

static void vault_lock_mu(void)
{
    if (s_mu == NULL) {
        s_mu = xSemaphoreCreateMutex();
    }
    if (s_mu != NULL) {
        xSemaphoreTake(s_mu, portMAX_DELAY);
    }
}

static void vault_unlock_mu(void)
{
    if (s_mu != NULL) {
        xSemaphoreGive(s_mu);
    }
}

static void vault_paths(char *dir, size_t dir_sz, char *hdr, size_t hdr_sz,
                        char *idx, size_t idx_sz)
{
    char raw[VAULT_PATH_BYTES];
    char resolved[VAULT_PATH_BYTES];
    const char *base = P4_CONFIG_VAULT_DIR;

    if (s_vault_name[0] != '\0') {
        snprintf(raw, sizeof(raw), "%s/%s", P4_CONFIG_VAULT_DIR, s_vault_name);
        base = raw;
    }
    /* `sd:/...` is a shell-facing spelling; the VFS uses the board mount
     * point (e.g. /sdcard on both supported profiles). */
    if (shell_fs_resolve_path(base, resolved, sizeof(resolved)) == ESP_OK) {
        base = resolved;
    }
    if (dir) snprintf(dir, dir_sz, "%s", base);
    if (hdr) snprintf(hdr, hdr_sz, "%s/%s", base, P4_CONFIG_VAULT_HEADER_FILE);
    if (idx) snprintf(idx, idx_sz, "%s/%s", base, P4_CONFIG_VAULT_INDEX_FILE);
}

static void vault_record_path(uint32_t id, char *out, size_t out_sz)
{
    char dir[VAULT_PATH_BYTES];
    int n;
    vault_paths(dir, sizeof(dir), NULL, 0, NULL, 0);
    n = snprintf(out, out_sz, "%s", dir);
    if (n >= 0 && (size_t)n < out_sz) {
        snprintf(out + n, out_sz - (size_t)n, "/R%08lX.VLT", (unsigned long)id);
    }
}

static void vault_file_path(const char *file, char *out, size_t out_sz)
{
    char dir[VAULT_PATH_BYTES];
    int n;
    vault_paths(dir, sizeof(dir), NULL, 0, NULL, 0);
    n = snprintf(out, out_sz, "%s", dir);
    if (n >= 0 && (size_t)n < out_sz) {
        snprintf(out + n, out_sz - (size_t)n, "/%s", file);
    }
}

/* Bounded copies for readdir names: snprintf's -Wformat-truncation is an
 * error in this build, and a FATFS name can be 255 bytes. */
static void vault_copy_bounded(char *dst, size_t dst_size, const char *src)
{
    size_t n = strlen(src);
    if (dst_size == 0) return;
    if (n >= dst_size) n = dst_size - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static void vault_join_path(char *out, size_t out_size, const char *dir, const char *name)
{
    size_t dlen;
    if (out_size == 0) return;
    dlen = strlen(dir);
    if (dlen + 1 >= out_size) dlen = out_size - 2;
    memcpy(out, dir, dlen);
    out[dlen] = '/';
    vault_copy_bounded(out + dlen + 1, out_size - dlen - 1, name);
}

static bool vault_name_valid(const char *name)
{
    size_t n;
    if (name == NULL) return false;
    n = strlen(name);
    if (n == 0 || n >= P4_CONFIG_VAULT_NAME_BYTES) return false;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c < 32 || c == '/' || c == '\\' || c == ':') return false;
    }
    return true;
}

static esp_err_t vault_ensure_dir(void)
{
    char dir[VAULT_PATH_BYTES];
    struct stat st;
    shell_sd_session_t session;

    vault_paths(dir, sizeof(dir), NULL, 0, NULL, 0);
    if (shell_sd_begin(&session) != ESP_OK) {
        return ESP_ERR_INVALID_STATE;
    }
    if (stat(dir, &st) == 0) {
        shell_sd_end(&session, VAULT_TAG);
        return S_ISDIR(st.st_mode) ? ESP_OK : ESP_FAIL;
    }
    if (mkdir(dir, 0775) != 0) {
        shell_sd_end(&session, VAULT_TAG);
        return ESP_FAIL;
    }
    shell_sd_end(&session, VAULT_TAG);
    return ESP_OK;
}

static esp_err_t vault_write_file(const char *path, const void *buf, size_t len)
{
    char tmp[VAULT_PATH_BYTES + 8];
    shell_sd_session_t session;
    FILE *f;

    if (shell_sd_begin(&session) != ESP_OK) return ESP_ERR_INVALID_STATE;
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    f = fopen(tmp, "wb");
    if (f == NULL) {
        shell_sd_end(&session, VAULT_TAG);
        return ESP_FAIL;
    }
    if (len > 0 && fwrite(buf, 1, len, f) != len) {
        fclose(f);
        remove(tmp);
        shell_sd_end(&session, VAULT_TAG);
        return ESP_FAIL;
    }
    if (fflush(f) != 0) {
        fclose(f);
        remove(tmp);
        shell_sd_end(&session, VAULT_TAG);
        return ESP_FAIL;
    }
    if (fclose(f) != 0) {
        remove(tmp);
        shell_sd_end(&session, VAULT_TAG);
        return ESP_FAIL;
    }
    if (rename(tmp, path) != 0) {
        remove(path);
        if (rename(tmp, path) != 0) {
            remove(tmp);
            shell_sd_end(&session, VAULT_TAG);
            return ESP_FAIL;
        }
    }
    shell_sd_end(&session, VAULT_TAG);
    return ESP_OK;
}

static esp_err_t vault_read_file(const char *path, uint8_t **out, size_t *out_len, size_t max_len)
{
    shell_sd_session_t session;
    struct stat st;
    FILE *f;
    uint8_t *buf;
    size_t n;

    *out = NULL;
    *out_len = 0;
    if (shell_sd_begin(&session) != ESP_OK) return ESP_ERR_INVALID_STATE;
    if (stat(path, &st) != 0 || st.st_size < 0 || (size_t)st.st_size > max_len) {
        shell_sd_end(&session, VAULT_TAG);
        return ESP_ERR_NOT_FOUND;
    }
    buf = malloc((size_t)st.st_size);
    if (buf == NULL) {
        shell_sd_end(&session, VAULT_TAG);
        return ESP_ERR_NO_MEM;
    }
    f = fopen(path, "rb");
    if (f == NULL) {
        free(buf);
        shell_sd_end(&session, VAULT_TAG);
        return ESP_ERR_NOT_FOUND;
    }
    n = fread(buf, 1, (size_t)st.st_size, f);
    fclose(f);
    shell_sd_end(&session, VAULT_TAG);
    if (n != (size_t)st.st_size) {
        free(buf);
        return ESP_FAIL;
    }
    *out = buf;
    *out_len = n;
    return ESP_OK;
}

static esp_err_t vault_sha256(const uint8_t *data, size_t len, uint8_t out[P4CRYPTO_SHA256_BYTES])
{
    const mbedtls_md_info_t *md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (md == NULL) return ESP_FAIL;
    if (mbedtls_md(md, data, len, out) != 0) return ESP_FAIL;
    return ESP_OK;
}

/* SHA-256 of the on-disk encrypted index (empty string when absent). The
 * header MAC covers this hash, so comparing it on open detects an index that
 * was replaced with an older valid copy from the same vault. */
static esp_err_t vault_index_hash(uint8_t out[P4CRYPTO_SHA256_BYTES])
{
    char path[VAULT_PATH_BYTES];
    uint8_t *blob = NULL;
    size_t len = 0;
    esp_err_t err;

    vault_file_path(P4_CONFIG_VAULT_INDEX_FILE, path, sizeof(path));
    err = vault_read_file(path, &blob, &len, 1024 * 256);
    if (err == ESP_ERR_NOT_FOUND) {
        return vault_sha256((const uint8_t *)"", 0, out);
    }
    if (err != ESP_OK) return err;
    err = vault_sha256(blob, len, out);
    free(blob);
    return err;
}

/* RAM-only failed-open throttle: after 5 failures the next open is refused
 * for 1, 2, 4, ... seconds (capped at 64 s). Resets on success/reboot. */
static void vault_note_failure(void)
{
    int64_t now = esp_timer_get_time();
    uint32_t shift;

    s_failed_opens++;
    if (s_failed_opens < 5) return;
    shift = s_failed_opens - 5;
    if (shift > 6) shift = 6;
    s_lockout_until_us = now + ((int64_t)1 << shift) * 1000000LL;
}

static esp_err_t vault_hmac_sha256(const uint8_t key[VAULT_KEY_BYTES],
                                   const uint8_t *data, size_t len,
                                   uint8_t out[P4CRYPTO_SHA256_BYTES])
{
    const mbedtls_md_info_t *md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (md == NULL) return ESP_FAIL;
    if (mbedtls_md_hmac(md, key, VAULT_KEY_BYTES, data, len, out) != 0) return ESP_FAIL;
    return ESP_OK;
}

static esp_err_t vault_derive_keys(const char *master_pass, const uint8_t *salt, size_t salt_len,
                                   uint32_t iters, uint8_t kek[VAULT_KEY_BYTES], uint8_t mak[VAULT_KEY_BYTES])
{
    static const uint8_t label[] = "P4VAULT-MAC";
    const mbedtls_md_info_t *md;

    if (master_pass == NULL || salt == NULL || kek == NULL || mak == NULL) return ESP_ERR_INVALID_ARG;
    if (p4crypto_pbkdf2_sha256(master_pass, strlen(master_pass), salt, salt_len, iters, kek) != 0) {
        return ESP_FAIL;
    }
    /* One PBKDF2 call keeps the expensive password work bounded; the separate
     * header-MAC key is domain-separated from the KEK with HMAC-SHA256. */
    md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (md == NULL ||
        mbedtls_md_hmac(md, kek, VAULT_KEY_BYTES, label, sizeof(label) - 1, mak) != 0) {
        p4crypto_secure_zero(kek, VAULT_KEY_BYTES);
        return ESP_FAIL;
    }
    return ESP_OK;
}


static esp_err_t vault_header_mac(const vault_header_t *hdr, const uint8_t mak[VAULT_KEY_BYTES],
                                  uint8_t out[P4CRYPTO_SHA256_BYTES])
{
    vault_header_t tmp = *hdr;
    memset(tmp.header_mac, 0, sizeof(tmp.header_mac));
    return vault_hmac_sha256(mak, (const uint8_t *)&tmp, sizeof(tmp), out);
}

static esp_err_t vault_save_header(const vault_header_t *hdr_in)
{
    char path[VAULT_PATH_BYTES];
    vault_header_t hdr = *hdr_in;
    uint8_t mac[P4CRYPTO_SHA256_BYTES];
    if (vault_header_mac(&hdr, s_mak, mac) != ESP_OK) return ESP_FAIL;
    memcpy(hdr.header_mac, mac, sizeof(mac));
    vault_file_path(P4_CONFIG_VAULT_HEADER_FILE, path, sizeof(path));
    return vault_write_file(path, &hdr, sizeof(hdr));
}

static esp_err_t vault_load_header(vault_header_t *out)
{
    char path[VAULT_PATH_BYTES];
    uint8_t *buf = NULL;
    size_t len = 0;
    esp_err_t err;
    vault_file_path(P4_CONFIG_VAULT_HEADER_FILE, path, sizeof(path));
    err = vault_read_file(path, &buf, &len, sizeof(vault_header_t));
    if (err != ESP_OK) return err;
    if (len != sizeof(vault_header_t)) { free(buf); return ESP_ERR_INVALID_SIZE; }
    memcpy(out, buf, sizeof(*out));
    free(buf);
    if (memcmp(out->magic, VAULT_MAGIC, 4) != 0 || out->version != VAULT_VERSION) return ESP_ERR_INVALID_VERSION;
    return ESP_OK;
}

static esp_err_t vault_encrypt_blob(const uint8_t *plain, size_t plain_len,
                                    uint8_t **out_blob, size_t *out_len)
{
    uint8_t nonce[VAULT_NONCE_BYTES];
    uint8_t tag[VAULT_TAG_BYTES];
    uint8_t *blob;
    size_t n = VAULT_NONCE_BYTES + plain_len + VAULT_TAG_BYTES;
    blob = malloc(n);
    if (blob == NULL) return ESP_ERR_NO_MEM;
    p4crypto_random_bytes(nonce, sizeof(nonce));
    memcpy(blob, nonce, sizeof(nonce));
    if (p4crypto_gcm_oneshot(true, s_dek, nonce, plain, plain_len,
                             blob + VAULT_NONCE_BYTES, tag) != 0) {
        free(blob);
        return ESP_FAIL;
    }
    memcpy(blob + VAULT_NONCE_BYTES + plain_len, tag, sizeof(tag));
    *out_blob = blob;
    *out_len = n;
    return ESP_OK;
}

static esp_err_t vault_decrypt_blob(const uint8_t *blob, size_t blob_len,
                                    uint8_t **out_plain, size_t *out_len)
{
    const uint8_t *nonce;
    const uint8_t *tag;
    const uint8_t *ct;
    size_t ct_len;
    uint8_t *plain;
    uint8_t check[VAULT_TAG_BYTES];

    if (blob_len < VAULT_NONCE_BYTES + VAULT_TAG_BYTES) return ESP_ERR_INVALID_SIZE;
    nonce = blob;
    ct_len = blob_len - VAULT_NONCE_BYTES - VAULT_TAG_BYTES;
    ct = blob + VAULT_NONCE_BYTES;
    tag = ct + ct_len;
    plain = malloc(ct_len ? ct_len : 1);
    if (plain == NULL) return ESP_ERR_NO_MEM;
    if (p4crypto_gcm_oneshot(false, s_dek, nonce, ct, ct_len, plain, check) != 0) {
        p4crypto_secure_zero(plain, ct_len ? ct_len : 1);
        free(plain);
        return ESP_FAIL;
    }
    if (!p4crypto_ct_equal(check, tag, VAULT_TAG_BYTES)) {
        p4crypto_secure_zero(check, sizeof(check));
        p4crypto_secure_zero(plain, ct_len ? ct_len : 1);
        free(plain);
        return ESP_ERR_INVALID_MAC;
    }
    p4crypto_secure_zero(check, sizeof(check));
    *out_plain = plain;
    *out_len = ct_len;
    return ESP_OK;
}

static esp_err_t vault_load_index(vault_index_entry_t **out, size_t *out_count)
{
    char path[VAULT_PATH_BYTES];
    uint8_t *blob = NULL, *plain = NULL;
    size_t blob_len = 0, plain_len = 0;
    esp_err_t err;

    *out = NULL; *out_count = 0;
    vault_file_path(P4_CONFIG_VAULT_INDEX_FILE, path, sizeof(path));
    err = vault_read_file(path, &blob, &blob_len, 1024 * 256);
    if (err != ESP_OK) {
        /* empty vault has no index yet */
        if (err == ESP_ERR_NOT_FOUND) return ESP_OK;
        return err;
    }
    err = vault_decrypt_blob(blob, blob_len, &plain, &plain_len);
    free(blob);
    if (err != ESP_OK) return err;
    if ((plain_len % sizeof(vault_index_entry_t)) != 0) {
        p4crypto_secure_zero(plain, plain_len);
        free(plain);
        return ESP_ERR_INVALID_SIZE;
    }
    *out = (vault_index_entry_t *)plain;
    *out_count = plain_len / sizeof(vault_index_entry_t);
    return ESP_OK;
}

static esp_err_t vault_save_index(const vault_index_entry_t *entries, size_t count)
{
    char path[VAULT_PATH_BYTES];
    uint8_t *blob = NULL;
    size_t blob_len = 0;
    esp_err_t err;
    err = vault_encrypt_blob((const uint8_t *)entries, count * sizeof(vault_index_entry_t), &blob, &blob_len);
    if (err != ESP_OK) return err;
    vault_file_path(P4_CONFIG_VAULT_INDEX_FILE, path, sizeof(path));
    err = vault_write_file(path, blob, blob_len);
    p4crypto_secure_zero(blob, blob_len);
    free(blob);
    return err;
}

static void vault_lock_state(void)
{
    p4crypto_secure_zero(s_dek, sizeof(s_dek));
    p4crypto_secure_zero(s_mak, sizeof(s_mak));
    s_open = false;
    s_record_count = 0;
}

bool vault_exists(void)
{
    char path[VAULT_PATH_BYTES];
    struct stat st;
    shell_sd_session_t session;
    bool exists = false;
    vault_file_path(P4_CONFIG_VAULT_HEADER_FILE, path, sizeof(path));
    if (shell_sd_begin(&session) != ESP_OK) return false;
    exists = (stat(path, &st) == 0);
    shell_sd_end(&session, VAULT_TAG);
    return exists;
}

bool vault_is_open(void) { return s_open; }
uint32_t vault_record_count(void) { return s_record_count; }
void vault_touch_activity(void) { s_last_activity_us = esp_timer_get_time(); }

void vault_autolock_tick(void)
{
    uint32_t secs = s_autolock_secs;
    int64_t now;
    if (!s_open || secs == 0) return;
    now = esp_timer_get_time();
    if ((now - s_last_activity_us) >= (int64_t)secs * 1000000LL) {
        vault_lock_mu();
        vault_lock_state();
        vault_unlock_mu();
        ESP_LOGI(VAULT_TAG, "vault auto-locked");
    }
}

void vault_set_autolock(uint32_t secs)
{
    s_autolock_secs = secs;
    vault_touch_activity();
}

uint32_t vault_autolock_secs(void) { return s_autolock_secs; }

uint32_t vault_lockout_remaining(void)
{
    int64_t now = esp_timer_get_time();
    if (s_lockout_until_us <= now) return 0;
    return (uint32_t)((s_lockout_until_us - now + 999999LL) / 1000000LL);
}

esp_err_t vault_create(const char *master_pass)
{
    vault_header_t hdr;
    uint8_t kek[VAULT_KEY_BYTES];
    uint8_t mak[VAULT_KEY_BYTES];
    uint8_t dek[VAULT_KEY_BYTES];
    uint8_t mac[P4CRYPTO_SHA256_BYTES];
    char dir[VAULT_PATH_BYTES], path[VAULT_PATH_BYTES];
    esp_err_t err;

    if (master_pass == NULL || strlen(master_pass) < P4_CONFIG_VAULT_PASS_MIN_BYTES ||
        strlen(master_pass) >= P4_CONFIG_VAULT_MASTER_MAX_BYTES) {
        return ESP_ERR_INVALID_ARG;
    }
    if (vault_exists()) return ESP_ERR_INVALID_STATE;
    err = vault_ensure_dir(); if (err != ESP_OK) return err;

    memset(&hdr, 0, sizeof(hdr));
    memcpy(hdr.magic, VAULT_MAGIC, 4);
    hdr.version = VAULT_VERSION;
    hdr.pbkdf2_iters = (uint32_t)P4_CONFIG_VAULT_PBKDF2_ITERS;
    hdr.record_count = 0;
    p4crypto_random_bytes(hdr.salt, sizeof(hdr.salt));
    p4crypto_random_bytes(dek, sizeof(dek));

    err = vault_derive_keys(master_pass, hdr.salt, sizeof(hdr.salt), hdr.pbkdf2_iters, kek, mak);
    if (err != ESP_OK) { p4crypto_secure_zero(dek, sizeof(dek)); return err; }
    if (p4crypto_wrap_key(kek, dek, sizeof(dek), hdr.dek_nonce, hdr.wrapped_dek, hdr.dek_tag) != 0) {
        p4crypto_secure_zero(kek, sizeof(kek)); p4crypto_secure_zero(mak, sizeof(mak)); p4crypto_secure_zero(dek, sizeof(dek));
        return ESP_FAIL;
    }
    /* empty index hash */
    {
        uint8_t *blob = NULL; size_t blob_len = 0;
        vault_lock_mu();
        memcpy(s_dek, dek, sizeof(s_dek));
        memcpy(s_mak, mak, sizeof(s_mak));
        s_open = true;
        err = vault_encrypt_blob(NULL, 0, &blob, &blob_len);
        if (err == ESP_OK) err = vault_sha256(blob, blob_len, hdr.index_hash);
        if (err == ESP_OK) { vault_file_path(P4_CONFIG_VAULT_INDEX_FILE, path, sizeof(path)); err = vault_write_file(path, blob, blob_len); }
        if (blob) { p4crypto_secure_zero(blob, blob_len); free(blob); }
        if (err != ESP_OK) { vault_lock_state(); vault_unlock_mu(); p4crypto_secure_zero(kek, sizeof(kek)); p4crypto_secure_zero(mak, sizeof(mak)); p4crypto_secure_zero(dek, sizeof(dek)); return err; }
        /* header mac */
        memset(hdr.header_mac, 0, sizeof(hdr.header_mac));
        if (vault_hmac_sha256(s_mak, (const uint8_t *)&hdr, sizeof(hdr), mac) != ESP_OK) { vault_lock_state(); vault_unlock_mu(); p4crypto_secure_zero(kek,sizeof(kek)); p4crypto_secure_zero(mak,sizeof(mak)); p4crypto_secure_zero(dek,sizeof(dek)); return ESP_FAIL; }
        memcpy(hdr.header_mac, mac, sizeof(mac));
        vault_file_path(P4_CONFIG_VAULT_HEADER_FILE, path, sizeof(path));
        err = vault_write_file(path, &hdr, sizeof(hdr));
        if (err != ESP_OK) { vault_lock_state(); vault_unlock_mu(); p4crypto_secure_zero(kek,sizeof(kek)); p4crypto_secure_zero(mak,sizeof(mak)); p4crypto_secure_zero(dek,sizeof(dek)); return err; }
        s_record_count = 0;
        vault_touch_activity();
        vault_unlock_mu();
    }
    p4crypto_secure_zero(kek, sizeof(kek));
    p4crypto_secure_zero(mak, sizeof(mak));
    p4crypto_secure_zero(dek, sizeof(dek));
    (void)dir;
    return ESP_OK;
}

esp_err_t vault_open(const char *master_pass)
{
    vault_header_t hdr;
    uint8_t kek[VAULT_KEY_BYTES];
    uint8_t mak[VAULT_KEY_BYTES];
    uint8_t dek[VAULT_KEY_BYTES];
    uint8_t mac[P4CRYPTO_SHA256_BYTES];
    uint8_t idx_hash[P4CRYPTO_SHA256_BYTES];
    vault_index_entry_t *idx = NULL;
    size_t idx_count = 0;
    esp_err_t err;

    if (master_pass == NULL) return ESP_ERR_INVALID_ARG;
    if (s_lockout_until_us > esp_timer_get_time()) return ESP_ERR_TIMEOUT;
    err = vault_load_header(&hdr); if (err != ESP_OK) return err;
    err = vault_derive_keys(master_pass, hdr.salt, sizeof(hdr.salt), hdr.pbkdf2_iters, kek, mak);
    if (err != ESP_OK) return err;
    err = vault_header_mac(&hdr, mak, mac);
    if (err != ESP_OK || !p4crypto_ct_equal(mac, hdr.header_mac, sizeof(mac))) {
        p4crypto_secure_zero(kek,sizeof(kek)); p4crypto_secure_zero(mak,sizeof(mak)); p4crypto_secure_zero(mac,sizeof(mac));
        vault_note_failure();
        return ESP_ERR_INVALID_ARG; /* wrong password / tampered */
    }
    /* The header MAC covers index_hash, so this detects a rolled-back or
     * replaced index even though the attacker never learns the password. */
    err = vault_index_hash(idx_hash);
    if (err != ESP_OK || !p4crypto_ct_equal(idx_hash, hdr.index_hash, sizeof(idx_hash))) {
        p4crypto_secure_zero(kek,sizeof(kek)); p4crypto_secure_zero(mak,sizeof(mak)); p4crypto_secure_zero(mac,sizeof(mac));
        p4crypto_secure_zero(idx_hash,sizeof(idx_hash));
        return ESP_ERR_INVALID_MAC;
    }
    p4crypto_secure_zero(idx_hash, sizeof(idx_hash));
    if (p4crypto_unwrap_key(kek, hdr.dek_nonce, hdr.wrapped_dek, sizeof(hdr.wrapped_dek), hdr.dek_tag, dek) != 0) {
        p4crypto_secure_zero(kek,sizeof(kek)); p4crypto_secure_zero(mak,sizeof(mak)); p4crypto_secure_zero(dek,sizeof(dek));
        vault_note_failure();
        return ESP_ERR_INVALID_ARG;
    }
    s_failed_opens = 0;
    s_lockout_until_us = 0;
    vault_lock_mu();
    memcpy(s_dek, dek, sizeof(s_dek));
    memcpy(s_mak, mak, sizeof(s_mak));
    s_open = true;
    err = vault_load_index(&idx, &idx_count);
    if (err != ESP_OK) { vault_lock_state(); vault_unlock_mu(); p4crypto_secure_zero(kek,sizeof(kek)); p4crypto_secure_zero(mak,sizeof(mak)); p4crypto_secure_zero(dek,sizeof(dek)); return err; }
    s_record_count = (uint32_t)idx_count;
    if (idx) { p4crypto_secure_zero(idx, idx_count * sizeof(*idx)); free(idx); }
    vault_touch_activity();
    vault_unlock_mu();
    p4crypto_secure_zero(kek,sizeof(kek)); p4crypto_secure_zero(mak,sizeof(mak)); p4crypto_secure_zero(dek,sizeof(dek)); p4crypto_secure_zero(mac,sizeof(mac));
    return ESP_OK;
}

void vault_close(void)
{
    vault_lock_mu();
    vault_lock_state();
    vault_unlock_mu();
}



static void vault_copy_str(char *dst, size_t dst_size, const char *src)
{
    if (dst_size == 0) return;
    if (src == NULL) { dst[0] = '\0'; return; }
    snprintf(dst, dst_size, "%s", src);
}
static int vault_find_index(const vault_index_entry_t *idx, size_t count, const char *name)
{
    for (size_t i = 0; i < count; i++) {
        if (strcmp(idx[i].name, name) == 0) return (int)i;
    }
    return -1;
}

static esp_err_t vault_update_header_count(uint32_t count)
{
    vault_header_t hdr;
    esp_err_t err = vault_load_header(&hdr);
    if (err != ESP_OK) return err;
    hdr.record_count = count;
    /* recompute index hash */
    {
        char path[VAULT_PATH_BYTES];
        uint8_t *blob=NULL; size_t blob_len=0;
        vault_file_path(P4_CONFIG_VAULT_INDEX_FILE,path,sizeof(path));
        err = vault_read_file(path,&blob,&blob_len,1024*256);
        if (err == ESP_OK) { err = vault_sha256(blob, blob_len, hdr.index_hash); free(blob); }
        else if (err == ESP_ERR_NOT_FOUND) { err = vault_sha256((const uint8_t*)"",0,hdr.index_hash); }
        if (err != ESP_OK) return err;
    }
    return vault_save_header(&hdr);
}

esp_err_t vault_add(const vault_record_t *rec, uint32_t *out_id)
{
    vault_index_entry_t *idx = NULL;
    size_t idx_count = 0;
    vault_index_entry_t *nidx = NULL;
    vault_payload_t payload;
    uint8_t *blob = NULL; size_t blob_len = 0;
    char path[VAULT_PATH_BYTES];
    uint32_t id = 0;
    esp_err_t err;

    if (!rec || !vault_name_valid(rec->name)) return ESP_ERR_INVALID_ARG;
    vault_lock_mu();
    if (!s_open) { vault_unlock_mu(); return ESP_ERR_INVALID_STATE; }
    err = vault_load_index(&idx, &idx_count);
    if (err != ESP_OK) { vault_unlock_mu(); return err; }
    if ((int)idx_count >= P4_CONFIG_VAULT_MAX_RECORDS) { if(idx) free(idx); vault_unlock_mu(); return ESP_ERR_NO_MEM; }
    if (vault_find_index(idx, idx_count, rec->name) >= 0) { if(idx) free(idx); vault_unlock_mu(); return ESP_ERR_INVALID_STATE; }
    for (size_t i=0;i<idx_count;i++) if (idx[i].id >= id) id = idx[i].id + 1;
    if (id == 0) id = 1;

    memset(&payload, 0, sizeof(payload));
    payload.magic = VAULT_PAYLOAD_MAGIC;
    payload.version = 1;
    vault_copy_str(payload.name, sizeof(payload.name), rec->name);
    vault_copy_str(payload.username, sizeof(payload.username), rec->username);
    vault_copy_str(payload.password, sizeof(payload.password), rec->password);
    vault_copy_str(payload.url, sizeof(payload.url), rec->url);
    vault_copy_str(payload.notes, sizeof(payload.notes), rec->notes);
    vault_copy_str(payload.totp, sizeof(payload.totp), rec->totp);

    err = vault_encrypt_blob((const uint8_t *)&payload, sizeof(payload), &blob, &blob_len);
    p4crypto_secure_zero(&payload, sizeof(payload));
    if (err != ESP_OK) { if(idx) free(idx); vault_unlock_mu(); return err; }
    vault_record_path(id, path, sizeof(path));
    err = vault_write_file(path, blob, blob_len);
    if (err != ESP_OK) { p4crypto_secure_zero(blob, blob_len); free(blob); if(idx) free(idx); vault_unlock_mu(); return err; }

    nidx = malloc((idx_count + 1) * sizeof(*nidx));
    if (nidx == NULL) { p4crypto_secure_zero(blob,blob_len); free(blob); if(idx) free(idx); vault_unlock_mu(); return ESP_ERR_NO_MEM; }
    if (idx_count > 0 && idx) memcpy(nidx, idx, idx_count * sizeof(*idx));
    memset(&nidx[idx_count], 0, sizeof(nidx[idx_count]));
    nidx[idx_count].id = id;
    nidx[idx_count].version = 1;
    nidx[idx_count].flags = 0;
    vault_copy_str(nidx[idx_count].name,sizeof(nidx[idx_count].name),rec->name);
    nidx[idx_count].payload_len = (uint32_t)blob_len;
    vault_sha256(blob, blob_len, nidx[idx_count].ct_hash);
    p4crypto_secure_zero(blob, blob_len); free(blob);

    err = vault_save_index(nidx, idx_count + 1);
    if (err == ESP_OK) err = vault_update_header_count((uint32_t)(idx_count + 1));
    if (err == ESP_OK) { s_record_count = (uint32_t)(idx_count + 1); vault_touch_activity(); if (out_id) *out_id = id; }
    p4crypto_secure_zero(nidx, (idx_count + 1) * sizeof(*nidx)); free(nidx);
    if (idx) { p4crypto_secure_zero(idx, idx_count * sizeof(*idx)); free(idx); }
    vault_unlock_mu();
    return err;
}

esp_err_t vault_list(vault_entry_info_t *out, size_t max, size_t *out_count)
{
    vault_index_entry_t *idx=NULL; size_t idx_count=0; esp_err_t err;
    if (out_count) *out_count = 0;
    vault_lock_mu();
    if (!s_open) { vault_unlock_mu(); return ESP_ERR_INVALID_STATE; }
    err = vault_load_index(&idx, &idx_count);
    if (err != ESP_OK) { vault_unlock_mu(); return err; }
    for (size_t i=0; i<idx_count && i<max && out; i++) {
        memset(&out[i],0,sizeof(out[i]));
        out[i].id = idx[i].id; out[i].version = idx[i].version; out[i].flags = idx[i].flags;
        vault_copy_str(out[i].name,sizeof(out[i].name),idx[i].name);
    }
    if (out_count) *out_count = idx_count;
    if (idx) { p4crypto_secure_zero(idx, idx_count*sizeof(*idx)); free(idx); }
    vault_touch_activity();
    vault_unlock_mu();
    return ESP_OK;
}

esp_err_t vault_get(const char *name, vault_record_t *out)
{
    vault_index_entry_t *idx=NULL; size_t idx_count=0; int pos; esp_err_t err;
    char path[VAULT_PATH_BYTES]; uint8_t *blob=NULL,*plain=NULL; size_t blob_len=0,plain_len=0;
    vault_payload_t payload;
    if (!name || !out) return ESP_ERR_INVALID_ARG;
    memset(out,0,sizeof(*out));
    vault_lock_mu();
    if (!s_open) { vault_unlock_mu(); return ESP_ERR_INVALID_STATE; }
    err = vault_load_index(&idx,&idx_count); if (err!=ESP_OK){ vault_unlock_mu(); return err; }
    pos = vault_find_index(idx, idx_count, name);
    if (pos < 0) { if(idx){p4crypto_secure_zero(idx,idx_count*sizeof(*idx)); free(idx);} vault_unlock_mu(); return ESP_ERR_NOT_FOUND; }
    vault_record_path(idx[pos].id, path, sizeof(path));
    err = vault_read_file(path, &blob, &blob_len, 65536);
    if (err==ESP_OK) {
        /* The index stores the hash of the encrypted record; comparing it
         * detects a record file swapped/rolled back within the vault. */
        uint8_t ct_hash[P4CRYPTO_SHA256_BYTES];
        err = vault_sha256(blob, blob_len, ct_hash);
        if (err == ESP_OK && !p4crypto_ct_equal(ct_hash, idx[pos].ct_hash, sizeof(ct_hash))) {
            err = ESP_ERR_INVALID_MAC;
        }
        p4crypto_secure_zero(ct_hash, sizeof(ct_hash));
    }
    if (err==ESP_OK) err = vault_decrypt_blob(blob, blob_len, &plain, &plain_len);
    if (blob){ p4crypto_secure_zero(blob,blob_len); free(blob); }
    if (err==ESP_OK) {
        if (plain_len != sizeof(payload)) err = ESP_ERR_INVALID_SIZE;
        else {
            memcpy(&payload, plain, sizeof(payload));
            if (payload.magic != VAULT_PAYLOAD_MAGIC ||
                strcmp(payload.name, name) != 0) {
                err = ESP_ERR_INVALID_RESPONSE;
            }
            else {
                vault_copy_str(out->name,sizeof(out->name),payload.name);
                vault_copy_str(out->username,sizeof(out->username),payload.username);
                vault_copy_str(out->password,sizeof(out->password),payload.password);
                vault_copy_str(out->url,sizeof(out->url),payload.url);
                vault_copy_str(out->notes,sizeof(out->notes),payload.notes);
                vault_copy_str(out->totp,sizeof(out->totp),payload.totp);
            }
            p4crypto_secure_zero(&payload,sizeof(payload));
        }
    }
    if (plain){ p4crypto_secure_zero(plain,plain_len); free(plain); }
    if (idx){ p4crypto_secure_zero(idx,idx_count*sizeof(*idx)); free(idx); }
    if (err==ESP_OK) vault_touch_activity();
    vault_unlock_mu();
    return err;
}

esp_err_t vault_rm(const char *name)
{
    vault_index_entry_t *idx=NULL,*nidx=NULL; size_t idx_count=0; int pos; esp_err_t err; char path[VAULT_PATH_BYTES];
    if (!name) return ESP_ERR_INVALID_ARG;
    vault_lock_mu();
    if (!s_open) { vault_unlock_mu(); return ESP_ERR_INVALID_STATE; }
    err = vault_load_index(&idx,&idx_count); if (err!=ESP_OK){ vault_unlock_mu(); return err; }
    pos = vault_find_index(idx, idx_count, name);
    if (pos < 0) { if(idx){p4crypto_secure_zero(idx,idx_count*sizeof(*idx)); free(idx);} vault_unlock_mu(); return ESP_ERR_NOT_FOUND; }
    vault_record_path(idx[pos].id, path, sizeof(path));
    nidx = malloc((idx_count>0?idx_count-1:0) * sizeof(*nidx));
    if (idx_count>1 && nidx==NULL) { if(idx){p4crypto_secure_zero(idx,idx_count*sizeof(*idx)); free(idx);} vault_unlock_mu(); return ESP_ERR_NO_MEM; }
    for (size_t i=0,j=0;i<idx_count;i++) if ((int)i!=pos) nidx[j++]=idx[i];
    err = vault_save_index(nidx, idx_count-1);
    if (err==ESP_OK) err = vault_update_header_count((uint32_t)(idx_count-1));
    if (err==ESP_OK) {
        shell_sd_session_t session; if (shell_sd_begin(&session)==ESP_OK){ remove(path); shell_sd_end(&session, VAULT_TAG); }
        s_record_count = (uint32_t)(idx_count-1); vault_touch_activity();
    }
    if (nidx){ p4crypto_secure_zero(nidx,(idx_count-1)*sizeof(*nidx)); free(nidx); }
    if (idx){ p4crypto_secure_zero(idx,idx_count*sizeof(*idx)); free(idx); }
    vault_unlock_mu();
    return err;
}

static const char VAULT_LOWER[]   = "abcdefghijkmnopqrstuvwxyz";
static const char VAULT_UPPER[]   = "ABCDEFGHJKLMNPQRSTUVWXYZ";
static const char VAULT_DIGITS[]  = "23456789";
static const char VAULT_SYMBOLS[] = "!@#$%^&*()-_=+";
static const char VAULT_AMBIG[]   = "loIO01";

static void vault_alphabet_add(char *dst, size_t dst_size, size_t *len,
                               const char *src, bool no_ambiguous)
{
    for (size_t i = 0; src[i] != '\0' && *len + 1 < dst_size; i++) {
        if (no_ambiguous && strchr(VAULT_AMBIG, src[i]) != NULL) continue;
        dst[(*len)++] = src[i];
    }
    dst[*len] = '\0';
}

esp_err_t vault_generate_password_ex(char *out, size_t out_size, size_t len,
                                     uint32_t flags)
{
    char alphabet[128];
    const char *classes[4];
    uint32_t class_flags[4] = { VAULT_GEN_LOWER, VAULT_GEN_UPPER,
                                VAULT_GEN_DIGITS, VAULT_GEN_SYMBOLS };
    size_t alpha_len = 0, forced = 0;

    if (out == NULL || out_size < 2) return ESP_ERR_INVALID_ARG;
    if (len == 0) len = P4_CONFIG_VAULT_GEN_DEFAULT_LEN;
    if (len > P4_CONFIG_VAULT_GEN_MAX_LEN) len = P4_CONFIG_VAULT_GEN_MAX_LEN;
    if (len + 1 > out_size) len = out_size - 1;
    if ((flags & VAULT_GEN_ALL) == 0) flags |= VAULT_GEN_ALL;

    alphabet[0] = '\0';
    classes[0] = VAULT_LOWER; classes[1] = VAULT_UPPER;
    classes[2] = VAULT_DIGITS; classes[3] = VAULT_SYMBOLS;
    for (size_t i = 0; i < 4; i++) {
        if ((flags & class_flags[i]) == 0) continue;
        vault_alphabet_add(alphabet, sizeof(alphabet), &alpha_len,
                           classes[i], (flags & VAULT_GEN_NO_AMBIGUOUS) != 0);
    }
    if (alpha_len == 0) {
        vault_alphabet_add(alphabet, sizeof(alphabet), &alpha_len,
                           "abcdefghijkmnopqrstuvwxyzABCDEFGHJKLMNPQRSTUVWXYZ"
                           "23456789!@#$%^&*()-_=+", false);
    }

    for (size_t i = 0; i < len; i++) {
        uint8_t b = 0;
        p4crypto_random_bytes(&b, 1);
        out[i] = alphabet[b % alpha_len];
    }
    /* Guarantee one character from each selected class, then shuffle. */
    for (size_t c = 0; c < 4 && forced < len; c++) {
        if ((flags & class_flags[c]) == 0) continue;
        {
            char cls[64];
            size_t clen = 0;
            uint8_t b = 0;
            vault_alphabet_add(cls, sizeof(cls), &clen, classes[c],
                               (flags & VAULT_GEN_NO_AMBIGUOUS) != 0);
            if (clen == 0) continue;
            p4crypto_random_bytes(&b, 1);
            out[forced++] = cls[b % clen];
        }
    }
    for (size_t i = len; i > 1; i--) {
        uint8_t b = 0;
        size_t j;
        char tmp;
        p4crypto_random_bytes(&b, 1);
        j = (size_t)b % i;
        tmp = out[i - 1]; out[i - 1] = out[j]; out[j] = tmp;
    }
    out[len] = '\0';
    return ESP_OK;
}

esp_err_t vault_generate_password(char *out, size_t out_size, size_t len)
{
    return vault_generate_password_ex(out, out_size, len, VAULT_GEN_ALL);
}

esp_err_t vault_passwd(const char *old_pass, const char *new_pass)
{
    vault_header_t hdr; uint8_t kek[VAULT_KEY_BYTES], mak[VAULT_KEY_BYTES], dek[VAULT_KEY_BYTES], mac[P4CRYPTO_SHA256_BYTES];
    uint8_t new_kek[VAULT_KEY_BYTES], new_mak[VAULT_KEY_BYTES];
    esp_err_t err;
    if (!old_pass || !new_pass) return ESP_ERR_INVALID_ARG;
    if (strlen(new_pass) < P4_CONFIG_VAULT_PASS_MIN_BYTES || strlen(new_pass) >= P4_CONFIG_VAULT_MASTER_MAX_BYTES) return ESP_ERR_INVALID_ARG;
    err = vault_load_header(&hdr); if (err!=ESP_OK) return err;
    err = vault_derive_keys(old_pass, hdr.salt, sizeof(hdr.salt), hdr.pbkdf2_iters, kek, mak); if (err!=ESP_OK) return err;
    err = vault_header_mac(&hdr, mak, mac);
    if (err!=ESP_OK || !p4crypto_ct_equal(mac, hdr.header_mac, sizeof(mac))) { p4crypto_secure_zero(kek,sizeof(kek)); p4crypto_secure_zero(mak,sizeof(mak)); return ESP_ERR_INVALID_ARG; }
    if (p4crypto_unwrap_key(kek, hdr.dek_nonce, hdr.wrapped_dek, sizeof(hdr.wrapped_dek), hdr.dek_tag, dek) != 0) {
        p4crypto_secure_zero(kek,sizeof(kek)); p4crypto_secure_zero(mak,sizeof(mak)); return ESP_ERR_INVALID_ARG;
    }
    /* new salt/keys */
    p4crypto_random_bytes(hdr.salt, sizeof(hdr.salt));
    err = vault_derive_keys(new_pass, hdr.salt, sizeof(hdr.salt), hdr.pbkdf2_iters, new_kek, new_mak);
    if (err!=ESP_OK) { p4crypto_secure_zero(kek,sizeof(kek)); p4crypto_secure_zero(mak,sizeof(mak)); p4crypto_secure_zero(dek,sizeof(dek)); return err; }
    if (p4crypto_wrap_key(new_kek, dek, sizeof(dek), hdr.dek_nonce, hdr.wrapped_dek, hdr.dek_tag) != 0) {
        p4crypto_secure_zero(kek,sizeof(kek)); p4crypto_secure_zero(mak,sizeof(mak)); p4crypto_secure_zero(new_kek,sizeof(new_kek)); p4crypto_secure_zero(new_mak,sizeof(new_mak)); p4crypto_secure_zero(dek,sizeof(dek)); return ESP_FAIL;
    }
    vault_lock_mu();
    memcpy(s_mak, new_mak, sizeof(s_mak)); /* for header save */
    memcpy(s_dek, dek, sizeof(s_dek));
    err = vault_save_header(&hdr);
    if (err == ESP_OK) { s_open = true; vault_touch_activity(); }
    vault_unlock_mu();
    p4crypto_secure_zero(kek,sizeof(kek)); p4crypto_secure_zero(mak,sizeof(mak)); p4crypto_secure_zero(new_kek,sizeof(new_kek)); p4crypto_secure_zero(new_mak,sizeof(new_mak)); p4crypto_secure_zero(dek,sizeof(dek)); p4crypto_secure_zero(mac,sizeof(mac));
    return err;
}

esp_err_t vault_update(const vault_record_t *rec)
{
    vault_index_entry_t *idx = NULL;
    size_t idx_count = 0;
    int pos;
    vault_payload_t payload;
    uint8_t *blob = NULL;
    size_t blob_len = 0;
    char path[VAULT_PATH_BYTES];
    esp_err_t err;

    if (rec == NULL || !vault_name_valid(rec->name)) return ESP_ERR_INVALID_ARG;
    vault_lock_mu();
    if (!s_open) { vault_unlock_mu(); return ESP_ERR_INVALID_STATE; }
    err = vault_load_index(&idx, &idx_count);
    if (err != ESP_OK) { vault_unlock_mu(); return err; }
    pos = vault_find_index(idx, idx_count, rec->name);
    if (pos < 0) {
        p4crypto_secure_zero(idx, idx_count * sizeof(*idx));
        free(idx); vault_unlock_mu();
        return ESP_ERR_NOT_FOUND;
    }

    memset(&payload, 0, sizeof(payload));
    payload.magic = VAULT_PAYLOAD_MAGIC;
    payload.version = 1;
    vault_copy_str(payload.name, sizeof(payload.name), rec->name);
    vault_copy_str(payload.username, sizeof(payload.username), rec->username);
    vault_copy_str(payload.password, sizeof(payload.password), rec->password);
    vault_copy_str(payload.url, sizeof(payload.url), rec->url);
    vault_copy_str(payload.notes, sizeof(payload.notes), rec->notes);
    vault_copy_str(payload.totp, sizeof(payload.totp), rec->totp);

    err = vault_encrypt_blob((const uint8_t *)&payload, sizeof(payload), &blob, &blob_len);
    p4crypto_secure_zero(&payload, sizeof(payload));
    if (err == ESP_OK) {
        vault_record_path(idx[pos].id, path, sizeof(path));
        err = vault_write_file(path, blob, blob_len);
    }
    if (err == ESP_OK) {
        idx[pos].version = 1;
        idx[pos].payload_len = (uint32_t)blob_len;
        vault_sha256(blob, blob_len, idx[pos].ct_hash);
        err = vault_save_index(idx, idx_count);
        if (err == ESP_OK) err = vault_update_header_count((uint32_t)idx_count);
    }
    if (blob) { p4crypto_secure_zero(blob, blob_len); free(blob); }
    p4crypto_secure_zero(idx, idx_count * sizeof(*idx));
    free(idx);
    if (err == ESP_OK) vault_touch_activity();
    vault_unlock_mu();
    return err;
}

static const char *vault_strcasestr(const char *haystack, const char *needle)
{
    size_t nlen = strlen(needle);
    if (nlen == 0) return haystack;
    for (; *haystack != '\0'; haystack++) {
        size_t i = 0;
        while (i < nlen && haystack[i] != '\0' &&
               tolower((unsigned char)haystack[i]) == tolower((unsigned char)needle[i])) {
            i++;
        }
        if (i == nlen) return haystack;
    }
    return NULL;
}

size_t vault_search(const char *query, vault_entry_info_t *out, size_t max)
{
    vault_index_entry_t *idx = NULL;
    size_t idx_count = 0, found = 0;
    esp_err_t err;

    if (query == NULL || out == NULL || max == 0) return 0;
    vault_lock_mu();
    if (!s_open) { vault_unlock_mu(); return 0; }
    err = vault_load_index(&idx, &idx_count);
    if (err == ESP_OK) {
        for (size_t i = 0; i < idx_count && found < max; i++) {
            if (vault_strcasestr(idx[i].name, query) == NULL) continue;
            memset(&out[found], 0, sizeof(out[found]));
            out[found].id = idx[i].id;
            out[found].version = idx[i].version;
            out[found].flags = idx[i].flags;
            vault_copy_str(out[found].name, sizeof(out[found].name), idx[i].name);
            found++;
        }
    }
    if (idx) { p4crypto_secure_zero(idx, idx_count * sizeof(*idx)); free(idx); }
    if (found > 0) vault_touch_activity();
    vault_unlock_mu();
    return found;
}

esp_err_t vault_verify(void)
{
    vault_header_t hdr;
    uint8_t idx_hash[P4CRYPTO_SHA256_BYTES];
    vault_index_entry_t *idx = NULL;
    size_t count = 0;
    esp_err_t err;

    vault_lock_mu();
    if (!s_open) { vault_unlock_mu(); return ESP_ERR_INVALID_STATE; }
    err = vault_load_header(&hdr);
    if (err == ESP_OK) err = vault_index_hash(idx_hash);
    if (err == ESP_OK && !p4crypto_ct_equal(idx_hash, hdr.index_hash, sizeof(idx_hash))) {
        err = ESP_ERR_INVALID_MAC;
    }
    if (err == ESP_OK) err = vault_load_index(&idx, &count);
    for (size_t i = 0; err == ESP_OK && i < count; i++) {
        char path[VAULT_PATH_BYTES];
        uint8_t *blob = NULL;
        size_t len = 0;
        uint8_t hash[P4CRYPTO_SHA256_BYTES];

        vault_record_path(idx[i].id, path, sizeof(path));
        err = vault_read_file(path, &blob, &len, 65536);
        if (err == ESP_OK) err = vault_sha256(blob, len, hash);
        if (blob) { p4crypto_secure_zero(blob, len); free(blob); }
        if (err == ESP_OK && !p4crypto_ct_equal(hash, idx[i].ct_hash, sizeof(hash))) {
            err = ESP_ERR_INVALID_MAC;
        }
        p4crypto_secure_zero(hash, sizeof(hash));
    }
    if (idx) { p4crypto_secure_zero(idx, count * sizeof(*idx)); free(idx); }
    p4crypto_secure_zero(idx_hash, sizeof(idx_hash));
    if (err == ESP_OK) vault_touch_activity();
    vault_unlock_mu();
    return err;
}

static void vault_root_dir(char *out, size_t out_sz)
{
    char resolved[VAULT_PATH_BYTES];
    const char *base = P4_CONFIG_VAULT_DIR;
    if (shell_fs_resolve_path(base, resolved, sizeof(resolved)) == ESP_OK) base = resolved;
    snprintf(out, out_sz, "%s", base);
}

esp_err_t vault_use(const char *name)
{
    if (name == NULL) return ESP_ERR_INVALID_ARG;
    if (strcmp(name, "default") == 0) name = "";
    if (name[0] != '\0' && !vault_name_valid(name)) return ESP_ERR_INVALID_ARG;
    vault_close();
    snprintf(s_vault_name, sizeof(s_vault_name), "%s", name);
    return ESP_OK;
}

const char *vault_current_name(void)
{
    return s_vault_name[0] != '\0' ? s_vault_name : "default";
}

size_t vault_list_vaults(char names[][P4_CONFIG_VAULT_NAME_BYTES], size_t max)
{
    char root[VAULT_PATH_BYTES];
    shell_sd_session_t session;
    DIR *dir;
    struct dirent *ent;
    size_t count = 0;

    if (names == NULL || max == 0) return 0;
    vault_root_dir(root, sizeof(root));
    if (shell_sd_begin(&session) != ESP_OK) return 0;

    {
        char header[VAULT_PATH_BYTES];
        struct stat st;
        vault_join_path(header, sizeof(header), root, P4_CONFIG_VAULT_HEADER_FILE);
        if (stat(header, &st) == 0) {
            snprintf(names[count], P4_CONFIG_VAULT_NAME_BYTES, "default");
            count++;
        }
    }
    dir = opendir(root);
    if (dir != NULL) {
        while ((ent = readdir(dir)) != NULL && count < max) {
            char path[VAULT_PATH_BYTES];
            struct stat st;
            if (ent->d_name[0] == '.' || ent->d_name[0] == '\0') continue;
            vault_join_path(path, sizeof(path), root, ent->d_name);
            if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
                vault_copy_bounded(names[count], P4_CONFIG_VAULT_NAME_BYTES, ent->d_name);
                count++;
            }
        }
        closedir(dir);
    }
    shell_sd_end(&session, VAULT_TAG);
    return count;
}

esp_err_t vault_delete(void)
{
    char dir[VAULT_PATH_BYTES];
    shell_sd_session_t session;
    DIR *d;
    struct dirent *ent;

    vault_close();
    vault_paths(dir, sizeof(dir), NULL, 0, NULL, 0);
    if (shell_sd_begin(&session) != ESP_OK) return ESP_ERR_INVALID_STATE;
    d = opendir(dir);
    if (d != NULL) {
        while ((ent = readdir(d)) != NULL) {
            char path[VAULT_PATH_BYTES];
            if (ent->d_name[0] == '.') continue;
            vault_join_path(path, sizeof(path), dir, ent->d_name);
            (void)remove(path);
        }
        closedir(d);
    }
    (void)rmdir(dir);
    shell_sd_end(&session, VAULT_TAG);
    return ESP_OK;
}

int vault_password_strength(const char *password)
{
    size_t len;
    bool lower = false, upper = false, digit = false, symbol = false;
    int classes = 0, score = 0, repeats = 0;

    if (password == NULL) return 0;
    len = strlen(password);
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)password[i];
        if (islower(c)) lower = true;
        else if (isupper(c)) upper = true;
        else if (isdigit(c)) digit = true;
        else if (isprint(c)) symbol = true;
        if (i > 0 && password[i] == password[i - 1]) repeats++;
    }
    if (lower) classes++;
    if (upper) classes++;
    if (digit) classes++;
    if (symbol) classes++;
    if (len >= 8) score++;
    if (len >= 12) score++;
    if (len >= 16) score++;
    score += classes;
    score -= repeats / 4;
    if (score < 0) score = 0;
    if (score > 4) score = 4;
    return score;
}

static int vault_base32_value(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a';
    if (c >= '2' && c <= '7') return c - '2' + 26;
    return -1;
}

static size_t vault_base32_decode(const char *in, uint8_t *out, size_t out_size)
{
    uint32_t buffer = 0;
    int bits = 0;
    size_t n = 0;

    for (; *in != '\0'; in++) {
        int v;
        if (*in == ' ' || *in == '-' || *in == '=') continue;
        v = vault_base32_value(*in);
        if (v < 0) return 0;
        buffer = (buffer << 5) | (uint32_t)v;
        bits += 5;
        if (bits >= 8) {
            bits -= 8;
            if (n < out_size) out[n++] = (uint8_t)(buffer >> bits);
        }
    }
    return n;
}

static uint32_t vault_hotp(const uint8_t *key, size_t key_len, uint64_t counter)
{
    const mbedtls_md_info_t *md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA1);
    uint8_t msg[8];
    uint8_t hash[20];
    uint32_t offset, bin;

    if (md == NULL) return 0;
    for (int i = 0; i < 8; i++) {
        msg[7 - i] = (uint8_t)(counter >> (8 * i));
    }
    if (mbedtls_md_hmac(md, key, key_len, msg, sizeof(msg), hash) != 0) return 0;
    offset = hash[19] & 0x0F;
    bin = ((uint32_t)(hash[offset] & 0x7F) << 24) |
          ((uint32_t)hash[offset + 1] << 16) |
          ((uint32_t)hash[offset + 2] << 8) |
          (uint32_t)hash[offset + 3];
    return bin % 1000000u;
}

esp_err_t vault_totp(const char *name, char *out, size_t out_size,
                     uint32_t *remaining_secs)
{
    vault_record_t rec;
    uint8_t secret[64];
    size_t secret_len;
    uint64_t counter;
    uint32_t code;
    time_t now;
    esp_err_t err;

    if (name == NULL || out == NULL || out_size < 7) return ESP_ERR_INVALID_ARG;
    err = vault_get(name, &rec);
    if (err != ESP_OK) return err;
    if (rec.totp[0] == '\0') {
        memset(&rec, 0, sizeof(rec));
        return ESP_ERR_NOT_FOUND;
    }
    secret_len = vault_base32_decode(rec.totp, secret, sizeof(secret));
    memset(&rec, 0, sizeof(rec));
    if (secret_len == 0) {
        p4crypto_secure_zero(secret, sizeof(secret));
        return ESP_ERR_INVALID_ARG;
    }
    now = time(NULL);
    counter = (uint64_t)now / 30u;
    code = vault_hotp(secret, secret_len, counter);
    p4crypto_secure_zero(secret, sizeof(secret));
    snprintf(out, out_size, "%06lu", (unsigned long)code);
    if (remaining_secs != NULL) {
        *remaining_secs = 30u - (uint32_t)((uint64_t)now % 30u);
    }
    return ESP_OK;
}

/* ---- encrypted export / import ----------------------------------------
 * Container (all big-endian except the count, which is host-endian):
 *   "P4VEXP1\0" | salt[16] | count(u32) | { nonce[12] | ct[payload] | tag[16] }...
 * The key is PBKDF2-HMAC-SHA256(passphrase, salt, P4_CONFIG_VAULT_PBKDF2_ITERS).
 * The container is streamed, so a full vault never needs a large contiguous
 * buffer, and no plaintext ever touches the SD card.
 */
#define VAULT_EXPORT_MAGIC "P4VEXP1"

static void vault_payload_from_record(vault_payload_t *payload, const vault_record_t *rec)
{
    memset(payload, 0, sizeof(*payload));
    payload->magic = VAULT_PAYLOAD_MAGIC;
    payload->version = 1;
    vault_copy_str(payload->name, sizeof(payload->name), rec->name);
    vault_copy_str(payload->username, sizeof(payload->username), rec->username);
    vault_copy_str(payload->password, sizeof(payload->password), rec->password);
    vault_copy_str(payload->url, sizeof(payload->url), rec->url);
    vault_copy_str(payload->notes, sizeof(payload->notes), rec->notes);
    vault_copy_str(payload->totp, sizeof(payload->totp), rec->totp);
}

esp_err_t vault_export(const char *path, const char *passphrase)
{
    static const uint8_t magic[8] = { 'P','4','V','E','X','P','1','\0' };
    vault_entry_info_t entries[P4_CONFIG_VAULT_MAX_RECORDS];
    size_t count = 0;
    uint8_t salt[16], key[VAULT_KEY_BYTES];
    uint32_t n32;
    char resolved[VAULT_PATH_BYTES];
    shell_sd_session_t session;
    FILE *f;
    esp_err_t err;

    if (path == NULL || passphrase == NULL || strlen(passphrase) < 8) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!vault_is_open()) return ESP_ERR_INVALID_STATE;
    err = vault_list(entries, P4_CONFIG_VAULT_MAX_RECORDS, &count);
    if (err != ESP_OK) return err;
    if (shell_fs_resolve_path(path, resolved, sizeof(resolved)) != ESP_OK) {
        return ESP_ERR_INVALID_ARG;
    }
    if (shell_sd_begin(&session) != ESP_OK) return ESP_ERR_INVALID_STATE;
    f = fopen(resolved, "wb");
    if (f == NULL) { shell_sd_end(&session, VAULT_TAG); return ESP_FAIL; }

    p4crypto_random_bytes(salt, sizeof(salt));
    err = p4crypto_pbkdf2_sha256(passphrase, strlen(passphrase), salt, sizeof(salt),
                                 P4_CONFIG_VAULT_PBKDF2_ITERS, key) == 0 ? ESP_OK : ESP_FAIL;
    n32 = (uint32_t)count;
    if (err == ESP_OK &&
        (fwrite(magic, 1, sizeof(magic), f) != sizeof(magic) ||
         fwrite(salt, 1, sizeof(salt), f) != sizeof(salt) ||
         fwrite(&n32, 1, sizeof(n32), f) != sizeof(n32))) {
        err = ESP_FAIL;
    }
    for (size_t i = 0; err == ESP_OK && i < count; i++) {
        vault_record_t rec;
        vault_payload_t payload;
        uint8_t nonce[P4CRYPTO_GCM_NONCE_BYTES];
        uint8_t ct[sizeof(vault_payload_t)];
        uint8_t tag[P4CRYPTO_GCM_TAG_BYTES];

        err = vault_get(entries[i].name, &rec);
        if (err != ESP_OK) break;
        vault_payload_from_record(&payload, &rec);
        memset(&rec, 0, sizeof(rec));
        p4crypto_random_bytes(nonce, sizeof(nonce));
        if (p4crypto_gcm_oneshot(true, key, nonce, (const uint8_t *)&payload,
                                 sizeof(payload), ct, tag) != 0) {
            err = ESP_FAIL;
        }
        p4crypto_secure_zero(&payload, sizeof(payload));
        if (err == ESP_OK &&
            (fwrite(nonce, 1, sizeof(nonce), f) != sizeof(nonce) ||
             fwrite(ct, 1, sizeof(ct), f) != sizeof(ct) ||
             fwrite(tag, 1, sizeof(tag), f) != sizeof(tag))) {
            err = ESP_FAIL;
        }
        p4crypto_secure_zero(ct, sizeof(ct));
        p4crypto_secure_zero(tag, sizeof(tag));
    }
    if (fflush(f) != 0) err = ESP_FAIL;
    if (fclose(f) != 0) err = ESP_FAIL;
    shell_sd_end(&session, VAULT_TAG);
    p4crypto_secure_zero(key, sizeof(key));
    p4crypto_secure_zero(salt, sizeof(salt));
    return err;
}

esp_err_t vault_import(const char *path, const char *passphrase, bool replace)
{
    uint8_t magic[8], salt[16], key[VAULT_KEY_BYTES];
    uint32_t n32 = 0;
    char resolved[VAULT_PATH_BYTES];
    shell_sd_session_t session;
    FILE *f;
    esp_err_t err = ESP_OK;

    if (path == NULL || passphrase == NULL || strlen(passphrase) < 8) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!vault_is_open()) return ESP_ERR_INVALID_STATE;
    if (shell_fs_resolve_path(path, resolved, sizeof(resolved)) != ESP_OK) {
        return ESP_ERR_INVALID_ARG;
    }
    if (shell_sd_begin(&session) != ESP_OK) return ESP_ERR_INVALID_STATE;
    f = fopen(resolved, "rb");
    if (f == NULL) { shell_sd_end(&session, VAULT_TAG); return ESP_ERR_NOT_FOUND; }

    if (fread(magic, 1, sizeof(magic), f) != sizeof(magic) ||
        memcmp(magic, VAULT_EXPORT_MAGIC, 7) != 0 ||
        fread(salt, 1, sizeof(salt), f) != sizeof(salt) ||
        fread(&n32, 1, sizeof(n32), f) != sizeof(n32) ||
        n32 > P4_CONFIG_VAULT_MAX_RECORDS) {
        err = ESP_ERR_INVALID_SIZE;
    }
    if (err == ESP_OK) {
        err = p4crypto_pbkdf2_sha256(passphrase, strlen(passphrase), salt, sizeof(salt),
                                     P4_CONFIG_VAULT_PBKDF2_ITERS, key) == 0
                  ? ESP_OK : ESP_FAIL;
    }
    for (uint32_t i = 0; err == ESP_OK && i < n32; i++) {
        uint8_t nonce[P4CRYPTO_GCM_NONCE_BYTES];
        uint8_t ct[sizeof(vault_payload_t)];
        uint8_t tag[P4CRYPTO_GCM_TAG_BYTES];
        uint8_t check[P4CRYPTO_GCM_TAG_BYTES];
        uint8_t plain[sizeof(vault_payload_t)];
        vault_payload_t payload;
        vault_record_t rec;

        if (fread(nonce, 1, sizeof(nonce), f) != sizeof(nonce) ||
            fread(ct, 1, sizeof(ct), f) != sizeof(ct) ||
            fread(tag, 1, sizeof(tag), f) != sizeof(tag)) {
            err = ESP_ERR_INVALID_SIZE;
            break;
        }
        if (p4crypto_gcm_oneshot(false, key, nonce, ct, sizeof(ct), plain, check) != 0 ||
            !p4crypto_ct_equal(check, tag, sizeof(check))) {
            p4crypto_secure_zero(plain, sizeof(plain));
            p4crypto_secure_zero(check, sizeof(check));
            err = ESP_ERR_INVALID_MAC;
            break;
        }
        p4crypto_secure_zero(check, sizeof(check));
        memcpy(&payload, plain, sizeof(payload));
        p4crypto_secure_zero(plain, sizeof(plain));
        if (payload.magic != VAULT_PAYLOAD_MAGIC) {
            err = ESP_ERR_INVALID_RESPONSE;
            break;
        }
        memset(&rec, 0, sizeof(rec));
        vault_copy_str(rec.name, sizeof(rec.name), payload.name);
        vault_copy_str(rec.username, sizeof(rec.username), payload.username);
        vault_copy_str(rec.password, sizeof(rec.password), payload.password);
        vault_copy_str(rec.url, sizeof(rec.url), payload.url);
        vault_copy_str(rec.notes, sizeof(rec.notes), payload.notes);
        vault_copy_str(rec.totp, sizeof(rec.totp), payload.totp);
        p4crypto_secure_zero(&payload, sizeof(payload));

        {
            uint32_t id = 0;
            err = vault_add(&rec, &id);
            if (err == ESP_ERR_INVALID_STATE) {
                /* Already present: replace only when asked, otherwise skip
                 * the duplicate and keep importing the rest. */
                err = replace ? vault_update(&rec) : ESP_OK;
            }
        }
        memset(&rec, 0, sizeof(rec));
    }
    fclose(f);
    shell_sd_end(&session, VAULT_TAG);
    p4crypto_secure_zero(key, sizeof(key));
    p4crypto_secure_zero(salt, sizeof(salt));
    return err;
}

/* ---- browser-compatible CSV (plaintext; the caller must warn) ---------- */

esp_err_t vault_export_csv(const char *path)
{
    vault_entry_info_t entries[P4_CONFIG_VAULT_MAX_RECORDS];
    size_t count = 0;
    char resolved[VAULT_PATH_BYTES];
    shell_sd_session_t session;
    FILE *f;
    esp_err_t err;

    if (path == NULL || path[0] == '\0') return ESP_ERR_INVALID_ARG;
    if (!vault_is_open()) return ESP_ERR_INVALID_STATE;
    err = vault_list(entries, P4_CONFIG_VAULT_MAX_RECORDS, &count);
    if (err != ESP_OK) return err;
    if (shell_fs_resolve_path(path, resolved, sizeof(resolved)) != ESP_OK) {
        return ESP_ERR_INVALID_ARG;
    }
    if (shell_sd_begin(&session) != ESP_OK) return ESP_ERR_INVALID_STATE;
    f = fopen(resolved, "w");
    if (f == NULL) { shell_sd_end(&session, VAULT_TAG); return ESP_FAIL; }

    fputs("name,url,username,password,note\n", f);
    for (size_t i = 0; err == ESP_OK && i < count; i++) {
        vault_record_t rec;
        err = vault_get(entries[i].name, &rec);
        if (err != ESP_OK) break;
        csv_write_field(f, rec.name); fputc(',', f);
        csv_write_field(f, rec.url); fputc(',', f);
        csv_write_field(f, rec.username); fputc(',', f);
        csv_write_field(f, rec.password); fputc(',', f);
        csv_write_field(f, rec.notes); fputc('\n', f);
        memset(&rec, 0, sizeof(rec));
    }
    if (fflush(f) != 0) err = ESP_FAIL;
    if (fclose(f) != 0) err = ESP_FAIL;
    shell_sd_end(&session, VAULT_TAG);
    return err;
}

enum {
    VAULT_CSV_NAME, VAULT_CSV_URL, VAULT_CSV_USER,
    VAULT_CSV_PASS, VAULT_CSV_NOTES, VAULT_CSV_TOTP, VAULT_CSV_COLS
};

static int vault_csv_column(const char *name)
{
    if (!strcasecmp(name, "name") || !strcasecmp(name, "title")) return VAULT_CSV_NAME;
    if (!strcasecmp(name, "url") || !strcasecmp(name, "login_uri") ||
        !strcasecmp(name, "uri") || !strcasecmp(name, "website")) return VAULT_CSV_URL;
    if (!strcasecmp(name, "username") || !strcasecmp(name, "login_username") ||
        !strcasecmp(name, "user") || !strcasecmp(name, "login")) return VAULT_CSV_USER;
    if (!strcasecmp(name, "password") || !strcasecmp(name, "login_password") ||
        !strcasecmp(name, "pass")) return VAULT_CSV_PASS;
    if (!strcasecmp(name, "note") || !strcasecmp(name, "notes") ||
        !strcasecmp(name, "extra") || !strcasecmp(name, "comments")) return VAULT_CSV_NOTES;
    if (!strcasecmp(name, "totp") || !strcasecmp(name, "login_totp") ||
        !strcasecmp(name, "otp")) return VAULT_CSV_TOTP;
    return -1;
}

static const char *vault_csv_field(char *fields[], int nf, int idx)
{
    if (idx < 0 || idx >= nf) return "";
    return fields[idx];
}

esp_err_t vault_import_csv(const char *path, bool replace)
{
    uint8_t *data = NULL;
    size_t len = 0;
    const char *p, *end;
    char scratch[2048];
    char *fields[16];
    char resolved[VAULT_PATH_BYTES];
    int nf;
    int col[VAULT_CSV_COLS] = { 0, 1, 2, 3, 4, -1 };
    bool header = false;
    esp_err_t err = ESP_OK;

    if (path == NULL || path[0] == '\0') return ESP_ERR_INVALID_ARG;
    if (!vault_is_open()) return ESP_ERR_INVALID_STATE;
    /* `sd:/...` is the shell spelling; vault_read_file() needs the VFS path. */
    if (shell_fs_resolve_path(path, resolved, sizeof(resolved)) != ESP_OK) {
        return ESP_ERR_INVALID_ARG;
    }
    err = vault_read_file(resolved, &data, &len, 1024 * 1024);
    if (err != ESP_OK) return err;
    p = (const char *)data;
    end = p + len;
    if (len >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF) p += 3;

    nf = csv_next_record(&p, end, scratch, sizeof(scratch), fields, 16);
    if (nf <= 0) { free(data); return ESP_ERR_INVALID_SIZE; }
    for (int i = 0; i < nf; i++) {
        if (vault_csv_column(fields[i]) >= 0) { header = true; break; }
    }
    if (header) {
        for (int i = 0; i < VAULT_CSV_COLS; i++) col[i] = -1;
        for (int i = 0; i < nf; i++) {
            int c = vault_csv_column(fields[i]);
            if (c >= 0 && col[c] < 0) col[c] = i;
        }
        nf = csv_next_record(&p, end, scratch, sizeof(scratch), fields, 16);
    }
    while (nf > 0 && err == ESP_OK) {
        const char *name = vault_csv_field(fields, nf, col[VAULT_CSV_NAME]);
        const char *url = vault_csv_field(fields, nf, col[VAULT_CSV_URL]);
        /* Firefox exports have no title column: use the URL as the name. */
        if (name[0] == '\0' && url[0] != '\0') name = url;
        if (name[0] != '\0') {
            vault_record_t rec;
            uint32_t id = 0;
            memset(&rec, 0, sizeof(rec));
            vault_copy_str(rec.name, sizeof(rec.name), name);
            vault_copy_str(rec.url, sizeof(rec.url), url);
            vault_copy_str(rec.username, sizeof(rec.username),
                           vault_csv_field(fields, nf, col[VAULT_CSV_USER]));
            vault_copy_str(rec.password, sizeof(rec.password),
                           vault_csv_field(fields, nf, col[VAULT_CSV_PASS]));
            vault_copy_str(rec.notes, sizeof(rec.notes),
                           vault_csv_field(fields, nf, col[VAULT_CSV_NOTES]));
            vault_copy_str(rec.totp, sizeof(rec.totp),
                           vault_csv_field(fields, nf, col[VAULT_CSV_TOTP]));
            err = vault_add(&rec, &id);
            if (err == ESP_ERR_INVALID_STATE) {
                err = replace ? vault_update(&rec) : ESP_OK;
            }
            memset(&rec, 0, sizeof(rec));
        }
        nf = csv_next_record(&p, end, scratch, sizeof(scratch), fields, 16);
    }
    free(data);
    return err;
}
