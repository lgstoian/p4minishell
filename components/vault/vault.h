/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "p4minishell_config.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file vault.h
 * @module vault
 * @layer leaf
 * @domain crypto
 * @provides encrypted password vault on SD
 * @status experimental
 * @test test/main/test_vault.c
 * @hard-rule ai-context.md#module-layering-rules
 * @brief Encrypted credential vault stored on SD.
 *
 * Secrets are encrypted at rest with AES-256-GCM under a random DEK. The DEK is
 * wrapped by a KEK derived from the master password (PBKDF2-HMAC-SHA256). The
 * device is the root of trust; plaintext secrets exist only in RAM briefly.
 */

typedef struct {
    uint32_t id;
    uint32_t version;
    uint32_t flags;
    char name[P4_CONFIG_VAULT_NAME_BYTES];
} vault_entry_info_t;

typedef struct {
    char name[P4_CONFIG_VAULT_NAME_BYTES];
    char username[P4_CONFIG_VAULT_USER_BYTES];
    char password[P4_CONFIG_VAULT_PASS_BYTES];
    char url[P4_CONFIG_VAULT_URL_BYTES];
    char notes[P4_CONFIG_VAULT_NOTES_BYTES];
    char totp[P4_CONFIG_VAULT_TOTP_BYTES];
} vault_record_t;

esp_err_t vault_create(const char *master_pass);
esp_err_t vault_open(const char *master_pass);
void      vault_close(void);
bool      vault_is_open(void);
bool      vault_exists(void);
uint32_t  vault_record_count(void);
esp_err_t vault_add(const vault_record_t *rec, uint32_t *out_id);
esp_err_t vault_update(const vault_record_t *rec);
esp_err_t vault_get(const char *name, vault_record_t *out);
esp_err_t vault_rm(const char *name);
esp_err_t vault_list(vault_entry_info_t *out, size_t max, size_t *out_count);
size_t    vault_search(const char *query, vault_entry_info_t *out, size_t max);
esp_err_t vault_passwd(const char *old_pass, const char *new_pass);
esp_err_t vault_generate_password(char *out, size_t out_size, size_t len);

/* Character-class flags for vault_generate_password_ex(). */
#define VAULT_GEN_LOWER         0x01u
#define VAULT_GEN_UPPER         0x02u
#define VAULT_GEN_DIGITS        0x04u
#define VAULT_GEN_SYMBOLS       0x08u
#define VAULT_GEN_NO_AMBIGUOUS  0x10u
#define VAULT_GEN_ALL           (VAULT_GEN_LOWER | VAULT_GEN_UPPER | \
                                 VAULT_GEN_DIGITS | VAULT_GEN_SYMBOLS)

esp_err_t vault_generate_password_ex(char *out, size_t out_size, size_t len,
                                     uint32_t flags);

/** RFC 6238 TOTP (6 digits, 30 s period) from the record's base32 secret. */
esp_err_t vault_totp(const char *name, char *out, size_t out_size,
                     uint32_t *remaining_secs);

/** Rough password strength score, 0 (weak) .. 4 (strong). */
int vault_password_strength(const char *password);

/** Recompute the index hash and every record hash; ESP_OK when intact. */
esp_err_t vault_verify(void);

/* ---- named vaults -------------------------------------------------- */
/** Switch to a named vault ("" or "default" = the root sd:/VAULT). */
esp_err_t vault_use(const char *name);
const char *vault_current_name(void);
/** List vault directory names under sd:/VAULT (excluding files). */
size_t vault_list_vaults(char names[][P4_CONFIG_VAULT_NAME_BYTES], size_t max);

/* ---- lifecycle / policy ------------------------------------------- */
/** Remove the current vault (header, index and every record file). */
esp_err_t vault_delete(void);

/** Runtime auto-lock timeout (0 disables); starts at the compile-time value. */
void     vault_set_autolock(uint32_t secs);
uint32_t vault_autolock_secs(void);
/** Seconds left in the failed-open lockout (0 when not locked). */
uint32_t vault_lockout_remaining(void);

/* ---- encrypted export / import ------------------------------------ */
/** Export every record to an encrypted P4VEXP1 container. */
esp_err_t vault_export(const char *path, const char *passphrase);
/** Import records from a P4VEXP1 container; @p replace overwrites by name. */
esp_err_t vault_import(const char *path, const char *passphrase, bool replace);

/**
 * Export every record to a PLAINTEXT browser-compatible CSV
 * (`name,url,username,password,note`, the Chrome/Edge column order).
 * The caller must warn the user: the file contains every password.
 */
esp_err_t vault_export_csv(const char *path);
/**
 * Import a browser CSV (Chrome `name,url,username,password,note`,
 * Bitwarden `login_*`, or Firefox `url,username,password,...`).
 * @p replace overwrites records whose name already exists.
 */
esp_err_t vault_import_csv(const char *path, bool replace);

void      vault_autolock_tick(void);
void      vault_touch_activity(void);

#ifdef __cplusplus
}
#endif
