#pragma once
#include <stddef.h>
#include <stdint.h>

enum { RAM_BYTES = 64 * 1024 * 1024, XBE_BASE = 0x10000 };
typedef struct {
    uint32_t entry, sections, image_size;
} ImageInfo;

// file and ram are disjoint. Returns NULL on success. Both outputs stay
// untouched on rejection. Only retail entry encoding is supported.
const char *map_retail(const uint8_t *file, size_t size,
                       uint8_t ram[RAM_BYTES], ImageInfo *info);
