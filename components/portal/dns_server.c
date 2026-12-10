/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file dns_server.c
 * @brief Minimal captive-portal DNS server.
 *
 * Responds to every DNS query with the device's AP IP address so that
 * captive-portal clients are redirected to the portal page.  The server
 * runs on a dedicated FreeRTOS task and uses a single UDP socket on port 53.
 */

#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "lwip/netdb.h"
#include "lwip/inet.h"
#include "p4minishell_config.h"
#include "portal_internal.h"

#define DNS_TAG "portal_dns"

/** Minimal DNS header (RFC 1035). */
typedef struct __attribute__((packed)) {
    uint16_t id;
    uint16_t flags;
    uint16_t qdcount;
    uint16_t ancount;
    uint16_t nscount;
    uint16_t arcount;
} dns_header_t;

/** Standard DNS response flags: response, no error, recursion desired. */
#define DNS_FLAGS_RESPONSE  0x8180

/** A-pointer response: answer class IN, type A, TTL 60s. */
static const uint8_t dns_answer_prefix[] = {
    0xC0, 0x0C,     /* name pointer to the query name */
    0x00, 0x01,     /* type A */
    0x00, 0x01,     /* class IN */
    0x00, 0x00, 0x00, 0x3C, /* TTL = 60 s */
    0x00, 0x04,     /* RDLENGTH = 4 (IPv4) */
};

static TaskHandle_t s_dns_task;
/* volatile: the task loop polls it from another task's writes. */
static volatile bool s_dns_running;
static uint32_t s_dns_server_ip;  /* AP IP in network byte order */

void dns_server_start(uint32_t ap_ip)
{
    /* s_dns_task is cleared by the task itself on exit: refuse to start a
     * second task while the previous one is still winding down after a stop
     * timeout, or its exit would clobber the new task's state. */
    if (s_dns_running || s_dns_task != NULL) {
        return;
    }
    s_dns_server_ip = ap_ip;
    s_dns_running = true;
    /* 4096, not 3072: the response path runs lwIP receive depth on top of the
     * 512-byte query buffer, and a portal restart overflowed the smaller
     * stack (stack-protection panic in dns_srv, SP below the stack bounds). */
    if (xTaskCreate(dns_server_task, "dns_srv", 4096, NULL,
                    tskIDLE_PRIORITY + 2, &s_dns_task) != pdPASS) {
        ESP_LOGE(DNS_TAG, "failed to create DNS server task");
        s_dns_task = NULL;
        s_dns_running = false;
    }
}

void dns_server_stop(void)
{
    int waited_ms = 0;

    if (!s_dns_running && s_dns_task == NULL) {
        return;
    }

    s_dns_running = false;
    /* The task owns its socket: it exits on the next receive timeout and
     * closes the socket itself. vTaskDelete() here used to kill it mid-recv,
     * leaking the UDP socket and leaving port 53 bound, so a portal restart
     * could not bind. Wait (bounded) so a restart starts clean. */
    while (s_dns_task != NULL && waited_ms < 1000) {
        vTaskDelay(pdMS_TO_TICKS(20));
        waited_ms += 20;
    }
    if (s_dns_task != NULL) {
        ESP_LOGW(DNS_TAG, "DNS task did not exit within 1 s");
    }
}

void dns_server_task(void *arg)
{
    (void)arg;

    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        ESP_LOGE(DNS_TAG, "socket: errno %d", errno);
        goto out;
    }

    /* Bounded receive: the loop re-checks s_dns_running at least every
     * 250 ms so dns_server_stop() never has to kill the task (which leaked
     * the socket and kept port 53 bound). */
    struct timeval recv_timeout = { .tv_sec = 0, .tv_usec = 250000 };

    (void)setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &recv_timeout, sizeof(recv_timeout));

    struct sockaddr_in server_addr = {
        .sin_family = AF_INET,
        .sin_port = htons(53),
        .sin_addr.s_addr = s_dns_server_ip,
    };

    if (bind(sock, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
        ESP_LOGE(DNS_TAG, "bind: errno %d", errno);
        close(sock);
        goto out;
    }

    ESP_LOGI(DNS_TAG, "DNS server started on %s:53",
             inet_ntoa(*(struct in_addr *)&s_dns_server_ip));

    while (s_dns_running) {
        uint8_t buf[512];
        struct sockaddr_in client_addr;
        socklen_t client_len = sizeof(client_addr);
        int len = recvfrom(sock, buf, sizeof(buf), 0,
                           (struct sockaddr *)&client_addr, &client_len);
        if (len < (int)sizeof(dns_header_t)) {
            continue;
        }

        dns_header_t *hdr = (dns_header_t *)buf;

        /* Answer in place: the query buffer is reused, so the task needs one
         * 512-byte buffer instead of two (the old resp[512] helped overflow
         * the stack). DNS responses are the query with flags changed and the
         * answer appended. */
        hdr->flags = htons(DNS_FLAGS_RESPONSE);
        hdr->ancount = htons(1);
        hdr->nscount = 0;
        hdr->arcount = 0;

        /* Find the end of the question section (skip the QNAME + QTYPE + QCLASS). */
        int qname_end = sizeof(dns_header_t);
        while (qname_end < len && buf[qname_end] != 0) {
            qname_end += buf[qname_end] + 1;
        }
        qname_end += 5; /* +1 for the null terminator + 2 for QTYPE + 2 for QCLASS */

        if (qname_end > len ||
            qname_end + (int)sizeof(dns_answer_prefix) + 4 > (int)sizeof(buf)) {
            /* Malformed query, or one whose question section leaves no room
             * for the A-record answer: echo it back with no answer instead of
             * writing past buf[]. */
            hdr->ancount = 0;
        } else {
            /* Append the A-record answer after the question section. */
            memcpy(buf + qname_end, dns_answer_prefix, sizeof(dns_answer_prefix));
            memcpy(buf + qname_end + sizeof(dns_answer_prefix), &s_dns_server_ip, 4);
            len = qname_end + (int)sizeof(dns_answer_prefix) + 4;
        }

        sendto(sock, buf, len, 0,
               (struct sockaddr *)&client_addr, client_len);
    }

    close(sock);
    ESP_LOGI(DNS_TAG, "DNS server stopped");

out:
    s_dns_running = false;
    s_dns_task = NULL;
    vTaskDelete(NULL);
}
