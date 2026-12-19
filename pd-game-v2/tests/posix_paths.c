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
    snprintf(output, sizeof output, "%s/Saves/Partition0.img", root);
    if (!same("\\Device\\Harddisk0\\partition0", output)) return 8;
    FILE *disk = fopen(output, "rb");
    char magic[16];
    if (!disk || fseek(disk, 0x800, SEEK_SET) || fread(magic, 1, 16, disk) != 16 ||
        memcmp(magic, "****PARTINFO****", 16)) return 9;
    fclose(disk);
    snprintf(output, sizeof output, "%s/Saves/Partition3.img", root);
    struct stat st;
    if (stat(output, &st) || st.st_size != (off_t)0x00177000*512) return 10;
    snprintf(output, sizeof output, "%s/Saves/TitleData", root);
    if (!same("\\Device\\Harddisk0\\partition1\\TDATA", output)) return 11;
    snprintf(output, sizeof output, "%s/Saves/UserData/slot.sav", root);
    if (!same("\\Device\\Harddisk0\\Partition1\\UDATA\\slot.sav", output)) return 12;
    for (int i=0; i<6; ++i) {
        snprintf(output, sizeof output, "%s/Saves/Partition%d.img", root, i); unlink(output);
    }
    unlink(file); rmdir(dir);
    snprintf(output, sizeof output, "%s/Saves/UserData", root);
    rmdir(output);
    const char *subs[] = {"TitleData","Cache","SystemData"};
    for (int i=0; i<3; ++i) { snprintf(output, sizeof output, "%s/Saves/%s",root,subs[i]); rmdir(output); }
    rmdir(save); rmdir(root);
    puts("POSIX paths: case-folded disc lookup, missing file, save path, sparse disk geometry, bounds PASS");
    return 0;
}
