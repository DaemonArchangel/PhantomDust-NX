// Register-only initialization model. No command consumption or rendering.
#include "gpu.h"
#include <stdlib.h>
#include <string.h>
#define BASE 0xfd000000u
bool gpu_contains(uint32_t addr) { return addr - BASE < GPU_BYTES; }
bool gpu_init(GpuRegs *gpu) {
    memset(gpu, 0, sizeof *gpu);
    gpu->regs = calloc(1, GPU_BYTES);
    if (!gpu->regs)
        return false;
    gpu->regs[0x2400 / 4] = 0x10;
    gpu->regs[0x3214 / 4] = 0x10;
    return true;
}
void gpu_destroy(GpuRegs *gpu) {
    free(gpu->regs);
    gpu->regs = NULL;
}
bool gpu_read32(GpuRegs *gpu, uint32_t addr, uint32_t *value) {
    if (!gpu_contains(addr) || (addr & 3))
        return false;
    gpu->reads++;
    if (addr == 0xfd6013d4)
        *value = gpu->crtc_index | ((uint32_t)gpu->crtc[gpu->crtc_index] << 8);
    else
        *value = gpu->regs[(addr - BASE) / 4];
    return true;
}
bool gpu_write32(GpuRegs *gpu, uint32_t addr, uint32_t value) {
    if (!gpu_contains(addr) || (addr & 3))
        return false;
    gpu->writes++;
    unsigned offset = addr - BASE;
    uint32_t *r = &gpu->regs[offset / 4];
    if ((offset >= 0x800000 && (offset & 0xffff) == 0x40) || offset == 0x3240) {
        // Stop before submitting pending commands. GET stays unchanged.
        unsigned get = offset + 4;
        if (value != gpu->regs[get / 4]) {
            gpu->submit_address = addr;
            gpu->submit_value = value;
            return false;
        }
    }
    switch (offset) {
    case 0x100:
    case 0x1100:
    case 0x2100:
    case 0x400100:
    case 0x600100:
        *r &= ~value;
        break;
    case 0x100410:
        *r = value & ~0x10000u;
        break;
    case 0x2400:
    case 0x3214:
        *r = value | 0x10;
        break;
    default:
        *r = value;
    }
    return true;
}

bool gpu_write8(GpuRegs *gpu, uint32_t addr, uint8_t v) {
    switch (addr) {
    case 0xfd6013d4:
        gpu->crtc_index = v;
        break;
    case 0xfd6013d5:
        gpu->crtc[gpu->crtc_index] = v;
        break;
    default:
        return false;
    }
    gpu->writes++;
    return true;
}
