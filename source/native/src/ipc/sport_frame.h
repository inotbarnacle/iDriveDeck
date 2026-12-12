#ifndef ID6_SPORT_FRAME_H
#define ID6_SPORT_FRAME_H

#include <math.h>
#include <stdint.h>

enum {
    SPORT_PORT = 42868,
    SPORT_STALE_MS = 2500,
    SPORT_TEMP_STALE_MS = 3500,
    SPORT_BAR_STEPS = 32,
    SPORT_POWER_BAR_STEPS = 32,
    SPORT_G_GRID = 9
};

enum {
    SPORT_SIG_RPM = 0,
    SPORT_SIG_BOOST = 1,
    SPORT_SIG_TORQUE = 2,
    SPORT_SIG_OIL_TEMP = 3,
    SPORT_SIG_OIL_PRESS = 4,
    SPORT_SIG_COOLANT = 5,
    SPORT_SIG_GFORCE = 6,
    SPORT_SIG_COUNT = 7
};

struct sport_frame {
    uint64_t sampled_ms;
    unsigned valid;
    unsigned rpm;
    double boost_bar;
    double torque_nm;
    double power_hp;
    double oil_temp_c;
    double oil_press_bar;
    double coolant_c;
    double lat_g;
    double lon_g;
    uint64_t sample_ms[SPORT_SIG_COUNT];
};

/* DSC local identifier 04: steering, longitudinal and lateral acceleration, yaw.
 * Each signed acceleration word represents 0.004 m/s². */
static inline int sport_decode_motion(const unsigned char *reply, unsigned size, double *lat, double *lon) {
    if (size < 10 || reply[0] != 0x61 || reply[1] != 0x04) return 0;
    int longitudinal = reply[4] * 256 + reply[5];
    int lateral = reply[6] * 256 + reply[7];
    if (longitudinal >= 32768) longitudinal -= 65536;
    if (lateral >= 32768) lateral -= 65536;
    if (longitudinal == 32767 || longitudinal == -32768 || lateral == 32767 || lateral == -32768) return 0;
    *lon = longitudinal * (0.004 / 9.80665);
    *lat = lateral * (0.004 / 9.80665);
    return 1;
}

/* DME8FF_R's chassis measurements use independent signed fields. */
static inline int sport_decode_dme_motion(const unsigned char *longitudinal, unsigned lon_size,
                                         const unsigned char *lateral, unsigned lat_size,
                                         double *lat, double *lon) {
    if (lon_size != 1 || lat_size != 2) return 0;
    int along = longitudinal[0];
    int across = lateral[0] * 256 + lateral[1];
    if (along >= 128) along -= 256;
    if (across >= 32768) across -= 65536;
    *lon = along * (0.217 / 9.80665);
    *lat = across / (640.0 * 9.80665);
    return 1;
}

static inline double sport_compute_hp(double torque_nm, unsigned rpm) {
    if (torque_nm <= 0.0 || rpm == 0u) return 0.0;
    return (torque_nm * (double)rpm) / 7127.0;
}

static inline unsigned sport_step(double value, double lo, double hi, unsigned steps) {
    double frac;
    if (!isfinite(value) || hi <= lo) return 0u;
    frac = (value - lo) / (hi - lo);
    if (frac <= 0.0) return 0u;
    if (frac >= 1.0) return steps;
    return (unsigned)(frac * (double)steps + 0.5);
}

static inline unsigned sport_gforce_index(double lat_g, double lon_g) {
    const double max_g = 1.2;
    const int half = SPORT_G_GRID / 2;
    double nx, ny;
    int gx, gy;
    if (!isfinite(lat_g) || !isfinite(lon_g)) return (unsigned)(half * SPORT_G_GRID + half);
    nx = lat_g / max_g;
    ny = lon_g / max_g;
    if (nx < -1.0) nx = -1.0;
    if (nx > 1.0) nx = 1.0;
    if (ny < -1.0) ny = -1.0;
    if (ny > 1.0) ny = 1.0;
    gx = half + (int)(nx * half + (nx >= 0.0 ? 0.5 : -0.5));
    gy = half + (int)(ny * half + (ny >= 0.0 ? 0.5 : -0.5));
    if (gx < 0) gx = 0;
    if (gx >= SPORT_G_GRID) gx = SPORT_G_GRID - 1;
    if (gy < 0) gy = 0;
    if (gy >= SPORT_G_GRID) gy = SPORT_G_GRID - 1;
    return (unsigned)(gy * SPORT_G_GRID + gx);
}

#endif
