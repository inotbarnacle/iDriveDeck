#include "sport_frame.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

int main(void) {
    /* Power calculation: HP = Nm * RPM / 7127 */
    assert(sport_compute_hp(0.0, 5000u) == 0.0);
    assert(sport_compute_hp(-20.0, 5000u) == 0.0);
    assert(sport_compute_hp(400.0, 0u) == 0.0);
    assert(fabs(sport_compute_hp(400.0, 5252u) - (400.0 * 5252.0 / 7127.0)) < 0.01);

    /* Bracket / Bar step clamping */
    assert(sport_step(-5.0, 0.0, 360.0, 32u) == 0u);
    assert(sport_step(0.0, 0.0, 360.0, 32u) == 0u);
    assert(sport_step(180.0, 0.0, 360.0, 32u) == 16u);
    assert(sport_step(360.0, 0.0, 360.0, 32u) == 32u);
    assert(sport_step(999.0, 0.0, 360.0, 32u) == 32u);
    assert(sport_step(NAN, 0.0, 360.0, 32u) == 0u);

    /* 2D G-Force 9x9 grid mapping */
    assert(sport_gforce_index(0.0, 0.0) == 40u);         /* exact center (4,4) */
    assert(sport_gforce_index(-1.2, -1.2) == 0u);        /* top-left (0,0) */
    assert(sport_gforce_index(1.2, 1.2) == 80u);         /* bottom-right (8,8) */
    assert(sport_gforce_index(5.0, -5.0) == 8u);         /* clamped top-right (8,0) */
    assert(sport_gforce_index(NAN, 0.5) == 40u);         /* NaN falls back to center */

    puts("SportDeck: HP math, bracket scaling, and 2D G-Force grid tests passed.");
    return 0;
}
