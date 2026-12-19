/* Real protected host pages, not just a fabricated CONTEXT. */
#define _GNU_SOURCE
#include "platform/win32_compat.h"
#include "platform/mmio_decode.h"
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>

static volatile uint32_t *page;
static uint32_t reg;
static unsigned reads, writes, steps;
static uint64_t read_reg(void *dev, uint32_t off, int size) {
    (void)dev; if (off || size != 4) _exit(2); ++reads; return reg;
}
static void write_reg(void *dev, uint32_t off, uint64_t val, int size) {
    (void)dev; if (off || size != 4) _exit(2); ++writes; reg = (uint32_t)val;
}
static LONG handler(PEXCEPTION_POINTERS ep) {
    if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION &&
        ep->ExceptionRecord->ExceptionInformation[1] == (uintptr_t)page)
        return mmio_emulate(ep->ContextRecord, 0, NULL, read_reg, write_reg) ? EXCEPTION_CONTINUE_EXECUTION : EXCEPTION_CONTINUE_SEARCH;
    if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_SINGLE_STEP) {
        ++steps; ep->ContextRecord->EFlags &= ~0x100u; return EXCEPTION_CONTINUE_EXECUTION;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
int main(void) {
    page = mmap(NULL, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (page == MAP_FAILED) return 1;
    PVOID h = AddVectoredExceptionHandler(1, handler);
    if (!h) return 1;
    uint32_t v;
    __asm__ volatile("movl $0x12345678, (%0)" :: "r"(page) : "memory");
    __asm__ volatile("movl (%1), %0" : "=r"(v) : "r"(page) : "memory");
    if (v != 0x12345678 || reads != 1 || writes != 1) return 2;
    __asm__ volatile("orl $1, (%0)" :: "r"(page) : "cc", "memory");
    if (reg != 0x12345679 || reads != 2 || writes != 2) return 3;
    __asm__ volatile("pushfq; orq $0x100, (%%rsp); popfq; nop" ::: "cc", "memory");
    if (steps != 1) return 4;
    pid_t child = fork();
    if (child < 0) return 5;
    if (!child) {
        volatile uint32_t *other = mmap(NULL, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        (void)*other; _exit(9);
    }
    int status;
    if (waitpid(child, &status, 0) < 0 || !WIFSIGNALED(status) || WTERMSIG(status) != SIGSEGV) return 6;
    if (!RemoveVectoredExceptionHandler(h)) return 7;
    munmap((void *)page, 4096);
    puts("POSIX signal/MMIO: read, write, RMW, single-step, unhandled fault PASS");
    return 0;
}
