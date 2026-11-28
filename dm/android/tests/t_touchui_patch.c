// Host test of dm/android/dos2_touchui_patch.h (the phone's TouchUI.pak update) on the real packages:
//   t_touchui_patch <dir with Game.pak + Engine.pak> <patch set .bin> <old TouchUI.pak | -> <work dir>
// Makes <work>/romfs/Data with links to Game.pak / Engine.pak and a COPY of the old pack (or none), runs the update twice (the second run
// must find nothing to do: the stamp), then prints the new pack's file list for tools/dos2_touchui_delta.py verify.
// Build (WSL): gcc -O1 -fsanitize=address,undefined -I dm/android -o /tmp/ttp dm/android/tests/t_touchui_patch.c -lz
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>
static void tp_log(const char *f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); printf("\n"); }
#define LOG(...) tp_log(__VA_ARGS__)
static uint64_t now_ns(void);
#include "dm_start_check.h"
#include "dos2_touchui_patch.h"
static uint64_t now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + t.tv_nsec; }

static int copy(const char *a, const char *b) {
    FILE *i = fopen(a, "rb"), *o = fopen(b, "wb"); if (!i || !o) return 1;
    static char buf[1 << 20]; size_t n; while ((n = fread(buf, 1, sizeof buf, i)) > 0) fwrite(buf, 1, n, o);
    fclose(i); fclose(o); return 0;
}

int main(int argc, char **argv) {
    if (argc != 5) { fprintf(stderr, "usage: %s <data dir> <patch set> <old TouchUI.pak | -> <work dir>\n", argv[0]); return 2; }
    char p[2048], q[2048];
    snprintf(p, sizeof p, "mkdir -p '%s/romfs/Data' '%s/files' && rm -f '%s/romfs/Data/'* '%s/files/'*", argv[4], argv[4], argv[4], argv[4]); if (system(p)) return 2;
    for (int k = 0; k < 2; k++) { const char *n = k ? "Engine.pak" : "Game.pak";
        snprintf(p, sizeof p, "%s/%s", argv[1], n); snprintf(q, sizeof q, "%s/romfs/Data/%s", argv[4], n); if (symlink(p, q)) { perror(q); return 2; } }
    if (strcmp(argv[3], "-")) { snprintf(q, sizeof q, "%s/romfs/Data/TouchUI.pak", argv[4]); if (copy(argv[3], q)) { perror(argv[3]); return 2; } }
    snprintf(q, sizeof q, "%s/files/touchui-patch.bin", argv[4]); if (copy(argv[2], q)) { perror(argv[2]); return 2; }
    char romfs[1200], files[1200]; snprintf(romfs, sizeof romfs, "%s/romfs", argv[4]); snprintf(files, sizeof files, "%s/files", argv[4]);
    const int r1 = dos2_touchui_patch(romfs, files);
    const int r2 = dos2_touchui_patch(romfs, files);
    printf("first run %d, second run %d\n", r1, r2);
    return r1 || r2;
}
