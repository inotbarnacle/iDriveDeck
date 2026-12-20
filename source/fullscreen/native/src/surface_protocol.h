#ifndef ID6_SURFACE_PROTOCOL_H
#define ID6_SURFACE_PROTOCOL_H

#include <stdint.h>

enum surface_page {
    surface_boost, surface_shift, surface_mhd, surface_codes, surface_road,
    surface_beamer, surface_launch, surface_warm,
    surface_home = 9, surface_updates, surface_system,
    surface_update_confirm, surface_install_confirm, surface_hidden
};
enum { surface_text_size = 36, surface_status_size = 96, xdrive_status_font = 16, xdrive_status_select = 8800 };
enum { surface_magic = 0x49443653 };
enum { surface_sport_wide = 1, surface_sport_extended = 2 };
enum { surface_bm3=40, surface_mg, surface_xdrive, surface_hybrid, surface_sport, surface_dpf, surface_appearance, surface_hud };

static inline int companion_surface_page(unsigned page) {
    return page>=surface_bm3 && page<=surface_hud;
}

static inline int sport_control_visible(unsigned action, unsigned flags) {
    if (action == 163) return (flags & surface_sport_extended) != 0;
    if (action == 160 || action == 161)
        return (flags & (surface_sport_wide | surface_sport_extended)) ==
               (surface_sport_wide | surface_sport_extended);
    return 1;
}

struct surface_state {
    uint32_t magic;
    uint32_t page;
    uint32_t selection;
    uint32_t launch_mode;
    uint32_t lamps;
    uint32_t road_mode;
    uint32_t road_distance;
    uint32_t road_lane;
    uint32_t road_altitude;
    uint32_t shift_target;
    uint32_t tach_visual; /* RPM plus one, or zero for the current sample. */
    /* Reuse the unused gauge slots on xDrive only. Keep the mode, controller
     * and first status line at their original wire offsets. */
    union {
        char values[9][surface_text_size];
        struct {
            char mode[surface_text_size], controller[72];
            char more[2][surface_status_size];
        } xdrive;
    };
    char status[surface_status_size];
    uint16_t boost_level[9];
    uint8_t boost_signal[9];
    /* For ShiftDeck only, reserved is the N57 warning RPM in hundreds and shift_target the upper RPM. */
    uint8_t boost_style, reserved, launch_run_state, warm_fahrenheit, road_has_scene;
};

/* The pipe delivers each state atomically even on hosts with the POSIX minimum. */
typedef char surface_state_wire_size[sizeof(struct surface_state) == 496 ? 1 : -1];

#endif
