// OHCI register subset. Ports remain empty; no transfer or IRQ delivery.
#include "ohci.h"
#include <string.h>

void ohci_init(OhciRegs *hc) {
    memset(hc, 0, sizeof *hc);
    hc->reg[0] = 0x10;
    hc->reg[0x34 / 4] = 0x27782edf;
    hc->reg[0x40 / 4] = 0x3e67;
    hc->reg[0x44 / 4] = 0x628;
    hc->reg[0x48 / 4] = 0x202;
    hc->reg[0x54 / 4] = hc->reg[0x58 / 4] = 0x100;
}

int ohci_decode(uint32_t addr, unsigned *controller, unsigned *offset) {
    for (unsigned i = 0; i < 2; i++) {
        uint32_t delta = addr - (0xfed00000u + 0x8000u * i);
        if (delta < 0x1000) {
            *controller = i;
            *offset = delta;
            return 1;
        }
    }
    return 0;
}

bool ohci_read32(OhciRegs *hc, unsigned offset, uint32_t *value) {
    if ((offset & 3) || offset >= sizeof hc->reg)
        return false;
    hc->reads++;
    *value = hc->reg[offset / 4];
    if (offset == 0x38)
        *value = (hc->reads * 977u) & 0x3fff;
    if (offset == 0x3c)
        *value = (hc->reads >> 3) & 0xffff;
    return true;
}

bool ohci_write32(OhciRegs *hc, unsigned offset, uint32_t v) {
    if ((offset & 3) || offset >= sizeof hc->reg)
        return false;
    hc->writes++;
    uint32_t *r = &hc->reg[offset / 4];
    switch (offset) {
    case 0:
    case 0x38:
    case 0x3c:
        return true;
    case 0x08:
        if (v & 1) {
            hc->reg[0x04 / 4] &= ~0xc0u;
            hc->reg[0x0c / 4] = hc->reg[0x10 / 4] = 0;
        }
        // Transfer scheduling requires descriptor processing.
        if (v & 6)
            return false;
        *r = 0;
        return true;
    case 0x0c:
        *r &= ~v;
        return true;
    case 0x10:
        *r |= v;
        return true;
    case 0x14:
        hc->reg[0x10 / 4] &= ~v;
        return true;
    case 0x48:
        *r = (*r & 255) | (v & ~255u);
        return true;
    case 0x54:
    case 0x58:
    case 0x5c:
    case 0x60:
        *r &= ~(v & 0xffff0000u);
        if (v & 0x100)
            *r |= 0x100;
        if (v & 0x200)
            *r &= ~0x100u;
        return true;
    default:
        *r = v;
        return true;
    }
}
