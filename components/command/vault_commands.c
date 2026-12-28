/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file vault_commands.c
 * @brief `vault` - encrypted password/secret store (AES-256-GCM, SD-backed).
 */

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "batch.h"
#include "command.h"
#include "p4minishell_config.h"
#include "shell.h"
#include "storage_commands.h"
#include "hid_type.h"
#include "vault.h"
#include "esp_err.h"
#include "ansi_palette.h"

static void vault_usage(void)
{
    shell_print_usage("Usage: vault status|create|open|close|lock|list|find <q>|add <name>|"
                      "edit <name>|get <name> [/show]|totp <name>|copy <name> [field]|type <name>|"
                      "rm <name>|passwd|gen [len] [/upper] [/lower] [/digits] [/symbols] "
                      "[/no-ambiguous]|strength|state|autolock [secs|on|off]|verify|"
                      "use <name>|vaults|delete|export <file>|import <file> [/replace]|"
                      "export-csv <file>|import-csv <file> [/replace]");
}

static void vault_print_error(esp_err_t err)
{
    if (err == ESP_ERR_TIMEOUT) {
        shell_print_error("vault: too many attempts, wait %lu s",
                          (unsigned long)vault_lockout_remaining());
    } else if (err == ESP_ERR_INVALID_MAC) {
        shell_print_error("vault: integrity check failed (tampered or rolled-back data)");
    } else if (err == ESP_ERR_NOT_FOUND) {
        shell_print_error("vault: not found");
    } else {
        shell_print_error("vault: %s", esp_err_to_name(err));
    }
}

static bool vault_read_hidden(const char *prompt, char *out, size_t out_size)
{
    shell_transcript_append_text(prompt);
    if (!shell_read_line_hidden(out, out_size, P4_CONFIG_KEY_WAIT_TIMEOUT_MS)) {
        shell_transcript_append_text("\n");
        shell_print_error("vault: input cancelled");
        return false;
    }
    shell_transcript_append_text("\n");
    return true;
}

static bool vault_read_plain(const char *prompt, char *out, size_t out_size)
{
    shell_transcript_append_text(prompt);
    if (!shell_read_line(out, out_size, P4_CONFIG_KEY_WAIT_TIMEOUT_MS)) {
        shell_transcript_append_text("\n");
        shell_print_error("vault: input cancelled");
        return false;
    }
    shell_transcript_append_text("\n");
    size_t n = strlen(out);
    while (n > 0 && (out[n-1] == '\r' || out[n-1] == '\n')) out[--n] = '\0';
    return true;
}

/* Prompt `label [current]: `; an empty answer keeps the current value.
 * `current` may alias `out` (the edit flow passes the same record field), so
 * snapshot it before the read overwrites the buffer. */
static bool vault_read_default(const char *label, const char *current,
                               char *out, size_t out_size)
{
    char saved[P4_CONFIG_VAULT_NOTES_BYTES];
    char prompt[P4_CONFIG_VAULT_NOTES_BYTES + 64];
    snprintf(saved, sizeof(saved), "%s", current);
    snprintf(prompt, sizeof(prompt), "%s [%s]: ", label, saved);
    if (!vault_read_plain(prompt, out, out_size)) return false;
    if (out[0] == '\0') snprintf(out, out_size, "%s", saved);
    return true;
}

static int vault_cmd_status(void)
{
    if (!vault_exists()) {
        shell_print_muted("vault: no vault (use `vault create`)");
        return 1;
    }
    if (vault_is_open()) {
        shell_print_ok("vault: open (%lu record(s))", (unsigned long)vault_record_count());
    } else {
        shell_print_muted("vault: locked");
    }
    return 0;
}

static int vault_cmd_state(void)
{
    shell_transcript_appendf_ansi(SH_LBL "vault.name:     " SH_RST "%s\n", vault_current_name());
    shell_transcript_appendf_ansi(SH_LBL "vault.exists:   " SH_RST "%s\n", vault_exists() ? "yes" : "no");
    shell_transcript_appendf_ansi(SH_LBL "vault.open:     " SH_RST "%s\n", vault_is_open() ? "yes" : "no");
    shell_transcript_appendf_ansi(SH_LBL "vault.records:  " SH_RST "%lu\n", (unsigned long)vault_record_count());
    shell_transcript_appendf_ansi(SH_LBL "vault.autolock: " SH_RST "%lu s%s\n",
                                  (unsigned long)vault_autolock_secs(),
                                  vault_autolock_secs() == 0 ? " (off)" : "");
    shell_transcript_appendf_ansi(SH_LBL "vault.lockout:  " SH_RST "%lu s\n",
                                  (unsigned long)vault_lockout_remaining());
    return 0;
}

static int vault_cmd_create(void)
{
    char pass1[P4_CONFIG_VAULT_MASTER_MAX_BYTES];
    char pass2[P4_CONFIG_VAULT_MASTER_MAX_BYTES];
    esp_err_t err;

    if (vault_exists()) { shell_print_error("vault: already exists"); return 1; }
    if (!vault_read_hidden("New master password: ", pass1, sizeof(pass1))) return 1;
    if (strlen(pass1) < P4_CONFIG_VAULT_PASS_MIN_BYTES) {
        memset(pass1,0,sizeof(pass1));
        shell_print_error("vault: password must be at least %d characters", P4_CONFIG_VAULT_PASS_MIN_BYTES);
        return 1;
    }
    if (!vault_read_hidden("Confirm password: ", pass2, sizeof(pass2))) { memset(pass1,0,sizeof(pass1)); return 1; }
    if (strcmp(pass1, pass2) != 0) {
        memset(pass1,0,sizeof(pass1)); memset(pass2,0,sizeof(pass2));
        shell_print_error("vault: passwords do not match");
        return 1;
    }
    memset(pass2,0,sizeof(pass2));
    err = vault_create(pass1);
    memset(pass1,0,sizeof(pass1));
    if (err != ESP_OK) { vault_print_error(err); return 1; }
    shell_print_ok("vault: created and opened");
    return 0;
}

static int vault_cmd_open(void)
{
    char pass[P4_CONFIG_VAULT_MASTER_MAX_BYTES];
    esp_err_t err;
    if (!vault_exists()) { shell_print_error("vault: no vault (use `vault create`)"); return 1; }
    if (vault_is_open()) { shell_print_muted("vault: already open"); return 0; }
    if (!vault_read_hidden("Master password: ", pass, sizeof(pass))) return 1;
    err = vault_open(pass);
    memset(pass,0,sizeof(pass));
    if (err != ESP_OK) { vault_print_error(err); return 1; }
    shell_print_ok("vault: opened (%lu record(s))", (unsigned long)vault_record_count());
    return 0;
}

static int vault_cmd_close(void)
{
    vault_close();
    shell_print_ok("vault: locked");
    return 0;
}

static int vault_cmd_list(void)
{
    vault_entry_info_t entries[P4_CONFIG_VAULT_MAX_RECORDS];
    size_t count = 0;
    esp_err_t err;
    if (!vault_is_open()) { shell_print_error("vault: locked (use `vault open`)"); return 1; }
    err = vault_list(entries, P4_CONFIG_VAULT_MAX_RECORDS, &count);
    if (err != ESP_OK) { vault_print_error(err); return 1; }
    if (count == 0) { shell_print_muted("vault: empty"); return 0; }
    for (size_t i=0;i<count;i++) {
        shell_transcript_appendf_ansi(SH_RST "  %3lu  %s" SH_RST "\n", (unsigned long)entries[i].id, entries[i].name);
    }
    shell_print_ok("%lu record(s)", (unsigned long)count);
    return 0;
}

static int vault_cmd_find(const char *query)
{
    vault_entry_info_t entries[P4_CONFIG_VAULT_MAX_RECORDS];
    size_t count;
    if (!vault_is_open()) { shell_print_error("vault: locked (use `vault open`)"); return 1; }
    if (query == NULL || query[0] == '\0') { shell_print_error("vault: missing query"); return 2; }
    count = vault_search(query, entries, P4_CONFIG_VAULT_MAX_RECORDS);
    if (count == 0) { shell_print_muted("vault: no match"); return 0; }
    for (size_t i = 0; i < count; i++) {
        shell_transcript_appendf_ansi(SH_RST "  %3lu  %s" SH_RST "\n",
                                      (unsigned long)entries[i].id, entries[i].name);
    }
    shell_print_ok("%lu match(es)", (unsigned long)count);
    return 0;
}

static int vault_cmd_add(const char *name)
{
    vault_record_t rec;
    char pass[P4_CONFIG_VAULT_PASS_BYTES];
    esp_err_t err;
    uint32_t id = 0;
    if (!vault_is_open()) { shell_print_error("vault: locked (use `vault open`)"); return 1; }
    if (name == NULL || name[0] == '\0') { shell_print_error("vault: missing name"); return 2; }
    memset(&rec,0,sizeof(rec));
    snprintf(rec.name, sizeof(rec.name), "%s", name);
    if (!vault_read_plain("Username: ", rec.username, sizeof(rec.username))) return 1;
    shell_print_muted("Password (leave empty to generate):");
    if (!vault_read_hidden("Password: ", pass, sizeof(pass))) return 1;
    if (pass[0] == '\0') {
        vault_generate_password(rec.password, sizeof(rec.password), P4_CONFIG_VAULT_GEN_DEFAULT_LEN);
        shell_print_ok("generated password (use `vault get %s /show` to view)", name);
    } else {
        snprintf(rec.password, sizeof(rec.password), "%s", pass);
    }
    memset(pass,0,sizeof(pass));
    if (!vault_read_plain("URL: ", rec.url, sizeof(rec.url))) return 1;
    if (!vault_read_plain("Notes: ", rec.notes, sizeof(rec.notes))) return 1;
    if (!vault_read_plain("TOTP secret (optional): ", rec.totp, sizeof(rec.totp))) return 1;
    err = vault_add(&rec, &id);
    memset(&rec,0,sizeof(rec));
    if (err != ESP_OK) { vault_print_error(err); return 1; }
    shell_print_ok("vault: saved %s (id %lu)", name, (unsigned long)id);
    return 0;
}

static int vault_cmd_edit(const char *name)
{
    vault_record_t rec;
    char pass[P4_CONFIG_VAULT_PASS_BYTES];
    char totp[P4_CONFIG_VAULT_TOTP_BYTES];
    esp_err_t err;
    if (!vault_is_open()) { shell_print_error("vault: locked (use `vault open`)"); return 1; }
    if (name == NULL || name[0] == '\0') { shell_print_error("vault: missing name"); return 2; }
    err = vault_get(name, &rec);
    if (err != ESP_OK) { vault_print_error(err); return 1; }
    if (!vault_read_default("Username", rec.username, rec.username, sizeof(rec.username))) {
        memset(&rec,0,sizeof(rec)); return 1;
    }
    shell_print_muted("Password (leave empty to keep):");
    if (!vault_read_hidden("Password: ", pass, sizeof(pass))) { memset(&rec,0,sizeof(rec)); return 1; }
    if (pass[0] != '\0') snprintf(rec.password, sizeof(rec.password), "%s", pass);
    memset(pass,0,sizeof(pass));
    if (!vault_read_default("URL", rec.url, rec.url, sizeof(rec.url))) { memset(&rec,0,sizeof(rec)); return 1; }
    if (!vault_read_default("Notes", rec.notes, rec.notes, sizeof(rec.notes))) { memset(&rec,0,sizeof(rec)); return 1; }
    shell_print_muted("TOTP secret (leave empty to keep):");
    if (!vault_read_hidden("TOTP: ", totp, sizeof(totp))) { memset(&rec,0,sizeof(rec)); return 1; }
    if (totp[0] != '\0') snprintf(rec.totp, sizeof(rec.totp), "%s", totp);
    memset(totp,0,sizeof(totp));
    err = vault_update(&rec);
    memset(&rec,0,sizeof(rec));
    if (err != ESP_OK) { vault_print_error(err); return 1; }
    shell_print_ok("vault: updated %s", name);
    return 0;
}

static int vault_cmd_get(const char *name, bool show)
{
    vault_record_t rec;
    esp_err_t err;
    if (!vault_is_open()) { shell_print_error("vault: locked (use `vault open`)"); return 1; }
    if (!name || !name[0]) { shell_print_error("vault: missing name"); return 2; }
    err = vault_get(name, &rec);
    if (err != ESP_OK) { vault_print_error(err); return 1; }
    shell_transcript_appendf_ansi(SH_LBL "Name:     " SH_RST "%s\n", rec.name);
    shell_transcript_appendf_ansi(SH_LBL "Username: " SH_RST "%s\n", rec.username);
    if (show) shell_transcript_appendf_ansi(SH_LBL "Password: " SH_RST "%s\n", rec.password);
    else shell_transcript_appendf_ansi(SH_LBL "Password: " SH_MUTE "********  (use /show to reveal)" SH_RST "\n");
    shell_transcript_appendf_ansi(SH_LBL "URL:      " SH_RST "%s\n", rec.url);
    shell_transcript_appendf_ansi(SH_LBL "Notes:    " SH_RST "%s\n", rec.notes);
    if (rec.totp[0]) shell_transcript_appendf_ansi(SH_LBL "TOTP:     " SH_MUTE "(configured; use `vault totp %s`)" SH_RST "\n", rec.name);
    memset(&rec,0,sizeof(rec));
    return 0;
}

static int vault_cmd_totp(const char *name)
{
    char code[8];
    uint32_t remaining = 0;
    esp_err_t err;
    if (!vault_is_open()) { shell_print_error("vault: locked (use `vault open`)"); return 1; }
    if (name == NULL || name[0] == '\0') { shell_print_error("vault: missing name"); return 2; }
    err = vault_totp(name, code, sizeof(code), &remaining);
    if (err == ESP_ERR_NOT_FOUND) { shell_print_error("vault: no TOTP secret for %s", name); return 1; }
    if (err != ESP_OK) { vault_print_error(err); return 1; }
    shell_transcript_appendf_ansi(SH_RST "%s  " SH_MUTE "(%lu s left)" SH_RST "\n",
                                  code, (unsigned long)remaining);
    return 0;
}

static int vault_cmd_copy(const char *name, const char *field)
{
    vault_record_t rec;
    const char *value = NULL;
    esp_err_t err;
    if (!vault_is_open()) { shell_print_error("vault: locked (use `vault open`)"); return 1; }
    if (name == NULL || name[0] == '\0') { shell_print_error("vault: missing name"); return 2; }
    err = vault_get(name, &rec);
    if (err != ESP_OK) { vault_print_error(err); return 1; }
    if (field == NULL || strcasecmp(field, "password") == 0 || strcasecmp(field, "pass") == 0) {
        value = rec.password; field = "password";
    } else if (strcasecmp(field, "username") == 0 || strcasecmp(field, "user") == 0) {
        value = rec.username; field = "username";
    } else if (strcasecmp(field, "url") == 0) {
        value = rec.url; field = "url";
    } else {
        memset(&rec,0,sizeof(rec));
        shell_print_error("vault: unknown field (password|username|url)");
        return 2;
    }
    shell_clipboard_set(value);
    memset(&rec,0,sizeof(rec));
    shell_print_ok("vault: copied %s to clipboard (cleared on reboot)", field);
    return 0;
}

static int vault_cmd_rm(const char *name)
{
    esp_err_t err;
    if (!vault_is_open()) { shell_print_error("vault: locked (use `vault open`)"); return 1; }
    if (!name || !name[0]) { shell_print_error("vault: missing name"); return 2; }
    err = vault_rm(name);
    if (err != ESP_OK) { vault_print_error(err); return 1; }
    shell_print_ok("vault: removed %s", name);
    return 0;
}

static int vault_cmd_passwd(void)
{
    char oldp[P4_CONFIG_VAULT_MASTER_MAX_BYTES];
    char new1[P4_CONFIG_VAULT_MASTER_MAX_BYTES];
    char new2[P4_CONFIG_VAULT_MASTER_MAX_BYTES];
    esp_err_t err;
    if (!vault_exists()) { shell_print_error("vault: no vault"); return 1; }
    if (!vault_read_hidden("Current master password: ", oldp, sizeof(oldp))) return 1;
    if (!vault_read_hidden("New master password: ", new1, sizeof(new1))) { memset(oldp,0,sizeof(oldp)); return 1; }
    if (strlen(new1) < P4_CONFIG_VAULT_PASS_MIN_BYTES) { memset(oldp,0,sizeof(oldp)); memset(new1,0,sizeof(new1)); shell_print_error("vault: password must be at least %d characters", P4_CONFIG_VAULT_PASS_MIN_BYTES); return 1; }
    if (!vault_read_hidden("Confirm new password: ", new2, sizeof(new2))) { memset(oldp,0,sizeof(oldp)); memset(new1,0,sizeof(new1)); return 1; }
    if (strcmp(new1,new2)!=0) { memset(oldp,0,sizeof(oldp)); memset(new1,0,sizeof(new1)); memset(new2,0,sizeof(new2)); shell_print_error("vault: passwords do not match"); return 1; }
    memset(new2,0,sizeof(new2));
    err = vault_passwd(oldp, new1);
    memset(oldp,0,sizeof(oldp)); memset(new1,0,sizeof(new1));
    if (err != ESP_OK) { vault_print_error(err); return 1; }
    shell_print_ok("vault: master password changed");
    return 0;
}

static int vault_cmd_gen(int argc, char **argv)
{
    char buf[P4_CONFIG_VAULT_GEN_MAX_LEN + 1];
    size_t len = P4_CONFIG_VAULT_GEN_DEFAULT_LEN;
    uint32_t flags = 0;
    int i = 2;

    if (argc > 2 && argv[2][0] != '/') { len = (size_t)atoi(argv[2]); i = 3; }
    if (len < 8) len = 8;
    if (len > P4_CONFIG_VAULT_GEN_MAX_LEN) len = P4_CONFIG_VAULT_GEN_MAX_LEN;
    for (; i < argc; i++) {
        if (strcasecmp(argv[i], "/upper") == 0) flags |= VAULT_GEN_UPPER;
        else if (strcasecmp(argv[i], "/lower") == 0) flags |= VAULT_GEN_LOWER;
        else if (strcasecmp(argv[i], "/digits") == 0) flags |= VAULT_GEN_DIGITS;
        else if (strcasecmp(argv[i], "/symbols") == 0) flags |= VAULT_GEN_SYMBOLS;
        else if (strcasecmp(argv[i], "/no-ambiguous") == 0) flags |= VAULT_GEN_NO_AMBIGUOUS;
    }
    if (flags == 0) flags = VAULT_GEN_ALL;
    if (vault_generate_password_ex(buf, sizeof(buf), len, flags) != ESP_OK) { shell_print_error("vault: generate failed"); return 1; }
    shell_transcript_appendf_ansi(SH_RST "%s" SH_RST "\n", buf);
    memset(buf,0,sizeof(buf));
    return 0;
}

static int vault_cmd_strength(int argc, char **argv)
{
    char pass[P4_CONFIG_VAULT_PASS_BYTES];
    int score;
    static const char *labels[] = { "very weak", "weak", "fair", "strong", "very strong" };

    if (argc >= 3) {
        snprintf(pass, sizeof(pass), "%s", argv[2]);
    } else {
        if (!vault_read_hidden("Password to score: ", pass, sizeof(pass))) return 1;
    }
    score = vault_password_strength(pass);
    memset(pass,0,sizeof(pass));
    shell_transcript_appendf_ansi(SH_LBL "strength: " SH_RST "%d/4 (%s)\n", score, labels[score]);
    return 0;
}

static int vault_cmd_autolock(int argc, char **argv)
{
    if (argc < 3) {
        shell_print_ok("vault: autolock %lu s%s", (unsigned long)vault_autolock_secs(),
                       vault_autolock_secs() == 0 ? " (off)" : "");
        return 0;
    }
    if (strcasecmp(argv[2], "off") == 0 || strcmp(argv[2], "0") == 0) {
        vault_set_autolock(0);
    } else if (strcasecmp(argv[2], "on") == 0) {
        vault_set_autolock((uint32_t)P4_CONFIG_VAULT_AUTOLOCK_SECS);
    } else {
        long secs = strtol(argv[2], NULL, 10);
        if (secs < 0) secs = 0;
        vault_set_autolock((uint32_t)secs);
    }
    shell_print_ok("vault: autolock %lu s (until reboot)", (unsigned long)vault_autolock_secs());
    return 0;
}

static int vault_cmd_verify(void)
{
    esp_err_t err;
    if (!vault_is_open()) { shell_print_error("vault: locked (use `vault open`)"); return 1; }
    err = vault_verify();
    if (err != ESP_OK) { vault_print_error(err); return 1; }
    shell_print_ok("vault: integrity OK");
    return 0;
}

static int vault_cmd_use(const char *name)
{
    esp_err_t err;
    if (name == NULL || name[0] == '\0') { shell_print_error("vault: missing name"); return 2; }
    err = vault_use(name);
    if (err != ESP_OK) { vault_print_error(err); return 1; }
    shell_print_ok("vault: using %s", vault_current_name());
    return 0;
}

static int vault_cmd_vaults(void)
{
    char names[16][P4_CONFIG_VAULT_NAME_BYTES];
    size_t count = vault_list_vaults(names, 16);
    if (count == 0) { shell_print_muted("vault: none"); return 0; }
    for (size_t i = 0; i < count; i++) {
        shell_transcript_appendf_ansi(SH_RST "  %s %s\n",
                                      strcmp(names[i], vault_current_name()) == 0 ? "*" : " ",
                                      names[i]);
    }
    return 0;
}

static int vault_cmd_delete(void)
{
    char detail[96];
    if (!vault_exists()) { shell_print_error("vault: no vault"); return 1; }
    snprintf(detail, sizeof(detail), "Vault '%s' and every record will be erased.\n",
             vault_current_name());
    if (!shell_confirm_destructive("vault delete",
                                   "This permanently deletes the encrypted vault.",
                                   detail)) {
        return 1;
    }
    vault_delete();
    shell_print_ok("vault: deleted");
    return 0;
}

static int vault_cmd_export(const char *path)
{
    char pass1[64], pass2[64];
    esp_err_t err;
    if (path == NULL || path[0] == '\0') { shell_print_error("vault: missing file"); return 2; }
    if (!vault_is_open()) { shell_print_error("vault: locked (use `vault open`)"); return 1; }
    if (!vault_read_hidden("Export passphrase (min 8 chars): ", pass1, sizeof(pass1))) return 1;
    if (strlen(pass1) < 8) { memset(pass1,0,sizeof(pass1)); shell_print_error("vault: passphrase must be at least 8 characters"); return 1; }
    if (!vault_read_hidden("Confirm passphrase: ", pass2, sizeof(pass2))) { memset(pass1,0,sizeof(pass1)); return 1; }
    if (strcmp(pass1, pass2) != 0) { memset(pass1,0,sizeof(pass1)); memset(pass2,0,sizeof(pass2)); shell_print_error("vault: passphrases do not match"); return 1; }
    memset(pass2,0,sizeof(pass2));
    err = vault_export(path, pass1);
    memset(pass1,0,sizeof(pass1));
    if (err != ESP_OK) { vault_print_error(err); return 1; }
    shell_print_ok("vault: exported %lu record(s) to %s", (unsigned long)vault_record_count(), path);
    return 0;
}

static int vault_cmd_import(const char *path, bool replace)
{
    char pass[64];
    esp_err_t err;
    if (path == NULL || path[0] == '\0') { shell_print_error("vault: missing file"); return 2; }
    if (!vault_is_open()) { shell_print_error("vault: locked (use `vault open`)"); return 1; }
    if (!vault_read_hidden("Import passphrase: ", pass, sizeof(pass))) return 1;
    err = vault_import(path, pass, replace);
    memset(pass,0,sizeof(pass));
    if (err != ESP_OK) { vault_print_error(err); return 1; }
    shell_print_ok("vault: imported into %s (%lu record(s))", vault_current_name(),
                   (unsigned long)vault_record_count());
    return 0;
}

static int vault_cmd_type(const char *name)
{
    vault_record_t rec;
    esp_err_t err;
    if (!vault_is_open()) { shell_print_error("vault: locked (use `vault open`)"); return 1; }
    if (name == NULL || name[0] == '\0') { shell_print_error("vault: missing name"); return 2; }
    err = vault_get(name, &rec);
    if (err != ESP_OK) { vault_print_error(err); return 1; }
    err = hid_type_text(rec.password);
    memset(&rec, 0, sizeof(rec));
    if (err != ESP_OK) {
        shell_print_error("vault: typing not available (%s)", esp_err_to_name(err));
        return 1;
    }
    shell_print_ok("vault: typed %s", name);
    return 0;
}

int shell_command_hid(int argc, char **argv)
{
    if (argc < 2 || strcasecmp(argv[1], "status") == 0) {
        shell_print_ok("hid: sink=%s", hid_type_active());
        return 0;
    }
    if (strcasecmp(argv[1], "select") == 0) {
        if (argc < 3) { shell_print_usage("Usage: hid select <ble|usb>"); return 2; }
        if (hid_type_select(argv[2]) != ESP_OK) {
            shell_print_error("hid: unknown sink %s", argv[2]);
            return 1;
        }
        shell_print_ok("hid: sink=%s", hid_type_active());
        return 0;
    }
    if (strcasecmp(argv[1], "type") == 0) {
        char text[256];
        size_t used = 0;
        esp_err_t err;

        if (argc < 3) { shell_print_usage("Usage: hid type <text>"); return 2; }
        text[0] = '\0';
        for (int i = 2; i < argc; i++) {
            int written = snprintf(text + used, sizeof(text) - used, "%s%s",
                                   i > 2 ? " " : "", argv[i]);
            if (written < 0 || (size_t)written >= sizeof(text) - used) break;
            used += (size_t)written;
        }
        err = hid_type_text(text);
        if (err != ESP_OK) {
            shell_print_error("hid: type failed (%s)", esp_err_to_name(err));
            return 1;
        }
        shell_print_ok("hid: typed %lu chars", (unsigned long)strlen(text));
        return 0;
    }
    shell_print_usage("Usage: hid status|select <ble|usb>|type <text>");
    return 2;
}

static int vault_cmd_export_csv(const char *path)
{
    char detail[160];
    esp_err_t err;
    if (path == NULL || path[0] == '\0') { shell_print_error("vault: missing file"); return 2; }
    if (!vault_is_open()) { shell_print_error("vault: locked (use `vault open`)"); return 1; }
    snprintf(detail, sizeof(detail),
             "Every password will be written in PLAINTEXT to:\n  %s\n"
             "Delete it as soon as it has been imported elsewhere.\n", path);
    if (!shell_confirm_destructive("vault export-csv",
                                   "PLAINTEXT CSV: this file contains every password.",
                                   detail)) {
        return 1;
    }
    err = vault_export_csv(path);
    if (err != ESP_OK) { vault_print_error(err); return 1; }
    shell_print_ok("vault: exported %lu record(s) to %s (PLAINTEXT - delete when done)",
                   (unsigned long)vault_record_count(), path);
    return 0;
}

static int vault_cmd_import_csv(const char *path, bool replace)
{
    esp_err_t err;
    if (path == NULL || path[0] == '\0') { shell_print_error("vault: missing file"); return 2; }
    if (!vault_is_open()) { shell_print_error("vault: locked (use `vault open`)"); return 1; }
    err = vault_import_csv(path, replace);
    if (err != ESP_OK) { vault_print_error(err); return 1; }
    shell_print_ok("vault: imported into %s (%lu record(s) total)",
                   vault_current_name(), (unsigned long)vault_record_count());
    return 0;
}

int shell_command_vault(int argc, char **argv)
{
    if (argc < 2) { vault_usage(); return 2; }
    if (strcasecmp(argv[1], "status") == 0) return vault_cmd_status();
    if (strcasecmp(argv[1], "state") == 0) return vault_cmd_state();
    if (strcasecmp(argv[1], "create") == 0) return vault_cmd_create();
    if (strcasecmp(argv[1], "open") == 0) return vault_cmd_open();
    if (strcasecmp(argv[1], "close") == 0 || strcasecmp(argv[1], "lock") == 0) return vault_cmd_close();
    if (strcasecmp(argv[1], "list") == 0) return vault_cmd_list();
    if (strcasecmp(argv[1], "find") == 0 || strcasecmp(argv[1], "search") == 0)
        return vault_cmd_find(argc >= 3 ? argv[2] : NULL);
    if (strcasecmp(argv[1], "add") == 0) return vault_cmd_add(argc >= 3 ? argv[2] : NULL);
    if (strcasecmp(argv[1], "edit") == 0 || strcasecmp(argv[1], "set") == 0)
        return vault_cmd_edit(argc >= 3 ? argv[2] : NULL);
    if (strcasecmp(argv[1], "get") == 0) {
        bool show = (argc >= 4 && strcasecmp(argv[3], "/show") == 0);
        return vault_cmd_get(argc >= 3 ? argv[2] : NULL, show);
    }
    if (strcasecmp(argv[1], "totp") == 0) return vault_cmd_totp(argc >= 3 ? argv[2] : NULL);
    if (strcasecmp(argv[1], "copy") == 0)
        return vault_cmd_copy(argc >= 3 ? argv[2] : NULL, argc >= 4 ? argv[3] : NULL);
    if (strcasecmp(argv[1], "type") == 0) return vault_cmd_type(argc >= 3 ? argv[2] : NULL);
    if (strcasecmp(argv[1], "rm") == 0 || strcasecmp(argv[1], "del") == 0) return vault_cmd_rm(argc >= 3 ? argv[2] : NULL);
    if (strcasecmp(argv[1], "passwd") == 0) return vault_cmd_passwd();
    if (strcasecmp(argv[1], "gen") == 0 || strcasecmp(argv[1], "generate") == 0) return vault_cmd_gen(argc, argv);
    if (strcasecmp(argv[1], "strength") == 0) return vault_cmd_strength(argc, argv);
    if (strcasecmp(argv[1], "autolock") == 0) return vault_cmd_autolock(argc, argv);
    if (strcasecmp(argv[1], "verify") == 0) return vault_cmd_verify();
    if (strcasecmp(argv[1], "use") == 0 || strcasecmp(argv[1], "select") == 0)
        return vault_cmd_use(argc >= 3 ? argv[2] : NULL);
    if (strcasecmp(argv[1], "vaults") == 0) return vault_cmd_vaults();
    if (strcasecmp(argv[1], "delete") == 0 || strcasecmp(argv[1], "reset") == 0) return vault_cmd_delete();
    if (strcasecmp(argv[1], "export") == 0) return vault_cmd_export(argc >= 3 ? argv[2] : NULL);
    if (strcasecmp(argv[1], "import") == 0) {
        bool replace = false;
        for (int i = 3; i < argc; i++) if (strcasecmp(argv[i], "/replace") == 0) replace = true;
        return vault_cmd_import(argc >= 3 ? argv[2] : NULL, replace);
    }
    if (strcasecmp(argv[1], "export-csv") == 0) return vault_cmd_export_csv(argc >= 3 ? argv[2] : NULL);
    if (strcasecmp(argv[1], "import-csv") == 0) {
        bool replace = false;
        for (int i = 3; i < argc; i++) if (strcasecmp(argv[i], "/replace") == 0) replace = true;
        return vault_cmd_import_csv(argc >= 3 ? argv[2] : NULL, replace);
    }
    vault_usage();
    return 2;
}
