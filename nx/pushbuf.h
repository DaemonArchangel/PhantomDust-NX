#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef struct {
    uint32_t packets, methods, noninc, nops, draws, channel_mask, hash;
    uint32_t failure_offset;
} PbStats;
// Linear segment parser. Control flow packets are rejected and never executed.
bool pb_scan(const uint8_t *ram, size_t ram_size, uint32_t get, uint32_t put, PbStats *stats);
