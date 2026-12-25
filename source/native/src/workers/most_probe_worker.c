/* Read-only probe: which ECUs answer through the head unit's MOST UDS tunnel, without ENET.
 * Sends only ReadDataByIdentifier: 22 F150 (SGBD index) and 22 F186 (active session) to each address, plus
 * the heating states the seat/wheel menu would use: 22 D714 on FAS 6D (FAS_12) and 22 D074 on FEM 40 (FEM_20).
 * Usage: most-probe-qnx [hex ECU address ...]   default: 12 (DME, control) 40 6D 78 29 18 */
#define _POSIX_C_SOURCE 200809L
#include "most/dsi_client.h"
#include "most/most_link.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static volatile sig_atomic_t running = 1;
static void stop(int sig) { (void)sig; running = 0; }

int main(int argc, char **argv) {
    static const unsigned defaults[] = {0x12, 0x40, 0x6D, 0x78, 0x29, 0x18};
    static const char *names[256];
    static const uint8_t reads[][3] = {{0x22, 0xF1, 0x50}, {0x22, 0xF1, 0x86}, {0x22, 0xD7, 0x14}, {0x22, 0xD0, 0x74}};
    unsigned ecus[32], n = 0, i, j, k;
    enum most_open_rc orc;
    names[0x12] = "DME (control)"; names[0x40] = "FEM body"; names[0x6D] = "FAS driver seat";
    names[0x78] = "IHKA climate"; names[0x29] = "DSC"; names[0x18] = "EGS";
    for (i = 1; i < (unsigned)argc && n < 32; i++) {
        char *end;
        unsigned long v = strtoul(argv[i], &end, 16);
        if (!*argv[i] || *end || v > 0xFF) { fprintf(stderr, "Usage: %s [hex ECU address ...]\n", argv[0]); return 2; }
        ecus[n++] = (unsigned)v;
    }
    if (!n) for (; n < sizeof defaults / sizeof *defaults; n++) ecus[n] = defaults[n];
    signal(SIGINT, stop); signal(SIGTERM, stop);
    signal(SIGALRM, SIG_DFL);
    alarm(90);   /* DSI sends have no timeout: bound the whole run */
    most_log_level(MOST_LOG_W);
    most_set_running(&running);
    orc = most_open(3000);
    if (orc != MOST_UP) {
        printf("MOST tunnel not available: %s\n", orc == MOST_NO_LIBRARY ? "no DSI library" :
               orc == MOST_NO_TARGET ? "no tunnel target" : "no DSYSMOSTServer");
        most_close();
        return 1;
    }
    puts("MOST tunnel up");
    for (i = 0; i < n && running; i++) {
        for (j = 0; j < sizeof reads / sizeof *reads && running; j++) {
            if ((j == 2 && ecus[i] != 0x6D) || (j == 3 && ecus[i] != 0x40)) continue;
            uint8_t reply[64];
            size_t len = 0;
            enum most_rc rc = most_request_wait((uint8_t)ecus[i], reads[j], 3, reply, sizeof reply, &len, 1500);
            printf("ECU %02X %-16s 22 %02X%02X: ", ecus[i], names[ecus[i]] ? names[ecus[i]] : "",
                   reads[j][1], reads[j][2]);
            if (rc == MOST_REPLY && len >= 3 && reply[0] == 0x7F) printf("NRC %02X (ECU answered)\n", reply[2]);
            else if (rc == MOST_REPLY) {
                for (k = 0; k < len; k++) printf("%02X", reply[k]);
                puts(" (ECU answered)");
            } else if (rc == MOST_TIMEOUT) puts("no reply");
            else if (rc == MOST_NOROUTE) puts("tunnel refused this address");
            else { puts("tunnel closed"); running = 0; }
        }
    }
    alarm(15);
    most_close();
    return 0;
}
