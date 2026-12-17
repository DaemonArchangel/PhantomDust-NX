#pragma once
#include "image.h"
#include <stdio.h>
// Bounded single-thread diagnostic. Consumes a freshly mapped guest image.
#ifdef NX_HOST_TEST
int boot_fixture(uint8_t *ram, const ImageInfo *image);
#endif
int boot_probe(uint8_t *ram, const ImageInfo *image, FILE *log, int warm);
