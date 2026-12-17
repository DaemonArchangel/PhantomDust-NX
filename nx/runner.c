#include "boot.h"
#include <stdlib.h>
int main(int argc, char **argv) {
    if (argc != 2)
        return 1;
    FILE *fp = fopen(argv[1], "rb");
    if (!fp)
        return 1;
    static uint8_t file[RAM_BYTES], ram[RAM_BYTES];
    size_t n = fread(file, 1, sizeof file, fp);
    fclose(fp);
    ImageInfo image;
    if (map_retail(file, n, ram, &image))
        return 1;
    int result = boot_probe(ram, &image, stdout, 0);
    if (map_retail(file, n, ram, &image))
        return 1;
    return result | boot_probe(ram, &image, stdout, 1);
}
