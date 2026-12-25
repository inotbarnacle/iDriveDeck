#define _POSIX_C_SOURCE 200809L
#include "diag_link.h"
#include "gauge_coexistence.h"
#include "gauge_core.h"
#include "sport_frame.h"
#include <math.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>

static int request_dme_did(struct diag_link *link, unsigned did, unsigned char *reply, unsigned capacity) {
    unsigned char req[3] = {0x22, (unsigned char)(did >> 8), (unsigned char)(did & 0xff)};
    unsigned char ack[3] = {0x62, req[1], req[2]};
    unsigned negative;
    return diag_link_request(link, 0x12, req, 3, ack, 3, reply, capacity, 350, &negative);
}

static int read_dme_did(struct diag_link *link, unsigned did, double *out) {
    unsigned char reply[32];
    int n = request_dme_did(link, did, reply, sizeof reply);
    if (n < 0) return n;
    if (n <= 3) return 0;
    return bd_decode_did(did, reply + 3, (size_t)(n - 3), out);
}

static int read_obd_raw(struct diag_link *link, unsigned char pid, unsigned char *data, size_t max_len, size_t *out_len) {
    unsigned char req[2] = {0x01, pid};
    unsigned char ack[2] = {0x41, pid};
    unsigned char reply[16];
    unsigned negative;
    int n = diag_link_request(link, 0x12, req, 2, ack, 2, reply, sizeof reply, 300, &negative);
    if (n < 0) return n;
    if (n <= 2) return 0;
    *out_len = (size_t)(n - 2);
    if (*out_len > max_len) return 0;
    memcpy(data, reply + 2, *out_len);
    return 1;
}

static int read_motion(struct diag_link *link, int *uses_dme, struct sport_frame *frame) {
    if (!*uses_dme) {
        /* BMW M3/M4 DSC local identifier 04, documented in OBDb. */
        unsigned char req[] = {0x21, 0x04}, ack[] = {0x61, 0x04}, reply[32];
        unsigned negative;
        int n = diag_link_request(link, 0x29, req, 2, ack, 2, reply, sizeof reply, 250, &negative);
        if (n == -1) return -1;
        if (n > 0 && sport_decode_motion(reply, (unsigned)n, &frame->lat_g, &frame->lon_g)) return 1;
    }

    unsigned char longitudinal[16], lateral[16];
    int along = request_dme_did(link, 0x4811, longitudinal, sizeof longitudinal);
    if (along < 4) return along == -1 ? -1 : 0;
    int across = request_dme_did(link, 0x4812, lateral, sizeof lateral);
    if (across < 5) return across == -1 ? -1 : 0;
    if (!sport_decode_dme_motion(longitudinal+3, along-3, lateral+3, across-3, &frame->lat_g, &frame->lon_g))
        return 0;
    *uses_dme = 1;
    return 1;
}

int main(int argc, char **argv) {
    struct diag_link_cfg cfg = {0, 6801, DIAG_AUTO, DIAG_LOOP, "sportdeck", 1};
    struct diag_link link;
    unsigned cycles = 0, count = 0;
    int demo = 0;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--demo")) demo = 1;
        else if (!strcmp(argv[i], "--host") && i + 1 < argc && !cfg.host) cfg.host = argv[++i];
        else if ((!strcmp(argv[i], "--port") || !strcmp(argv[i], "--cycles")) && i + 1 < argc) {
            const int is_port = !strcmp(argv[i], "--port");
            char *end;
            unsigned long val = strtoul(argv[++i], &end, 10);
            if (*end || !val || val > (is_port ? 65535u : 100000u)) return 2;
            if (is_port) cfg.port = (unsigned)val;
            else cycles = (unsigned)val;
        } else return 2;
    }
    const pid_t parent = getppid();
    const int socket_fd = gauge_bind(SPORT_ACTIVE_PORT);
    if (socket_fd < 0 || (!demo && parent <= 1)) return 1;
    const struct sockaddr_in peer = gauge_local_address(SPORT_PORT);

    struct sport_frame frame;
    memset(&frame, 0, sizeof frame);
    double ambient_kpa = 101.3, ref_torque_nm = 0.0;
    int have_ambient = 0, have_ref_torque = 0;
    int motion_uses_dme = 0;
    uint64_t next_slow = 0, next_ambient = 0, next_ref = 0, next_motion = 0;

    diag_link_signals();
    if (!demo) diag_link_init(&link, &cfg);

    while (diag_running && (demo || getppid() == parent) && (!cycles || count < cycles)) {
        const uint64_t now = bd_mono_ms();
        frame.sampled_ms = now;
        if (demo) {
            double t = count * 0.08;
            frame.rpm = (unsigned)(3200 + 2200 * sin(t));
            frame.boost_bar = 0.9 + 0.65 * sin(t);
            frame.torque_nm = 280.0 + 145.0 * sin(t);
            frame.power_hp = sport_compute_hp(frame.torque_nm, frame.rpm);
            frame.oil_temp_c = 94.0 + 3.0 * sin(t * 0.3);
            frame.oil_press_bar = 3.2 + 1.1 * sin(t);
            frame.coolant_c = 91.0 + 2.0 * sin(t * 0.2);
            frame.lat_g = 0.75 * sin(t * 0.7);
            frame.lon_g = 0.55 * cos(t * 0.9);
            frame.valid = (1u << SPORT_SIG_COUNT) - 1u;
            for (unsigned i = 0; i < SPORT_SIG_COUNT; ++i) frame.sample_ms[i] = now;
        } else if (diag_link_up(&link)) {
            unsigned char raw[8];
            size_t rlen = 0;
            double v = 0.0;
            int rc;
            diag_link_tick(&link);

            /* Ambient pressure (every 2s): the DME's 4201, else the OBD 01 33 barometric PID.
             * Until either answers, ambient_kpa stays one standard atmosphere for oil pressure. */
            if (now >= next_ambient) {
                rc = read_dme_did(&link, 0x4201, &v);
                if (rc == -1) { diag_link_drop(&link); goto send; }
                if (rc == 1) { ambient_kpa = v; have_ambient = 1; }
                else {
                    rc = read_obd_raw(&link, 0x33, raw, sizeof raw, &rlen);
                    if (rc == -1) { diag_link_drop(&link); goto send; }
                    if (rc == 1 && rlen == 1 && raw[0] >= 40 && raw[0] <= 115) {
                        ambient_kpa = raw[0]; have_ambient = 1;
                    }
                }
                next_ambient = now + 2000;
            }
            /* Reference torque Nm (OBD 01 63, cached) */
            if (!have_ref_torque && now >= next_ref) {
                rc = read_obd_raw(&link, 0x63, raw, sizeof raw, &rlen);
                if (rc == 1 && rlen == 2) {
                    unsigned ref = ((unsigned)raw[0] << 8) | raw[1];
                    if (ref >= 100 && ref <= 2000) { ref_torque_nm = (double)ref; have_ref_torque = 1; }
                } else if (rc == -1) { diag_link_drop(&link); goto send; }
                next_ref = now + 10000;
            }
            /* Fast: RPM (01 0C) */
            rc = read_obd_raw(&link, 0x0c, raw, sizeof raw, &rlen);
            if (rc == 1 && rlen == 2) {
                frame.rpm = (((unsigned)raw[0] << 8) | raw[1]) / 4u;
                frame.sample_ms[SPORT_SIG_RPM] = bd_mono_ms();
                frame.valid |= (1u << SPORT_SIG_RPM);
            } else if (rc == -1) { diag_link_drop(&link); goto send; }

            /* Fast: Boost (22 42 05) */
            rc = read_dme_did(&link, 0x4205, &v);
            if (rc == 1 && have_ambient) {
                double bar = (v - ambient_kpa) / 100.0;
                frame.boost_bar = bar < 0.0 ? 0.0 : bar;
                frame.sample_ms[SPORT_SIG_BOOST] = bd_mono_ms();
                frame.valid |= (1u << SPORT_SIG_BOOST);
            } else if (rc == -1) { diag_link_drop(&link); goto send; }

            /* Fast: Actual Engine % Torque (01 62) -> Nm & HP */
            if (have_ref_torque) {
                rc = read_obd_raw(&link, 0x62, raw, sizeof raw, &rlen);
                if (rc == 1 && rlen == 1) {
                    int pct = (int)raw[0] - 125;
                    double nm = pct > 0 ? (pct / 100.0) * ref_torque_nm : 0.0;
                    frame.torque_nm = nm;
                    frame.power_hp = sport_compute_hp(nm, frame.rpm);
                    frame.sample_ms[SPORT_SIG_TORQUE] = bd_mono_ms();
                    frame.valid |= (1u << SPORT_SIG_TORQUE);
                } else if (rc == -1) { diag_link_drop(&link); goto send; }
            }

            /* Fast: Oil Pressure (22 58 6F) */
            rc = read_dme_did(&link, 0x586f, &v);
            if (rc == 1) {
                /* 586F is absolute (about 1 bar with the engine off); show gauge pressure. */
                double bar = v - ambient_kpa / 100.0;
                frame.oil_press_bar = bar < 0.0 ? 0.0 : bar;
                frame.sample_ms[SPORT_SIG_OIL_PRESS] = bd_mono_ms();
                frame.valid |= (1u << SPORT_SIG_OIL_PRESS);
            } else if (rc == -1) { diag_link_drop(&link); goto send; }

            /* Slow (every 2s): Oil Temp (01 5C) & Coolant (22 43 00) */
            if (now >= next_slow) {
                rc = read_obd_raw(&link, 0x5c, raw, sizeof raw, &rlen);
                if (rc == 1 && rlen == 1 && raw[0] != 0xff) {
                    double oc = (double)raw[0] - 40.0;
                    if (oc >= -40.0 && oc <= 180.0) {
                        frame.oil_temp_c = oc;
                        frame.sample_ms[SPORT_SIG_OIL_TEMP] = bd_mono_ms();
                        frame.valid |= (1u << SPORT_SIG_OIL_TEMP);
                    }
                } else if (rc == -1) { diag_link_drop(&link); goto send; }

                rc = read_dme_did(&link, 0x4300, &v);
                if (rc == 1) {
                    frame.coolant_c = v;
                    frame.sample_ms[SPORT_SIG_COOLANT] = bd_mono_ms();
                    frame.valid |= (1u << SPORT_SIG_COOLANT);
                } else if (rc == -1) { diag_link_drop(&link); goto send; }
                next_slow = now + 2000;
            }
            if (now >= next_motion) {
                rc = read_motion(&link, &motion_uses_dme, &frame);
                const uint64_t sampled = bd_mono_ms();
                next_motion = sampled + (rc == 1 ? 120 : 3000);
                if (rc == 1) {
                    frame.sample_ms[SPORT_SIG_GFORCE] = sampled;
                    frame.valid |= 1u << SPORT_SIG_GFORCE;
                } else if (rc == -1) {
                    diag_link_drop(&link);
                    goto send;
                }
            }
            (void)diag_link_should_yield(&link, bd_mono_ms());
        }
    send:
        (void)sendto(socket_fd, &frame, sizeof frame, 0,
                     (const struct sockaddr *)&peer, sizeof peer);
        ++count;
        if (diag_running && (!cycles || count < cycles)) poll(0, 0, demo ? 80 : 60);
    }

    if (!demo) diag_link_close(&link);
    close(socket_fd);
    return 0;
}
