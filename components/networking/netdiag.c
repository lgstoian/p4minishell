/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file netdiag.c
 * @brief Network diagnostics: `netstat` and `ipconfig` companions.
 *
 * Reads lwIP state directly (netif_list, dns_getserver, and the TCP/UDP PCB
 * lists) so the shell can inspect the live network without reaching into the
 * driver. The PCB lists are external globals from the lwIP core; they are
 * traversed read-only and the report is capped by P4_CONFIG_NETSTAT_ROW_MAX.
 * This module is the only place that walks these lists, keeping the
 * networking component the sole owner of the lwIP surface.
 *
 * The TCP/IP core lock is held only while lwIP state is copied into a bounded
 * snapshot. Formatting the report and handing it to the transcript host
 * callback happen after the lock is released, so a slow print can never stall
 * the network stack (and a host callback that touches lwIP cannot deadlock).
 */

#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_err.h"

#include "lwip/netif.h"
#include "lwip/ip_addr.h"
#include "lwip/ip4_addr.h"
#include "lwip/tcp.h"
#include "lwip/udp.h"
#include "lwip/dns.h"
#include "lwip/inet.h"
#include "lwip/priv/tcp_priv.h"   /* the TCP PCB list globals: tcp_active_pcbs etc. */

#include "ansi.h"
#include "ansi_palette.h"
#include "netdiag.h"
#include "networking.h"
#include "p4heap.h"
#include "p4minishell_config.h"

#define NETDIAG_ROW_MAX         P4_CONFIG_NETSTAT_ROW_MAX
#define NETDIAG_TAG             P4_CONFIG_SHELL_TAG

/* ---- TCP/IP core lock (no-op when core locking is disabled) ---- */
#if LWIP_TCPIP_CORE_LOCKING
#define NETDIAG_LOCK_CORE()    LOCK_TCPIP_CORE()
#define NETDIAG_UNLOCK_CORE()  UNLOCK_TCPIP_CORE()
#else
#define NETDIAG_LOCK_CORE()    do { } while (0)
#define NETDIAG_UNLOCK_CORE()  do { } while (0)
#endif

/* ---- Transcript output through the networking host ops ---- */

static const networking_host_ops_t *netdiag_ops(void)
{
    return networking_get_host_ops();
}

static void netdiag_appendf(const char *format, ...)
{
    const networking_host_ops_t *ops = netdiag_ops();
    char buffer[512];
    va_list args;

    if (ops == NULL || ops->transcript_append_ansi == NULL) {
        return;
    }
    va_start(args, format);
    ansi_vformat(buffer, sizeof(buffer), format, args);
    va_end(args);
    ops->transcript_append_ansi(buffer);
}

/* ---- Bounded snapshots of lwIP state ----------------------------------
 * Filled under the TCP/IP core lock by copying plain fields out of the
 * netif/PCB structs; everything that can be slow (string formatting, the
 * transcript callback) then runs on the copies after the lock is released.
 * The caps are the existing report caps: a row beyond NETDIAG_ROW_MAX was
 * already omitted from the netstat report, and ipconfig's interface walk uses
 * the same bound (lwIP never has anywhere near 64 netifs). */

typedef struct {
    char name[2];
    uint8_t num;
    bool is_default;
    bool is_up;
    uint16_t mtu;
    uint8_t hwaddr_len;
    uint8_t hwaddr[6];
    ip_addr_t ip;
    ip_addr_t netmask;
    ip_addr_t gw;
} netdiag_if_row_t;

typedef enum {
    NETDIAG_TCP_ACTIVE = 0,
    NETDIAG_TCP_LISTEN,
    NETDIAG_TCP_TIME_WAIT,
} netdiag_tcp_kind_t;

typedef struct {
    ip_addr_t local_ip;
    ip_addr_t remote_ip;
    uint16_t local_port;
    uint16_t remote_port;
    uint8_t state;
    uint8_t kind;
} netdiag_tcp_row_t;

typedef struct {
    ip_addr_t local_ip;
    ip_addr_t remote_ip;
    uint16_t local_port;
    uint16_t remote_port;
} netdiag_udp_row_t;

typedef struct {
    netdiag_if_row_t interfaces[NETDIAG_ROW_MAX];
    size_t interface_count;
    netdiag_tcp_row_t tcp[NETDIAG_ROW_MAX];
    size_t tcp_count;
    netdiag_udp_row_t udp[NETDIAG_ROW_MAX];
    size_t udp_count;
    ip_addr_t dns[DNS_MAX_SERVERS];
    bool dns_set[DNS_MAX_SERVERS];
} netdiag_snapshot_t;

/** PSRAM snapshot buffer (bulk data, never internal-RAM spill); freed before
 *  the command returns. */
static netdiag_snapshot_t *netdiag_snapshot_alloc(void)
{
    return (netdiag_snapshot_t *)p4heap_calloc_psram(1, sizeof(netdiag_snapshot_t));
}

static void netdiag_snapshot_interfaces(netdiag_snapshot_t *snap)
{
    struct netif *netif;
    size_t count = 0;

    for (netif = netif_list; netif != NULL && count < NETDIAG_ROW_MAX; netif = netif->next) {
        netdiag_if_row_t *row = &snap->interfaces[count];

        row->name[0] = netif->name[0];
        row->name[1] = netif->name[1];
        row->num = netif->num;
        row->is_default = (netif == netif_default);
        row->is_up = netif_is_up(netif) ? true : false;
        row->mtu = netif->mtu;
        row->hwaddr_len = netif->hwaddr_len;
        memcpy(row->hwaddr, netif->hwaddr, sizeof(row->hwaddr));
        row->ip = netif->ip_addr;
        row->netmask = netif->netmask;
        row->gw = netif->gw;
        count++;
    }
    snap->interface_count = count;
}

static void netdiag_snapshot_tcp(netdiag_snapshot_t *snap)
{
    struct tcp_pcb *pcb;
    struct tcp_pcb_listen *lpcb;
    size_t count = 0;

    for (pcb = tcp_active_pcbs; pcb != NULL && count < NETDIAG_ROW_MAX; pcb = pcb->next) {
        netdiag_tcp_row_t *row = &snap->tcp[count++];

        row->local_ip = pcb->local_ip;
        row->remote_ip = pcb->remote_ip;
        row->local_port = pcb->local_port;
        row->remote_port = pcb->remote_port;
        row->state = pcb->state;
        row->kind = (uint8_t)NETDIAG_TCP_ACTIVE;
    }
    for (lpcb = tcp_listen_pcbs.listen_pcbs; lpcb != NULL && count < NETDIAG_ROW_MAX; lpcb = lpcb->next) {
        netdiag_tcp_row_t *row = &snap->tcp[count++];

        row->local_port = lpcb->local_port;
        row->kind = (uint8_t)NETDIAG_TCP_LISTEN;
    }
    for (pcb = tcp_tw_pcbs; pcb != NULL && count < NETDIAG_ROW_MAX; pcb = pcb->next) {
        netdiag_tcp_row_t *row = &snap->tcp[count++];

        row->local_ip = pcb->local_ip;
        row->remote_ip = pcb->remote_ip;
        row->local_port = pcb->local_port;
        row->remote_port = pcb->remote_port;
        row->state = pcb->state;
        row->kind = (uint8_t)NETDIAG_TCP_TIME_WAIT;
    }
    snap->tcp_count = count;
}

static void netdiag_snapshot_udp(netdiag_snapshot_t *snap)
{
    struct udp_pcb *upcb;
    size_t count = 0;

    for (upcb = udp_pcbs; upcb != NULL && count < NETDIAG_ROW_MAX; upcb = upcb->next) {
        netdiag_udp_row_t *row = &snap->udp[count++];

        row->local_ip = upcb->local_ip;
        row->remote_ip = upcb->remote_ip;
        row->local_port = upcb->local_port;
        row->remote_port = upcb->remote_port;
    }
    snap->udp_count = count;
}

static void netdiag_snapshot_dns(netdiag_snapshot_t *snap)
{
    int index;

    for (index = 0; index < DNS_MAX_SERVERS; index++) {
        const ip_addr_t *server = dns_getserver((u8_t)index);

        snap->dns_set[index] = (server != NULL && !ip_addr_isany(server));
        if (snap->dns_set[index]) {
            snap->dns[index] = *server;
        }
    }
}

/* ---- Helpers ---- */

/** IPv4 text of an ip_addr_t, or "-" for non-IPv4. */
static const char *netdiag_ip_string(const ip_addr_t *ip, char *buf, size_t buf_size)
{
    if (ip == NULL || !IP_IS_V4(ip) || ip4_addr_isany_val(*ip_2_ip4(ip))) {
        snprintf(buf, buf_size, "-");
        return buf;
    }
    return ip4addr_ntoa_r(ip_2_ip4(ip), buf, buf_size);
}

/** Format "ip:port" without aliasing the destination as the %s source. */
static void netdiag_fmt_endpoint(const ip_addr_t *ip, uint16_t port,
                                 char *out, size_t out_size)
{
    char ipbuf[16];

    netdiag_ip_string(ip, ipbuf, sizeof(ipbuf));
    snprintf(out, out_size, "%s:%u", ipbuf, (unsigned int)port);
}

/** Map a lwIP tcp_state to a short string. */
static const char *netdiag_tcp_state_string(u8_t state)
{
    switch (state) {
    case CLOSED:        return "CLOSED";
    case LISTEN:        return "LISTEN";
    case SYN_SENT:      return "SYN_SENT";
    case SYN_RCVD:      return "SYN_RCVD";
    case ESTABLISHED:   return "ESTABLISHED";
    case FIN_WAIT_1:    return "FIN_WAIT_1";
    case FIN_WAIT_2:    return "FIN_WAIT_2";
    case CLOSE_WAIT:    return "CLOSE_WAIT";
    case CLOSING:       return "CLOSING";
    case LAST_ACK:      return "LAST_ACK";
    case TIME_WAIT:     return "TIME_WAIT";
    default:            return "?";
    }
}

/** Format a MAC address as colon-separated hex. */
static void netdiag_mac_string(const uint8_t *hwaddr, size_t hwaddr_len,
                               char *buf, size_t buf_size)
{
    size_t i;
    size_t o = 0;
    size_t len = hwaddr_len;

    if (len > 6) {
        len = 6;
    }
    if (len == 0) {
        if (buf_size > 0) {
            buf[0] = '\0';
        }
        return;
    }
    for (i = 0; i < len; i++) {
        int written = snprintf(buf + o, buf_size - o, "%s%02x",
                               i > 0 ? ":" : "", hwaddr[i]);
        if (written < 0 || (size_t)written >= buf_size - o) {
            break;
        }
        o += (size_t)written;
    }
}

/* ---- Report formatting (runs outside the core lock) ---- */

/** Print one network interface row. */
static void netdiag_print_interface(const netdiag_if_row_t *row)
{
    char ip[16];
    char mask[16];
    char gw[16];
    char mac[24];

    netdiag_ip_string(&row->ip, ip, sizeof(ip));
    netdiag_ip_string(&row->netmask, mask, sizeof(mask));
    netdiag_ip_string(&row->gw, gw, sizeof(gw));
    netdiag_mac_string(row->hwaddr, row->hwaddr_len, mac, sizeof(mac));

    netdiag_appendf("  " SH_LBL "%c%c%d" SH_RST " ",
                    (row->name[0] != '\0' ? row->name[0] : '?'),
                    (row->name[1] != '\0' ? row->name[1] : '?'),
                    (int)row->num);
    if (row->is_default) {
        netdiag_appendf(SH_OK "*" SH_RST " ");
    } else {
        netdiag_appendf(SH_MUTE "-" SH_RST " ");
    }
    netdiag_appendf(SH_VAL "%-9s" SH_RST " " SH_VAL "%-15s" SH_RST " "
                    SH_NUM "%-15s" SH_RST " " SH_NUM "%-15s" SH_RST " " SH_NUM "%5u" SH_RST " "
                    SH_MUTE "%s" SH_RST "\n",
                    row->is_up ? "up" : "down",
                    ip,
                    mask,
                    gw,
                    (unsigned int)row->mtu,
                    mac);
}

/** Print the TCP rows (active, listening, TIME_WAIT) collected in one pass. */
static void netdiag_print_tcp_rows(const netdiag_snapshot_t *snap)
{
    char local[48];
    char remote[48];
    size_t index;

    for (index = 0; index < snap->tcp_count; index++) {
        const netdiag_tcp_row_t *row = &snap->tcp[index];

        if (row->kind == (uint8_t)NETDIAG_TCP_LISTEN) {
            snprintf(local, sizeof(local), "*:%u", (unsigned int)row->local_port);
            netdiag_appendf("  " SH_NUM "%-25s" SH_RST " " SH_MUTE "%-25s" SH_RST " " SH_VAL "%-10s" SH_RST "\n",
                            local, "-", "LISTEN");
        } else {
            netdiag_fmt_endpoint(&row->local_ip, row->local_port, local, sizeof(local));
            netdiag_fmt_endpoint(&row->remote_ip, row->remote_port, remote, sizeof(remote));
            netdiag_appendf("  " SH_NUM "%-25s" SH_RST " " SH_NUM "%-25s" SH_RST " " SH_VAL "%s" SH_RST "\n",
                            local, remote, netdiag_tcp_state_string(row->state));
        }
    }
    if (snap->tcp_count == 0) {
        netdiag_appendf("  " SH_MUTE "no active connections" SH_RST "\n");
    }
}

/** Print the UDP endpoint rows. */
static void netdiag_print_udp_rows(const netdiag_snapshot_t *snap)
{
    char local[48];
    char remote[48];
    size_t index;

    for (index = 0; index < snap->udp_count; index++) {
        const netdiag_udp_row_t *row = &snap->udp[index];

        netdiag_fmt_endpoint(&row->local_ip, row->local_port, local, sizeof(local));
        if (row->remote_port != 0) {
            netdiag_fmt_endpoint(&row->remote_ip, row->remote_port, remote, sizeof(remote));
        } else {
            snprintf(remote, sizeof(remote), "-");
        }
        netdiag_appendf("  " SH_NUM "%-25s" SH_RST " " SH_NUM "%-25s" SH_RST "\n", local, remote);
    }
    if (snap->udp_count == 0) {
        netdiag_appendf("  " SH_MUTE "no active endpoints" SH_RST "\n");
    }
}

/* ---- Public commands ---- */

void networking_netstat(void)
{
    netdiag_snapshot_t *snap = netdiag_snapshot_alloc();
    size_t index;

    if (snap == NULL) {
        netdiag_appendf(SH_ERR "netstat:" SH_RST " out of memory\n");
        return;
    }

    NETDIAG_LOCK_CORE();
    netdiag_snapshot_interfaces(snap);
    netdiag_snapshot_tcp(snap);
    netdiag_snapshot_udp(snap);
    NETDIAG_UNLOCK_CORE();

    netdiag_appendf(SH_HEAD "Network Interfaces" SH_RST "\n");
    netdiag_appendf("  " SH_MUTE "IF   State      IPv4            Netmask         Gateway          MTU   MAC" SH_RST "\n");
    for (index = 0; index < snap->interface_count; index++) {
        netdiag_print_interface(&snap->interfaces[index]);
    }

    netdiag_appendf(SH_HEAD "Active TCP Connections" SH_RST "\n");
    netdiag_appendf("  " SH_MUTE "Local                     Remote                    State" SH_RST "\n");
    netdiag_print_tcp_rows(snap);

    netdiag_appendf(SH_HEAD "UDP Endpoints" SH_RST "\n");
    netdiag_appendf("  " SH_MUTE "Local                     Remote" SH_RST "\n");
    netdiag_print_udp_rows(snap);

    p4heap_free(snap);
}

void networking_ipconfig(void)
{
    netdiag_snapshot_t *snap = netdiag_snapshot_alloc();
    size_t index;
    bool any = false;
    char ip[16];

    if (snap == NULL) {
        netdiag_appendf(SH_ERR "ipconfig:" SH_RST " out of memory\n");
        return;
    }

    NETDIAG_LOCK_CORE();
    netdiag_snapshot_interfaces(snap);
    netdiag_snapshot_dns(snap);
    NETDIAG_UNLOCK_CORE();

    netdiag_appendf(SH_HEAD "IP Configuration" SH_RST "\n");
    for (index = 0; index < snap->interface_count; index++) {
        const netdiag_if_row_t *row = &snap->interfaces[index];
        char mask[16];
        char gw[16];
        char mac[24];

        netdiag_ip_string(&row->ip, ip, sizeof(ip));
        netdiag_ip_string(&row->netmask, mask, sizeof(mask));
        netdiag_ip_string(&row->gw, gw, sizeof(gw));
        netdiag_mac_string(row->hwaddr, row->hwaddr_len, mac, sizeof(mac));

        netdiag_appendf("  " SH_LBL "interface %c%c%d" SH_RST "%s" SH_RST "\n",
                        (row->name[0] != '\0' ? row->name[0] : '?'),
                        (row->name[1] != '\0' ? row->name[1] : '?'),
                        (int)row->num,
                        row->is_default ? " (default route)" : "");
        if (row->is_up) {
            netdiag_appendf("    " SH_LBL "state:" SH_RST " " SH_OK "up" SH_RST "\n");
        } else {
            netdiag_appendf("    " SH_LBL "state:" SH_RST " " SH_MUTE "down" SH_RST "\n");
        }
        netdiag_appendf("    " SH_LBL "mac:" SH_RST " " SH_VAL "%s" SH_RST "\n", mac);
        netdiag_appendf("    " SH_LBL "ipv4:" SH_RST " " SH_VAL "%s" SH_RST "\n", ip);
        netdiag_appendf("    " SH_LBL "netmask:" SH_RST " " SH_VAL "%s" SH_RST "\n", mask);
        netdiag_appendf("    " SH_LBL "gateway:" SH_RST " " SH_VAL "%s" SH_RST "\n", gw);
        netdiag_appendf("    " SH_LBL "mtu:" SH_RST " " SH_NUM "%u" SH_RST "\n", (unsigned int)row->mtu);
    }

    netdiag_appendf(SH_LBL "DNS servers:" SH_RST " ");
    {
        int dns_index;

        for (dns_index = 0; dns_index < DNS_MAX_SERVERS; dns_index++) {
            if (snap->dns_set[dns_index]) {
                netdiag_appendf("%s" SH_VAL "%s" SH_RST,
                                any ? ", " : "",
                                netdiag_ip_string(&snap->dns[dns_index], ip, sizeof(ip)));
                any = true;
            }
        }
    }
    if (!any) {
        netdiag_appendf(SH_MUTE "none" SH_RST);
    }
    netdiag_appendf("\n");

    p4heap_free(snap);
}
