/* Case-sensitive host filesystem, Xbox-style paths. */
#include "kernel.h"
#include <sys/stat.h>
#include <unistd.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>

const char *xbox_LookupSymbolicLink(const char *name) { (void)name; return NULL; }
void xbox_log(int lvl, const char *sub, const char *fmt, ...) { (void)lvl; (void)sub; (void)fmt; }
static int same(const char *guest, const char *expect) {
    char out[MAX_PATH];
    if (!xbox_translate_path(guest, out, sizeof out) || strcmp(out, expect)) {
        fprintf(stderr, "path mismatch for %s (wanted %s)\n", guest, expect); return 0;
    }
    return 1;
}
int main(void) {
    char root[] = "/tmp/pd-case-XXXXXX";
    if (!mkdtemp(root)) return 1;
    char dir[MAX_PATH], file[MAX_PATH], save[MAX_PATH], output[MAX_PATH];
    snprintf(dir, sizeof dir, "%s/DaTa", root);
    snprintf(file, sizeof file, "%s/DaTa/Asset.DAT", root);
    snprintf(save, sizeof save, "%s/Saves", root);
    if (mkdir(dir, 0700)) return 2;
    FILE *f = fopen(file, "wb"); if (!f) return 2; fclose(f);
    xbox_path_init(root, save);
    if (!same("D:\\data\\asset.dat", file)) return 3;
    snprintf(output, sizeof output, "%s/DaTa/new.bin", root);
    if (!same("D:\\DATA\\new.bin", output)) return 4;
    snprintf(output, sizeof output, "%s/Saves/UserData/slot.sav", root);
    if (!same("U:\\slot.sav", output)) return 5;
    if (xbox_translate_path("D:\\..\\escape", output, sizeof output)) return 6;
    if (xbox_translate_path("D:\\long_name", output, 3)) return 7;
    unlink(file); rmdir(dir);
    snprintf(output, sizeof output, "%s/Saves/UserData", root);
    rmdir(output); rmdir(save); rmdir(root);
    puts("POSIX paths: case-folded disc lookup, missing file, save path, bounds PASS");
    return 0;
}
