#include "guest.h"
#include <switch.h>
#include <switch/crypto/sha256.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "image.h"

#define ROOT "sdmc:/switch/PhantomDust-NX"
static FILE *logfile;
#define REPORT(...) do { printf(__VA_ARGS__); if (logfile) { \
    fprintf(logfile, __VA_ARGS__); fflush(logfile); } } while (0)

static const char *probe(void) {
    FILE *fp = fopen(ROOT "/default.xbe", "rb");
    if (!fp) return "Cannot open " ROOT "/default.xbe";
    const char *error = "Invalid file size";
    uint8_t *file = NULL, *ram = NULL;
    if (fseek(fp, 0, SEEK_END)) goto done;
    long n = ftell(fp);
    if (n <= 0 || n > RAM_BYTES || fseek(fp, 0, SEEK_SET)) goto done;
    file = malloc(n);
    if (!file) { error = "No file buffer"; goto done; }
    if (fread(file, 1, n, fp) != (size_t)n) { error = "Short read"; goto done; }
    uint8_t digest[32];
    char hex[65];
    sha256CalculateHash(digest, file, n);
    for (unsigned i = 0; i < sizeof digest; ++i)
        snprintf(hex + i * 2, 3, "%02x", (unsigned)digest[i]);
    REPORT("Bytes %ld\nSHA256 %s\n", n, hex);
    if (strcmp(hex, "fbac4829a44f87a2399e623e2d6347c54839184efd6dce7307deb52391f9b910")) {
        error = "Unsupported revision. Expected USA retail from install.ps1";
        goto done;
    }
    ram = malloc(RAM_BYTES);
    if (!ram) { error = "Cannot allocate 64 MiB. Use full application mode"; goto done; }
    ImageInfo info;
    u64 start = armGetSystemTick();
    error = map_retail(file, n, ram, &info);
    if (!error) {
        u64 elapsed = armTicksToNs(armGetSystemTick() - start);
        REPORT("Sections %u  Image %u bytes  Entry 0x%08x\nMap time %llu us\n",
               (unsigned)info.sections, (unsigned)info.image_size, (unsigned)info.entry,
               (unsigned long long)(elapsed / 1000));
        if (info.entry != 0x145b19) error = "Unexpected entry point";
    }
    if (!error) {
        REPORT("Starting synthetic guest tests\n");
        int result = guest_test(ram);
        REPORT("Guest result %d (0 = 40/40 plus RAM checks)\n", result);
        if (result) error = "FAIL - guest test";
    }
done:
    free(ram);
    free(file);
    fclose(fp);
    return error;
}

int main(void) {
    consoleInit(NULL);
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);
    mkdir(ROOT, 0777);
    logfile = fopen(ROOT "/probe.log", "w");
    if (!logfile) puts("Cannot write probe.log");
    REPORT("PhantomDust-NX M1 | Synthetic execution | No game execution\n");
    consoleUpdate(NULL);
    const char *error = probe();
    REPORT("%s\n", error ? error : "PASS - retail image mapped and synthetic tests passed");
    if (logfile) fclose(logfile);
    puts("Press + to exit");
    while (appletMainLoop()) {
        padUpdate(&pad);
        if (padGetButtonsDown(&pad) & HidNpadButton_Plus) break;
        consoleUpdate(NULL);
    }
    consoleExit(NULL);
    return 0;
}
