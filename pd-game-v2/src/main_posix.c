/* POSIX host launcher for the existing static recompiler.
 * SDL owns the main thread; the guest, with its TLS register file, runs on a
 * separate pthread. The only host-architecture-specific device handling is
 * in platform/win32_compat.c. This is an initial diagnostic software-rendering
 * path, not the planned Vulkan renderer. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <pthread.h>
#include <stdatomic.h>
#include <unistd.h>
#include <limits.h>
#include <SDL.h>

#include "kernel.h"
#include "xbox_memory_layout.h"
#include "platform/mmio_decode.h"
#include "apu.h"
#include "ohci.h"
#include "video_player.h"

extern RECOMP_TLS uint32_t g_eax, g_ebx, g_ecx, g_edx, g_esi, g_edi, g_esp;
extern ptrdiff_t g_xbox_mem_offset;
extern MCPXAPUState *g_apu_state;
extern void xbe_entry_point(void);
extern int recomp_dispatch_init(void);
extern void (*g_nv2a_swm_hook)(uint32_t, uint32_t);
extern void xbox_GuestKeSetEvent(uint32_t);
extern void xbox_EnableGuestEvent(uint32_t);
extern int xbox_FramebufferPosixRun(const atomic_int *done);

extern volatile uint32_t g_icall_trace[16], g_icall_trace_idx;
int main(int argc, char **argv);
volatile int g_fn_watch_on;
volatile int g_pd_hub_req, g_pd_hook_va;
int g_fps60;
static RECOMP_TLS uint32_t trace[32], trace_pos;
void recomp_fn_watch_hit(uint32_t va) { trace[trace_pos++ & 31] = va; }

/* Handler output avoids stdio, allocation and symbol APIs. Main's address
 * allows offline symbol resolution for PIE executables with ASLR. */
static void fault_word(const char *label, uint64_t value)
{
    char out[64];
    size_t n = 0;
    while (*label && n < sizeof(out)-20) out[n++] = *label++;
    out[n++] = '0'; out[n++] = 'x';
    for (int i = 60; i >= 0; i -= 4) out[n++] = "0123456789ABCDEF"[(value >> i) & 15];
    out[n++] = '\n';
    (void)write(STDERR_FILENO, out, n);
}

static atomic_int guest_done;
static int guest_status;
static const char *game_dir, *save_dir;
static int init_only;

#if defined(__linux__) && defined(__x86_64__)
static uint64_t apu_read(void *dev, uint32_t off, int size)
{
    return mcpx_apu_mmio_read(dev, off, size);
}
static void apu_write(void *dev, uint32_t off, uint64_t val, int size)
{
    mcpx_apu_mmio_write(dev, off, val, size);
}
static LONG CALLBACK device_fault(PEXCEPTION_POINTERS ep)
{
    if (ep->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION ||
        ep->ExceptionRecord->ExceptionInformation[0] == 8)
        return EXCEPTION_CONTINUE_SEARCH;

    uintptr_t at = ep->ExceptionRecord->ExceptionInformation[1];
    uintptr_t base = (uintptr_t)g_xbox_mem_offset;
    if (at >= base && at - base <= UINT32_MAX) {
        uint32_t va = (uint32_t)(at - base);
        if (g_apu_state && va >= 0xFE800000u && va < 0xFE830000u &&
            mmio_emulate(ep->ContextRecord, va - 0xFE800000u, g_apu_state, apu_read, apu_write))
            return EXCEPTION_CONTINUE_EXECUTION;
        if (xbox_OhciOwnsAddress(va) && xbox_OhciHandleMmio(ep->ContextRecord, va))
            return EXCEPTION_CONTINUE_EXECUTION;
    }

    /* Minimal async-signal-safe marker; the native core/backtrace supplies
     * the full stack for unsupported faults. */
    static const char msg[] = "[PD POSIX] unhandled memory fault (inspect native core/backtrace)\n";
    (void)write(STDERR_FILENO, msg, sizeof(msg) - 1);
    fault_word("[CRASH] native RIP=", ep->ContextRecord->Rip);
    fault_word("[CRASH] native main=", (uintptr_t)&main);
    fault_word("[CRASH] host address=", at);
    fault_word("[CRASH] guest offset=", at - base);
    fault_word("[CRASH] access=", ep->ExceptionRecord->ExceptionInformation[0]);
    fault_word("eax=", g_eax); fault_word("ebx=", g_ebx);
    fault_word("ecx=", g_ecx); fault_word("edx=", g_edx);
    fault_word("esi=", g_esi); fault_word("edi=", g_edi); fault_word("esp=", g_esp);
    for (unsigned i=0; i<32; ++i) {
        uint32_t v = trace[(trace_pos+i)&31];
        if (v) fault_word("recent guest entry=", v);
    }
    for (unsigned i=0; i<16; ++i) {
        uint32_t v = g_icall_trace[(g_icall_trace_idx+i)&15];
        if (v) fault_word("recent ICALL=", v);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

static void swm_hook(uint32_t subch, uint32_t data)
{
    if (subch == 0 && (data & 0x1Fu) == 5u)
        xbox_GuestKeSetEvent(0x002532A8u + 0x1A4u);
}

static void *read_xbe(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); return NULL; }
    if (fseek(f, 0, SEEK_END)) { fclose(f); return NULL; }
    long n = ftell(f);
    if (n <= 0 || n > 64 * 1024 * 1024 || fseek(f, 0, SEEK_SET)) {
        fclose(f); return NULL;
    }
    void *p = malloc((size_t)n);
    if (!p || fread(p, 1, (size_t)n, f) != (size_t)n) {
        free(p); fclose(f); return NULL;
    }
    fclose(f);
    *size = (size_t)n;
    return p;
}

static void *guest_main(void *unused)
{
    (void)unused;
    char path[PATH_MAX];
    size_t size = 0;
    guest_status = 1;
    if (snprintf(path, sizeof path, "%s/default.xbe", game_dir) >= (int)sizeof path)
        goto done;
    void *xbe = read_xbe(path, &size);
    if (!xbe) goto done;
    if (size < 0x178 || memcmp(xbe, "XBEH", 4) != 0) {
        fprintf(stderr, "[BOOT] invalid XBE header\n");
        free(xbe);
        goto done;
    }
#if defined(__linux__) && defined(__x86_64__)
    if (!AddVectoredExceptionHandler(1, device_fault)) {
        fprintf(stderr, "[BOOT] could not enable native MMIO fault bridge\n");
        free(xbe);
        goto done;
    }
#else
    fprintf(stderr, "[BOOT] MMIO context adapter is not yet implemented on this host\n");
    free(xbe);
    goto done;
#endif
    if (!xbox_MemoryLayoutInit(xbe, size)) {
        fprintf(stderr, "[BOOT] memory layout failed\n");
        free(xbe);
        goto done;
    }
    /* MemoryLayoutInit consumes the XBE synchronously but some runtime
     * loaders retain the original image, so keep it until process exit. */
    fprintf(stderr, "[BOOT] memory mapped: %zu bytes, offset=%p\n", size,
            (void *)(uintptr_t)xbox_GetMemoryOffset());
    xbox_kernel_init();
    xbox_path_init(game_dir, save_dir);
    xbox_kernel_bridge_init();
    g_esp = XBOX_STACK_TOP;
    if (!recomp_dispatch_init()) fprintf(stderr, "[BOOT] using binary-search dispatch\n");
    if (init_only) {
        fprintf(stderr, "[BOOT] init-only: kernel and dispatch initialized\n");
        guest_status = 0;
        goto done;
    }

    if (getenv("RECOMP_AC97_READY")) {
        g_apu_state = mcpx_apu_init_standalone(xbox_GetMemoryBase());
        if (!g_apu_state) { fprintf(stderr, "[BOOT] APU initialization failed\n"); goto done; }
        fprintf(stderr, "[BOOT] APU initialized\n");
    }
    xbox_OhciInit();
    xbox_EnableGuestEvent(0x002532A8u + 0x1A4u);
    g_nv2a_swm_hook = swm_hook;
    g_fn_watch_on = getenv("RECOMP_FN_WATCH") && atoi(getenv("RECOMP_FN_WATCH"));
    xbox_WatchdogStart();
    fprintf(stderr, "[BOOT] entering translated guest code, ESP=%08X\n", g_esp);
    xbe_entry_point();
    fprintf(stderr, "[BOOT] guest returned\n");
    guest_status = 0;
done:
    /* Device workers in the upstream runtime are process-lifetime. Do not
     * unmap their guest memory before they stop; process exit reclaims it. */
    atomic_store_explicit(&guest_done, 1, memory_order_release);
    return NULL;
}

static void default_env(const char *k, const char *v) { if (!getenv(k)) setenv(k, v, 0); }

int main(int argc, char **argv)
{
    int headless = 0;
    game_dir = "extracted";
    char save[PATH_MAX];
    const char *xdg = getenv("XDG_DATA_HOME"), *home = getenv("HOME");
    int len = (xdg && *xdg) ?
        snprintf(save, sizeof save, "%s/phantomdust", xdg) :
        snprintf(save, sizeof save, "%s/.local/share/phantomdust", home && *home ? home : ".");
    if (len < 0 || len >= (int)sizeof save) return 2;
    save_dir = save;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--game-dir") && i+1 < argc) game_dir = argv[++i];
        else if (!strcmp(argv[i], "--save-dir") && i+1 < argc) save_dir = argv[++i];
        else if (!strcmp(argv[i], "--headless")) headless = 1;
        else if (!strcmp(argv[i], "--init-only")) { headless = 1; init_only = 1; }
        else {
            fprintf(stderr, "Usage: %s [--game-dir DIR] [--save-dir DIR] [--headless] [--init-only]\n", argv[0]);
            return !strcmp(argv[i], "--help") ? 0 : 2;
        }
    }
    setvbuf(stderr, NULL, _IONBF, 0);
    default_env("RECOMP_PB_EXEC", "1");
    default_env("RECOMP_VBLANK", "1");
    default_env("RECOMP_TRACE_BUDGET", "0");
    default_env("RECOMP_AC97_READY", "1");
    default_env("RECOMP_APU_DSP_ACK", "0x83050810");
    default_env("RECOMP_USB", "1");
    default_env("RECOMP_USB_PADS", "1");
    default_env("RECOMP_WATCHDOG_SECS", "30");
    default_env("RECOMP_FN_WATCH", "1");
    if (!headless) default_env("RECOMP_FB_WINDOW", "1");
    fprintf(stderr, "[BOOT] Phantom Dust native POSIX prototype (software NV2A reference)\n");
    if (!headless && SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
        fprintf(stderr, "[BOOT] SDL: %s\n", SDL_GetError());
        return 1;
    }
    pthread_t thread;
    if (pthread_create(&thread, NULL, guest_main, NULL)) return 1;
    if (!headless && xbox_FramebufferPosixRun(&guest_done) != 0)
        _Exit(1);
    if (!headless && !atomic_load_explicit(&guest_done, memory_order_acquire))
        _Exit(0); /* user closed the window */
    pthread_join(thread, NULL);
    return guest_status;
}
