#include "image.h"
#include <string.h>
#include <stdbool.h>

static uint32_t le32(const uint8_t *p) {
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

const char *map_retail(const uint8_t *file, size_t size,
                       uint8_t ram[RAM_BYTES], ImageInfo *info) {
    enum { MIN_HEADER = 0x178, STRIDE = 56 };
    if (size < MIN_HEADER || memcmp(file, "XBEH", 4)) return "Invalid XBE header";
    uint32_t base = le32(file + 0x104), headers = le32(file + 0x108);
    uint32_t image = le32(file + 0x10c), count = le32(file + 0x11c);
    uint32_t table = le32(file + 0x120);
    uint32_t entry = le32(file + 0x128) ^ 0xa8fc57abU;
    if (base != XBE_BASE || headers < MIN_HEADER || headers > size ||
        headers > image || image > RAM_BYTES - base) return "Invalid image bounds";
    if (!count || table < base + MIN_HEADER || table > base + headers ||
        count > (base + headers - table) / STRIDE) return "Invalid section table";

    const uint8_t *first = file + (table - base);
    bool executable = false;
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t *s = first + i * STRIDE;
        uint32_t va = le32(s + 4), span = le32(s + 8);
        uint32_t offset = le32(s + 12), raw = le32(s + 16);
        if (va < base + headers || va > base + image || span > base + image - va)
            return "Invalid guest range";
        if (offset > size || raw > size - offset) return "Invalid section data";
        if ((le32(s) & 4) && entry >= va && entry - va < span && entry - va < raw)
            executable = true;
    }
    if (!executable) return "Entry outside executable data";

    memset(ram, 0, RAM_BYTES);
    memcpy(ram + base, file, headers);
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t *s = first + i * STRIDE;
        uint32_t span = le32(s + 8), raw = le32(s + 16);
        memcpy(ram + le32(s + 4), file + le32(s + 12), raw < span ? raw : span);
    }
    *info = (ImageInfo){entry, count, image};
    return NULL;
}
