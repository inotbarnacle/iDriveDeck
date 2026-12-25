#define _POSIX_C_SOURCE 200809L
#include "gauge_core.h"
#include "diagnostic_lease.h"
#include "gauge_coexistence.h"
#include "diag_link.h"
#include "f150_table.h"
#include <arpa/inet.h>
#include <errno.h>
#include <math.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static unsigned number(const char *s, unsigned lo, unsigned hi) {
    char *end; unsigned long n = strtoul(s, &end, 10);
    if (!*s || *end || n < lo || n > hi) { fprintf(stderr, "Invalid number: %s\n", s); exit(2); }
    return (unsigned)n;
}

#include <fcntl.h>

/* The result is out: end the plugin's pipe now, before the link's bounded close. */
static void result_done(void) {
    int null;
    fflush(stdout);
    null = open("/dev/null", O_WRONLY);
    if (null >= 0) { dup2(null, 1); close(null); }
}

/* The S63TU has two DMEs: 0x12 runs bank 1 and 0x13 bank 2, and each drives one of the two flaps. On an
 * F85 X5 M (S63TU, F025 I-level, over the MOST tunnel) both flaps opened and closed with every position
 * sent to both DMEs. The master's 22 F150 says whether this is such a car; other cars get nothing more
 * than that one read. Other twin-DME engines (N63TU, DME8FF_L) are left out: not tested. */
static int second_dme(struct diag_link *link) {
    const unsigned char request[] = {0x22, 0xf1, 0x50}, prefix[] = {0x62, 0xf1, 0x50};
    unsigned char reply[16];
    unsigned negative = 0, index;
    const char *sgbd;
    int n = diag_link_request(link, 0x12, request, 3u, prefix, 3u, reply, sizeof reply, 500, &negative);
    if (n < 6) return 0;
    index = ((unsigned)reply[n-3] << 16) | ((unsigned)reply[n-2] << 8) | reply[n-1];
    sgbd = f150_sgbd(0x12, index);
    return sgbd && !strcmp(sgbd, "S63TU_R0");
}

int main(int argc, char **argv) {
    const char *host = 0;
    unsigned port = 6801, mode = 3, negative;
    int i, n, transport = DIAG_AUTO;
    struct diag_link link;
    struct diag_link_cfg cfg;
    static const unsigned char requests[][6] = {
        {0x2f, 0x60, 0xfd, 0},
        {0x2f, 0x60, 0xfd, 3, 0x14, 0xfe},
        {0x2f, 0x60, 0xfd, 3, 0x23, 0x28}
    };
    /* Stock S55 DME, from ISTA's flap actuator test on an F87 M2 Competition: shortTermAdjustment
     * takes four data bytes and the two-byte form above gets NRC 13. 1999 opens and E666 closes
     * (checked by ear); 0A FF is sent exactly as ISTA sends it. Used only after an NRC 13. */
    static const unsigned char s55[][8] = {
        {0x2f, 0x60, 0xfd, 3, 0x19, 0x99, 0x0a, 0xff},
        {0x2f, 0x60, 0xfd, 3, 0xe6, 0x66, 0x0a, 0xff}
    };
    static const char *labels[] = {"Exhaust auto", "Exhaust open", "Exhaust closed"};
    const unsigned char prefix[] = {0x6f, 0x60, 0xfd};
    unsigned char reply[64];

    for (i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--host") && i+1 < argc && !host) host = argv[++i];
        else if (!strcmp(argv[i], "--port") && i+1 < argc) port = number(argv[++i], 1, 65535);
        else if (!strcmp(argv[i], "--flap") && i+1 < argc && mode == 3) mode = number(argv[++i], 0, 2);
        else if (!strcmp(argv[i], "--transport") && i+1 < argc && !strcmp(argv[i+1], "hsfz")) {
            transport = DIAG_HSFZ; ++i;
        } else if (!strcmp(argv[i], "--transport") && i+1 < argc && !strcmp(argv[i+1], "most")) {
            transport = DIAG_MOST; ++i;
        } else return 2;
    }
    if (mode == 3 || (!host && transport == DIAG_HSFZ)) return 2;
    diag_link_signals();
    memset(&cfg, 0, sizeof cfg);
    cfg.host = host;
    cfg.port = port;
    cfg.transport = transport;
    cfg.kind = DIAG_ONESHOT;
    cfg.dsi_name = "exhaustflap";
    diag_link_init(&link, &cfg);
    if (!diag_link_reserve_oneshot(&link)) {
        puts("Diagnostics busy. Wait a moment and try again.");
        return 0;
    }
    if (diag_link_up(&link)) {
        const unsigned char *sent = requests[mode];
        unsigned length = mode ? 6u : 4u;
        n = diag_link_request(&link, 0x12, sent, length,
                              prefix, sizeof prefix, reply, sizeof reply, 1600, &negative);
        if (n == -2 && negative == 0x13 && mode) {
            sent = s55[mode - 1]; length = 8u;
            n = diag_link_request(&link, 0x12, sent, length,
                                  prefix, sizeof prefix, reply, sizeof reply, 1600, &negative);
        }
        if (n >= 3) printf("Confirmed: %s\n", labels[mode]);
        else if (n == -2) printf("%s refused by DME (NRC %02X)\n", labels[mode], negative);
        else printf("%s: no DME reply\n", labels[mode]);
        result_done();
        /* The answer above is the master's; the second DME follows with the request the master took. */
        if (n >= 3 && second_dme(&link)) {
            int n2;
            negative = 0;
            n2 = diag_link_request(&link, 0x13, sent, length,
                                   prefix, sizeof prefix, reply, sizeof reply, 1600, &negative);
            if (n2 == -2 && negative == 0x13 && mode && length == 6u) {
                negative = 0;
                n2 = diag_link_request(&link, 0x13, s55[mode - 1], 8u,
                                       prefix, sizeof prefix, reply, sizeof reply, 1600, &negative);
            }
            if (n2 >= 3) fprintf(stderr, "Second DME (0x13): confirmed\n");
            else if (n2 == -2) fprintf(stderr, "Second DME (0x13): refused (NRC %02X)\n", negative);
            else fprintf(stderr, "Second DME (0x13): no reply\n");
        }
    } else {
        puts("Diagnostic gateway unavailable");
        result_done();
    }
    diag_link_close(&link);
    return 0;
}
