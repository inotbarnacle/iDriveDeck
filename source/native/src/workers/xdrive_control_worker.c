#define _POSIX_C_SOURCE 200809L
#include "diag_link.h"
#include "gauge_core.h"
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
    /* HSFZ when OBD is plugged in, else the head unit's MOST tunnel (no OBD needed). */
    struct diag_link_cfg cfg = {request.host, request.port, DIAG_AUTO_XDRIVE, DIAG_ONESHOT, "xdrivectl", 0};
    struct diag_link link;
    diag_link_signals();
    diag_link_init(&link, &cfg);
    if (!diag_link_reserve_oneshot(&link)) set_message(&report, "Diagnostics busy. Try again.");
    else if (!diag_link_up(&link)) set_message(&report, "Diagnostic gateway unavailable.");
    else xdrive_control(&link, &request, &report);
    int result = emit_xdrive_report(&request, &report);
    diag_link_close(&link);
    return result;
}
