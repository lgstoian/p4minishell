/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file chat_commands.c
 * @brief `chat` verb family implementation.
 *
 * Verb table (all read-only, no remote execution):
 *   chat host [ssid]          — start SoftAP host (opt-in STA exception)
 *   chat host off             — stop host, restore STA-only
 *   chat peer <host-ip>       — join host AP via `wifi connect`
 *   chat peer off             — disconnect from host
 *   chat send <text...>       — send message to peer (POST /chat)
 *   chat poll                 — fetch new messages since last poll (GET /chat?since=)
 *   chat log                  — show full local log
 *   chat clear                — clear inbox and log
 *   chat status               — show host/peer state
 *   chat onmsg <line>|off     — register /onmsg hook (runs on message receive)
 */

#include "command.h"
#include "networking.h"
#include "chat.h"
#include "shell.h"
#include "strutil.h"
#include "p4minishell_config.h"
#include <string.h>
#include <stdlib.h>

/* Stored peer IP for chat send (set by chat peer <host-ip>). */
static char s_chat_peer_ip[16] = "";

/* True while this board runs a peer-mode chat instance started here. A host
 * instance is never stopped by `chat peer off`. */
static bool s_chat_peer_mode = false;

/* `chat poll` cursor, owned by the current chat instance. A restarted
 * instance begins its sequence numbers at 0 again, so the cursor - and the
 * "first poll prints everything" flag - must not survive it. The reset is
 * explicit on start/stop because the allocator can hand the same handle
 * address to the next instance. */
static chat_handle_t s_chat_poll_instance = NULL;
static uint32_t s_chat_poll_seq = 0;
static bool s_chat_poll_fresh = true;

static void chat_poll_cursor_reset(void)
{
    s_chat_poll_instance = NULL;
    s_chat_poll_seq = 0;
    s_chat_poll_fresh = true;
}

/* Stored on-message batch line, invoked through the chat onmsg hook. */
static char *s_chat_onmsg_line = NULL;

static void chat_run_onmsg(const char *from_ip, const char *text, uint32_t seq)
{
    (void)from_ip; (void)text; (void)seq;
    if (s_chat_onmsg_line == NULL || s_chat_onmsg_line[0] == '\0') {
        return;
    }
    char *copy = strdup(s_chat_onmsg_line);
    if (copy != NULL) {
        shell_execute_command_async(copy);
        free(copy);
    }
}

/* Forward declarations */

int shell_command_chat(int argc, char **argv)
{
    if (argc < 2) {
        shell_print_muted("chat host [ssid|off] | peer <host-ip|off> | send <text...> | poll | log | clear | status | onmsg <line>|off");
        return 2;
    }

    const shell_command_entry_t *table = chat_commands_get_table(NULL);
    size_t count = 0;
    chat_commands_get_table(&count);

    for (size_t i = 0; i < count; i++) {
        if (strcasecmp(argv[1], table[i].name) == 0) {
            /* Build new argv for sub-command: shift by 1 */
            int sub_argc = argc - 1;
            char **sub_argv = &argv[1];
            return table[i].handler(sub_argc, sub_argv);
        }
    }

    shell_print_error("chat: unknown sub-command '%s'", argv[1]);
    shell_print_muted("chat host [ssid|off] | peer <host-ip|off> | send <text...> | poll | log | clear | status | onmsg <line>|off");
    return 2;
}

/* Forward declarations */
static esp_err_t chat_cmd_host(int argc, char *argv[]);
static esp_err_t chat_cmd_peer(int argc, char *argv[]);
static esp_err_t chat_cmd_send(int argc, char *argv[]);
static esp_err_t chat_cmd_poll(int argc, char *argv[]);
static esp_err_t chat_cmd_log(int argc, char *argv[]);
static esp_err_t chat_cmd_clear(int argc, char *argv[]);
static esp_err_t chat_cmd_status(int argc, char *argv[]);
static esp_err_t chat_cmd_onmsg(int argc, char *argv[]);

/* ---- chat host ---- */
static esp_err_t chat_cmd_host(int argc, char *argv[])
{
    if (argc < 2) {
        shell_print_muted("chat host [ssid|off]");
        return ESP_OK;
    }

    if (strutil_text_equals_ignore_case(argv[1], "off")) {
        esp_err_t err = chat_host_off();

        if (err == ESP_OK) {
            /* chat_host_off() stops whichever singleton is active, so a peer
             * instance started by `chat peer` is gone too. */
            s_chat_peer_mode = false;
            chat_poll_cursor_reset();
            shell_print_ok("chat: host stopped");
        }
        return err;
    }

    /* chat host [ssid] — default SSID if omitted */
    const char *ssid = (argc >= 3) ? argv[2] : NULL;
    char active_ssid[64];
    char url[96];
    esp_err_t err = chat_host_on(ssid, active_ssid, sizeof(active_ssid),
                                 url, sizeof(url));

    if (err == ESP_OK) {
        chat_poll_cursor_reset();
        shell_print_ok("chat: host active - SSID %s, %s", active_ssid, url);
    } else {
        shell_print_error("chat: host start failed (%s)", esp_err_to_name(err));
    }
    return err;
}

/* ---- chat peer ---- */
static esp_err_t chat_cmd_peer(int argc, char *argv[])
{
    if (argc < 2) {
        shell_print_error("chat: host IP required "
                          "(usage: chat peer <host-ip|off>)");
        return ESP_ERR_INVALID_ARG;
    }

    if (strutil_text_equals_ignore_case(argv[1], "off")) {
        bool was_peer = s_chat_peer_mode;

        s_chat_peer_ip[0] = '\0';
        if (s_chat_peer_mode) {
            /* Stops the peer instance and restores the file HTTP server.
             * Keep the flag when the stop was refused so a retry can finish. */
            esp_err_t err = chat_host_off();

            if (err == ESP_OK || err == ESP_ERR_INVALID_STATE) {
                s_chat_peer_mode = false;
            }
        }
        if (!chat_host_is_active()) {
            chat_poll_cursor_reset();
        }
        /* networking_wifi_disconnect() returns void, so report success
         * rather than a (non-existent) value. */
        networking_wifi_disconnect();
        if (was_peer) {
            shell_print_ok("chat: peer off");
        } else {
            shell_print_muted("chat: peer off (no peer service was running)");
        }
        return ESP_OK;
    }

    /* chat peer <host-ip> — run the peer chat service (HTTP server on the
     * station link) and join the host's AP. The host SSID is fixed. */
    const char *host_ip = argv[1];
    /* Validate IP format (basic check). */
    if (host_ip == NULL || host_ip[0] == '\0') {
        shell_print_error("chat: host IP required");
        return ESP_ERR_INVALID_ARG;
    }

    /* Repeated `chat peer` must not create a second instance. A running host
     * instance is reused as-is (it already serves /chat), never replaced. */
    bool already_joined = s_chat_peer_mode && networking_wifi_is_connected();
    bool started_now = false;

    if (!s_chat_peer_mode && !chat_host_is_active()) {
        esp_err_t err = chat_host_peer_on();

        if (err != ESP_OK) {
            shell_print_error("chat: peer service start failed (%s)",
                              esp_err_to_name(err));
            return err;
        }
        s_chat_peer_mode = true;
        started_now = true;
        chat_poll_cursor_reset();
    }

    /* Store peer IP for chat send. */
    strlcpy(s_chat_peer_ip, host_ip, sizeof(s_chat_peer_ip));

    if (already_joined) {
        /* Already joined: only the stored host address changed. */
        return ESP_OK;
    }

    if (chat_host_is_active() && !s_chat_peer_mode) {
        /* A host instance already owns port 80: remember the address but do
         * not make this board join its own SoftAP. */
        return ESP_OK;
    }

    if (!networking_wifi_connect_to(P4_CONFIG_CHAT_AP_SSID, NULL)) {
        shell_print_error("chat: could not join %s", P4_CONFIG_CHAT_AP_SSID);
        if (started_now) {
            /* Undo the peer service this call started; this also restores
             * the file HTTP server's auto-start. A pre-existing instance is
             * kept (a join may already be in flight for it). */
            s_chat_peer_ip[0] = '\0';
            s_chat_peer_mode = false;
            (void)chat_host_off();
            if (!chat_host_is_active()) {
                chat_poll_cursor_reset();
            }
        }
        return ESP_FAIL;
    }
    return ESP_OK;
}

/* ---- chat send ---- */
static esp_err_t chat_cmd_send(int argc, char *argv[])
{
    if (argc < 2) {
        shell_print_error("chat: send <text...>");
        return ESP_ERR_INVALID_ARG;
    }

    /* Explicit peer address when `chat peer` set one; NULL lets the host
     * fall back to the last board that sent it a message. */
    const char *peer = (s_chat_peer_ip[0] != '\0') ? s_chat_peer_ip : NULL;

    if (peer == NULL && !chat_host_is_active()) {
        shell_print_error("chat: no peer set (run 'chat peer <host-ip>' first)");
        return ESP_ERR_INVALID_STATE;
    }

    /* Join remaining args as the message text. */
    size_t total_len = 0;
    for (int i = 1; i < argc; i++) {
        total_len += strlen(argv[i]) + 1;
    }

    char *text = malloc(total_len + 1);
    if (text == NULL) {
        return ESP_ERR_NO_MEM;
    }

    char *p = text;
    for (int i = 1; i < argc; i++) {
        if (i > 1) *p++ = ' ';
        size_t len = strlen(argv[i]);
        memcpy(p, argv[i], len);
        p += len;
    }
    *p = '\0';

    esp_err_t err = chat_host_send(peer, text);
    free(text);

    if (err == ESP_OK) {
        shell_print_muted("chat: message sent");
    } else if (err == ESP_ERR_INVALID_STATE && peer == NULL) {
        /* Host side with no message received yet: no address to answer. */
        shell_print_error("chat: no peer set (run 'chat peer <host-ip>' first)");
    } else {
        shell_print_error("chat: send failed (@y%s@R)", esp_err_to_name(err));
    }
    return err;
}

/* ---- chat poll ---- */
static esp_err_t chat_cmd_poll(int argc, char *argv[])
{
    (void)argc;
    (void)argv;
    chat_handle_t instance = chat_host_handle();

    if (instance != s_chat_poll_instance) {
        chat_poll_cursor_reset();
        s_chat_poll_instance = instance;
    }

    char *messages = NULL;
    /* A fresh cursor must also show the first message, whose sequence is 0:
     * "seq > since" cannot express that. Dump the bounded local log once,
     * then switch to the incremental poll. */
    esp_err_t err = s_chat_poll_fresh ? chat_host_log(&messages)
                                      : chat_host_poll(s_chat_poll_seq, &messages);
    if (err != ESP_OK) {
        shell_print_error("chat: poll failed (@y%s@R)", esp_err_to_name(err));
        return err;
    }

    if (messages != NULL && messages[0] != '\0') {
        bool saw_message = false;

        /* Parse messages to update the cursor and print. */
        char *line = strtok(messages, "\n");
        while (line != NULL) {
            uint32_t seq;
            char *text = strchr(line, '\t');
            if (text != NULL) {
                *text++ = '\0';
                char *from = strchr(text, '\t');
                if (from != NULL) {
                    *from++ = '\0';
                    seq = (uint32_t)strtoul(line, NULL, 10);
                    if (seq > s_chat_poll_seq) s_chat_poll_seq = seq;
                    saw_message = true;
                    shell_transcript_appendf_ansi("@M%s@R: %s", from, text);
                }
            }
            line = strtok(NULL, "\n");
        }
        if (saw_message) {
            /* From here on the incremental path is exact. */
            s_chat_poll_fresh = false;
        }
    }

    free(messages);
    return ESP_OK;
}

/* ---- chat log ---- */
static esp_err_t chat_cmd_log(int argc, char *argv[])
{
    (void)argc;
    (void)argv;
    char *log = NULL;
    esp_err_t err = chat_host_log(&log);
    if (err != ESP_OK) {
        shell_print_error("chat: log failed (@y%s@R)", esp_err_to_name(err));
        return err;
    }

    if (log != NULL && log[0] != '\0') {
        shell_transcript_appendf_ansi("%s", log);
    } else {
        shell_print_muted("chat: log empty");
    }

    free(log);
    return ESP_OK;
}

/* ---- chat clear ---- */
static esp_err_t chat_cmd_clear(int argc, char *argv[])
{
    (void)argc;
    (void)argv;
    esp_err_t err = chat_host_clear();

    if (err == ESP_OK) {
        /* chat_clear() restarts the sequence numbers: the poll cursor is stale. */
        chat_poll_cursor_reset();
    }
    return err;
}

/* ---- chat status ---- */
static esp_err_t chat_cmd_status(int argc, char *argv[])
{
    (void)argc;
    (void)argv;
    char *status = NULL;
    esp_err_t err = chat_host_status(&status);
    if (err != ESP_OK) {
        shell_print_error("chat: status failed (@y%s@R)", esp_err_to_name(err));
        return err;
    }

    if (status != NULL) {
        shell_transcript_appendf_ansi("%s", status);
        free(status);
    }
    return ESP_OK;
}

/* ---- chat onmsg ---- */
static esp_err_t chat_cmd_onmsg(int argc, char *argv[])
{
    if (argc < 2) {
        shell_print_muted("chat onmsg <line>|off");
        return ESP_OK;
    }

    if (strutil_text_equals_ignore_case(argv[1], "off")) {
        if (s_chat_onmsg_line != NULL) {
            free(s_chat_onmsg_line);
            s_chat_onmsg_line = NULL;
        }
        (void)chat_host_onmsg(NULL, NULL);
        shell_print_muted("chat: onmsg disabled");
        return ESP_OK;
    }

    /* Join remaining args as the batch line to run on message receive. */
    size_t total_len = 0;
    for (int i = 1; i < argc; i++) {
        total_len += strlen(argv[i]) + 1;
    }

    char *line = malloc(total_len + 1);
    if (line == NULL) {
        return ESP_ERR_NO_MEM;
    }

    char *p = line;
    for (int i = 1; i < argc; i++) {
        if (i > 1) *p++ = ' ';
        size_t len = strlen(argv[i]);
        memcpy(p, argv[i], len);
        p += len;
    }
    *p = '\0';

    if (s_chat_onmsg_line != NULL) {
        free(s_chat_onmsg_line);
    }
    s_chat_onmsg_line = line;
    if (chat_host_onmsg(line, chat_run_onmsg) != ESP_OK) {
        shell_print_muted("chat: onmsg hook failed to register");
    }
    shell_print_muted("chat: onmsg set to: %s", s_chat_onmsg_line);
    return ESP_OK;
}

/* ---- Command table ---- */
static const shell_command_entry_t s_chat_commands[] = {
    { "host",   chat_cmd_host,   "chat host [ssid|off] — start/stop SoftAP host (opt-in APSTA)" },
    { "peer",   chat_cmd_peer,   "chat peer <host-ip|off> — join/leave host AP" },
    { "send",   chat_cmd_send,   "chat send <text...> — send message to peer" },
    { "poll",   chat_cmd_poll,   "chat poll — fetch new messages since last poll" },
    { "log",    chat_cmd_log,    "chat log — show full local message log" },
    { "clear",  chat_cmd_clear,  "chat clear — clear inbox and log" },
    { "status", chat_cmd_status, "chat status — show host/peer state" },
    { "onmsg",  chat_cmd_onmsg,  "chat onmsg <line>|off — register on-message hook" },
};

const shell_command_entry_t *chat_commands_get_table(size_t *out_count)
{
    if (out_count != NULL) {
        *out_count = sizeof(s_chat_commands) / sizeof(s_chat_commands[0]);
    }
    return s_chat_commands;
}