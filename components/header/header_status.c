/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file header_status.c
 * @brief Pure status-indicator mapping for the top status bar.
 *
 * Thresholds are read from p4minishell_config.h so the pure policy and the
 * widgets can never disagree. No LVGL, no allocation, no I/O.
 */

#include "header_status.h"
#include "p4minishell_config.h"
#include <string.h>

const char *header_status_glyph(header_status_kind_t kind)
{
    switch (kind) {
    case HEADER_STATUS_WIFI:      return "W";
    case HEADER_STATUS_BLUETOOTH: return "BT";
    case HEADER_STATUS_USB:       return "U";
    case HEADER_STATUS_SD:        return "S";
    case HEADER_STATUS_ACTIVITY:  return "A";
    case HEADER_STATUS_MEM:       return "M";
    case HEADER_STATUS_CPU:       return "C";
    case HEADER_STATUS_BATTERY:   return "B";
    default:                      return "?";
    }
}

const char *header_status_wifi_label(int rssi)
{
    if (rssi == P4_CONFIG_HEADER_RSSI_UNKNOWN) return "OK";
    if (rssi >= P4_CONFIG_HEADER_RSSI_STRONG) return "HI";
    if (rssi >= P4_CONFIG_HEADER_RSSI_GOOD)   return "MID";
    if (rssi >= P4_CONFIG_HEADER_RSSI_WEAK)   return "LOW";
    return "WEAK";
}

header_tone_t header_status_wifi_tone(bool connected, int rssi)
{
    if (!connected) {
        return HEADER_TONE_ERR;
    }
    /* Associated but with no usable RSSI (the hosted get_ap_info RPC reports 0,
     * and the cached scan record may be missing): show the connected colour
     * instead of a false error. */
    if (rssi == P4_CONFIG_HEADER_RSSI_UNKNOWN) {
        return HEADER_TONE_OK;
    }
    if (rssi >= P4_CONFIG_HEADER_RSSI_GOOD) {
        return HEADER_TONE_OK;
    }
    if (rssi >= P4_CONFIG_HEADER_RSSI_WEAK) {
        return HEADER_TONE_WARN;
    }
    return HEADER_TONE_ERR;
}

header_tone_t header_status_bluetooth_tone(bool enabled, bool connected)
{
    if (!enabled) {
        return HEADER_TONE_ERR;
    }
    return connected ? HEADER_TONE_OK : HEADER_TONE_WARN;
}

header_tone_t header_status_usb_tone(bool connected)
{
    return connected ? HEADER_TONE_OK : HEADER_TONE_ERR;
}

header_tone_t header_status_sd_tone(header_sd_state_t state)
{
    switch (state) {
    case HEADER_SD_MOUNTED:  return HEADER_TONE_OK;
    case HEADER_SD_INSERTED: return HEADER_TONE_WARN;
    case HEADER_SD_ERROR:    return HEADER_TONE_ERR;
    case HEADER_SD_NONE:
    default:                 return HEADER_TONE_MUTED;
    }
}

header_tone_t header_status_mem_tone(uint32_t free_bytes, uint32_t total_bytes)
{
    int percent;

    if (total_bytes == 0) {
        return HEADER_TONE_MUTED;
    }
    /* 64-bit math: free_bytes * 100 overflows uint32 past ~42 MB free. */
    percent = (int)(((uint64_t)free_bytes * 100u) / total_bytes);
    if (percent <= P4_CONFIG_HEADER_MEM_CRIT_PCT) {
        return HEADER_TONE_ERR;
    }
    if (percent <= P4_CONFIG_HEADER_MEM_LOW_PCT) {
        return HEADER_TONE_WARN;
    }
    return HEADER_TONE_OK;
}

header_tone_t header_status_cpu_tone(int cpu_percent)
{
    if (cpu_percent >= P4_CONFIG_HEADER_CPU_CRIT_PCT) {
        return HEADER_TONE_ERR;
    }
    if (cpu_percent >= P4_CONFIG_HEADER_CPU_WARN_PCT) {
        return HEADER_TONE_WARN;
    }
    return HEADER_TONE_OK;
}

header_tone_t header_status_battery_tone(int percent, bool adc_ready)
{
    if (!adc_ready) {
        return HEADER_TONE_MUTED;
    }
    if (percent <= P4_CONFIG_HEADER_BAT_CRIT_PCT) {
        return HEADER_TONE_ERR;
    }
    if (percent <= P4_CONFIG_HEADER_BAT_LOW_PCT) {
        return HEADER_TONE_WARN;
    }
    return HEADER_TONE_OK;
}

void header_status_format_notification(const char *in, char *out, size_t out_size)
{
    size_t o = 0;

    if (in == NULL || out == NULL || out_size == 0) {
        return;
    }
    while (*in != '\0' && o + 1 < out_size) {
        if (in[0] == '*' && in[1] == '*' && in[2] != '\0' && in[2] != ' ') {
            const char *close = strstr(in + 2, "**");
            if (close != NULL && close > in + 2 && close[-1] != ' ') {
                static const char open[] = "#FFFFFF";
                size_t inner = (size_t)(close - (in + 2));
                size_t need = (sizeof(open) - 1) + inner * 2u + 1u;
                if (o + need + 1u >= out_size) {
                    break;
                }
                memcpy(out + o, open, sizeof(open) - 1);
                o += sizeof(open) - 1;
                for (const char *p = in + 2; p < close; p++) {
                    if (*p == '#') {
                        out[o++] = '#';
                        out[o++] = '#';
                    } else {
                        out[o++] = *p;
                    }
                }
                out[o++] = '#';
                in = close + 2;
                continue;
            }
        }
        if (*in == '#') {
            if (o + 2 >= out_size) {
                break;
            }
            out[o++] = '#';
            out[o++] = '#';
            in++;
            continue;
        }
        out[o++] = *in++;
    }
    out[o < out_size ? o : out_size - 1] = '\0';
}
