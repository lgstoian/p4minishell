/* Standalone host stand-in for components/storage/storage.h.
 * Only the surface the real storage_chunk.c / applib_state.c consume. Paths
 * resolve under a per-run temp SD root; no FATFS, VFS or second filesystem
 * layer is present. The gate compiles the REAL firmware sources against this.
 */
#ifndef STORAGE_HOST_STORAGE_H
#define STORAGE_HOST_STORAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/stat.h>

#include "esp_err.h"

#define P4_CONFIG_SD_PATH_BYTES 320

/* The gate narrows the cap so the over-cap guard can be exercised with a
 * small fixture file; firmware uses 16 MiB (see the real storage.h). */
#define STORAGE_CHUNK_MAX_BYTES (4096u)

typedef struct {
    int active;
} shell_sd_session_t;

typedef struct {
    uint32_t magic;
    uint32_t size;
    char path[P4_CONFIG_SD_PATH_BYTES];
} storage_chunk_t;

esp_err_t shell_sd_begin(shell_sd_session_t *session);
void shell_sd_end(shell_sd_session_t *session, const char *operation);
esp_err_t shell_fs_resolve_path(const char *input, char *output, size_t size);
bool storage_check_free_space(uint64_t needed_bytes, uint64_t reclaim_bytes,
                              const char *operation);
uint64_t storage_get_file_size(const char *resolved_path);
esp_err_t storage_replace_file(const char *tmp, const char *dest);
esp_err_t storage_mkdir_p(const char *vfs_dir);

esp_err_t storage_chunk_open(const char *path, storage_chunk_t *out);
esp_err_t storage_chunk_read_at(storage_chunk_t *chunk, uint32_t off, void *dst, size_t n);
esp_err_t storage_chunk_write_at(storage_chunk_t *chunk, uint32_t off, const void *src, size_t n);
void storage_chunk_close(storage_chunk_t *chunk);
uint32_t storage_crc32_update(uint32_t crc, const uint8_t *data, size_t len);

#endif /* STORAGE_HOST_STORAGE_H */
