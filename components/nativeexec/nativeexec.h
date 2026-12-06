/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file nativeexec.h
 * @module nativeexec
 * @layer leaf
 * @domain app
 * @provides the one fixed-ABI loader for opted-in signed native payloads
 * @status experimental
 * @test test/main/test_native_exec.c, tools/host_native_api_gate.py
 * @hard-rule ai-context.md#module-layering-rules
 * @brief Single loader for one verified `NATIVE/<APP>.P4X` envelope (ABI.md §4.1).
 *
 * There is exactly ONE loader path. This component does not parse ELF, does not
 * relocate, does not create an MMU address space and does not offer a second
 * dispatcher. The payload is a flat, position-independent blob with a fixed
 * export table at offset zero; the envelope's entry ordinal indexes that table
 * and the selected address is a plain offset into the mapped blob. Nothing is
 * executed until `native_pay_check()` has returned NATIVE_PAY_OK and the
 * required API bits have been checked against the installed API table.
 *
 * Layering: the crypto hooks, the single `p4sign` key, the executable-memory
 * map hooks and the concrete API provider are installed from the command layer
 * (`components/command/native_commands.c`). This module only owns the loader
 * logic, so the host lane can test its pure half without ESP-IDF.
 *
 * Payload ABI (little-endian, fixed, no ELF):
 *
 * | Offset | Bytes | Field |
 * |--------|-------|-------|
 * | 0      | 4     | magic `P4EX` |
 * | 4      | 2     | export version (u16, currently 1) |
 * | 6      | 2     | export count (u16, 1..P4_CONFIG_NATIVE_MAX_EXPORTS) |
 * | 8      | 4*N   | entry offsets (u32, relative to payload base) |
 *
 * Entry ABI: `int entry(const native_exec_api_t *api, int argc, char **argv)`.
 * Its return value becomes the shell ERRORLEVEL. The API table is a stable,
 * versioned struct copied from the boot-installed provider; no payload ever
 * supplies its own function pointers.
 *
 * API ABI v2 keeps the original six pointers at the front and APPENDS the new
 * capability pointers at the end, in a fixed order. A v1 table (six pointers)
 * stays valid: v1 providers expose only the legacy console/env/state/time
 * groups, while v2 providers advertise `P4_CONFIG_NATIVE_API_SUPPORTED_MASK`.
 * The envelope format version stays 1 — the API version is a field inside the
 * provider table, never a new envelope or payload-body format.
 */

#ifndef P4MINISHELL_NATIVEEXEC_H
#define P4MINISHELL_NATIVEEXEC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "native_payload.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Fixed payload export table constants (protocol, not configuration). */
#define NATIVE_EXEC_EXPORT_MAGIC       "P4EX"
#define NATIVE_EXEC_EXPORT_VERSION     1u
#define NATIVE_EXEC_EXPORT_HDR_BYTES   8u
#define NATIVE_EXEC_ENTRY_ALIGN        4u

/** Stable API table version. Bump only on a breaking ABI change: v2 appends
 *  pointers, it never moves or removes the original six. */
#define NATIVE_EXEC_API_VERSION        2u
#define NATIVE_EXEC_API_V1_POINTERS    6u
#define NATIVE_EXEC_API_V2_POINTERS   26u

/** Legacy mask: the six original pointers cover exactly these four groups.
 *  A v1 provider is validated against this mask, a v2 provider against the
 *  configured (superset) mask. */
#define NATIVE_EXEC_API_LEGACY_MASK                                     \
    (NATIVE_PAY_API_CONSOLE | NATIVE_PAY_API_ENV |                      \
     NATIVE_PAY_API_STATE | NATIVE_PAY_API_TIME)

/* Configuration with safe fallbacks. The authoritative entries belong in
 * p4minishell_config.h; the build owner is asked to add them (see
 * .agent/notes/native-patch.md). */
#ifndef P4_CONFIG_NATIVE_MAX_EXPORTS
#define P4_CONFIG_NATIVE_MAX_EXPORTS   16u
#endif
#ifndef P4_CONFIG_NATIVE_API_SUPPORTED_MASK
#define P4_CONFIG_NATIVE_API_SUPPORTED_MASK                              \
    (NATIVE_EXEC_API_LEGACY_MASK | NATIVE_PAY_API_INPUT |                \
     NATIVE_PAY_API_GFX | NATIVE_PAY_API_AUDIO | NATIVE_PAY_API_FS |      \
     NATIVE_PAY_API_MEM | NATIVE_PAY_API_TIME_US)
#endif
/** Upper bound for one copy inside the mapped executable region. The begin
 *  hook reserves the whole (bounded) payload region; the chunk hook copies at
 *  most this many bytes per call. */
#ifndef P4_CONFIG_NATIVE_MAP_CHUNK_BYTES
#define P4_CONFIG_NATIVE_MAP_CHUNK_BYTES 4096u
#endif

/** Loader status codes. Zero only means "fully verified AND dispatched". */
typedef enum {
    NATIVE_EXEC_OK              = 0,
    NATIVE_EXEC_ERR_ARG         = -1, /**< NULL argument or impossible view. */
    NATIVE_EXEC_ERR_ENVELOPE    = -2, /**< native_pay_* refused; see plan. */
    NATIVE_EXEC_ERR_ABI_MAGIC   = -3, /**< payload does not start with P4EX. */
    NATIVE_EXEC_ERR_ABI_VERSION = -4, /**< unknown fixed-ABI version. */
    NATIVE_EXEC_ERR_ABI_COUNT   = -5, /**< zero/too many exports or truncated table. */
    NATIVE_EXEC_ERR_ABI_ORDINAL = -6, /**< envelope ordinal outside the table. */
    NATIVE_EXEC_ERR_ABI_OFFSET  = -7, /**< entry offset outside blob or unaligned. */
    NATIVE_EXEC_ERR_API         = -8, /**< required API bits unsupported or missing. */
    NATIVE_EXEC_ERR_NO_PROVIDER = -9, /**< no API table installed at boot. */
    NATIVE_EXEC_ERR_MAP         = -10 /**< no executable-memory map hooks or mapping failed. */
} native_exec_status_t;

/** Pure outcome of inspecting one envelope. Every field is filled on OK and
 *  on a structural failure; `envelope_status` is the exact native_pay code. */
typedef struct {
    int envelope_status;      /**< native_pay_parse() code (header verdict). */
    int verify_status;        /**< native_pay_check() code (trust verdict). */
    int abi_status;           /**< native_exec_status_t for the export table. */
    bool api_ok;              /**< required API bits are all supported. */
    uint16_t entry_ordinal;   /**< from the signed envelope header. */
    uint32_t required_api_set;/**< from the signed envelope header. */
    uint32_t export_count;    /**< decoded export-table count. */
    uint32_t entry_offset;    /**< offset of the selected entry in the payload. */
    size_t payload_size;      /**< payload byte count from the envelope. */
} native_exec_plan_t;

/** Derived layout of the fixed export table (no relocation is performed). */
typedef struct {
    uint32_t export_count;
    uint32_t entry_offset;
    size_t header_bytes;
} native_exec_layout_t;

/* ------------------------------------------------------------------------
 * Capability handles. The concrete structs belong to the owning components
 * (gfx, gfx/gfx_commands, audio, storage, applib); the ABI passes opaque
 * pointers only. Declaring them here keeps this header host-compilable before
 * an owner header lands and keeps the pointer widths ABI-stable. The thin
 * wrappers in native_commands.c call the one owner per function.
 * ---------------------------------------------------------------------- */
typedef struct native_exec_gfx_surface     native_exec_gfx_surface_t;    /**< gfx_surface_t */
typedef struct native_exec_frame_stats     native_exec_frame_stats_t;    /**< gfx_frame_stats_t */
typedef struct native_exec_audio_mix       native_exec_audio_mix_t;      /**< audio_mix_t */
typedef struct native_exec_storage_chunk   native_exec_storage_chunk_t;  /**< storage_chunk_t */

/** Mirror of the one `app_gamepad_t` value type (contract §Input). */
typedef struct {
    int16_t axis[4];
    uint16_t buttons;
    bool connected;
} native_exec_gamepad_t;

/** One decoded input event from the one tui event path. */
typedef struct {
    uint16_t code;     /**< key/scan code or button index */
    uint16_t buttons;  /**< gamepad/touch button bits */
    int16_t x;         /**< pointer/touch X */
    int16_t y;         /**< pointer/touch Y */
    bool connected;    /**< source is live */
} native_exec_event_t;

/** Function-pointer typedefs: exact shapes from the capability contract;
 *  owner-specific structs are represented by the opaque handles above. */
typedef uint8_t *(*native_exec_gfx_vram_mut_fn)(native_exec_gfx_surface_t *s);
typedef void (*native_exec_gfx_dirty_fn)(native_exec_gfx_surface_t *s,
                                         int x, int y, int w, int h);
typedef void (*native_exec_gfx_column_fn)(native_exec_gfx_surface_t *s,
                                          int x, int y, int h,
                                          const uint8_t *colormap,
                                          const uint8_t *src, int src_step);
typedef void (*native_exec_gfx_palette_set_fn)(native_exec_gfx_surface_t *s,
                                               unsigned idx, uint32_t rgb);
typedef bool (*native_exec_gfx_present_fn)(bool force_full);
typedef void (*native_exec_frame_stats_sample_fn)(native_exec_frame_stats_t *stats,
                                                  uint64_t now_us);
typedef bool (*native_exec_key_poll_fn)(char *key_out);   /**< app_wait_key(0, ...) */
typedef bool (*native_exec_event_poll_fn)(native_exec_event_t *out);
typedef int (*native_exec_pcm_stream_fn)(native_exec_audio_mix_t *mix,
                                          const int16_t *pcm, size_t frames,
                                          unsigned rate_hz);
typedef uint64_t (*native_exec_now_us_fn)(void);
typedef void (*native_exec_delay_ms_fn)(uint32_t ms);
typedef int (*native_exec_chunk_open_fn)(const char *path,
                                          native_exec_storage_chunk_t *out);
typedef int (*native_exec_chunk_read_at_fn)(native_exec_storage_chunk_t *c,
                                             uint32_t off, void *dst, size_t n);
typedef int (*native_exec_chunk_write_at_fn)(native_exec_storage_chunk_t *c,
                                              uint32_t off, const void *src, size_t n);
typedef void (*native_exec_chunk_close_fn)(native_exec_storage_chunk_t *c);
typedef int (*native_exec_save_put_fn)(unsigned slot, const void *data,
                                        size_t n, uint32_t version);
typedef int (*native_exec_save_get_fn)(unsigned slot, void *dst, size_t cap,
                                        size_t *out_n, uint32_t *version);
typedef void *(*native_exec_alloc_psram_fn)(size_t size);
typedef void (*native_exec_free_fn)(void *ptr);
typedef void (*native_exec_log_fn)(const char *text);

/** Stable API table handed to the single registered entry ABI. Function
 *  pointers are supplied by the boot provider only; unchecked groups stay
 *  NULL and are refused through P4_CONFIG_NATIVE_API_SUPPORTED_MASK. The
 *  first six fields are frozen for v1 compatibility; everything after
 *  `time_ms` is appended, in this exact order, for v2. */
typedef struct {
    uint32_t version;                              /**< NATIVE_EXEC_API_VERSION. */
    /* --- v1: immutable order and offsets --- */
    int (*console_print)(const char *text);        /**< NATIVE_PAY_API_CONSOLE. */
    const char *(*env_get)(const char *key);       /**< NATIVE_PAY_API_ENV. */
    int (*env_set)(const char *key, const char *value);
    int (*state_get)(const char *key, char *out, size_t size); /**< ..._STATE. */
    int (*state_set)(const char *key, const char *value);
    uint32_t (*time_ms)(void);                     /**< NATIVE_PAY_API_TIME. */
    /* --- v2: appended capability surface --- */
    native_exec_gfx_vram_mut_fn     gfx_vram_mut;      /**< ..._GFX */
    native_exec_gfx_dirty_fn        gfx_dirty;         /**< ..._GFX */
    native_exec_gfx_column_fn       gfx_column;        /**< ..._GFX */
    native_exec_gfx_palette_set_fn  gfx_palette_set;   /**< ..._GFX */
    native_exec_gfx_present_fn      gfx_present;       /**< ..._GFX */
    native_exec_frame_stats_sample_fn frame_stats_sample; /**< ..._GFX */
    native_exec_key_poll_fn         key_poll;          /**< ..._INPUT */
    native_exec_event_poll_fn       event_poll;        /**< ..._INPUT */
    native_exec_pcm_stream_fn       pcm_stream;        /**< ..._AUDIO */
    native_exec_now_us_fn           now_us;            /**< ..._TIME_US */
    native_exec_delay_ms_fn         delay_ms;          /**< ..._TIME_US */
    native_exec_chunk_open_fn       chunk_open;        /**< ..._FS */
    native_exec_chunk_read_at_fn    chunk_read_at;     /**< ..._FS */
    native_exec_chunk_write_at_fn   chunk_write_at;    /**< ..._FS */
    native_exec_chunk_close_fn      chunk_close;       /**< ..._FS */
    native_exec_save_put_fn         save_put;          /**< ..._FS */
    native_exec_save_get_fn         save_get;          /**< ..._FS */
    native_exec_alloc_psram_fn      alloc_psram;       /**< ..._MEM */
    native_exec_free_fn             free;              /**< ..._MEM */
    native_exec_log_fn              log;               /**< baseline console */
} native_exec_api_t;

/** The one entry ABI. Identical call shape for every registered payload. */
typedef int (*native_exec_entry_t)(const native_exec_api_t *api,
                                   int argc, char **argv);

/** Segmented executable-memory seam, installed once at boot:
 *  - `map(total_size)` reserves one bounded writable/executable region or
 *    returns NULL (an honest "cannot map");
 *  - `chunk(code, offset, src, n)` copies at most
 *    P4_CONFIG_NATIVE_MAP_CHUNK_BYTES bytes and returns false on failure;
 *  - `unmap(code, size)` releases the region exactly once.
 *  The chunk hook is also where the owner keeps instruction/data coherency,
 *  so every piece is flushed before the single indirect call. */
typedef void *(*native_exec_map_fn)(size_t total_size);
typedef bool (*native_exec_map_chunk_fn)(void *code, size_t offset,
                                          const uint8_t *src, size_t n);
typedef void (*native_exec_unmap_fn)(void *code, size_t size);

/** Validate the fixed export table at the start of a payload. This is pure:
 *  no memory is mapped and no function pointer is formed or called. */
int native_exec_abi_validate(const uint8_t *payload, size_t payload_size,
                             uint16_t ordinal, native_exec_layout_t *out);

/** True when @p required is supported by the installed table: no unknown bits,
 *  no bit outside the version's declared mask, valid table version and every
 *  pointer those bits need is present. True never substitutes for a signature. */
bool native_exec_api_supported(uint32_t required);

/** Structural plan: envelope header verdict + export table + API mask bits.
 *  No cryptography or provider check is run here, so `api_ok` describes only
 *  the declared mask; `native_exec_launch()` re-checks the installed pointers. */
int native_exec_plan(const uint8_t *envelope, size_t len,
                     native_exec_plan_t *out);

/** Full inspection: verify the envelope with the installed hooks/key, then
 *  plan. Never reports OK without a valid signature. */
int native_exec_inspect(const uint8_t *envelope, size_t len,
                        native_exec_plan_t *out);

/** Install (or, with NULL, clear) the stable API provider. The struct is
 *  copied; the caller owns any buffers its functions point at. A v1 table is
 *  validated against the legacy four groups; a v2 table against the configured
 *  mask. Any missing required pointer leaves the provider NOT installed. */
void native_exec_set_api(const native_exec_api_t *api);
bool native_exec_api_ready(void);

/** Install (or, with NULL/clear call, remove) the executable-memory hooks. */
void native_exec_set_map_ops(native_exec_map_fn map,
                             native_exec_map_chunk_fn chunk,
                             native_exec_unmap_fn unmap);
bool native_exec_map_ready(void);

/** THE loader: inspect -> check API bits -> map (in bounded chunks) -> call the
 *  one entry ABI -> unmap. No execution happens on any failure path, and no
 *  payload is ever called when a provider or a map hook is missing. Returns the
 *  payload's exit code on success (>= 0) or a negative native_exec_status_t. */
int native_exec_launch(const uint8_t *envelope, size_t len,
                       int argc, char **argv);

/** Stable diagnostic name (never NULL). */
const char *native_exec_status_name(int status);

#ifdef __cplusplus
}
#endif

#endif /* P4MINISHELL_NATIVEEXEC_H */
