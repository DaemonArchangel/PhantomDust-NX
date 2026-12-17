#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t reg[25], reads, writes;
} OhciRegs;
void ohci_init(OhciRegs *hc);
int ohci_decode(uint32_t addr, unsigned *controller, unsigned *offset);
bool ohci_read32(OhciRegs *hc, unsigned offset, uint32_t *value);
bool ohci_write32(OhciRegs *hc, unsigned offset, uint32_t value);
