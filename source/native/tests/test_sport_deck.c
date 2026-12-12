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

    /* Bar step clamping */
    assert(sport_step(-5.0, 0.0, 360.0, 32u) == 0u);
    assert(sport_step(0.0, 0.0, 360.0, 32u) == 0u);
    assert(sport_step(180.0, 0.0, 360.0, 32u) == 16u);
    assert(sport_step(360.0, 0.0, 360.0, 32u) == 32u);
    assert(sport_step(999.0, 0.0, 360.0, 32u) == 32u);
    assert(sport_step(NAN, 0.0, 360.0, 32u) == 0u);

    /* 2D G-Force 9x9 grid mapping */
    assert(sport_gforce_index(0.0, 0.0) == 40u);         /* exact center (4,4) */
    assert(sport_gforce_index(-1.2, -1.2) == 0u);        /* braking and left */
    assert(sport_gforce_index(1.2, 1.2) == 80u);         /* acceleration and right */
    assert(sport_gforce_index(5.0, -5.0) == 8u);         /* clamped braking and right */
    assert(sport_gforce_index(NAN, 0.5) == 40u);         /* NaN falls back to center */

    double lat = 0, lon = 0;
    const unsigned char motion[] = {0x61, 0x04, 0, 0, 0x09, 0x94, 0xf6, 0x6c, 0, 0};
    const unsigned char at_rest[] = {0x61, 0x04, 0, 0, 0, 0, 0, 0, 0, 0};
    assert(sport_decode_motion(motion, sizeof motion, &lat, &lon));
    assert(fabs(lon - 1.0) < 0.001 && fabs(lat + 1.0) < 0.001);
    assert(!sport_decode_motion(motion, 7, &lat, &lon));
    assert(sport_decode_motion(at_rest, sizeof at_rest, &lat, &lon) && lat == 0.0 && lon == 0.0);

    const unsigned char along[] = {0xfb}, across[] = {0x18, 0x84};
    assert(sport_decode_dme_motion(along, sizeof along, across, sizeof across, &lat, &lon));
    assert(fabs(lon - (-5 * .217 / 9.80665)) < 0.00001);
    assert(fabs(lat - 1.0) < 0.001);
    assert(!sport_decode_dme_motion(along, 0, across, sizeof across, &lat, &lon));
    puts("SportDeck: motion decoders, power, bar scaling and radar grid passed.");
    return 0;
}
