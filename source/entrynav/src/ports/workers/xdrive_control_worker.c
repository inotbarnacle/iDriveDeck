#define _POSIX_C_SOURCE 200809L
#include "diag_link.h"
#include "diagnostic_lease.h"
#include "gauge_core.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    const char *host;
    unsigned port;
    int fd;
} xdrive_link;

static void stop(int sig)
{
    (void)sig;
    diag_running = 0;
}

static int exchange(xdrive_link *link, unsigned ecu, const unsigned char *uds, unsigned uds_size,
                    const unsigned char *prefix, unsigned prefix_size,
                    unsigned char *reply, unsigned reply_size, unsigned timeout,
                    unsigned *negative)
{
    if (link->fd < 0) return -1;
    return diag_hsfz_exchange(link->fd, ecu, uds, uds_size, prefix, prefix_size,
                              reply, reply_size, timeout, negative);
}

static int reconnect_link(xdrive_link *link)
{
    if (link->fd >= 0) close(link->fd);
    link->fd = diag_running ? diag_hsfz_connect(link->host, link->port) : -1;
    return link->fd >= 0;
}

#include "xdrive_control.h"

int main(int argc, char **argv)
{
    struct xdrive_request request;
    if (!xdrive_args(argc, argv, &request)) return 2;

    signal(SIGINT, stop);
    signal(SIGTERM, stop);
    signal(SIGPIPE, SIG_IGN);
    struct xdrive_report report;
    memset(&report, 0, sizeof report);
    report.magic = XDRIVE_REPORT_MAGIC;
    int lock = reserve_gateway();
    xdrive_link link = {request.host, request.port, -1};
    if (lock < 0) set_message(&report, "Diagnostics busy. Try again.");
    else if (!reconnect_link(&link)) set_message(&report, "Diagnostic gateway unavailable.");
    else xdrive_control(&link, &request, &report);
    int result = emit_xdrive_report(&request, &report);
    if (link.fd >= 0) close(link.fd);
    if (lock >= 0) close(lock);
    return result;
}
