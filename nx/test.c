#include "hwtest.h"
#include "boot.h"
#include "guest.h"
#include "image.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void put(uint8_t *p, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) p[i] = value >> (8*i);
}

int main(void) {
    assert(hardware_test()==0);
    puts("PASS: 17 OHCI/NV2A/packet checks");
    static uint8_t file[65536], ram[RAM_BYTES];
    FILE *fp = fopen("../xboxrecomp/tools/conformance/test.xbe", "rb");
    assert(fp);
    size_t n = fread(file, 1, sizeof file, fp);
    assert(feof(fp) && n > 0x1000);
    fclose(fp);
    ImageInfo info = {0};
    // Upstream fixture stores the entry unencoded.
    put(file + 0x128, 0x11000 ^ 0xa8fc57abU);
    assert(!map_retail(file, n, ram, &info));
    assert(info.entry == 0x11000 && info.sections == 1);
    assert(!memcmp(ram + XBE_BASE, file, n));
    assert(boot_fixture(ram, &info) == 0);
    assert(boot_probe(ram, &info, NULL, 0) == 1); // no import table or TLS
    put(file + 0x410, 2);
    assert(!map_retail(file, n, ram, &info));
    assert(ram[0x11001] == 0x8b && ram[0x11002] == 0);
    ram[0] = 42;
    info.entry = 123;
    for (size_t len = 0; len < 0x1002; ++len)
        assert(map_retail(file, len, ram, &info));
    const unsigned fields[] = {0,0x104,0x108,0x10c,0x11c,0x120,0x128,0x404,0x408,0x40c,0x410};
    for (unsigned i = 0; i < sizeof fields / sizeof *fields; ++i) {
        uint8_t *p = file + fields[i], saved[4];
        memcpy(saved, p, 4);
        put(p, UINT32_MAX);
        assert(map_retail(file, n, ram, &info));
        memcpy(p, saved, 4);
    }
    put(file + 0x400, 2);
    assert(map_retail(file, n, ram, &info));
    assert(ram[0] == 42 && info.entry == 123);
    memset(ram, 0xa5, RAM_BYTES);
    assert(guest_test(ram) == 0);
    for (unsigned i = 0; i < RAM_BYTES; ++i) assert(ram[i] == 0xa5);
    puts("PASS: RAM aliases, 20520 translated cases and RAM restoration");
    puts("PASS: mapping, BSS, truncation, bounds, entry permissions");
}
