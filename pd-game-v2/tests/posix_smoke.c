/* Synthetic linkage and entry probe: no retail translation or assets. */
#include <stdint.h>
#include <stdio.h>
#include "kernel.h"
#include "xbox_memory_layout.h"
typedef void (*recomp_func_t)(void);
recomp_func_t recomp_lookup(uint32_t va) { (void)va; return NULL; }
recomp_func_t recomp_lookup_manual(uint32_t va) { (void)va; return NULL; }
int recomp_dispatch_init(void) { return 1; }
void xbe_entry_point(void) { fprintf(stderr, "[SMOKE] synthetic guest entry reached\n"); }
