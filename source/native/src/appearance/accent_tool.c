/* deck-accent-qnx: the iDrive accent colour (design MTOOLS_ACCENT_COLOUR_DESIGN_2026-12-07.md 0.10-0.12, owner
 * approved 2026-12-07). Recolours BMW's own 14 accent files (src/accent_core.h) or puts the factory ones back.
 *
 *   deck-accent-qnx --apply RRGGBB   the whole accent in that colour (test G's rule)
 *   deck-accent-qnx --restore        factory orange
 *   deck-accent-qnx --app RRGGBB      save the independent iDriveDeck accent
 *   deck-accent-qnx --app-default     restore the default iDriveDeck accent
 *   deck-accent-qnx --restart     flush storage and restart the head unit
 *   deck-accent-qnx --check          are all 14 files ones we know? changes nothing
 *   deck-accent-qnx --started        iDrive started: probation count (src/picture_guard.h), automatic restore
 *                                      after 3 starts in a row that never ran for a minute
 *   deck-accent-qnx --healthy        this start has run for a minute
 *   options: --brand <HMI_BRAND>       only 00 (BMW theme, ro/bmw) is supported
 *
 * Safety (as the car picture tool, src/picture_tool.c):
 *   - only files whose sha256 is BMW's factory file (or our saved factory copy of it) are ever used as the source;
 *     a car with different files is refused before anything is written (code 30);
 *   - every new file is made in memory and checked (only colour bytes / the 6 outline instructions changed; arrows
 *     decode to the expected pixels with alpha untouched) before the first write;
 *   - the factory files are saved to /var/opt/hmi/data/ID5/DeckAppearance-accent/factory/ first;
 *   - the probation file is written before the first system file;
 *   - each write: temp file, fsync, rename, read back, compare; /fs/sda0 writable only for the writes;
 *   - any write that fails or does not read back puts every file this run changed back to factory.
 * The iDrive reads these files at startup. Apply and restore take effect after a restart.
 *
 * Exit codes:
 *   0 done (or nothing to change)        2 bad arguments
 *   12 unsupported brand / a file is missing
 *   30 the files on this iDrive are not ones MTools knows, nothing changed
 *   31 a recoloured file failed its own check, nothing changed
 *   13 saving the factory files failed, nothing changed
 *   22 the probation could not be written, nothing changed
 *   14 could not make the system partition writable, nothing changed
 *   15 a write failed; every file is factory again        16 a file did not read back; every file is factory again
 *   19 a write failed AND putting the factory files back failed (choose Factory orange)
 *   17 done, but the partition stayed writable (the restart fixes it)
 *   18 restore: no factory copy for some files (those were left as they are)
 *   32 saving the selected color failed
 *   20 --started: put back to factory automatically       21 as 20, partition stayed writable */
#define _QNX_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifndef ACCENT_HOST_TEST
#include <sys/statvfs.h>
#include <sys/sysmgr.h>
#include <sys/wait.h>
#include "mtools_spawn.h"
#endif
#if defined(ACCENT_HOST_TEST) && defined(_WIN32)
/* PC test on Windows: rename() does not replace an existing file there (POSIX and QNX do). */
static int acc_test_rename(const char* from, const char* to) { remove(to); return rename(from, to); }
#define rename acc_test_rename
#define mkdir(p, m) mkdir(p)
#include <io.h>
#define fsync(fd) _commit(fd)
#define ACC_O_BINARY O_BINARY
#else
#define ACC_O_BINARY 0
#endif
#include "accent_core.h"
#include "../common/deck_accent.h"
#include "picture_guard.h"

static char kRoot[300] = "/fs/sda0/opt/hmi/ID5/data/ro/bmw/id6l/widgetasset";
static char kRepo[300] = "/fs/sda0/repository/istep/opt/hmi/ID5/data/ro/bmw/id6l/widgetasset";
static char kDir[300] = ID6_ACCENT_DIR;
static char kFactoryDir[360], kProbation[360], kAutoRestored[360], kColour[360], kAppColour[360];

#ifdef ACCENT_HOST_TEST
/* PC test (tests/test_accent_tool.sh): paths under $ACCENT_TEST_ROOT, no mount, and ACCENT_TEST_FAIL_WRITE=N makes
 * the Nth system-file write fail, ACCENT_TEST_BAD_READBACK=N makes the Nth one read back wrong. */
static int g_write_no = 0;
static int run_mount(const char* option) { (void)option; return getenv("ACCENT_TEST_FAIL_MOUNT") ? -1 : 0; }
static int partition_read_only(void) { return 1; }
#else
static int run_mount(const char* option) {
    const char* argv[] = {"/bin/mount", option, "/fs/sda0", 0};
    int status = 0;
    pid_t pid = mtools_spawn(argv, 0);
    if (pid <= 0) return -1;
    while (waitpid(pid, &status, 0) < 0) if (errno != EINTR) return -1;
    return WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : -1;
}
static int partition_read_only(void) {
    struct statvfs s;
    return statvfs("/fs/sda0", &s) == 0 && (s.f_flag & ST_RDONLY) != 0;
}
#endif

static long read_file(const char* path, unsigned char* buf, long cap) {
    int fd = open(path, O_RDONLY | ACC_O_BINARY);
    long total = 0;
    if (fd < 0) return -1;
    for (;;) {
        ssize_t n = read(fd, buf + total, (size_t)(cap + 1 - total));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        total += n;
        if (total > cap) { close(fd); return -1; }
    }
    close(fd);
    return total;
}

/* Temp file next to path, fsync, rename over path. */
static int replace_file(const char* path, const unsigned char* data, long n, int system_file) {
    char tmp[600];
    long done = 0;
    int fd;
#ifdef ACCENT_HOST_TEST
    if (system_file) {
        const char* f = getenv("ACCENT_TEST_FAIL_WRITE");
        ++g_write_no;
        if (f && atoi(f) == g_write_no) return -1;
    }
#else
    (void)system_file;
#endif
    snprintf(tmp, sizeof tmp, "%s.mtools-new", path);
    fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | ACC_O_BINARY, 0644);
    if (fd < 0) return -1;
    while (done < n) {
        ssize_t w = write(fd, data + done, (size_t)(n - done));
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) { close(fd); unlink(tmp); return -1; }
        done += w;
    }
    const int sync_failed = fsync(fd) != 0;
    if (close(fd) != 0 || sync_failed) { unlink(tmp); return -1; }
    if (rename(tmp, path) != 0) { unlink(tmp); return -1; }
#ifdef ACCENT_HOST_TEST
    if (system_file) {
        const char* f = getenv("ACCENT_TEST_BAD_READBACK");
        if (f && atoi(f) == g_write_no) {   /* damage the written file */
            FILE* h = fopen(path, "r+b");
            if (h) { fputc(0x5a, h); fclose(h); }
        }
    }
#endif
    return 0;
}

static unsigned char g_factory[ACC_NFILES][ACC_MAX_FILE + 1];
static long g_factory_n[ACC_NFILES];
static unsigned char g_new[ACC_NFILES][ACC_MAX_FILE * 2];
static long g_new_n[ACC_NFILES];
static unsigned char g_scratch[ACC_MAX_FILE * 2 + 1];

static int same_contents(const char* path, const unsigned char* data, long n) {
    long m = read_file(path, g_scratch, (long)sizeof g_scratch - 1);
    return m == n && memcmp(g_scratch, data, (size_t)n) == 0;
}

static void path_of(char* out, size_t cap, const char* base, const char* rel) { snprintf(out, cap, "%s/%s", base, rel); }

/* BMW's factory bytes for file i: our saved copy, else the update repository's copy, else the live file. Each only
 * if its sha256 is BMW's. *from_live = 1 when it came from the live file (it still needs saving). 1 if found. */
static int load_factory(int i, int* from_live) {
    const char* sources[3];
    int s;
    char a[480], b[480], c[480];
    path_of(a, sizeof a, kFactoryDir, kAccFiles[i].flat);
    path_of(b, sizeof b, kRepo, kAccFiles[i].rel);
    path_of(c, sizeof c, kRoot, kAccFiles[i].rel);
    sources[0] = a; sources[1] = b; sources[2] = c;
    for (s = 0; s < 3; ++s) {
        long n = read_file(sources[s], g_factory[i], ACC_MAX_FILE);
        if (n > 0 && acc_is_factory(i, g_factory[i], n)) {
            g_factory_n[i] = n;
            *from_live = s == 2;
            return 1;
        }
    }
    g_factory_n[i] = -1;
    return 0;
}

static void end_probation(int automatic) {
    remove(kProbation);
    if (automatic) {
        FILE* f = fopen(kAutoRestored, "w");
        if (f) { fputs("1\n", f); fclose(f); }
    } else {
        remove(kAutoRestored);
    }
}

static int write_colour(const char* path, const char* text) {
    char tmp[600];
    FILE* f;
    snprintf(tmp, sizeof tmp, "%s.new", path);
    f = fopen(tmp, "w");
    if (!f) return -1;
    const int wrote = fprintf(f, "%s\n", text);
    if (fclose(f) == 0 && wrote >= 0 && rename(tmp, path) == 0) return 0;
    remove(tmp);
    return -1;
}

/* Write want[i] (wn[i] bytes) over every live file that differs. On any failure, every file goes back to factory. Returns 0, 15, 16, 19 (14 if the partition could not be made writable; 17 if it stayed
 * writable after an otherwise good run). */
static int write_all(unsigned char want[][ACC_MAX_FILE * 2], const long* wn, int to_factory) {
    char p[480];
    int i, result = 0;
    const int was_ro = partition_read_only();
    if (was_ro && run_mount("-uw") != 0) return 14;
    for (i = 0; i < ACC_NFILES && result == 0; ++i) {
        const unsigned char* data = to_factory ? g_factory[i] : want[i];
        const long n = to_factory ? g_factory_n[i] : wn[i];
        if (n <= 0) continue;   /* restore without a factory copy: left as it is */
        path_of(p, sizeof p, kRoot, kAccFiles[i].rel);
        if (same_contents(p, data, n)) continue;
        if (replace_file(p, data, n, 1) != 0) result = 15;
        else if (!same_contents(p, data, n)) result = 16;
        if (result) fprintf(stderr, "%s: %s\n", kAccFiles[i].rel, result == 15 ? "write failed" : "did not read back");
    }
    if (result) {   /* put EVERY file back to factory (never a mix of two colours) */
        for (i = 0; i < ACC_NFILES; ++i) {
            path_of(p, sizeof p, kRoot, kAccFiles[i].rel);
            if (g_factory_n[i] > 0 && same_contents(p, g_factory[i], g_factory_n[i])) continue;
            if (g_factory_n[i] <= 0 || replace_file(p, g_factory[i], g_factory_n[i], 1) != 0 ||
                !same_contents(p, g_factory[i], g_factory_n[i])) {
                fprintf(stderr, "%s: putting the factory file back failed\n", kAccFiles[i].rel);
                result = 19;
            }
        }
    }
    if (was_ro && run_mount("-ur") != 0 && result == 0) result = 17;
    return result;
}

int main(int argc, char** argv) {
    const char* mode = 0;
    const char* hex = 0;
    const char* brand = "00";
    int i, automatic = 0, missing = 0, from_live[ACC_NFILES], result;
    guard_state guard;
    acc_target t;

#ifndef ACCENT_HOST_TEST
    if (argc == 2 && !strcmp(argv[1], "--restart")) {
        sync();
        if (sysmgr_reboot() < 0) perror("iDrive restart");
        else sleep(10);
        return 1;
    }
#endif

#ifdef ACCENT_HOST_TEST
    {
        const char* r = getenv("ACCENT_TEST_ROOT");
        if (!r) return 2;
        snprintf(kRoot, sizeof kRoot, "%s/live", r);
        snprintf(kRepo, sizeof kRepo, "%s/repo", r);
        snprintf(kDir, sizeof kDir, "%s/var", r);
    }
#endif
    snprintf(kFactoryDir, sizeof kFactoryDir, "%s/factory", kDir);
    snprintf(kProbation, sizeof kProbation, "%s/probation", kDir);
    snprintf(kAutoRestored, sizeof kAutoRestored, "%s/auto-restored", kDir);
    snprintf(kColour, sizeof kColour, "%s/colour", kDir);
    snprintf(kAppColour, sizeof kAppColour, "%s/app-colour", kDir);

    for (i = 1; i < argc; ++i) {
        if ((!strcmp(argv[i], "--apply") || !strcmp(argv[i], "--app")) && i + 1 < argc) { mode = argv[i]; hex = argv[++i]; }
        else if (!strcmp(argv[i], "--restore") || !strcmp(argv[i], "--check") || !strcmp(argv[i], "--started") ||
                 !strcmp(argv[i], "--healthy") || !strcmp(argv[i], "--app-default")) mode = argv[i];
        else if (!strcmp(argv[i], "--brand") && i + 1 < argc) brand = argv[++i];
        else return 2;
    }
    if (!mode) return 2;
    if (hex && !acc_parse_target(hex, &t)) return 2;

    if (!strcmp(mode, "--app") || !strcmp(mode, "--app-default")) {
        if (mkdir(kDir, 0755) != 0 && errno != EEXIST) return 32;
        return write_colour(kAppColour, hex ? hex : "default") == 0 ? 0 : 32;
    }

    if (!strcmp(mode, "--healthy")) {
        if (!guard_read(kProbation, &guard)) return 0;
        if (guard_on_healthy(&guard)) remove(kProbation);
        else guard_write(kProbation, &guard);
        return 0;
    }
    if (!strcmp(mode, "--started")) {
        if (!guard_read(kProbation, &guard)) return 0;
        if (!guard_on_start(&guard)) { guard_write(kProbation, &guard); return 0; }
        fprintf(stderr, "%d iDrive starts in a row stopped within a minute of an accent colour change: restoring\n",
                guard.pending);
        automatic = 1;
        mode = "--restore";
    }
    if (strcmp(brand, "00") != 0) { fprintf(stderr, "unsupported HMI_BRAND %s\n", brand); return 12; }

    for (i = 0; i < ACC_NFILES; ++i) {
        char p[480];
        path_of(p, sizeof p, kRoot, kAccFiles[i].rel);
        if (access(p, F_OK) != 0) { fprintf(stderr, "missing %s\n", p); return 12; }
        if (!load_factory(i, &from_live[i])) { fprintf(stderr, "not a known factory file: %s\n", kAccFiles[i].rel); ++missing; }
    }

    if (!strcmp(mode, "--restore")) {
        result = write_all(g_new, g_new_n, 1);
        if (result == 0 || result == 17) {
            end_probation(automatic);
            if (write_colour(kColour, "factory") != 0) return 32;
            if (missing && result == 0) result = 18;
        }
        if (automatic && result == 0) return 20;
        if (automatic && result == 17) return 21;
        return result;
    }

    if (missing) return 30;
    for (i = 0; i < ACC_NFILES; ++i) {
        g_new_n[i] = hex ? acc_make(i, g_factory[i], g_factory_n[i], &t, g_new[i], (long)sizeof g_new[i]) : 1;
        if (g_new_n[i] <= 0) { fprintf(stderr, "%s: recolour check failed (%ld)\n", kAccFiles[i].rel, g_new_n[i]); return 31; }
    }
    if (hex) fprintf(stderr, "#%s: outline (%.3f, %.3f, %.3f) %s\n", hex, t.out_r, t.out_g, t.out_b,
                     acc_outline_exact(&t) ? "exact" : "close match");
    if (!strcmp(mode, "--check")) return 0;

    /* save the factory files (once) */
    mkdir(kDir, 0755);
    mkdir(kFactoryDir, 0755);
    for (i = 0; i < ACC_NFILES; ++i) {
        char p[480];
        path_of(p, sizeof p, kFactoryDir, kAccFiles[i].flat);
        if (same_contents(p, g_factory[i], g_factory_n[i])) continue;
        if (replace_file(p, g_factory[i], g_factory_n[i], 0) != 0 || !same_contents(p, g_factory[i], g_factory_n[i])) return 13;
    }
    (void)from_live;

    /* nothing to change? */
    for (i = 0; i < ACC_NFILES; ++i) {
        char p[480];
        path_of(p, sizeof p, kRoot, kAccFiles[i].rel);
        if (!same_contents(p, g_new[i], g_new_n[i])) break;
    }
    if (i == ACC_NFILES) return write_colour(kColour, hex) == 0 ? 0 : 32;

    /* the probation goes first: the new files are never on the car without the automatic restore behind them */
    guard.pending = guard.healthy = 0;
    if (guard_write(kProbation, &guard) != 0) return 22;
    remove(kAutoRestored);
    result = write_all(g_new, g_new_n, 0);
    if (result == 0 || result == 17) {
        if (write_colour(kColour, hex) != 0) return 32;
    } else if (result == 15 || result == 16) {
        remove(kProbation);
        if (write_colour(kColour, "factory") != 0) return 32;
    }   /* all factory again */
    /* 14: nothing was written, the earlier colour (and its probation, if any) stays */
    return result;
}
