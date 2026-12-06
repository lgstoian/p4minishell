/* Standalone host stand-in for components/strutil/include/strutil.h. */
#ifndef STORAGE_HOST_STRUTIL_H
#define STORAGE_HOST_STRUTIL_H

#include <stddef.h>
#include <stdint.h>

uint32_t strutil_crc32_update(uint32_t crc, const uint8_t *data, size_t len);

#endif /* STORAGE_HOST_STRUTIL_H */
