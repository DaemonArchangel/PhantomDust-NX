// Diagnostic x86 subset for the retail startup path. No host code generation,
// native guest pointers, filesystem calls, or implicit success for unknown APIs.
#include "boot.h"
#include "gpu.h"
#include "guest.h"
#include "ohci.h"
#include "pushbuf.h"
#include <math.h>
#include <stdbool.h>
typedef uint32_t U;
enum { A, C, D, B, SP, BP, SI, DI, FS = 0x4000, STACK = 0xf7fff0, TLS = 0x770000 };
typedef struct {
    uint8_t *m;
    OhciRegs usb[2];
    GpuRegs gpu;
    U dma_alloc[32], dma_size[32], dma_count;
    U r[8], pc, start, end, thunk, imports, thread, context, calls, steps;
    char links[26][128];
    U active;
    char dirs[8][128];
    U open_dirs, sizes[8], seen[512];
    U xmm[8][4];
    double st[8];
    U top;
    U fp, heap, last[16], lock[64], depth, budget;
    bool title, warm, disk, volume, z, s, cf, of, entered;
    const char *stop;
    FILE *log;
} Cpu;
#define LOG(...)                                                                                   \
    do {                                                                                           \
        if (p->log) {                                                                              \
            fprintf(p->log, __VA_ARGS__);                                                          \
        }                                                                                          \
    } while (0)
#define R(a) read_guest(p, (a))
static U read_guest(Cpu *p, U a) {
    if (gpu_contains(a)) {
        U value = 0;
        if (!gpu_read32(&p->gpu, a & ~3u, &value))
            p->stop = "GPU read";
        return value >> ((a & 3) * 8);
    }
    unsigned hc, ofs;
    if (ohci_decode(a, &hc, &ofs)) {
        U v = 0;
        if (!ohci_read32(&p->usb[hc], ofs, &v))
            p->stop = "OHCI read";
        return v;
    }
    if (a - 0x80010000u < 4096)
        return ram_read32(p->m, 0x752000 + (a & 4095));
    if (a >= RAM_BYTES && a - 0x80000000u >= RAM_BYTES) {
        p->stop = "unmapped direct read";
        return 0;
    }
    return ram_read32(p->m, a);
}
static void write_guest(Cpu *p, U a, U v) {
    if (gpu_contains(a)) {
        if (a == 0xfd800040u && !p->gpu.regs[0x800044 / 4] && !p->gpu.submit_address) {
            for (U i = 0; i < p->dma_count; i++)
                if (v == p->dma_alloc[i] && p->dma_size[i] >= 4096) {
                    p->gpu.regs[0x800044 / 4] = v;
                    LOG("DMA ring initialized at %08x capacity=%x (empty)\n", v, p->dma_size[i]);
                    break;
                }
        }
        if (!gpu_write32(&p->gpu, a, v))
            p->stop = p->gpu.submit_address ? "pending GPU submission" : "invalid GPU write";
        return;
    }
    unsigned hc, ofs;
    if (ohci_decode(a, &hc, &ofs)) {
        if (!ohci_write32(&p->usb[hc], ofs, v))
            p->stop = "OHCI write or transfer";
    } else if (a >= RAM_BYTES && a - 0x80000000u >= RAM_BYTES) {
        p->stop = "unmapped direct write";
    } else
        ram_write32(p->m, a, v);
}
#define W(a, v) write_guest(p, (a), (v))
static void write_byte(Cpu *p, U a, U v) {
    unsigned hc, ofs;
    if (gpu_contains(a)) {
        if (!gpu_write8(&p->gpu, a, (uint8_t)v)) {
            LOG("GPU byte write addr=%08x\n", a);
            p->stop = "partial MMIO write";
        }
    } else if (ohci_decode(a, &hc, &ofs))
        p->stop = "OHCI byte write";
    else if (a >= RAM_BYTES && a - 0x80000000u >= RAM_BYTES)
        p->stop = "unmapped byte write";
    else
        p->m[a & (RAM_BYTES - 1)] = (uint8_t)v;
}
static bool inside(Cpu *p, U a, U n) { return a >= XBE_BASE && a <= p->end && n <= p->end - a; }
static bool code(Cpu *p, U a) {
    U table = R(XBE_BASE + 0x120);
    for (U i = 0; i < 64 && i < R(XBE_BASE + 0x11c); i++, table += 56)
        if ((R(table) & 4) && a - R(table + 4) < R(table + 8))
            return true;
    return false;
}
static int prepare(Cpu *p) {
    U dir = R(XBE_BASE + 0x12c), cert = R(XBE_BASE + 0x118);
    p->thunk = R(XBE_BASE + 0x158) ^ 0x5b6d40b6u;
    bool header = inside(p, cert, 12) && inside(p, cert, R(cert)) && R(cert) >= 12;
    LOG("Certificate %s title=%08x stack_commit=%u\n", header ? "OK" : "FAIL",
        header ? R(cert + 8) : 0, R(XBE_BASE + 0x130));
    bool imports = false;
    for (U i = 0; i < 512 && inside(p, p->thunk, 4 * (i + 1)); i++) {
        U v = R(p->thunk + i * 4);
        if (!v) {
            imports = i > 0;
            break;
        }
        if (v <= 0x80000000u || v > 0x800001ffu)
            break;
        p->imports++;
    }
    LOG("Imports %s base=%08x count=%u\n", imports ? "OK" : "FAIL", p->thunk, p->imports);
    bool tls = inside(p, dir, 24);
    U lo = 0, n = 0, zero = 0, index = 0;
    if (tls) {
        lo = R(dir);
        n = R(dir + 4) - lo;
        zero = R(dir + 16);
        index = R(dir + 8);
        tls = (!n || inside(p, lo, n)) && inside(p, index, 4) && n <= 0x1f0 && zero <= 0x1f0 - n;
    }
    LOG("TLS %s init=%u zero=%u index=%08x\n", tls ? "OK" : "FAIL", n, zero, index);
    if (!tls || !imports || !header || p->end > 0x700000 || !code(p, p->pc))
        return 1;
    U total = ((n + zero + 15) & ~15u) + 4;
    // Match the main-thread layout in xbox_memory_layout.c.
    W(FS, UINT32_MAX);
    W(FS + 4, TLS + total);
    W(FS + 8, 0x780000);
    W(FS + 24, FS);
    W(FS + 32, 0x761000);
    W(FS + 40, 0x760000);
    W(0x760028, 0x700000);
    if (n)
        memcpy(p->m + TLS, p->m + lo, n);
    W(TLS, TLS + 0x200);
    W(0x75203c, 0x80); // separate kernel PE page
    W(0x750004, 0xb1a1);
    W(0x750010, 1);
    W(0x750014, 5849);
    for (U i = 0; i < p->imports; i++) {
        U slot = p->thunk + i * 4;
        if (R(slot) == 0x80000146u) {
            const char name[] = "\\Device\\CdRom0\\default.xbe";
            W(slot, 0x750060);
            W(0x750060, (sizeof(name) << 16) | (sizeof(name) - 1));
            W(0x750064, 0x750080);
            memcpy(p->m + 0x750080, name, sizeof(name));
        }
        if (R(slot) == 0x8000009cu)
            W(slot, 0x750054);
        if (R(slot) == 0x800000a4u)
            W(slot, 0x750050);
        if (R(slot) == 0x80000028u) {
            W(slot, 0x750040);
            W(0x750040, 3);
        }
        if (R(slot) == 0x80000142u)
            W(slot, 0x750000);
        if (R(slot) == 0x80000144u)
            W(slot, 0x750010);
    }
    if (p->warm) {
        W(0x754000, 0x97315286);
        W(0x754004, 2);
        W(0x754008, R(cert + 8));
        W(0x754010, 1);
        W(0x7541f8, 0xaa550000);
    }
    p->r[SP] = STACK;
    return 0;
}

static void push(Cpu *p, U v) {
    p->r[SP] -= 4;
    W(p->r[SP], v);
}
static U pop(Cpu *p) {
    U v = R(p->r[SP]);
    p->r[SP] += 4;
    return v;
}
static U byte(Cpu *p) { return p->m[p->pc++]; }
static U word(Cpu *p) {
    U v = R(p->pc);
    p->pc += 4;
    return v;
}
static U sx(U b) { return (U)(int8_t)b; }
static void kernel(Cpu *p, U ordinal) {
    U sp = p->r[SP], arg = R(sp);
    if (ordinal >= 512) {
        p->stop = "ordinal";
        return;
    }
    if (!p->seen[ordinal]++)
        LOG("Kernel #%u at %08x arg0=%08x\n", ordinal, p->start, arg);
    switch (ordinal) {
    case 2: {
        U opt = R(sp + 4), param = R(sp + 8), out = R(sp + 12), val = 0;
        LOG("AV option %x param=%x\n", opt, param);
        switch (opt) {
        case 1:
            val = R(0x7500c4);
            break;
        case 2:
            W(0x7500c4, param);
            break;
        case 6:
            val = 0x400104;
            break;
        case 8:
            val = 4;
            break;
        case 9:
        case 14:
            val = 0x57;
            break;
        case 10:
        case 11:
        case 12:
        case 13:
            break;
        default:
            p->stop = "AV option";
            return;
        }
        if (out) {
            if (out > RAM_BYTES - 4) {
                p->stop = "AV output";
                return;
            }
            W(out, val);
        }
        p->r[SP] += 12;
        break;
    }
    case 3:
        LOG("Display mode=%08x format=%08x pitch=%u fb=%08x\n", R(sp + 8), R(sp + 12), R(sp + 16),
            R(sp + 20));
        p->r[SP] += 20;
        break;
    case 99: // deterministic wait, no asynchronous callback delivery
        if (R(sp + 4) > 1 || !R(sp + 8)) {
            p->stop = "delay args";
            return;
        }
        p->r[SP] += 8;
        break;
    case 151:
        p->r[SP] += 0;
        break;
    case 46: { // virtual PCI configuration space, one GPU function
        U slot = R(sp + 4), reg = R(sp + 8), buf = R(sp + 12), len = R(sp + 16), write = R(sp + 20);
        if (arg != 1 || slot != 0 || reg != 0x4c || len != 4 || buf > RAM_BYTES - 4 || write > 1) {
            p->stop = "PCI config request";
            return;
        }
        if (write)
            W(0x7500c0, R(buf));
        else
            W(buf, R(0x7500c0));
        p->r[SP] += 20;
        break;
    }
    case 44: {
        U out = R(sp + 4);
        if (out >= RAM_BYTES) {
            p->stop = "IRQL output";
            return;
        }
        if (out)
            p->m[out] = arg & 255;
        p->r[A] = arg;
        p->r[SP] += 8;
        return;
    }
    case 109: {
        if ((arg & (RAM_BYTES - 1)) > RAM_BYTES - 44 ||
            (arg >= RAM_BYTES && arg - 0x80000000u >= RAM_BYTES)) {
            p->stop = "interrupt object";
            return;
        }
        memset(p->m + (arg & (RAM_BYTES - 1)), 0, 44);
        W(arg, R(sp + 4));
        W(arg + 4, R(sp + 8));
        W(arg + 8, R(sp + 12));
        p->r[SP] += 24;
        break;
    }
    case 98: // Record registration, do not dispatch interrupts in this runner.
        if ((arg & (RAM_BYTES - 1)) > RAM_BYTES - 44 || !code(p, R(arg))) {
            p->stop = "interrupt callback";
            return;
        }
        p->r[A] = 1;
        p->r[SP] += 4;
        return;
    case 65: { // IoCreateDevice: guest-resident 32-bit object and extension
        U ext = R(sp + 4), type = R(sp + 12), out = R(sp + 20);
        if (!out || out > RAM_BYTES - 4 || ext > 0x100000 ||
            p->heap > 0x3c00000 - 0x38 - ext - 4095) {
            p->stop = "device allocation bounds";
            return;
        }
        U object = p->heap;
        p->heap += (ext + 0x38 + 4095) & ~4095u;
        memset(p->m + object, 0, ext + 0x38);
        W(object, 0x00380000);
        W(object + 4, 1);
        W(object + 8, arg);
        W(object + 0x18, ext ? object + 0x38 : 0);
        W(object + 0x1c, 0x100 | (type & 255));
        W(out, object);
        LOG("Device object=%08x ext=%x type=%x\n", object, ext, type);
        p->r[SP] += 20;
        break;
    }
    case 255: // PsCreateSystemThreadEx, one inline startup thread
        if (p->thread || arg < 0x780000 || arg > STACK || !code(p, R(sp + 36)) ||
            !code(p, R(sp + 20)) || R(sp + 28)) {
            p->stop = "thread arguments";
            return;
        }
        p->thread = R(sp + 36);
        p->context = R(sp + 20);
        LOG("Thread wrapper=%08x start=%08x TLS=%u stack=%u\n", p->thread, p->context, R(sp + 12),
            R(sp + 8));
        W(arg, 0xbeef0001);
        push(p, R(sp + 24));
        push(p, p->context);
        push(p, 0);
        p->pc = p->thread;
        return;
    case 67: { // retain guest-side DOS device link, no host filesystem access
        U target = R(sp + 4), ln = R(arg) & 65535, tn = R(target) & 65535;
        U l = R(arg + 4), t = R(target + 4);
        if (ln > 127 || tn > 127 || l > RAM_BYTES - ln || t > RAM_BYTES - tn) {
            p->stop = "invalid device link";
            return;
        }
        LOG("Link %.*s -> %.*s\n", (int)ln, (char *)p->m + l, (int)tn, (char *)p->m + t);
        if (ln != 6 || p->m[l + 4] < 'A' || p->m[l + 4] > 'Z') {
            p->stop = "link name";
            return;
        }
        char *link = p->links[p->m[l + 4] - 'A'];
        memcpy(link, p->m + t, tn);
        link[tn] = 0;
        p->r[SP] += 4;
        break;
    }
    case 190:
    case 202: {
        U str = R(R(sp + 8) + 4), len = R(str) & 65535, buf = R(str + 4);
        if (len > 127 || buf > RAM_BYTES - len) {
            p->stop = "invalid object";
            return;
        }
        LOG("Open %.*s\n", (int)len, (char *)p->m + buf);
        if (ordinal == 190) {
            if (len >= 3 && (p->m[buf] | 32) == 't' && p->m[buf + 1] == ':' && R(sp + 28) == 1) {
                W(R(sp + 12), 0xc0000034);
                W(R(sp + 12) + 4, 0);
                p->r[A] = 0xc0000034;
                p->r[SP] += 36;
                return;
            }
            const char root[] = "\\Device\\Harddisk0\\partition1\\";
            if (len < sizeof(root) || memcmp(p->m + buf, root, sizeof(root) - 1)) {
                p->stop = "NtCreateFile outside virtual directories";
                return;
            }
            for (U i = 0; i < 8; i++) {
                char *name = p->dirs[i];
                if (*name && (strlen(name) != len || memcmp(name, p->m + buf, len)))
                    continue;
                if (p->open_dirs & (1u << i))
                    break;
                W(R(sp + 12), 0);
                W(R(sp + 12) + 4, *name ? 1 : 2);
                memcpy(name, p->m + buf, len);
                p->open_dirs |= 1u << i;
                W(arg, 0x4100 + i);
                p->r[SP] += 36;
                p->r[A] = 0;
                return;
            }
            p->stop = "directory handles";
            return;
        }
        const char path[] = "\\Device\\Harddisk0\\partition1\\";
        if (!p->disk && len == sizeof(path) - 2 && !memcmp(p->m + buf, path, len - 1) &&
            p->m[buf + len - 1] == '0') {
            p->disk = true;
            W(arg, 0x4000);
            W(R(sp + 12), 0);
            W(R(sp + 12) + 4, 1);
            p->r[SP] += 20;
            break;
        }
        const char cache[] = "\\Device\\Harddisk0\\Partition";
        bool cached = (len == sizeof(cache) || len == sizeof(cache) + 1) &&
                      !memcmp(p->m + buf, cache, sizeof(cache) - 1) &&
                      p->m[buf + sizeof(cache) - 1] >= '3' && p->m[buf + sizeof(cache) - 1] <= '5';
        if (p->volume || (!cached && (len != sizeof(path) - 1 || memcmp(p->m + buf, path, len)))) {
            p->stop = "unmounted device";
            return;
        }
        p->volume = true;
        W(arg, 0x4001);
        W(R(sp + 12), 0);
        W(R(sp + 12) + 4, 1);
        p->r[SP] += 20;
        break;
    }
    case 327:
    case 328: { // already mapped by map_retail
        U off = arg - R(XBE_BASE + 0x120);
        if (off % 56 || off / 56 >= R(XBE_BASE + 0x11c) || !inside(p, arg, 56)) {
            p->stop = "section handle";
            return;
        }
        if (ordinal == 328 && !R(arg + 24)) {
            p->stop = "section refcount";
            return;
        }
        W(arg + 24, R(arg + 24) + (ordinal == 327 ? 1u : UINT32_MAX));
        break;
    }
    case 219:
    case 211:
    case 236: {
        if (arg == 0x4001 && p->volume && ordinal == 236) {
            U io = R(sp + 16), buf = R(sp + 20), len = R(sp + 24), offset = R(sp + 28);
            if (len > 0x200000 || buf > RAM_BYTES - len || !offset || R(offset) > 0x200000 - len ||
                R(offset + 4)) {
                p->stop = "virtual cache range";
                return;
            }
            memmove(p->m + 0x3c00000 + R(offset), p->m + buf, len);
            W(io, 0);
            W(io + 4, len);
            p->r[SP] += 28;
            break;
        }
        if (arg == 0x4000 && p->disk && ordinal != 211) {
            U io = R(sp + 16), buf = R(sp + 20), len = R(sp + 24), offset = R(sp + 28);
            if (len != 512 || buf > RAM_BYTES - len || !offset || R(offset) != 0x800 ||
                R(offset + 4)) {
                p->stop = "unsupported virtual disk sector";
                return;
            }
            if (ordinal == 219)
                memmove(p->m + buf, p->m + 0x754000, len);
            else
                memmove(p->m + 0x754000, p->m + buf, len);
            W(io, 0);
            W(io + 4, len);
            p->r[SP] += 28;
            break;
        }
        if (ordinal == 219) {
            p->stop = "file read";
            return;
        }
        U id = arg - 0x4100;
        if (id >= 8 || !(p->open_dirs & (1u << id))) {
            p->stop = "file handle";
            return;
        }
        if (ordinal == 211) {
            U io = R(sp + 4), out = R(sp + 8);
            if (R(sp + 16) != 34 || R(sp + 12) < 56 || out > RAM_BYTES - 56) {
                p->stop = "file query";
                return;
            }
            memset(p->m + out, 0, 56);
            W(out + 40, p->sizes[id]);
            W(io, 0);
            W(io + 4, 56);
            p->r[SP] += 16;
        } else {
            U io = R(sp + 16), buf = R(sp + 20), len = R(sp + 24);
            if (len > 0x8000 || buf > RAM_BYTES - len || R(sp + 28)) {
                p->stop = "file write";
                return;
            }
            memmove(p->m + 0x710000 + id * 0x8000, p->m + buf, len);
            p->sizes[id] = len;
            LOG("Volatile write %u bytes\n", len);
            W(io, 0);
            W(io + 4, len);
            p->r[SP] += 28;
        }
        break;
    }
    case 37:
        if (arg > 512) {
            p->stop = "file cache limit";
            return;
        }
        W(0x750058, arg);
        break;
    case 35:
        p->r[A] = R(0x750058);
        return;
    case 128: // deterministic timestamp for scratch volume
        W(arg, 0);
        W(arg + 4, 0x1d90000);
        break;
    case 203: {
        U name = R(R(sp + 4) + 4), letter = (R(R(name + 4) + 4) & 255) - 'A';
        if ((R(name) & 65535) != 6 || letter >= 26 || !p->links[letter][0]) {
            p->r[A] = 0xc0000034;
            p->r[SP] += 8;
            return;
        }
        W(arg, 0x4200 + letter);
        p->active = 0x4200 + letter;
        p->r[SP] += 4;
        break;
    }
    case 215: {
        if (arg != p->active || arg - 0x4200 >= 26) {
            p->stop = "link handle";
            return;
        }
        U str = R(sp + 4), out = R(str + 4);
        char *link = p->links[arg - 0x4200];
        U n = strlen(link);
        if (n > (R(str) >> 16) || out > RAM_BYTES - n) {
            p->stop = "link buffer";
            return;
        }
        memcpy(p->m + out, link, n);
        W(str, (R(str) & 0xffff0000) | n);
        if (R(sp + 8))
            W(R(sp + 8), n);
        p->r[SP] += 8;
        break;
    }
    case 187:
        if (arg && arg == p->active) {
            p->active = 0;
            break;
        }
        if (arg == 0x4000 && p->disk) {
            p->disk = false;
            break;
        }
        if (arg - 0x4100 < 8 && (p->open_dirs & (1u << (arg - 0x4100)))) {
            p->open_dirs &= ~(1u << (arg - 0x4100));
            break;
        }
        if (!p->volume || arg != 0x4001) {
            p->stop = "unknown handle";
            return;
        }
        p->volume = false;
        break;
    case 200:
        if (!p->volume || arg != 0x4001 || R(sp + 20) != 0x90020) {
            p->stop = "volume dismount";
            return;
        }
        W(R(sp + 16), 0);
        W(R(sp + 16) + 4, 0);
        p->r[SP] += 36;
        break;
    case 196: {
        U io = R(sp + 16), ctl = R(sp + 20), out = R(sp + 32), len = R(sp + 36);
        LOG("Virtual disk query %x\n", ctl);
        if (!p->volume || arg != 0x4001 || len > 64 || out > RAM_BYTES - len ||
            !((ctl == 0x70000 && len == 24) || (ctl == 0x74004 && len == 32))) {
            p->stop = "volume control";
            return;
        }
        memset(p->m + out, 0, len);
        if (ctl == 0x70000) {
            W(out, 1216);
            W(out + 8, 11);
            W(out + 12, 255);
            W(out + 16, 63);
            W(out + 20, 512);
        } else
            W(out + 8, 0x2ee00000);
        W(io, 0);
        W(io + 4, len);
        p->r[SP] += 36;
        break;
    }
    case 218: { // FileFsSizeInformation, virtual FATX volume
        U io = R(sp + 4), out = R(sp + 8);
        if (!p->volume || arg != 0x4001 || R(sp + 12) < 24 || R(sp + 16) != 3) {
            p->stop = "volume query";
            return;
        }
        W(out, 262144);
        W(out + 4, 0);
        W(out + 8, 131072);
        W(out + 12, 0);
        W(out + 16, 32);
        W(out + 20, 512);
        W(io, 0);
        W(io + 4, 24);
        p->r[SP] += 16;
        break;
    }
    case 103:
    case 129:
    case 160:
    case 161:
        p->r[A] = p->m[FS + 0x24];
        if (ordinal != 103)
            p->m[FS + 0x24] = ordinal == 129 ? 2 : p->r[C] & 255;
        return;
    case 175: // RAM is always resident within this diagnostic
        if (arg >= RAM_BYTES || R(sp + 4) > RAM_BYTES - arg || R(sp + 8) > 1) {
            p->stop = "buffer lock range";
            return;
        }
        p->r[SP] += 8;
        break;
    case 173:
        if (arg >= RAM_BYTES && arg - 0x80000000u >= RAM_BYTES) {
            p->stop = "physical address range";
            return;
        }
        p->r[A] = arg & (RAM_BYTES - 1);
        p->r[SP] += 4;
        return;
    case 168: {
        U size = arg == UINT32_MAX ? 0x100000 : arg, out = R(sp + 4);
        if (size > 0x200000 || out > RAM_BYTES - 4) {
            p->stop = "GPU instance memory";
            return;
        }
        if (out)
            W(out, 0);
        p->r[A] = 0x84000000 - size;
        p->r[SP] += 8;
        return;
    }
    case 166: {
        U low = R(sp + 4), high = R(sp + 8), align = R(sp + 12);
        if (!align)
            align = 4096;
        if (align & (align - 1) || align > 0x100000 || !arg || arg > 0x3c00000 - p->heap) {
            p->stop = "contiguous allocation";
            return;
        }
        U base = (p->heap + align - 1) & ~(align - 1);
        if (base < low || base > high || arg - 1 > high - base || arg > 0x3c00000 - base) {
            p->r[A] = 0;
            p->r[SP] += 20;
            return;
        }
        LOG("Contiguous allocation base=%08x bytes=%x\n", base, arg);
        if (p->dma_count < 32) {
            p->dma_alloc[p->dma_count] = base;
            p->dma_size[p->dma_count++] = arg;
        }
        p->heap = (base + arg + 4095) & ~4095u;
        p->r[A] = base;
        p->r[SP] += 20;
        return;
    }
    case 14:
    case 15:
    case 165:
        if (!arg || arg > 0x3c00000 - p->heap) {
            p->stop = "pool limit";
            return;
        }
        p->r[A] = p->heap;
        p->heap += (arg + 4095) & ~4095u;
        p->r[SP] += ordinal == 15 ? 8 : 4;
        return;
    case 184: { // NtAllocateVirtualMemory, monotonic boot reservations
        U sizeptr = R(sp + 8), kind = R(sp + 12) & ~0x800000u, base = R(arg), bytes = R(sizeptr);
        LOG("VM flags=%x base=%x bytes=%x\n", kind, base, bytes);
        if (!bytes || bytes > RAM_BYTES || R(sp + 4) ||
            (kind != 0x1000 && kind != 0x2000 && kind != 0x3000)) {
            p->stop = "unsupported VM request";
            return;
        }
        bytes = (bytes + 4095) & ~4095u;
        if (!base) {
            if (bytes > 0x3c00000 - p->heap) {
                p->stop = "heap exhausted";
                return;
            }
            base = p->heap;
            p->heap += bytes;
        } else if (kind != 0x1000 || (base & 4095) || base < 0xf80000 || base > p->heap ||
                   bytes > p->heap - base) {
            p->stop = "invalid commit";
            return;
        }
        W(arg, base);
        W(sizeptr, bytes);
        p->r[SP] += 16;
        break;
    }
    case 107: // KeInitializeDpc
        if ((arg & (RAM_BYTES - 1)) > RAM_BYTES - 32 ||
            (arg >= RAM_BYTES && arg - 0x80000000u >= RAM_BYTES)) {
            p->stop = "DPC range";
            return;
        }
        memset(p->m + (arg & (RAM_BYTES - 1)), 0, 32);
        W(arg, 0x13);
        W(arg + 12, R(sp + 4));
        W(arg + 16, R(sp + 8));
        p->r[SP] += 8;
        break;
    case 149: // KeSetTimer: record deadline and DPC without firing it
        if ((arg & (RAM_BYTES - 1)) > RAM_BYTES - 40 || p->m[(arg + 3) & (RAM_BYTES - 1)]) {
            p->stop = "timer rearm";
            return;
        }
        p->m[(arg + 3) & (RAM_BYTES - 1)] = 1;
        W(arg + 16, R(sp + 4));
        W(arg + 20, R(sp + 8));
        W(arg + 32, R(sp + 12));
        p->r[SP] += 12;
        break;
    case 113: // KeInitializeTimerEx, no asynchronous delivery
        if ((arg & (RAM_BYTES - 1)) > RAM_BYTES - 40 ||
            (arg >= RAM_BYTES && arg - 0x80000000u >= RAM_BYTES)) {
            p->stop = "timer range";
            return;
        }
        memset(p->m + (arg & (RAM_BYTES - 1)), 0, 40);
        W(arg, 0x280008 | (R(sp + 4) & 1));
        p->r[SP] += 4;
        break;
    case 24: // ExQueryNonVolatileSetting: default power settings
        if (arg == 0x103) {
            LOG("Factory settings query %x\n", arg);
            p->r[A] = 0xc0000034;
            p->r[SP] += 20;
            return;
        }
        if ((arg != 17 && arg != 10 && arg != 7 && arg != 8 && arg != 9 && arg != 18 && arg != 0) ||
            R(sp + 12) < 4) {
            p->stop = "unknown setting";
            return;
        }
        if (R(sp + 4))
            W(R(sp + 4), 4);
        W(R(sp + 8), (arg == 10 || arg == 7 || arg == 18) ? 1 : 0);
        if (R(sp + 16))
            W(R(sp + 16), 4);
        p->r[SP] += 16;
        break;
    case 301: // RtlNtStatusToDosError
        if (arg == 0xc0000034) {
            p->r[A] = 2;
            p->r[SP] += 4;
            return;
        }
        if (arg) {
            p->stop = "NTSTATUS conversion";
            return;
        }
        break;
    case 279: { // RtlEqualString
        U rhs = R(sp + 4), len = R(arg) & 65535, l = R(arg + 4), r = R(rhs + 4);
        bool same = len == (R(rhs) & 65535);
        for (U i = 0; same && i < len; i++) {
            U a = R(l + i) & 255, b = R(r + i) & 255;
            if (R(sp + 8)) {
                if (a >= 'A' && a <= 'Z')
                    a += 32;
                if (b >= 'A' && b <= 'Z')
                    b += 32;
            }
            same = a == b;
        }
        p->r[A] = same;
        p->r[SP] += 12;
        return;
    }
    case 289: {
        U src = R(sp + 4), len = 0;
        if (src) {
            while (len < 65534 && src + len < RAM_BYTES && p->m[src + len])
                len++;
            if (len == 65534 || src + len >= RAM_BYTES) {
                p->stop = "ANSI string bounds";
                return;
            }
        }
        W(arg, src ? len | ((len + 1) << 16) : 0);
        W(arg + 4, src);
        p->r[SP] += 4;
        break;
    }
    case 291:
        if (arg > RAM_BYTES - 28) {
            p->stop = "critical section range";
            return;
        }
        memset(p->m + arg, 0, 28);
        W(arg + 16, UINT32_MAX);
        break;
    case 277: // single-thread recursive critical section
        if (p->depth >= 64) {
            p->stop = "nested lock";
            return;
        }
        p->lock[p->depth++] = arg;
        break;
    case 294:
        if (!p->depth || p->lock[p->depth - 1] != arg) {
            p->stop = "lock mismatch";
            return;
        }
        p->depth--;
        break;
    case 47: // register shutdown callback, never dispatched in the probe
        W(0x750020, R(sp + 4) ? arg : 0);
        p->r[SP] += 4;
        break;
    default:
        p->stop = "unimplemented kernel call";
        return;
    }
    p->r[A] = 0;
    p->r[SP] += 4;
}
static U address(Cpu *p, U mod, U rm) {
    U v = 0;
    if (rm == 4) {
        U sib = byte(p), idx = (sib >> 3) & 7;
        if (idx != 4)
            v = p->r[idx] << (sib >> 6);
        rm = sib & 7;
    }
    v += (!mod && rm == 5) ? word(p) : p->r[rm];
    if (mod == 1)
        v += sx(byte(p));
    if (mod == 2)
        v += word(p);
    return v;
}
static U alu(Cpu *p, U kind, U x, U y) {
    U v;
    U carry = p->cf;
    p->cf = p->of = false;
    switch (kind) {
    case 0:
        v = x + y;
        p->cf = v < x;
        p->of = (~(x ^ y) & (x ^ v)) >> 31;
        break;
    case 1:
        v = x | y;
        break;
    case 2:
    case 3: {
        uint64_t b = (uint64_t)y + carry;
        int64_t result = (int32_t)x + (kind == 2 ? 1 : -1) * ((int64_t)(int32_t)y + carry);
        v = (U)result;
        p->cf = kind == 2 ? x + b > UINT32_MAX : x < b;
        p->of = result != (int32_t)v;
        break;
    }
    case 4:
        v = x & y;
        break;
    case 5:
    case 7:
        v = x - y;
        p->cf = x < y;
        p->of = ((x ^ y) & (x ^ v)) >> 31;
        break;
    case 6:
        v = x ^ y;
        break;
    default:
        p->stop = "unsupported arithmetic";
        return x;
    }
    p->z = !v;
    p->s = v >> 31;
    return v;
}
static bool branch(Cpu *p, U cc) {
    bool take = false;
    switch ((cc & 15) >> 1) {
    case 0:
        take = p->of;
        break;
    case 1:
        take = p->cf;
        break;
    case 2:
        take = p->z;
        break;
    case 3:
        take = p->cf || p->z;
        break;
    case 4:
        take = p->s;
        break;
    case 6:
        take = p->s != p->of;
        break;
    case 7:
        take = p->z || p->s != p->of;
        break;
    default:
        p->stop = "parity condition";
        break;
    }
    return take != (bool)(cc & 1);
}
static void transfer(Cpu *p, U target, bool call) {
    if (call) {
        push(p, p->pc);
        p->calls++;
    }
    p->pc = target;
}
static U get8(U *r, U n) { return (r[n & 3] >> ((n & 4) * 2)) & 255; }
static void set8(U *r, U n, U b) {
    U shift = (n & 4) * 2;
    r[n & 3] = (r[n & 3] & ~(255u << shift)) | ((b & 255) << shift);
}
static void step(Cpu *p) {
    U *r = p->r, op = byte(p), seg = 0;
    if (op == 0x64) {
        seg = FS;
        op = byte(p);
    }
    if (op >= 0x50 && op <= 0x57) {
        push(p, r[op & 7]);
        return;
    }
    if (op >= 0x58 && op <= 0x5f) {
        U v = pop(p);
        r[op & 7] = v;
        return;
    }
    if (op >= 0xb0 && op <= 0xb7) {
        set8(r, op & 7, byte(p));
        return;
    }
    if (op >= 0xb8 && op <= 0xbf) {
        r[op & 7] = word(p);
        return;
    }
    if (op >= 0x40 && op <= 0x4f) {
        bool cf = p->cf;
        r[op & 7] = alu(p, op < 0x48 ? 0 : 5, r[op & 7], 1);
        p->cf = cf;
        return;
    }
    if (op == 0x66)
        op = 0x200 + byte(p);
    if (op == 0xf3 && p->m[p->pc] == 0x0f) {
        p->pc++;
        op = 0x300 + byte(p);
    }
    if (op >= 0x2b8 && op <= 0x2bf) {
        r[op & 7] = (r[op & 7] & 0xffff0000) | (R(p->pc) & 65535);
        p->pc += 2;
        return;
    }
    if (op == 0x0f)
        op = 0x100 + byte(p);
    else if (op == 0x20f)
        op = 0x400 + byte(p);
    if ((op >= 0x70 && op <= 0x7f) || (op >= 0x180 && op <= 0x18f)) {
        U disp = op < 256 ? sx(byte(p)) : word(p);
        if (branch(p, op))
            p->pc += disp;
        return;
    }
    switch (op) {
    case 0xaa:
        p->m[r[DI]++ & (RAM_BYTES - 1)] = r[A] & 255;
        return;
    case 0x2ab:
        W(r[DI], (R(r[DI]) & 0xffff0000) | (r[A] & 65535));
        r[DI] += 2;
        return;
    case 0xee:
        if ((r[D] & 65535) != 0x80c0) {
            p->stop = "port output";
            return;
        }
        LOG("GPU port output %04x=%02x\n", r[D] & 65535, r[A] & 255);
        return;
    case 0xab:
        W(r[DI], r[A]);
        r[DI] += 4;
        return;
    case 0xdb:
        if (p->m[p->pc] == 0xe2) {
            p->pc++;
            return;
        }
        break;
    case 0x9b:
    case 0x90:
        return;
    case 0x1ae:
        if (byte(p) == 0xf8)
            return;
        p->stop = "SSE fence group";
        return;
    case 0x109:
        return; // guest WBINVD: RAM and modeled registers are coherent
    case 0x131: {
        uint64_t ticks = (uint64_t)p->steps * 0x2bb5c755 / 1000000;
        r[A] = (U)ticks;
        r[D] = ticks >> 32;
        return;
    }
    case 0x99:
        r[D] = (U)((int32_t)r[A] >> 31);
        return;
    case 0x68:
        push(p, word(p));
        return;
    case 0x6a:
        push(p, sx(byte(p)));
        return;
    case 0xa2:
        write_byte(p, seg + word(p), r[A]);
        return;
    case 0xa0:
        set8(r, A, R(seg + word(p)));
        return;
    case 0x2a3: {
        U addr = seg + word(p);
        W(addr, (R(addr) & 0xffff0000) | (r[A] & 65535));
        return;
    }
    case 0x2a1:
        r[A] = (r[A] & 0xffff0000) | (R(seg + word(p)) & 65535);
        return;
    case 0xa1:
        r[A] = R(seg + word(p));
        return;
    case 0xa3:
        W(seg + word(p), r[A]);
        return;
    case 0xc9:
        r[SP] = r[BP];
        r[BP] = pop(p);
        return;
    case 0xc2:
    case 0xc3: {
        U adjust = op == 0xc2 ? R(p->pc) & 65535 : 0;
        p->pc = pop(p);
        r[SP] += adjust;
        return;
    }
    case 0xe8:
    case 0xe9:
    case 0xeb: {
        U disp = op == 0xeb ? sx(byte(p)) : word(p);
        transfer(p, p->pc + disp, op == 0xe8);
        return;
    }
    case 0xf3: {
        U action = byte(p), width = (action & 1) ? 4 : 1;
        if ((action & ~1u) != 0xa4 && (action & ~1u) != 0xaa) {
            p->stop = "repeat opcode";
            return;
        }
        if (r[C] > p->budget) {
            p->stop = "string budget";
            return;
        }
        p->budget -= r[C];
        while (r[C]) {
            U value = r[A];
            if (action < 0xaa) {
                value = R(r[SI]);
                r[SI] += width;
            }
            if (width == 4)
                W(r[DI], value);
            else
                p->m[r[DI] & (RAM_BYTES - 1)] = (uint8_t)value;
            r[DI] += width;
            r[C]--;
        }
        return;
    }
    case 0x225:
    case 0x20d:
        r[A] =
            (r[A] & 0xffff0000) | (alu(p, op == 0x225 ? 4 : 1, r[A] << 16, R(p->pc) << 16) >> 16);
        p->pc += 2;
        return;
    case 0x23d:
        alu(p, 7, r[A] << 16, R(p->pc) << 16);
        p->pc += 2;
        return;
    case 0xa8:
        alu(p, 4, r[A] << 24, byte(p) << 24);
        return;
    case 0xa9:
        alu(p, 4, r[A], word(p));
        return;
    case 0x3c:
        alu(p, 7, r[A] << 24, byte(p) << 24);
        return;
    case 0x24: {
        U v = (r[A] & 255) & byte(p);
        r[A] = (r[A] & ~255u) | v;
        p->cf = p->of = false;
        p->s = v >> 7;
        p->z = !v;
        return;
    }
    }
    if (op < 0x40 && (op & 7) == 5) {
        U v = alu(p, op >> 3, r[A], word(p));
        if (op != 0x3d)
            r[A] = v;
        return;
    }
    U m = byte(p), mod = m >> 6, reg = (m >> 3) & 7, rm = m & 7;
    U addr = mod == 3 ? 0 : address(p, mod, rm) + seg;
    unsigned hc, ofs;
    if (mod != 3 && op != 0x8d && addr >= RAM_BYTES && addr - 0x80000000u >= RAM_BYTES &&
        !ohci_decode(addr, &hc, &ofs) && !gpu_contains(addr)) {
        p->stop = "non-RAM operand";
        return;
    }
    U x = mod == 3 ? r[rm] : op == 0x8d ? 0 : R(addr), y = r[reg], v = x;
    if (op == 0x157) {
        for (U i = 0; i < 4; i++)
            p->xmm[reg][i] ^= mod == 3 ? p->xmm[rm][i] : R(addr + 4 * i);
        return;
    }
    if (op == 0x310 || op == 0x311 || op == 0x128 || op == 0x129 || op == 0x110 || op == 0x111) {
        U n = op > 0x300 ? 1 : 4;
        if (op == 0x310 && mod != 3)
            memset(p->xmm[reg], 0, 16);
        for (U i = 0; i < n; i++) {
            if (!(op & 1))
                p->xmm[reg][i] = mod == 3 ? p->xmm[rm][i] : R(addr + 4 * i);
            else if (mod == 3)
                p->xmm[rm][i] = p->xmm[reg][i];
            else
                W(addr + 4 * i, p->xmm[reg][i]);
        }
        return;
    }
    if (op >= 0x140 && op <= 0x14f) {
        if (branch(p, op))
            r[reg] = x;
        return;
    }
    bool small = op == 0xfe || op == 0xc0 || op == 0xd0 || op == 0xd2 || op == 0x88 || op == 0x8a ||
                 op == 0x84 || op == 0x80 || op == 0xc6 || op == 0xf6 || op == 0x1be ||
                 op == 0x1b6 || op == 0x4b6 || (op < 0x40 && (op & 5) == 0) ||
                 (op >= 0x190 && op <= 0x19f);
    if (small && mod == 3)
        x = get8(r, rm);
    if (op < 0x40 && (op & 5) == 0) {
        U a = x & 255, b = get8(r, reg);
        if (op & 2) {
            U tmp = a;
            a = b;
            b = tmp;
        }
        if ((op >> 3) == 2 || (op >> 3) == 3) {
            p->stop = "byte carry";
            return;
        }
        v = alu(p, op >> 3, a << 24, b << 24) >> 24;
        if ((op >> 3) == 7)
            return;
        if (op & 2) {
            set8(r, reg, v);
            return;
        }
    } else if (op >= 0x190 && op <= 0x19f) {
        v = (x & ~255u) | branch(p, op);
    } else if (op < 0x40 && (op & 5) == 1) {
        if (op & 2) {
            v = alu(p, op >> 3, y, x);
            if (op >> 3 != 7)
                r[reg] = v;
            return;
        }
        v = alu(p, op >> 3, x, y);
        if (op >> 3 == 7)
            return;
    } else
        switch (op) {
        case 0x2ff: {
            if (reg > 1) {
                p->stop = "word group";
                return;
            }
            bool cf = p->cf;
            v = (x & 0xffff0000) | (alu(p, reg ? 5 : 0, x << 16, 65536) >> 16);
            p->cf = cf;
            break;
        }
        case 0x2f7:
            if (reg) {
                p->stop = "word test";
                return;
            }
            alu(p, 4, x << 16, R(p->pc) << 16);
            p->pc += 2;
            return;
        case 0x285:
            alu(p, 4, x << 16, y << 16);
            return;
        case 0x201:
            v = (x & 0xffff0000) | (alu(p, 0, x << 16, y << 16) >> 16);
            break;
        case 0x203:
            r[reg] = (y & 0xffff0000) | (alu(p, 0, y << 16, x << 16) >> 16);
            return;
        case 0x239:
            alu(p, 7, x << 16, y << 16);
            return;
        case 0x23b:
            alu(p, 7, y << 16, x << 16);
            return;
        case 0x289:
            v = (x & 0xffff0000) | (y & 65535);
            break;
        case 0x28b:
            r[reg] = (y & 0xffff0000) | (x & 65535);
            return;
        case 0x2c7:
            v = (x & 0xffff0000) | (R(p->pc) & 65535);
            p->pc += 2;
            break;
        case 0x281:
        case 0x283: {
            U imm = op == 0x281 ? R(p->pc) & 65535 : sx(byte(p)) & 65535;
            if (op == 0x281)
                p->pc += 2;
            U low = alu(p, reg, x & 65535, imm) & 65535;
            p->z = !low;
            p->s = low >> 15;
            if (reg == 7)
                return;
            v = (x & 0xffff0000) | low;
            break;
        }
        case 0x80: {
            U imm = byte(p), low = alu(p, reg, x & 255, imm) & 255;
            p->z = !low;
            p->s = low >> 7;
            if (reg == 7)
                return;
            v = (x & ~255u) | low;
            break;
        }
        case 0xc6:
            v = (x & ~255u) | byte(p);
            break;
        case 0x88:
            v = get8(r, reg);
            break;
        case 0x8a:
            set8(r, reg, x);
            return;
        case 0x69:
        case 0x6b:
        case 0x1af: {
            if (op != 0x1af)
                y = op == 0x69 ? word(p) : sx(byte(p));
            int64_t product = (int64_t)(int32_t)y * (int32_t)x;
            r[reg] = (U)product;
            p->cf = p->of = product != (int32_t)r[reg];
            return;
        }
        case 0xdb:
            if (mod != 3 && !reg && p->top < 8) {
                p->st[p->top++] = (int32_t)x;
                return;
            }
            p->stop = "x87 integer";
            return;
        case 0xd8:
        case 0xd9: {
            if (op == 0xd9 && m == 0xfe && p->top) {
                p->st[p->top - 1] = sin(p->st[p->top - 1]);
                return;
            }
            float f;
            memcpy(&f, &x, 4);
            if (op == 0xd8 && mod != 3 && p->top) {
                double *a = &p->st[p->top - 1];
                switch (reg) {
                case 0:
                    *a += f;
                    return;
                case 1:
                    *a *= f;
                    return;
                case 4:
                    *a -= f;
                    return;
                case 5:
                    *a = f - *a;
                    return;
                case 6:
                    *a /= f;
                    return;
                case 7:
                    *a = f / *a;
                    return;
                }
            }
            if (op == 0xd9 && p->top < 8 && ((mod != 3 && !reg) || m == 0xee || m == 0xe8)) {
                p->st[p->top++] = mod == 3 ? (m == 0xe8) : f;
                return;
            }
            if (op == 0xd9 && mod != 3 && (reg == 2 || reg == 3) && p->top) {
                f = (float)p->st[p->top - 1];
                if (reg == 3)
                    p->top--;
                memcpy(&v, &f, 4);
                break;
            }
            if (op != 0xd9) {
                p->stop = "x87 arithmetic";
                return;
            }
            if (mod != 3 && reg == 7) {
                v = (x & 0xffff0000) | p->fp;
                break;
            }
            if (mod != 3 && reg == 5) {
                p->fp = x & 65535;
                return;
            }
            p->stop = "x87";
            return;
        }
        case 0x8b:
            r[reg] = x;
            return;
        case 0x89:
            v = y;
            break;
        case 0x8d:
            r[reg] = addr - seg;
            return;
        case 0x1bc:
            p->z = !x;
            if (x)
                r[reg] = __builtin_ctz(x);
            return;
        case 0x1be:
            r[reg] = sx(x);
            return;
        case 0x1bf:
            r[reg] = (U)(int16_t)x;
            return;
        case 0x4b6:
            r[reg] = (y & 0xffff0000) | (x & 255);
            return;
        case 0x1b6:
            r[reg] = x & 255;
            return;
        case 0x1b7:
            r[reg] = x & 65535;
            return;
        case 0x84: {
            U b = x & get8(r, reg);
            p->z = !b;
            p->s = b >> 7;
            p->cf = p->of = false;
            return;
        }
        case 0x85:
            alu(p, 4, x, y);
            return;
        case 0x81:
        case 0x83:
            v = alu(p, reg, x, op == 0x81 ? word(p) : sx(byte(p)));
            if (reg == 7)
                return;
            break;
        case 0xc7:
            if (reg) {
                p->stop = "mov group";
                return;
            }
            v = word(p);
            break;
        case 0xc0:
        case 0xd0:
        case 0xd2: {
            U bits = (op == 0xd0 ? 1 : op == 0xc0 ? byte(p) : r[C]) & 31;
            if (!bits)
                return;
            if (reg == 5) {
                v = (x & 255) >> bits;
                p->cf = bits <= 8 && ((x >> (bits - 1)) & 1);
                p->z = !v;
                p->s = false;
                p->of = (x & 128) != 0;
                break;
            }
            if (reg != 4) {
                p->stop = "byte shift";
                return;
            }
            v = alu(p, 4, ((x & 255) << bits) << 24, UINT32_MAX) >> 24;
            p->cf = bits <= 8 && ((x >> (8 - bits)) & 1);
            p->of = p->cf != p->s;
            break;
        }
        case 0xd3:
        case 0xc1:
        case 0xd1: {
            U bits = op == 0xd1 ? 1 : op == 0xd3 ? r[C] & 31 : byte(p) & 31;
            if (reg == 4 || reg == 7) {
                if (!bits)
                    return;
                v = reg == 4 ? x << bits : (U)((int32_t)x >> bits);
                p->cf = reg == 4 ? (x >> (32 - bits)) & 1 : (x >> (bits - 1)) & 1;
                p->z = !v;
                p->s = v >> 31;
                p->of = reg == 4 && (p->s != p->cf);
                break;
            }
            if (reg != 5) {
                p->stop = "shift group";
                return;
            }
            if (!bits)
                return;
            v = x >> bits;
            p->cf = (x >> (bits - 1)) & 1;
            p->of = x >> 31;
            p->z = !v;
            p->s = false;
            break;
        }
        case 0xf6:
            if (!reg) {
                U b = x & byte(p);
                p->z = !b;
                p->s = (b & 128) != 0;
                p->cf = p->of = false;
                return;
            }
            if (reg == 3) {
                v = alu(p, 5, 0, x << 24) >> 24;
                break;
            }
            if (m != 0xd0) {
                p->stop = "byte group";
                return;
            }
            r[A] ^= 255;
            return;
        case 0xf7: {
            if (!reg) {
                alu(p, 4, x, word(p));
                return;
            }
            if (reg == 2) {
                v = ~x;
                break;
            }
            if (reg == 3) {
                v = alu(p, 5, 0, x);
                break;
            }
            if (reg == 6 && x && r[D] < x) {
                uint64_t div = ((uint64_t)r[D] << 32) | r[A];
                r[D] = div % x;
                r[A] = div / x;
                return;
            }
            if (reg == 4 || reg == 5) {
                uint64_t prod =
                    reg == 4 ? (uint64_t)r[A] * x : (uint64_t)((int64_t)(int32_t)r[A] * (int32_t)x);
                r[A] = (U)prod;
                r[D] = prod >> 32;
                p->cf = p->of = reg == 4 ? r[D] != 0 : r[D] != (U)((int32_t)r[A] >> 31);
                return;
            }
            if (reg != 7 || !x || r[D] != (U)((int32_t)r[A] >> 31) ||
                (r[A] == 0x80000000u && x == UINT32_MAX)) {
                p->stop = "division";
                return;
            }
            r[D] = (int32_t)r[A] % (int32_t)x;
            r[A] = (int32_t)r[A] / (int32_t)x;
            return;
        }
        case 0xfe: {
            if (reg > 1) {
                p->stop = "byte inc group";
                return;
            }
            bool cf = p->cf;
            v = alu(p, reg ? 5 : 0, x << 24, 1u << 24) >> 24;
            p->cf = cf;
            break;
        }
        case 0xff:
            if (reg < 2) {
                bool cf = p->cf;
                v = alu(p, reg ? 5 : 0, x, 1);
                p->cf = cf;
                break;
            }
            if (reg == 6) {
                push(p, x);
                return;
            }
            if ((reg == 2 || reg == 4) && x > 0x80000000u && x <= 0x800001ffu) {
                if (reg == 4)
                    p->pc = pop(p);
                kernel(p, x & 0x7fffffff);
                return;
            }
            if (reg == 2 || reg == 4) {
                transfer(p, x, reg == 2);
                return;
            }
            p->stop = "indirect group";
            return;
        default:
            p->stop = "opcode";
            return;
        }
    if (small) {
        if (mod == 3)
            set8(r, rm, v);
        else
            write_byte(p, addr, v);
    } else if (mod == 3)
        r[rm] = v;
    else
        W(addr, v);
}

int boot_probe(uint8_t *ram, const ImageInfo *image, FILE *log, int warm) {
    Cpu c = {.warm = warm,
             .m = ram,
             .pc = image->entry,
             .end = XBE_BASE + image->image_size,
             .fp = 0x27f,
             .heap = 0xf80000,
             .budget = 1048576,
             .log = log},
        *p = &c;
    ohci_init(&p->usb[0]);
    ohci_init(&p->usb[1]);
    LOG("Cache profile %s\n", warm ? "warm" : "cold");
    if (prepare(p))
        return 1;
    if (!gpu_init(&p->gpu))
        return 1;
    LOG("Entry %08x ESP=%08x\n", p->pc, p->r[SP]);
    while (!p->stop && p->steps < 2000000) {
        p->start = p->pc;
        if (p->pc > RAM_BYTES - 16 || !inside(p, p->pc, 1) || !code(p, p->pc)) {
            p->stop = "outside code";
            break;
        }
        if (p->pc == p->context && !p->entered) {
            p->entered = true;
            LOG("Main thread entered at %08x step=%u\n", p->pc, p->steps);
        }
        if (p->pc == 0xb1440) {
            p->title = true;
            LOG("Title main reached at step %u\n", p->steps);
        }
        p->last[p->steps++ & 15] = p->pc;
        W(0x750054, p->steps / 1000);
        step(p);
    }
    LOG("STOP %s at %08x opcode=%02x steps=%u calls=%u esp=%08x\n",
        p->stop ? p->stop : "instruction budget", p->start, ram[p->start & (RAM_BYTES - 1)],
        p->steps, p->calls, p->r[SP]);
    LOG("Recent PCs");
    for (U i = p->steps > 16 ? p->steps - 16 : 0; i < p->steps; i++)
        LOG(" %08x", p->last[i & 15]);
    LOG("\n");
    U distinct = 0, total = 0;
    for (U i = 0; i < 512; i++) {
        distinct += !!p->seen[i];
        total += p->seen[i];
    }
    LOG("Kernel calls=%u distinct=%u heap_end=%08x\n", total, distinct, p->heap);
    if (!p->entered || !p->title || !p->seen[65]) {
        gpu_destroy(&p->gpu);
        return 2;
    }
    LOG("OHCI0 reads=%u writes=%u, OHCI1 reads=%u writes=%u\n", p->usb[0].reads, p->usb[0].writes,
        p->usb[1].reads, p->usb[1].writes);
    LOG("NV2A reads=%u writes=%u pending=%08x value=%08x\n", p->gpu.reads, p->gpu.writes,
        p->gpu.submit_address, p->gpu.submit_value);
    U get = p->gpu.regs[0x800044 / 4], put = p->gpu.submit_value;
    PbStats stats;
    bool parsed =
        p->gpu.submit_address == 0xfd800040u && pb_scan(p->m, RAM_BYTES, get, put, &stats);
    if (p->gpu.submit_address == 0xfd800040u) {
        LOG("Pushbuffer GET=%08x PUT=%08x bytes=%u valid=%u packets=%u methods=%u noninc=%u "
            "nops=%u draw_begin=%u channels=%x method_hash=%08x offset=%x\n",
            get, put, put - get, parsed, stats.packets, stats.methods, stats.noninc, stats.nops,
            stats.draws, stats.channel_mask, stats.hash, stats.failure_offset);
    }
    bool match = parsed && p->steps == (warm ? 543264u : 544374u) && stats.packets == 32 &&
                 stats.methods == 128 && stats.hash == 0x54e3a8b9u && put - get == 640;
    gpu_destroy(&p->gpu);
    return match ? 0 : 3;
}

#ifdef NX_HOST_TEST
// Synthetic conformance fixture, never retail bytes.
int boot_fixture(uint8_t *ram, const ImageInfo *image) {
    Cpu cpu = {.m = ram, .end = XBE_BASE + image->image_size}, *p = &cpu;
    const U expected[] = {23, (U)-6, 640, 5, 36};
    for (U i = 0; i < 5; ++i) {
        p->pc = image->entry + i * 16;
        p->r[SP] = STACK;
        push(p, 11);
        push(p, 7);
        push(p, 5);
        push(p, 0);
        for (U j = 0; j < 32 && p->pc && !p->stop; ++j) {
            if (!code(p, p->pc))
                return -1;
            step(p);
        }
        if (p->pc || p->stop || p->r[SP] != STACK - 12 || p->r[A] != expected[i])
            return i + 1;
    }
    return 0;
}
#endif
