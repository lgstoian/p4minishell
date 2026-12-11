/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file serial_commands.c
 * @brief Screenshot and serial-transfer verbs (screenshot/receive/send).
 *
 * Moved verbatim out of command.c in v0.35.4. Binary host<->device
 * transfer over USB-Serial-JTAG plus LVGL screen capture as BMP. The
 * httpget response-body helper stays in command.c with the inline httpget
 * dispatch arm. The single dispatcher in command.c calls these, it never
 * implements them.
 */

#include <errno.h>
#include "header.h"
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "shell.h"
#include "batch.h"
#include "storage.h"
#include "strutil.h"
#include "networking.h"
#include "ansi.h"
#include "ansi_palette.h"
#include "command.h"
#include "tui.h"
#include "imagefmt.h"
#include "board_config.h"
#include "p4minishell_config.h"
#include "p4heap.h"
#include "esp_err.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_chip_info.h"
#include "esp_lvgl_port.h"
#include "lvgl.h"
#include "driver/usb_serial_jtag.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/* ========================================================================
 * SCREENSHOT / SCR / CAPTURE
 * ========================================================================
 * Captures the current LVGL screen as a BMP image and either streams it
 * over the UART/USB-Serial-JTAG console with magic markers, or writes
 * it to an SD card file. Uses the LVGL snapshot API for pixel-perfect
 * capture with the LVGL lock held for thread safety.
 */

/**
 * Bounded wait for the LVGL port lock during a capture. The lock is normally
 * free, but a modal's blinking cursor/redraw can hold it briefly; a bounded
 * wait (rather than 0) keeps the host capture from intermittently failing
 * while a modal is open. This also runs on the console-reader task during a
 * modal, where a momentary busy lock is expected.
 */
#define SCREENSHOT_LVGL_LOCK_MS 1000

/**
 * Write a standard 14-byte BMP file header + 40-byte info header for an
 * RGB888 image into the output buffer, then return the header size (54).
 *
 * BMP format (bottom-up, 24-bit RGB888):
 *   - File header: signature 'BM', file size, reserved, pixel data offset
 *   - Info header: header size (40), width, height, planes (1), bpp (24),
 *     compression (0=BI_RGB), image size, resolution, color count
 */
/** Pure BMP header writer (unit-tested): fills 54 header bytes, no I/O. */
int screenshot_write_bmp_headers(uint8_t *buf, uint32_t width, uint32_t height)
{
    return imagefmt_write_bmp_header(buf, width, height);
}

/**
 * Convert one RGB565 row to 24-bit BGR (BMP bottom-up byte order).
 */
static inline void rgb565_to_bmp_row(uint8_t *dst, const uint16_t *src, uint32_t width)
{
    imagefmt_rgb565_to_bgr24(src, dst, (size_t)width);
}

/**
 * `screenshot` / `scr` / `capture` — capture the LVGL screen as a BMP image.
 *
 * Usage:
 *   screenshot              → stream BMP over UART with magic markers
 *   screenshot file.bmp     → save BMP to SD card (current directory)
 *
 * Captures via lv_snapshot_take_to_draw_buf(), converts RGB565 → RGB888 for the BMP,
 * and outputs either to the serial console (with begin/end markers for
 * host-side extraction) or to an SD card file with free-space precheck.
 */

/* Raw byte write straight to the USB-Serial/JTAG TX ring. Unlike fwrite to
 * stdout, this bypasses the console VFS's CRLF newline translation, so binary
 * payloads (send/screenshot frames, receive ACKs) are never corrupted by an
 * inserted \r before every \n byte. Delegates to the shared UART writer, which
 * chunks for the driver's TX ring (4 KB) and completes partial writes under a
 * bounded total wait, so a big payload cannot be truncated under backpressure
 * and a host that stops reading cannot wedge the command worker. Shared with
 * the serial transfer engine below (and future `pim` frames).
 *
 * @return the number of bytes accepted: == @p len on success, 0 when the
 * bounded writer gave up (it completes partial writes internally, so a 0
 * already means the whole write failed). Callers byte-account against it so
 * a verdict line can report the real streamed count like the `send` path. */
size_t serial_write_raw(const void *data, size_t len)
{
    /* One shared writer completes partial writes under a bounded total wait
     * (chunked internally for the TX ring), so a full screenshot/send frame is
     * never truncated by transient TX backpressure. */
    return shell_uart_console_write_bytes(data, len,
                                          P4_CONFIG_UART_WRITE_TOTAL_MS)
               ? len : 0u;
}

/* Serial binary-stream framing shared by `screenshot`, `send`, the `receive`
 * protocol, and future `pim` frames: a 4-byte magic + 4-byte little-endian
 * payload size, then the raw bytes. The magic/size lets a host reader frame
 * exactly one payload off the USB-Serial/JTAG console stream without depending
 * on the surrounding transcript text. */
void serial_write_frame_header(const char *magic4, uint32_t payload_size)
{
    uint8_t hdr[8];

    memcpy(hdr, magic4, 4);
    hdr[4] = (uint8_t)(payload_size & 0xFFu);
    hdr[5] = (uint8_t)((payload_size >> 8) & 0xFFu);
    hdr[6] = (uint8_t)((payload_size >> 16) & 0xFFu);
    hdr[7] = (uint8_t)((payload_size >> 24) & 0xFFu);
    (void)serial_write_raw(hdr, sizeof(hdr));
}

void shell_command_screenshot(int argc, char **argv)
{
    lv_draw_buf_t *draw_buf = NULL;
    void *pixel_data = NULL;
    lv_obj_t *screen;
    uint32_t width = 0;
    uint32_t height = 0;
    bool to_sd = (argc >= 2);
    bool panel = false;
    const char *out_name = (argc >= 2) ? argv[1] : NULL;
    const uint8_t *src_base = NULL;
    uint32_t src_stride = 0;

    /* `screenshot /panel <file.bmp>` captures the MIPI-DSI panel's frame
     * buffer - what the glass is actually scanning - instead of re-rendering
     * the LVGL object model. A present bug (a sprite that was invalidated
     * away, a stale pixel, a tear) only exists in the panel buffer, which is
     * why the model snapshots could never catch it. */
    if (argc == 3 && strcmp(argv[1], "/panel") == 0) {
        panel = true;
        out_name = argv[2];
    } else if (argc > 2) {
        shell_print_usage("Usage: screenshot [filename.bmp | /panel <filename.bmp>]");
        batch_set_errorlevel(2);
        return;
    }

    /* No transcript output before the snapshot: printing would repaint the
     * transcript over a TUI page (e.g. the browser showcase) before capture. */

    /* Allocate the lv_draw_buf_t structure via the central allocator */
    draw_buf = (lv_draw_buf_t *)p4heap_alloc_any(sizeof(lv_draw_buf_t));
    if (draw_buf == NULL) {
        shell_print_error("screenshot: out of memory for draw buffer structure");
        batch_set_errorlevel(1);
        return;
    }
    memset(draw_buf, 0, sizeof(lv_draw_buf_t));

    /* Take the LVGL lock and do all LVGL operations inside it. Bounded so a
     * modal's brief redraw cannot make the capture fail outright. */
    if (!lvgl_port_lock(SCREENSHOT_LVGL_LOCK_MS)) {
        shell_print_error("screenshot: could not acquire LVGL lock");
        free(draw_buf);
        batch_set_errorlevel(1);
        return;
    }

    /* Repaint any output deferred by the segment batching so the capture
     * sees the current transcript, not a stale label. Never do that while the
     * TUI page is the foreground surface: flushing repaints the transcript
     * label over it and the capture would show the transcript instead. */
    if (!tui_is_active()) {
        shell_transcript_flush_now();
    }

    if (panel) {
        /* The LVGL port's display context starts with disp_type then
         * panel_handle (mirrored here, like the touch context above). */
        typedef struct {
            int disp_type;
            void *io_handle;
            esp_lcd_panel_handle_t panel_handle;
        } port_disp_prefix_t;
        lv_display_t *disp = lv_display_get_default();
        port_disp_prefix_t *ctx = (disp == NULL)
            ? NULL : (port_disp_prefix_t *)lv_display_get_driver_data(disp);
        void *fb = NULL;
        lv_display_rotation_t rot;

        if (ctx == NULL || ctx->panel_handle == NULL ||
            esp_lcd_dpi_panel_get_frame_buffer(ctx->panel_handle, 1, &fb) !=
                ESP_OK || fb == NULL) {
            lvgl_port_unlock();
            shell_print_error("screenshot: no panel frame buffer");
            batch_set_errorlevel(1);
            return;
        }
        width = lv_display_get_horizontal_resolution(disp);
        height = lv_display_get_vertical_resolution(disp);
        rot = lv_display_get_rotation(disp);
        if (rot == LV_DISPLAY_ROTATION_90 || rot == LV_DISPLAY_ROTATION_270) {
            uint32_t tmp = width;
            width = height;
            height = tmp;
        }
        src_base = (const uint8_t *)fb;
        src_stride = width * 2u;
        lvgl_port_unlock();
        goto pixels_ready;
    }

    screen = lv_screen_active();
    if (screen == NULL) {
        lvgl_port_unlock();
        free(draw_buf);
        shell_print_error("screenshot: no active LVGL screen");
        batch_set_errorlevel(1);
        return;
    }

    width = lv_display_get_horizontal_resolution(NULL);
    height = lv_display_get_vertical_resolution(NULL);

    if (width == 0 || height == 0) {
        lvgl_port_unlock();
        free(draw_buf);
        shell_print_error("screenshot: invalid display resolution %lux%lu",
                          (unsigned long)width, (unsigned long)height);
        batch_set_errorlevel(1);
        return;
    }

    /* Calculate required buffer size for RGB565 */
    uint32_t data_size = width * height * 2;  /* RGB565 = 2 bytes per pixel */
    uint32_t stride = width * 2;  /* stride in bytes */

    /* Allocate pixel data from PSRAM */
    pixel_data = p4heap_alloc_psram(data_size);
    if (pixel_data == NULL) {
        lvgl_port_unlock();
        free(draw_buf);
        shell_print_error("screenshot: out of memory for pixel data (%lu bytes)",
                          (unsigned long)data_size);
        batch_set_errorlevel(1);
        return;
    }

    /* Initialize the draw buffer with the pre-allocated PSRAM buffer */
    lv_result_t init_result = lv_draw_buf_init(draw_buf, width, height,
                                               LV_COLOR_FORMAT_RGB565,
                                               stride, pixel_data, data_size);
    if (init_result != LV_RESULT_OK) {
        lvgl_port_unlock();
        free(pixel_data);
        free(draw_buf);
        shell_print_error("screenshot: failed to initialize draw buffer");
        batch_set_errorlevel(1);
        return;
    }

    /* Take the snapshot into the pre-created buffer */
    lv_result_t result = lv_snapshot_take_to_draw_buf(screen, LV_COLOR_FORMAT_RGB565, draw_buf);
    lvgl_port_unlock();

    if (result != LV_RESULT_OK) {
        shell_print_error("screenshot: snapshot capture failed");
        free(pixel_data);
        free(draw_buf);
        batch_set_errorlevel(1);
        return;
    }
    src_base = (const uint8_t *)draw_buf->data;
    src_stride = (uint32_t)draw_buf->header.stride;

pixels_ready:

    /* Success is quiet on the transcript: the header notification below is
     * the user-facing acknowledgement (errors stay on the transcript). */

    if (to_sd) {
        /* Write to SD card file */
        char resolved[P4_CONFIG_SD_PATH_BYTES];
        shell_sd_session_t session;

        if (shell_fs_resolve_path(out_name, resolved, sizeof(resolved)) != ESP_OK) {
            shell_print_error("screenshot: invalid path %s", out_name);
            free(pixel_data);
        free(draw_buf);
            batch_set_errorlevel(1);
            return;
        }

        if (shell_sd_begin(&session) != ESP_OK) {
            shell_print_error("screenshot: SD card not present");
            free(pixel_data);
        free(draw_buf);
            batch_set_errorlevel(1);
            return;
        }

        /* Precheck free space: 54-byte header + width*height*3 pixel data */
        {
            uint64_t needed = 54 + (uint64_t)width * (uint64_t)height * 3;
            uint64_t reclaim = storage_get_file_size(resolved);
            if (!storage_check_free_space(needed, reclaim, "screenshot")) {
                shell_sd_end(&session, "screenshot");
                free(pixel_data);
        free(draw_buf);
                batch_set_errorlevel(1);
                return;
            }
        }

        FILE *f = fopen(resolved, "wb");
        if (f == NULL) {
            shell_print_error("screenshot: cannot create %s", resolved);
            shell_sd_end(&session, "screenshot");
            free(pixel_data);
        free(draw_buf);
            batch_set_errorlevel(1);
            return;
        }

        /* Write BMP headers */
        uint8_t headers[54];
        int hdr_size = screenshot_write_bmp_headers(headers, width, height);
        size_t written = fwrite(headers, 1, hdr_size, f);
        if (written != (size_t)hdr_size) {
            shell_print_error("screenshot: failed to write BMP header");
            fclose(f);
            remove(resolved);
            shell_sd_end(&session, "screenshot");
            free(pixel_data);
        free(draw_buf);
            batch_set_errorlevel(1);
            return;
        }

        /* Convert RGB565 to RGB888 bottom-up (BMP convention), but write in
         * large chunks. One `fwrite` per 3 KB row costs several milliseconds
         * on the card, so a full 1024x600 capture used to spend 4.5-6 s in
         * the filesystem - past the 5 s task watchdog, which is what reset
         * the board (and showed the panel's blue field) after an app's final
         * screenshot. A ~256 KB staging buffer cuts the transaction count by
         * ~20x, and a tick between chunks keeps the idle task (the watchdog
         * subscriber) running even on a slow card. */
        uint32_t row_bytes = width * 3;
        size_t chunk_rows = (256u * 1024u) / (row_bytes ? row_bytes : 1u);
        size_t chunk_size;
        uint8_t *chunk;

        if (chunk_rows == 0) {
            chunk_rows = 1;
        }
        if (chunk_rows > (size_t)height) {
            chunk_rows = (size_t)height;
        }
        chunk_size = chunk_rows * row_bytes;
        chunk = p4heap_alloc_psram(chunk_size);
        if (chunk == NULL) {
            shell_print_error("screenshot: out of memory for the row chunk");
            fclose(f);
            remove(resolved);
            shell_sd_end(&session, "screenshot");
            free(pixel_data);
        free(draw_buf);
            batch_set_errorlevel(1);
            return;
        }

        bool write_ok = true;
        int32_t y = (int32_t)height - 1;
        while (y >= 0 && write_ok) {
            size_t rows = 0;
            size_t bytes;

            while (rows < chunk_rows && y >= 0) {
                const uint16_t *row = (const uint16_t *)(
                    src_base + (uint32_t)y * src_stride);
                rgb565_to_bmp_row(chunk + rows * row_bytes, row, width);
                rows++;
                y--;
            }
            bytes = rows * row_bytes;
            if (fwrite(chunk, 1, bytes, f) != bytes) {
                write_ok = false;
            }
            /* Feed the idle task (the task-watchdog subscriber) between SD
             * bursts so a slow card can never look like a hung CPU. */
            vTaskDelay(1);
        }

        free(chunk);
        fclose(f);
        shell_sd_end(&session, "screenshot");

        if (!write_ok) {
            shell_print_error("screenshot: write failed at row, removing partial file");
            remove(resolved);
            free(pixel_data);
        free(draw_buf);
            batch_set_errorlevel(1);
            return;
        }

        {
            const char *name = strrchr(resolved, '/');
            char message[96];

            name = (name != NULL) ? name + 1 : resolved;
            snprintf(message, sizeof(message), "screenshot saved: %.60s", name);
            header_notify(HEADER_NOTIFY_INFO, message, 2000);
        }
        free(pixel_data);
        free(draw_buf);
        batch_set_errorlevel(0);
        return;
    }

    /* Stream raw BMP binary to UART/USB-Serial-JTAG console.
     * Protocol: 4-byte magic "BMPX" + 4-byte little-endian size + raw data.
     * The host reads the magic, then the size, then exactly that many bytes. */
    {
        size_t total_size = 54 + (size_t)width * height * 3;
        header_notify(HEADER_NOTIFY_INFO, "screenshot: streaming to serial", 2000);

        /* Stream the BMP row-by-row instead of materialising a second full
         * frame. The capture buffer is already ~1.2 MB; allocating a further
         * 1.8 MB BMP needed ~3 MB contiguous PSRAM and failed once PSRAM was
         * below that (the reference board boots with ~2.9 MB free). */
        uint32_t row_bytes = width * 3;
        uint8_t *row_buf = p4heap_alloc_psram(row_bytes);
        if (row_buf == NULL) {
            shell_print_error("screenshot: out of memory for row buffer");
            free(pixel_data);
            free(draw_buf);
            batch_set_errorlevel(1);
            return;
        }
        uint8_t bmp_header[54];
        screenshot_write_bmp_headers(bmp_header, width, height);

        /* The raw stream owns the console byte stream: suspend the console
         * reader (as `send`/`receive` do) so no host input is misread and no
         * console echo interleaves with the BMP payload. */
        shell_uart_console_rx_begin();
        serial_write_frame_header(P4_CONFIG_SCREENSHOT_BMP_MAGIC, (uint32_t)total_size);
        /* Byte-accounted verdict, like the `send` path: every chunk's return
         * is the count the TX ring accepted, so the closing line reports the
         * real streamed bytes and rate (and the failure line the shortfall).
         * `streamed` counts the BMP payload only (54-byte header + rows); the
         * 8-byte frame prelude is protocol, not image bytes. */
        int64_t start_us = esp_timer_get_time();
        size_t streamed = serial_write_raw(bmp_header, sizeof(bmp_header));
        bool written = (streamed == sizeof(bmp_header));
        for (int32_t y = (int32_t)height - 1; y >= 0 && written; y--) {
            const uint16_t *row = (const uint16_t *)((const uint8_t *)draw_buf->data +
                                                       (uint32_t)y * draw_buf->header.stride);
            rgb565_to_bmp_row(row_buf, row, width);
            size_t got = serial_write_raw(row_buf, row_bytes);
            streamed += got;
            if (got != (size_t)row_bytes) {
                written = false;
                break;
            }
        }
        shell_uart_console_rx_end();
        free(row_buf);

        if (!written) {
            shell_print_error("screenshot: stream write failed "
                              "(streamed %lu/%lu bytes)",
                              (unsigned long)streamed,
                              (unsigned long)total_size);
            batch_set_errorlevel(1);
        } else {
            header_notify(HEADER_NOTIFY_INFO, "screenshot streamed", 2000);
            {
                uint32_t ms = (uint32_t)((esp_timer_get_time() - start_us) / 1000);
                uint32_t rate = ms > 0
                                    ? (uint32_t)(((uint32_t)streamed * 1000u) / ms)
                                    : 0u;

                shell_print_ok("screenshot: streamed %lu/%lu bytes in %u ms "
                               "(%lu KB/s, drain=%lu)",
                               (unsigned long)streamed,
                               (unsigned long)total_size, ms,
                               (unsigned long)(rate / 1024u),
                               (unsigned long)shell_uart_console_tx_drain_rearms());
            }
        }
    }

    /* Free the pixel data and draw buffer structure */
    if (pixel_data != NULL) {
        free(pixel_data);
    }
    if (draw_buf != NULL) {
        free(draw_buf);
    }
    batch_set_errorlevel(0);
}

/* ========================================================================
 * SERIAL FILE TRANSFER (receive / send)
 * ========================================================================
 * `receive` pushes a binary from the host into an SD file; `send` streams an
 * SD file (or a compact diagnostic report) back to the host. Both run over the
 * USB-Serial/JTAG console and both suspend the console reader for the
 * duration, so the raw byte stream is never mistaken for command lines and no
 * console echo interleaves with the payload. Both set ERRORLEVEL: 0 success,
 * 1 transfer/IO error (or CRC mismatch), 2 usage.
 *
 * receive protocol (ACK-paced: the device's USB RX ring drops bytes under a
 * burst, so the host only sends what the ACK count confirms was accepted):
 *   host   -> "receive <path> <size> [/crc]\n"
 *   device -> "\n" P4_CONFIG_SERIAL_RX_READY_MARKER "\n"
 *   loop: device reads up to P4_CONFIG_SERIAL_XFER_CHUNK_BYTES, writes SD,
 *         device -> "RX <cumulative>\n", host sends the remaining delta
 *   until cumulative == size
 *   optional (only with /crc): host -> 4-byte little-endian CRC-32 trailer
 *   device -> P4_CONFIG_SERIAL_RX_DONE_MARKER (or an error, then the partial
 *   file is removed)
 *
 * send protocol (framed payload; the size in the header tells the host how
 * many bytes to read):
 *   host   -> "send <path> [offset] [count]\n"   or   "send /diag\n"
 *   device -> "SDFX" + 4-byte little-endian payload size + raw bytes
 *   device -> "\n" P4_CONFIG_SERIAL_TX_DONE_MARKER "\n"
 *
 * `send <path> [offset] [count]` streams a byte range of a file (defaults:
 * whole file), bounded by P4_CONFIG_SERIAL_SEND_MAX_BYTES. `send /diag`
 * streams a bounded text report of version/heap/uptime/tasks/wifi for host
 * side scripting.
 */

/* Incremental CRC-32 (IEEE 802.3, reflected poly 0xEDB88320). Matches the
 * value zlib's crc32() reports for the same bytes: start the accumulator at
 * 0xFFFFFFFF and invert the result when the transfer completes. Thin wrapper
 * over the single strutil implementation (shared with the `crc32`/`asset`
 * verbs and `himem crc`), kept under its historical name for command.h. */
uint32_t shell_crc32_update(uint32_t crc, const uint8_t *data, size_t len)
{
    return strutil_crc32_update(crc, data, len);
}

/* ========================================================================
 * SHARED SERIAL TRANSFER ENGINE
 * ========================================================================
 * `receive` and `send` are thin policy shells (usage, paths, SD sessions,
 * markers, summaries) over this engine; future `pim get`/`pim put` reuse the
 * same engine with the PIMX magic. There is exactly one framing writer
 * (serial_write_frame_header above), one TX path per source shape, one RX
 * pump, and one CRC trailer — never a second copy.
 */

/**
 * Stream an SD file range as one framed TX payload: `magic4` + 4-byte
 * little-endian size header, `count` bytes from `file` at `offset`, then the
 * 4-byte little-endian CRC-32 trailer (empty payload => 0x00000000).
 *
 * The console reader must already be suspended by the caller
 * (`shell_uart_console_rx_begin/end`).
 *
 * @return true only when the header, every byte, and the trailer were
 * accepted by the TX ring.
 */
bool serial_xfer_stream_file(FILE *file, size_t offset, size_t count,
                             const char *magic4)
{
    uint32_t crc = 0xFFFFFFFFu;
    bool stream_ok;

    serial_write_frame_header(magic4, (uint32_t)count);
    if (count > 0) {
        uint8_t *buf = malloc(P4_CONFIG_SERIAL_XFER_CHUNK_BYTES);
        size_t remaining = count;

        if (buf == NULL) {
            return false;
        }
        if (fseek(file, (long)offset, SEEK_SET) != 0) {
            free(buf);
            return false;
        }
        stream_ok = true;
        while (stream_ok && remaining > 0) {
            size_t want = remaining > P4_CONFIG_SERIAL_XFER_CHUNK_BYTES
                              ? P4_CONFIG_SERIAL_XFER_CHUNK_BYTES
                              : remaining;
            size_t got = fread(buf, 1, want, file);

            if (got == 0) {
                stream_ok = false;
                break;
            }
            if (serial_write_raw(buf, got) != got) {
                stream_ok = false;
                break;
            }
            crc = shell_crc32_update(crc, buf, got);
            remaining -= got;
        }
        free(buf);
    } else {
        stream_ok = true;
    }

    /* CRC-32 trailer over the payload so the host can verify the frame was
     * not corrupted or interleaved. */
    if (stream_ok) {
        uint32_t final_crc = ~crc;
        uint8_t trailer[4];

        trailer[0] = (uint8_t)(final_crc & 0xFFu);
        trailer[1] = (uint8_t)((final_crc >> 8) & 0xFFu);
        trailer[2] = (uint8_t)((final_crc >> 16) & 0xFFu);
        trailer[3] = (uint8_t)((final_crc >> 24) & 0xFFu);
        if (serial_write_raw(trailer, sizeof(trailer)) != sizeof(trailer)) {
            stream_ok = false;
        }
    }
    return stream_ok;
}

/**
 * Stream one framed TX payload from memory: `magic4` + 4-byte little-endian
 * size header, `len` bytes, then the 4-byte little-endian CRC-32 trailer.
 * Same frame layout as serial_xfer_stream_file (buffer source instead of a
 * file range). The console reader must already be suspended by the caller.
 *
 * @return true only when the header, every byte, and the trailer were
 * accepted by the TX ring.
 */
bool serial_xfer_stream_buffer(const uint8_t *data, size_t len,
                               const char *magic4)
{
    uint32_t final_crc;
    uint8_t trailer[4];

    if (data == NULL && len > 0) {
        return false;
    }
    serial_write_frame_header(magic4, (uint32_t)len);
    if (len > 0) {
        if (serial_write_raw(data, len) != len) {
            return false;
        }
    }
    final_crc = ~shell_crc32_update(0xFFFFFFFFu, data, len);
    trailer[0] = (uint8_t)(final_crc & 0xFFu);
    trailer[1] = (uint8_t)((final_crc >> 8) & 0xFFu);
    trailer[2] = (uint8_t)((final_crc >> 16) & 0xFFu);
    trailer[3] = (uint8_t)((final_crc >> 24) & 0xFFu);
    return serial_write_raw(trailer, sizeof(trailer)) == sizeof(trailer);
}

/* Bounded append helper for the `send /diag` report. */
static void serial_diag_line(char *buf, size_t cap, size_t *pos, const char *fmt, ...)
{
    int n;
    va_list args;

    if (buf == NULL || *pos >= cap) {
        return;
    }
    va_start(args, fmt);
    n = vsnprintf(buf + *pos, cap - *pos, fmt, args);
    va_end(args);
    if (n > 0) {
        /* vsnprintf returns the length it WOULD have written; on truncation
         * keep *pos at the last writable byte so callers can never use a
         * length that runs past the buffer. */
        if (*pos + (size_t)n >= cap) {
            *pos = cap - 1;
        } else {
            *pos += (size_t)n;
        }
    }
}

/**
 * ACK-paced RX pump shared by `receive` and future `pim put`: read exactly
 * `size` raw bytes from the USB-Serial/JTAG ring into `file`, emitting an
 * "RX <cumulative>" ACK per accepted chunk. The device's USB RX ring drops
 * bytes under a burst, so the host only sends what the ACK count confirms
 * was accepted. With `verify_crc`, read and check the 4-byte little-endian
 * CRC-32 trailer after the payload.
 *
 * Drains the ring and resumes the console reader before returning — in that
 * order, so leftover binary can never reach the resumed console task as
 * command lines.
 *
 * Entry contract: the console reader is already suspended
 * (`shell_uart_console_rx_begin`), the READY marker is already emitted, and
 * `file` is already open for writing. `tag` names the caller in error lines
 * ("receive", "pim").
 *
 * @return true only when all `size` bytes arrived (and a matching trailer,
 * when requested); `*cumulative_out` holds the accepted byte count.
 */
bool serial_xfer_receive_pump(FILE *file, unsigned long size, bool verify_crc,
                              const char *tag, unsigned long *cumulative_out)
{
    uint8_t *buf = malloc(P4_CONFIG_SERIAL_XFER_CHUNK_BYTES);
    bool ok = (buf != NULL);
    unsigned long cumulative = 0;
    unsigned long idle_ms = 0;
    uint32_t crc = 0xFFFFFFFFu;

    if (buf == NULL) {
        shell_print_error("%s: out of memory", tag);
    } else {
        while (cumulative < size && ok) {
            size_t want = size - cumulative;
            size_t got;

            if (want > P4_CONFIG_SERIAL_XFER_CHUNK_BYTES) {
                want = P4_CONFIG_SERIAL_XFER_CHUNK_BYTES;
            }

            /* Read until the chunk is full, or the host goes idle. Reads
             * go through the USB-Serial/JTAG driver ring (installed with a
             * large RX buffer in shell_uart_console_start) so bursts do
             * not overflow; the 100 ms window gives a bounded idle check. */
            got = 0;
            while (got < want && ok) {
                int r = usb_serial_jtag_read_bytes(buf + got, want - got,
                                                   pdMS_TO_TICKS(100));

                if (r < 0 || r == 0) {
                    idle_ms += 100;
                    if (idle_ms >= P4_CONFIG_SERIAL_XFER_IDLE_TIMEOUT_MS) {
                        shell_print_error("%s: timed out waiting for data", tag);
                        ok = false;
                        break;
                    }
                    continue;
                }
                idle_ms = 0;
                got += (size_t)r;
            }

            if (ok && got > 0) {
                if (fwrite(buf, 1, got, file) != got) {
                    shell_print_error("%s: SD write failed", tag);
                    ok = false;
                    break;
                }
                crc = shell_crc32_update(crc, buf, got);
                cumulative += got;

                /* ACK: report cumulative bytes so the host knows how much
                 * of this chunk was accepted and sends the right delta
                 * next. */
                {
                    char ack[48];
                    int ack_len = snprintf(ack, sizeof(ack), "RX %lu\n", cumulative);

                    (void)serial_write_raw(ack, (size_t)ack_len);
                }
            }
        }

        if (ok && verify_crc) {
            /* The host appended a 4-byte little-endian CRC-32 trailer. */
            uint8_t crc_bytes[4];
            size_t got_crc = 0;
            unsigned long crc_idle_ms = 0;

            while (got_crc < sizeof(crc_bytes) && ok) {
                int r = usb_serial_jtag_read_bytes(crc_bytes + got_crc,
                                                   sizeof(crc_bytes) - got_crc,
                                                   pdMS_TO_TICKS(100));

                if (r < 0 || r == 0) {
                    crc_idle_ms += 100;
                    if (crc_idle_ms >= P4_CONFIG_SERIAL_XFER_IDLE_TIMEOUT_MS) {
                        shell_print_error("%s: timed out waiting for CRC trailer", tag);
                        ok = false;
                        break;
                    }
                    continue;
                }
                crc_idle_ms = 0;
                got_crc += (size_t)r;
            }
            if (ok) {
                uint32_t expected = (uint32_t)crc_bytes[0]
                    | ((uint32_t)crc_bytes[1] << 8)
                    | ((uint32_t)crc_bytes[2] << 16)
                    | ((uint32_t)crc_bytes[3] << 24);
                uint32_t computed = ~crc;

                if (computed != expected) {
                    shell_print_error("%s: CRC mismatch (expected %08lx, computed %08lx)",
                                      tag, (unsigned long)expected,
                                      (unsigned long)computed);
                    ok = false;
                }
            }
        }
        free(buf);
    }

    /* Drain any bytes still buffered in the USB ring so the resumed
     * console task never sees leftover binary as a command line. */
    {
        uint8_t drain_buf[64];

        while (usb_serial_jtag_read_bytes(drain_buf, sizeof(drain_buf), 0) > 0) {
        }
    }

    shell_uart_console_rx_end();
    if (cumulative_out != NULL) {
        *cumulative_out = cumulative;
    }
    return ok;
}

void shell_command_receive(int argc, char **argv)
{
    char resolved[P4_CONFIG_SD_PATH_BYTES];
    char tmp_path[P4_CONFIG_SD_PATH_BYTES + 8];
    shell_sd_session_t session;
    FILE *file = NULL;
    unsigned long size = 0;
    unsigned long cumulative = 0;
    bool verify_crc = false;
    bool ok = false;
    char *end = NULL;
    esp_err_t error;
    int64_t start_us;

    if (argc != 3 && argc != 4) {
        shell_print_usage("Usage: receive <path> <size> [/crc]");
        batch_set_errorlevel(2);
        return;
    }
    if (argc == 4) {
        if (shell_text_equals_ignore_case(argv[3], "/crc")) {
            verify_crc = true;
        } else {
            shell_print_usage("Usage: receive <path> <size> [/crc]");
            batch_set_errorlevel(2);
            return;
        }
    }

    size = strtoul(argv[2], &end, 10);
    if (*end != '\0' || size == 0 || size > P4_CONFIG_SERIAL_RX_MAX_BYTES) {
        shell_print_error("receive: size must be 1..%lu bytes",
                          (unsigned long)P4_CONFIG_SERIAL_RX_MAX_BYTES);
        batch_set_errorlevel(2);
        return;
    }

    error = shell_fs_resolve_path(argv[1], resolved, sizeof(resolved));
    if (error != ESP_OK) {
        shell_print_error("receive: invalid path %s", argv[1]);
        batch_set_errorlevel(2);
        return;
    }
    snprintf(tmp_path, sizeof(tmp_path), "%s.rx", resolved);

    if (shell_sd_begin(&session) != ESP_OK) {
        shell_print_error("receive: SD card not present - insert and retry");
        batch_set_errorlevel(1);
        return;
    }

    {
        uint64_t reclaim = storage_get_file_size(resolved);

        if (!storage_check_free_space(size + 64, reclaim, "receive")) {
            shell_sd_end(&session, "receive");
            batch_set_errorlevel(1);
            return;
        }
    }

    file = fopen(tmp_path, "wb");
    if (file == NULL) {
        shell_print_error("receive: cannot create %s", tmp_path);
        shell_sd_end(&session, "receive");
        batch_set_errorlevel(1);
        return;
    }

    /* Suspend the console reader BEFORE signalling READY so that bytes the
     * host sends the instant it sees the marker cannot be consumed as command
     * lines by the (not yet suspended) console task. */
    start_us = esp_timer_get_time();
    shell_uart_console_rx_begin();

    /* Ready marker: the host now streams `size` raw bytes, ACK-paced. It is
     * written inside the suspended window by design (above), so it must use
     * the protocol writer that bypasses the V13 frame-ownership gate. */
    shell_uart_console_write_protocol_text(
        "\n" P4_CONFIG_SERIAL_RX_READY_MARKER "\n");

    ok = serial_xfer_receive_pump(file, size, verify_crc, "receive",
                                  &cumulative);

    fclose(file);
    file = NULL;

    if (!ok || cumulative < size) {
        if (verify_crc && cumulative == size) {
            shell_print_error("receive: transfer failed - CRC mismatch or missing trailer (%lu bytes received)",
                              size);
        } else {
            shell_print_error("receive: transfer incomplete (%lu/%lu bytes)",
                              cumulative, size);
        }
        remove(tmp_path);
        shell_sd_end(&session, "receive");
        batch_set_errorlevel(1);
        return;
    }

    /* Atomic replace: FATFS f_rename refuses to overwrite, so remove first. */
    remove(resolved);
    if (rename(tmp_path, resolved) != 0) {
        int err = errno;

        remove(tmp_path);
        shell_print_error("receive: failed to finalize %s (errno %d: %s)",
                          resolved, err, strerror(err));
        shell_sd_end(&session, "receive");
        batch_set_errorlevel(1);
        return;
    }

    shell_sd_end(&session, "receive");
    shell_uart_console_write_protocol_text(P4_CONFIG_SERIAL_RX_DONE_MARKER "\n");
    {
        uint32_t ms = (uint32_t)((esp_timer_get_time() - start_us) / 1000);
        uint32_t rate = ms > 0 ? (uint32_t)((size * 1000u) / ms) : 0u;

        shell_print_ok("receive: wrote %lu bytes to %s in %u ms (%lu KB/s)",
                       size, resolved, ms, (unsigned long)(rate / 1024u));
    }
    batch_set_errorlevel(0);
}

void shell_command_send(int argc, char **argv)
{
    char resolved[P4_CONFIG_SD_PATH_BYTES];
    shell_sd_session_t session;
    FILE *file = NULL;
    bool diag = false;
    bool stream_ok = false;
    uint32_t payload_size = 0;
    int64_t start_us;

    if (argc == 2 && shell_text_equals_ignore_case(argv[1], "/diag")) {
        diag = true;
    } else if (argc < 2 || argc > 4) {
        shell_print_usage("Usage: send <path> [offset] [count]  |  send /diag");
        batch_set_errorlevel(2);
        return;
    }

    start_us = esp_timer_get_time();

    /* The transfer owns the raw console byte stream: suspend the console
     * reader so no host input is misread and no console echo interleaves with
     * the framed payload. */
    shell_uart_console_rx_begin();

    if (diag) {
        char *report = malloc(P4_CONFIG_SERIAL_DIAG_BYTES);
        size_t pos = 0;

        if (report == NULL) {
            shell_uart_console_rx_end();
            shell_print_error("send: out of memory for diagnostic report");
            batch_set_errorlevel(1);
            return;
        }

        serial_diag_line(report, P4_CONFIG_SERIAL_DIAG_BYTES, &pos,
                         "P4MiniShell %s\n", P4_CONFIG_VERSION_STRING);
        serial_diag_line(report, P4_CONFIG_SERIAL_DIAG_BYTES, &pos,
                         "board %s\n", BOARD_CFG_NAME);
        serial_diag_line(report, P4_CONFIG_SERIAL_DIAG_BYTES, &pos,
                         "idf %s\n", esp_get_idf_version());
        {
            esp_chip_info_t chip_info;

            esp_chip_info(&chip_info);
            serial_diag_line(report, P4_CONFIG_SERIAL_DIAG_BYTES, &pos,
                             "chip %s rev %u, %u cores\n",
                             CONFIG_IDF_TARGET, chip_info.revision,
                             (unsigned int)chip_info.cores);
        }
        serial_diag_line(report, P4_CONFIG_SERIAL_DIAG_BYTES, &pos,
                         "heap_free %lu\n",
                         (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT));
        serial_diag_line(report, P4_CONFIG_SERIAL_DIAG_BYTES, &pos,
                         "heap_internal %lu\n",
                         (unsigned long)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
        serial_diag_line(report, P4_CONFIG_SERIAL_DIAG_BYTES, &pos,
                         "heap_psram %lu\n",
                         (unsigned long)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
        serial_diag_line(report, P4_CONFIG_SERIAL_DIAG_BYTES, &pos,
                         "uptime_s %llu\n",
                         (unsigned long long)(esp_timer_get_time() / 1000000));
        serial_diag_line(report, P4_CONFIG_SERIAL_DIAG_BYTES, &pos,
                         "tasks %u\n", (unsigned int)uxTaskGetNumberOfTasks());
        {
            char cwd_buf[P4_CONFIG_SD_PATH_BYTES];

            shell_get_cwd_for_prompt(cwd_buf, sizeof(cwd_buf));
            serial_diag_line(report, P4_CONFIG_SERIAL_DIAG_BYTES, &pos,
                             "cwd %s\n", cwd_buf);
        }
        serial_diag_line(report, P4_CONFIG_SERIAL_DIAG_BYTES, &pos,
                         "wifi %s\n", networking_wifi_state_string());

        payload_size = (uint32_t)pos;
        /* `send /diag` is best-effort and historically always reports success
         * once the report is built, so keep that verdict here while the
         * shared engine returns its real status for the `send`/future `pim`
         * file paths below. */
        (void)serial_xfer_stream_buffer((const uint8_t *)report, pos,
                                        P4_CONFIG_SERIAL_SEND_MAGIC);
        free(report);
        stream_ok = true;
    } else {
        size_t offset = 0;
        size_t count = P4_CONFIG_SERIAL_SEND_MAX_BYTES;
        long file_size_long = -1;
        char *end = NULL;

        if (shell_sd_begin(&session) != ESP_OK) {
            shell_uart_console_rx_end();
            shell_print_error("send: SD card not present - insert and retry");
            batch_set_errorlevel(1);
            return;
        }

        if (shell_fs_resolve_path(argv[1], resolved, sizeof(resolved)) != ESP_OK) {
            shell_uart_console_rx_end();
            shell_sd_end(&session, "send");
            shell_print_error("send: invalid path %s", argv[1]);
            batch_set_errorlevel(1);
            return;
        }

        if (argc >= 3) {
            offset = strtoul(argv[2], &end, 10);
            if (*end != '\0') {
                shell_uart_console_rx_end();
                shell_sd_end(&session, "send");
                shell_print_error("send: invalid offset %s", argv[2]);
                batch_set_errorlevel(1);
                return;
            }
        }
        if (argc >= 4) {
            count = strtoul(argv[3], &end, 10);
            if (*end != '\0') {
                shell_uart_console_rx_end();
                shell_sd_end(&session, "send");
                shell_print_error("send: invalid count %s", argv[3]);
                batch_set_errorlevel(1);
                return;
            }
        }

        file = fopen(resolved, "rb");
        if (file == NULL) {
            shell_uart_console_rx_end();
            shell_sd_end(&session, "send");
            shell_print_error("send: cannot open %s", resolved);
            batch_set_errorlevel(1);
            return;
        }

        if (fseek(file, 0, SEEK_END) == 0) {
            file_size_long = ftell(file);
        }
        if (fseek(file, 0, SEEK_SET) != 0 || file_size_long < 0) {
            fclose(file);
            shell_uart_console_rx_end();
            shell_sd_end(&session, "send");
            shell_print_error("send: cannot size %s", resolved);
            batch_set_errorlevel(1);
            return;
        }

        /* Clamp the requested byte range to the file and the hard bound. */
        if (offset >= (size_t)file_size_long) {
            count = 0;
        } else {
            size_t available = (size_t)file_size_long - offset;

            if (count > available) {
                count = available;
            }
            if (count > P4_CONFIG_SERIAL_SEND_MAX_BYTES) {
                count = P4_CONFIG_SERIAL_SEND_MAX_BYTES;
            }
        }

        payload_size = (uint32_t)count;
        stream_ok = serial_xfer_stream_file(file, offset, count,
                                            P4_CONFIG_SERIAL_SEND_MAGIC);

        fclose(file);
        file = NULL;
        shell_sd_end(&session, "send");
    }

    if (stream_ok) {
        /* Written before rx_end by design (the host reads the boundary before
         * the console resumes input), so it bypasses the V13 frame gate. */
        shell_uart_console_write_protocol_text(
            "\n" P4_CONFIG_SERIAL_TX_DONE_MARKER "\n");
        shell_uart_console_rx_end();
        {
            uint32_t ms = (uint32_t)((esp_timer_get_time() - start_us) / 1000);
            uint32_t rate = ms > 0 ? (uint32_t)(((uint32_t)payload_size * 1000u) / ms) : 0u;

            shell_print_ok("send: streamed %lu bytes in %u ms (%lu KB/s)",
                           (unsigned long)payload_size, ms,
                           (unsigned long)(rate / 1024u));
        }
        batch_set_errorlevel(0);
    } else {
        shell_uart_console_rx_end();
        shell_print_error("send: transfer failed");
        batch_set_errorlevel(1);
    }
}
