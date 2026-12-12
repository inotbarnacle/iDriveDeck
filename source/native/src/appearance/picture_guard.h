/* picture_guard.h: the car picture's probation (owner 2026-11-30: "do everything to prevent" a picture that
 * stops iDrive at every start). Kept free of QNX calls so the same code is tested on the PC
 * (tests/test_picture_guard.c).
 *
 * After mtools-picture-qnx writes a new picture it leaves a probation file. MTools counts every iDrive start
 * (mtools-picture-qnx --started, from its first tick) and every start that keeps running for a minute
 * (--healthy). Starts that never reach that minute pile up; after GUARD_FAILED_STARTS of them in a row, the
 * next start puts the factory picture back by itself. After GUARD_HEALTHY_STARTS healthy starts the picture
 * has proven itself and the probation file goes. Restore (by hand or automatic) also ends it.
 *
 * Limit: this only works if iDrive gets as far as loading MTools at each start. */
#ifndef MTOOLS_PICTURE_GUARD_H
#define MTOOLS_PICTURE_GUARD_H

#include <stdio.h>

enum { GUARD_FAILED_STARTS = 3, GUARD_HEALTHY_STARTS = 3, GUARD_HEALTHY_MS = 60000 };

#ifndef PICTURE_GUARD_CONSTANTS_ONLY   /* the plugin needs only GUARD_HEALTHY_MS */

typedef struct {
    int pending;   /* starts since the last healthy one, this one included */
    int healthy;   /* starts that kept running for GUARD_HEALTHY_MS */
} guard_state;

/* 1 if the probation file exists. A file that cannot be read back counts as a fresh probation. */
static int guard_read(const char* path, guard_state* s) {
    FILE* f = fopen(path, "r");
    s->pending = s->healthy = 0;
    if (!f) return 0;
    if (fscanf(f, "pending=%d healthy=%d", &s->pending, &s->healthy) != 2 || s->pending < 0 || s->healthy < 0 ||
        s->pending > 1000 || s->healthy > 1000)
        s->pending = s->healthy = 0;
    fclose(f);
    return 1;
}

/* Written to a temporary file and renamed over the old one, so a power cut leaves the old or the new count. */
static int guard_write(const char* path, const guard_state* s) {
    char tmp[512];
    FILE* f;
    snprintf(tmp, sizeof tmp, "%s.new", path);
    f = fopen(tmp, "w");
    if (!f) return -1;
    fprintf(f, "pending=%d healthy=%d\n", s->pending, s->healthy);
    if (fflush(f) != 0) { fclose(f); remove(tmp); return -1; }
    if (fclose(f) != 0 || rename(tmp, path) != 0) { remove(tmp); return -1; }
    return 0;
}

/* iDrive started. 1: the last GUARD_FAILED_STARTS starts all stopped within the minute, so the factory
 * picture must go back now. 0: counted. */
static int guard_on_start(guard_state* s) {
    if (s->pending >= GUARD_FAILED_STARTS) return 1;
    ++s->pending;
    return 0;
}

/* This start has kept running for GUARD_HEALTHY_MS. 1: the picture has proven itself, end the probation. */
static int guard_on_healthy(guard_state* s) {
    s->pending = 0;
    ++s->healthy;
    return s->healthy >= GUARD_HEALTHY_STARTS;
}

#endif /* PICTURE_GUARD_CONSTANTS_ONLY */
#endif
