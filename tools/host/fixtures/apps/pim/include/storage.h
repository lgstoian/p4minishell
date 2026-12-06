/* Standalone host stand-in for the storage functions db.c uses.
 * Every path is an absolute path under the per-run temp SD root; no real SD
 * card, mount or FATFS is involved. The implementations live in
 * pim_host_stubs.c next to this header. */
#ifndef PIM_HOST_STORAGE_H
#define PIM_HOST_STORAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/stat.h>

#include "esp_err.h"

typedef struct {
    int active;
} shell_sd_session_t;

esp_err_t shell_sd_begin(shell_sd_session_t *session);
void shell_sd_end(shell_sd_session_t *session, const char *operation);
esp_err_t shell_sd_stat_path(const char *path, struct stat *st);
bool storage_check_free_space(uint64_t needed_bytes, uint64_t reclaim_bytes,
                              const char *operation);
esp_err_t storage_mkdir_p(const char *vfs_dir);
esp_err_t storage_ini_file_get(const char *path, const char *key,
                               char *value, size_t value_size);
esp_err_t storage_ini_file_set(const char *path, const char *key,
                               const char *value);
esp_err_t storage_ini_file_delete(const char *path, const char *key);
esp_err_t storage_ini_file_foreach(const char *path,
                                   bool (*cb)(const char *key, const char *value,
                                              void *ctx), void *ctx);
esp_err_t shell_fs_resolve_path(const char *input, char *output, size_t size);

#endif /* PIM_HOST_STORAGE_H */
