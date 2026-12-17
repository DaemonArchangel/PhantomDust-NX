#include "guest.h"

// Single-threaded synthetic ABI. Keep the real image intact across the test.
static uint8_t *ram;
static uint32_t eax, ecx, esp, g_ebp, g_seh_ebp;
#define MEM32(addr) ram_read32(ram, (addr))
#define PUSH32(sp, val) do { (sp) -= 4; ram_write32(ram, (sp), (val)); } while (0)
#define POP32(sp, val) do { (val) = MEM32(sp); (sp) += 4; } while (0)
#define LO8(x) ((uint8_t)(x))
#define CMP_GE(a,b) ((a) >= (b))
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-label"
#pragma GCC diagnostic ignored "-Wunused-variable"
#include "synthetic.inc"
#pragma GCC diagnostic pop

static int exercise(void) {
    ram_write32(ram, UINT32_MAX - 1, 0x12345678);
    if (ram[RAM_BYTES-2] != 0x78 || ram[RAM_BYTES-1] != 0x56 ||
        ram[0] != 0x34 || ram[1] != 0x12 || MEM32(RAM_BYTES-2) != 0x12345678)
        return -1;
    ram_write32(ram, RAM_BYTES + 3, 0xdeadbeef);
    if (MEM32(3) != 0xdeadbeef || MEM32(2*RAM_BYTES+3) != 0xdeadbeef)
        return -2;

    void (*const fn[])(void) = {lifted_00011000, lifted_00011010,
        lifted_00011020, lifted_00011030, lifted_00011040};
    const uint32_t vectors[][3] = {
        {5, 7, 11}, {0, 0, 0}, {UINT32_MAX, 32, 1}, {0x80000000, 63, 9},
        {0x7fffffff, 255, 2}, {123456, 1, 42}, {8, 3, 4}, {1, 31, 0}
    };
    uint32_t seed = 0x4d530046;
    for (unsigned i = 0; i < 4104; ++i) {
        unsigned idx = i % (sizeof vectors / sizeof *vectors);
        uint32_t a = vectors[idx][0], b = vectors[idx][1], c = vectors[idx][2];
        if (i >= 8) {
            a = seed = seed * 1664525u + 1013904223u;
            b = seed = seed * 1664525u + 1013904223u;
            c = seed = seed * 1664525u + 1013904223u;
        }
        uint32_t bits = ~(a & b);
        uint32_t expected[] = {a+b+c, (a-b)*3u, a << (b & 31),
            (int32_t)a < (int32_t)b ? a : b, bits*bits};
        for (unsigned j = 0; j < 5; ++j) {
            esp = RAM_BYTES-8; // arguments span the mirror boundary
            g_ebp = 0x11223344;
            ram_write32(ram, esp, 0xcafebabe);
            ram_write32(ram, esp+4, a);
            ram_write32(ram, esp+8, b);
            ram_write32(ram, esp+12, c);
            fn[j]();
            if (eax != expected[j] || esp != RAM_BYTES-4 ||
                MEM32(RAM_BYTES-8) != 0xcafebabe || MEM32(RAM_BYTES-12) != 0x11223344)
                return 1 + i*5 + j;
        }
    }
    return 0;
}

int guest_test(uint8_t *memory) {
    uint8_t low[16], high[16];
    ram = memory;
    memcpy(low, ram, sizeof low);
    memcpy(high, ram + RAM_BYTES-16, sizeof high);
    int result = exercise();
    memcpy(ram, low, sizeof low);
    memcpy(ram + RAM_BYTES-16, high, sizeof high);
    ram = NULL;
    return result;
}
