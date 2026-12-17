#include "hwtest.h"
#include "gpu.h"
#include "ohci.h"
#include "pushbuf.h"
#include <string.h>
// Same test suite runs on the host and on Horizon.
int hardware_test(void) {
    unsigned hc, ofs;
    if (!ohci_decode(0xfed08054, &hc, &ofs) || hc != 1 || ofs != 0x54 ||
        ohci_decode(0xfed04000, &hc, &ofs))
        return 1;
    OhciRegs usb;
    ohci_init(&usb);
    uint32_t v;
    if (!ohci_read32(&usb, 0, &v) || v != 0x10)
        return 2;
    if (!ohci_read32(&usb, 0x48, &v) || (v & 255) != 2)
        return 3;
    if (!ohci_write32(&usb, 0x10, 0x80000002) || !ohci_write32(&usb, 0x14, 2) ||
        !ohci_read32(&usb, 0x10, &v) || v != 0x80000000)
        return 4;
    if (!ohci_write32(&usb, 0x04, 0x80) || !ohci_write32(&usb, 8, 1) || !ohci_read32(&usb, 4, &v) ||
        v || !ohci_read32(&usb, 8, &v) || v)
        return 5;
    if (!ohci_read32(&usb, 0x54, &v) || v != 0x100 || ohci_write32(&usb, 8, 2))
        return 6;
    if (ohci_read32(&usb, 3, &v) || ohci_read32(&usb, 0x64, &v))
        return 7;
    GpuRegs gpu;
    if (!gpu_init(&gpu))
        return 8;
    int result = 0;
    if (!gpu_read32(&gpu, 0xfd003214, &v) || v != 0x10)
        result = 9;
    else if (!gpu_write32(&gpu, 0xfd100410, 0x10004) || !gpu_read32(&gpu, 0xfd100410, &v) || v != 4)
        result = 10;
    else if (gpu_write32(&gpu, 0xfd800040, 64) || !gpu_read32(&gpu, 0xfd800044, &v) || v ||
             gpu.submit_address != 0xfd800040 || gpu.submit_value != 64)
        result = 11;
    else if (gpu_read32(&gpu, 0xfd000001, &v) || gpu_read32(&gpu, 0xfe000000, &v))
        result = 12;
    if (!result &&
        (!gpu_write8(&gpu, 0xfd6013d4, 0x12) || !gpu_write8(&gpu, 0xfd6013d5, 0x34) ||
         !gpu_read32(&gpu, 0xfd6013d4, &v) || v != 0x3412 || gpu_write8(&gpu, 0xfd000000, 1)))
        result = 17;
    gpu_destroy(&gpu);
    if (result)
        return result;
    const uint32_t packets[] = {0, (2u << 18) | 0x180, 1, 2, 0x40000000u | (2u << 18) | 0x17fc, 0,
                                1};
    PbStats stats;
    if (!pb_scan((const uint8_t *)packets, sizeof packets, 0, sizeof packets, &stats) ||
        stats.packets != 2 || stats.methods != 4 || stats.nops != 1 || stats.noninc != 1 ||
        stats.draws != 1)
        return 13;
    if (pb_scan((const uint8_t *)packets, sizeof packets, 0, sizeof packets - 4, &stats))
        return 14;
    if (pb_scan((const uint8_t *)packets, sizeof packets, 2, sizeof packets, &stats))
        return 15;
    const uint32_t jump = 0x20000000;
    if (pb_scan((const uint8_t *)&jump, sizeof jump, 0, 4, &stats))
        return 16;
    return 0;
}
