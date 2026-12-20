#define ID6_N57_CONTROL
#define _POSIX_C_SOURCE 200809L
#include "diag_link.h"
#include "gauge_core.h"
#include "n57.h"
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct diag_link xdrive_link;

static int exchange(xdrive_link *link, unsigned ecu, const unsigned char *uds, unsigned uds_size,
                    const unsigned char *prefix, unsigned prefix_size,
                    unsigned char *reply, unsigned reply_size, unsigned timeout,
                    unsigned *negative)
{
    return diag_link_request(link, ecu, uds, uds_size, prefix, prefix_size, reply, reply_size, timeout, negative);
}

static int reconnect_link(xdrive_link *link)
{
    diag_link_drop(link);
    return diag_running && diag_link_up(link);
}

#include "xdrive_control.h"

int main(int argc, char **argv)
{
    struct xdrive_request request;
    if (!xdrive_args(argc, argv, &request)) return 2;

    struct xdrive_report report;
    memset(&report, 0, sizeof report);
    report.magic = XDRIVE_REPORT_MAGIC;
    unsigned pin=0;
    const int configured=n57_settings(&pin);
    if (configured<0) {
        set_message(&report,"Invalid N57 DDE identity setting; no mode change sent.");
        (void)emit_xdrive_report(&request,&report);
        return 2;
    }
    if (!request.n57_index) request.n57_index=pin;
    struct diag_link_cfg cfg = {request.host, request.port,
        request.status_only || request.n57_index ? DIAG_AUTO : DIAG_HSFZ, DIAG_ONESHOT,
        request.status_only ? "xdrivestatus" : "xdrivecontrol", 0, 0};
    struct diag_link link;
    diag_link_signals();
    diag_link_init(&link, &cfg);
    link.xdrive_status=request.status_only;
    link.xdrive_control=!request.status_only;
    if (!diag_link_reserve_oneshot(&link)) set_message(&report, "Diagnostics busy. Try again.");
    else {
        const uint64_t until=bd_mono_ms()+6000;
        while (diag_running && !diag_link_up(&link) && link.most_usable &&
               bd_mono_ms()<until && cfg.transport!=DIAG_HSFZ) poll(0,0,50);
        if (!diag_running || !diag_link_up(&link))
            set_message(&report,"HSFZ/MOST route unavailable or busy. No mode change sent.");
        else {
            if (!diag_link_on_most(&link)) link.xdrive_status=link.xdrive_control=0;
            xdrive_control(&link, &request, &report);
        }
    }
    int result = emit_xdrive_report(&request, &report);
    diag_link_close(&link);
    return result;
}
