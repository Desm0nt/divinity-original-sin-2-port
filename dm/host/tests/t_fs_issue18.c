// [DOS2] issue #18 unit test: exercises the real hle_fs.c + android compat clonefile.c on Linux.
// Covers:
//   (1) rm_tree with readdir() returning d_type == DT_UNKNOWN on nested directories + symlinks;
//   (2) rm_tree preserving the real inner errno (EACCES) instead of masking it with ENOTEMPTY (39);
//   (3) clonefile + mount_ex on a read-only imported save/ (0555 dir, 0444 file) -> writable save.work + Commit;
//   (4) mount_ex clearing a read-only leftover save.work (0555/0000 dirs);
//   (5) mount_ex moving an undeletable save.work aside to save.work.stuck so saves stay writable;
//   (6) mount_ex falling back to read-only + front_save_failed(real_errno) when both remove and rename fail;
//   (7) stray regular file at save.work unlinked cleanly at mount.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

// Minimal Apple/Android shims so hle_fs.c compiles cleanly on desktop Linux (WSL) with real clonefile.c.
#ifndef CLOCK_UPTIME_RAW
#define CLOCK_UPTIME_RAW CLOCK_MONOTONIC
#endif
static inline uint64_t clock_gettime_nsec_np(clockid_t c) {
    struct timespec ts; if (clock_gettime(c, &ts)) return 0;
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
static size_t dm_strlcpy(char *dst, const char *src, size_t n) {
    size_t l = strlen(src);
    if (n) { size_t k = l < n - 1 ? l : n - 1; memcpy(dst, src, k); dst[k] = 0; }
    return l;
}
#define strlcpy dm_strlcpy
int clonefile(const char *src, const char *dst, int flags);
int dm_rename_swap(const char *from, const char *to);
int dm_fs_no_exchange(void);
#ifndef RENAME_SWAP
#define RENAME_SWAP (1u << 1)
#endif
static inline int renamex_np(const char *from, const char *to, unsigned flags) {
    if (flags & RENAME_SWAP) return dm_rename_swap(from, to);
    return rename(from, to);
}

// Intercept readdir() (to simulate DT_UNKNOWN) and unlink() (to simulate EACCES on a stuck file).
static int g_force_dt_unknown = 0;
static int g_fail_unlink_eacces = 0;
static struct dirent *fake_readdir(DIR *d) {
    struct dirent *e = readdir(d);
    if (e && g_force_dt_unknown) e->d_type = DT_UNKNOWN;
    return e;
}
static int fake_unlink(const char *p) {
    if (g_fail_unlink_eacces) { errno = EACCES; return -1; }
    return unlink(p);
}
#define readdir fake_readdir
#define unlink fake_unlink
#define DM_GAME_DOOM 1
#define DM_GAME_DOS2 1
#include "../hle_fs.c"
#undef readdir
#undef unlink

struct dm_flags g_flag;
uint64_t g_t0_ns;
uint64_t now_ns(void) { return 0; }
void dm_prof_add(int id, uint64_t ns, uint64_t b) { (void)id; (void)ns; (void)b; }
void dm_guest_write_prepare(void *a, size_t n) { (void)a; (void)n; }
void dm_dos2_touchui_open(const char *path, int fd) { (void)path; (void)fd; }
void dm_dos2_touchui_read(int64_t off, size_t n) { (void)off; (void)n; }
void dm_dos2_heat_open(const char *path, const char *host, int fd, int writing) { (void)path; (void)host; (void)fd; (void)writing; }
void dm_dos2_heat_read(int fd, int64_t off, size_t n) { (void)fd; (void)off; (void)n; }
uint8_t g_dm_dos2_touchui_fd[4096];
uint8_t g_dm_dos2_heat_fd[4096];

extern int g_nfail, g_lasterr;

static int checks, fails;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("  FAIL "); } else printf("  OK   "); printf(__VA_ARGS__); printf("\n"); } while (0)

static void put(const char *p, const char *s) {
    FILE *f = fopen(p, "w");
    if (!f) { perror(p); exit(2); }
    fputs(s, f);
    fclose(f);
}
static int same(const char *p, const char *s) {
    char b[128] = {0};
    FILE *f = fopen(p, "r"); if (!f) return 0;
    size_t k = fread(b, 1, sizeof b - 1, f); fclose(f);
    return k == strlen(s) && !memcmp(b, s, k);
}
static Result write_save(const char *path, const char *s) {
    uint64_t h; Result r = h_fs_OpenFile(&h, path, MODE_WRITE); if (r) return r;
    h_fs_SetFileSize(h, (int64_t)strlen(s));
    r = h_fs_WriteFile(h, 0, s, strlen(s), NULL); h_fs_CloseFile(h); return r;
}
static int read_fs(const char *path, char *out, size_t n) {
    uint64_t h; size_t got = 0; if (h_fs_OpenFile(&h, path, MODE_READ)) return 0;
    Result r = h_fs_ReadFile(&got, h, 0, out, n - 1); h_fs_CloseFile(h); out[got] = 0; return !r;
}

int main(void) {
    char root[512]; snprintf(root, sizeof root, "/tmp/t_fs_i18.XXXXXX");
    if (!mkdtemp(root)) { perror("mkdtemp"); return 2; }
    char p[1024], p2[1200], save[768], work[800], stuck[820];

    printf("1. rm_tree with DT_UNKNOWN\n");
    snprintf(p, sizeof p, "%s/dtu", root); mkdir(p, 0755);
    snprintf(p2, sizeof p2, "%s/Save0006", p); mkdir(p2, 0755);
    snprintf(p2, sizeof p2, "%s/Save0006/Save0006.lsv", p); put(p2, "lsv");
    snprintf(p2, sizeof p2, "%s/Profile", p); mkdir(p2, 0755);
    snprintf(p2, sizeof p2, "%s/Profile/sub", p); mkdir(p2, 0755);
    snprintf(p2, sizeof p2, "%s/Profile/sub/x", p); put(p2, "x");
    snprintf(p2, sizeof p2, "%s/link", p); if (symlink("/nonexistent", p2)) { perror("symlink"); return 2; }
    g_force_dt_unknown = 1;
    int rc = rm_tree(p);
    g_force_dt_unknown = 0;
    CHECK(rc == 0 && access(p, F_OK) != 0, "rm_tree removes nested dirs + symlink when d_type == DT_UNKNOWN");

    printf("2. rm_tree preserves inner EACCES instead of ENOTEMPTY (39)\n");
    snprintf(p, sizeof p, "%s/eacc", root); mkdir(p, 0755);
    snprintf(p2, sizeof p2, "%s/Sub", p); mkdir(p2, 0755);
    snprintf(p2, sizeof p2, "%s/Sub/file", p); put(p2, "hi");
    g_fail_unlink_eacces = 1; errno = 0;
    rc = rm_tree(p);
    int saved_err = errno;
    g_fail_unlink_eacces = 0;
    CHECK(rc != 0 && saved_err == EACCES, "rm_tree returns EACCES (%d), not ENOTEMPTY (39) (got %d)", EACCES, saved_err);
    CHECK(rm_tree(p) == 0, "cleanup after EACCES test");

    printf("3. clonefile + mount_ex on read-only imported save/ (0555 dir, 0444 file)\n");
    snprintf(save, sizeof save, "%s/save", root); snprintf(work, sizeof work, "%s.work", save);
    mkdir(save, 0755);
    snprintf(p, sizeof p, "%s/Save0006", save); mkdir(p, 0755);
    snprintf(p2, sizeof p2, "%s/Save0006/Save0006.lsv", save); put(p2, "imported");
    chmod(p2, 0444);
    chmod(p, 0555);
    setenv("DM_SAVE", save, 1);
    setenv("DM_FS_NO_EXCHANGE", "1", 1);   // also exercises the Android 3-rename swap
    g_nmnt = 0; g_nfail = 0; g_lasterr = 0;
    CHECK(h_fs_MountSave("save", NULL) == RES_OK && g_nfail == 0, "MountSave succeeds on read-only imported save/");
    struct stat st;
    snprintf(p, sizeof p, "%s/Save0006", work);
    CHECK(!stat(p, &st) && (st.st_mode & 0700) == 0700, "cloned save.work/Save0006 has owner rwx (%#o)", st.st_mode & 0777);
    snprintf(p, sizeof p, "%s/Save0006/Save0006.lsv", work);
    CHECK(!stat(p, &st) && (st.st_mode & 0600) == 0600, "cloned save.work/Save0006/Save0006.lsv has owner rw (%#o)", st.st_mode & 0777);
    CHECK(write_save("save:/Save0006/Save0006.lsv", "updated") == RES_OK, "write to cloned file succeeds");
    CHECK(h_fs_Commit("save") == RES_OK, "Commit succeeds");
    snprintf(p, sizeof p, "%s/Save0006/Save0006.lsv", save);
    CHECK(same(p, "updated"), "committed Save0006.lsv == updated");
    // restore write bit on save/Save0006 if needed (already replaced by Commit from writable work)

    printf("4. mount_ex clears read-only leftover save.work (0555/0000)\n");
    snprintf(p, sizeof p, "%s/RoSub", work); mkdir(p, 0755);
    snprintf(p2, sizeof p2, "%s/RoSub/f", work); put(p2, "ro"); chmod(p2, 0444);
    chmod(p, 0555);
    snprintf(p, sizeof p, "%s/NoRead", work); mkdir(p, 0755);
    snprintf(p2, sizeof p2, "%s/NoRead/f", work); put(p2, "nr");
    chmod(p, 0000);
    chmod(work, 0555);
    g_nmnt = 0; g_nfail = 0;
    CHECK(h_fs_MountSave("save", NULL) == RES_OK && g_nfail == 0, "MountSave clears read-only/0000 save.work cleanly");
    CHECK(write_save("save:/Save0006/Save0006.lsv", "v2") == RES_OK && h_fs_Commit("save") == RES_OK, "write + Commit works after clearing RO save.work");

    printf("5. mount_ex moves undeletable save.work aside to save.work.stuck\n");
    setenv("DM_TEST_FS_FAILAT", "mountrm:1", 1);
    g_nmnt = 0; g_nfail = 0;
    CHECK(h_fs_MountSave("save", NULL) == RES_OK && g_nfail == 0, "MountSave stays writable when rm_tree fails by moving save.work aside");
    snprintf(stuck, sizeof stuck, "%s.stuck", work);
    CHECK(access(stuck, F_OK) == 0, "save.work.stuck exists");
    CHECK(write_save("save:/Save0006/Save0006.lsv", "v3") == RES_OK && h_fs_Commit("save") == RES_OK, "write + Commit works after moving stuck dir aside");
    unsetenv("DM_TEST_FS_FAILAT");

    printf("6. both remove and rename fail -> read-only fallback with preserved errno + front_save_failed\n");
    setenv("DM_TEST_FS_FAILAT", "mountrm:1,mountmv:16", 1);
    g_nmnt = 0; g_nfail = 0; g_lasterr = 0;
    CHECK(h_fs_MountSave("save", NULL) == RES_OK, "MountSave still returns OK (read-only fallback)");
    CHECK(g_nfail == 1 && g_lasterr == ENOSPC, "front_save_failed called once with real errno=%d (got n=%d err=%d)", ENOSPC, g_nfail, g_lasterr);
    char got[64] = "";
    CHECK(read_fs("save:/Save0006/Save0006.lsv", got, sizeof got) && !strcmp(got, "v3"), "read under read-only fallback returns v3 (got %s)", got);
    CHECK(write_save("save:/Save0006/Save0006.lsv", "nope") == RES_FAIL, "write under read-only fallback fails");
    unsetenv("DM_TEST_FS_FAILAT");

    printf("7. stray regular file at save.work unlinked cleanly\n");
    rm_tree(work);
    put(work, "not-a-dir");
    g_nmnt = 0; g_nfail = 0;
    CHECK(h_fs_MountSave("save", NULL) == RES_OK && g_nfail == 0, "MountSave removes stray regular file at save.work");
    CHECK(write_save("save:/Save0006/Save0006.lsv", "v4") == RES_OK && h_fs_Commit("save") == RES_OK, "write + Commit works after stray file");

    rm_tree(root);
    printf("== issue18 %d checks, %d failed ==\n", checks, fails);
    return fails != 0;
}
