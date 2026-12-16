#pragma once
#include "image.h"
#include <string.h>

// Physical RAM only. Callers must route MMIO separately.
static inline uint32_t ram_read32(const uint8_t *ram, uint32_t va) {
    uint32_t off = va & (RAM_BYTES - 1), value = 0;
    if (off <= RAM_BYTES - 4) {
        memcpy(&value, ram + off, 4); // little-endian hosts, unaligned safe
    } else {
        for (unsigned i = 0; i < 4; ++i)
            value |= (uint32_t)ram[(off+i) & (RAM_BYTES-1)] << (8*i);
    }
    return value;
}

static inline void ram_write32(uint8_t *ram, uint32_t va, uint32_t value) {
    uint32_t off = va & (RAM_BYTES - 1);
    if (off <= RAM_BYTES - 4) {
        memcpy(ram + off, &value, 4);
    } else {
        for (unsigned i = 0; i < 4; ++i)
            ram[(off+i) & (RAM_BYTES-1)] = value >> (8*i);
    }
}

// Returns zero on success, a negative RAM error or 1-based failed case.
int guest_test(uint8_t *memory);
