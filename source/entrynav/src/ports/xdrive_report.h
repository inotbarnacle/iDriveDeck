#ifndef ID6_XDRIVE_REPORT_H
#define ID6_XDRIVE_REPORT_H

#include <stdint.h>

enum { XDRIVE_UNKNOWN, XDRIVE_RWD, XDRIVE_AWD };
enum { XDRIVE_REPORT_MAGIC = 0x58445232u };

/* The menu and its one-shot worker are installed together. The command-line
 * interface still prints text. RHMI reads this record from the worker pipe. */
struct xdrive_report {
    uint32_t magic;
    uint32_t mode;
    char controller[72];
    char message[4096];
};

#endif
