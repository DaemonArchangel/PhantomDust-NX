#pragma once
#include <stdbool.h>
#include <stdint.h>
enum { GPU_BYTES = 16 * 1024 * 1024 };
typedef struct {
    uint32_t *regs;
    uint32_t reads, writes, submit_address, submit_value;
    uint8_t crtc_index, crtc[256];
} GpuRegs;
bool gpu_init(GpuRegs *gpu);
void gpu_destroy(GpuRegs *gpu);
bool gpu_contains(uint32_t addr);
bool gpu_read32(GpuRegs *gpu, uint32_t addr, uint32_t *value);
bool gpu_write32(GpuRegs *gpu, uint32_t addr, uint32_t value);
bool gpu_write8(GpuRegs *gpu, uint32_t addr, uint8_t value);
