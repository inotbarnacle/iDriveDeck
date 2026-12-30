#ifndef WARM_FRAME_H
#define WARM_FRAME_H

#include <stdint.h>

enum { WARM_PORT=42862, WARM_STALE_MS=4500 };
enum { WARM_OIL, WARM_COOLANT, WARM_TRANS, WARM_COUNT };

struct warm_frame {
    uint64_t sample[WARM_COUNT]; /* when the reading was requested; 0: unavailable */
    double celsius[WARM_COUNT];
};

/* sample[WARM_TRANS] on a car without a gearbox computer (egs_state.h). It is no valid time, so a screen that does
 * not know it shows the reading as unavailable. */
#define WARM_NOT_FITTED (~(uint64_t)0)

#endif
