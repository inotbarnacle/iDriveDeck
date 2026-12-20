#ifndef ID6_XDRIVE_CONTROL_H
#define ID6_XDRIVE_CONTROL_H

#include "dsc_control_table.h"
#include "xdrive_report.h"
#ifdef ID6_N57_CONTROL
#include "n57.h"
#include <sys/stat.h>
#include <unistd.h>
#endif

enum park_check { PARK_OK, PARK_DATA_MISSING, PARK_NOT_SELECTED, ENGINE_DATA_MISSING,
                  ENGINE_MUST_RUN, ENGINE_MUST_STOP, SPEED_DATA_MISSING, VEHICLE_MOVING };

struct xdrive_request {
    unsigned enabled;
    int status_only;
    int rhmi;
    const char *host;
    unsigned port;
    unsigned n57_index;
};

struct xdrive_mode_read {
    int length;
    unsigned negative;
    unsigned mode;
    unsigned qualifier;
};

static int xdrive_args(int argc, char **argv, struct xdrive_request *out)
{
    if (argc < 5 || strcmp(argv[1], "--host") || !argv[2][0]) return 0;
    const int status = !strcmp(argv[3], "--status");
    if (!status && strcmp(argv[3], "--drive-mode")) return 0;
    if (strcmp(argv[4], "0") && strcmp(argv[4], "1")) return 0;
    out->status_only = status;
    out->enabled = argv[4][0] == '1';
    out->host = argv[2];
    out->port = 6801;
    out->rhmi = 0;
    out->n57_index = 0;
    int port_set = 0;
    for (int i = 5; i < argc; ++i) {
        if (!strcmp(argv[i], "--rhmi") && !out->rhmi) {
            out->rhmi = 1;
        } else if (!strcmp(argv[i], "--port") && !port_set && i + 1 < argc) {
            char *end;
            const char *value = argv[++i];
            unsigned long port = strtoul(value, &end, 10);
            if (!*value || *end || !port || port > 65535) return 0;
            out->port = (unsigned)port;
            port_set = 1;
#ifdef ID6_N57_CONTROL
        } else if (!strcmp(argv[i],"--n57-sgbd") && !out->n57_index && i+1<argc) {
            out->n57_index=n57_parse_index(argv[++i]);
            if (!out->n57_index) return 0;
#endif
        } else {
            return 0;
        }
    }
    return 1;
}

static unsigned read_sgbd(xdrive_link *link, unsigned ecu, int *length, unsigned *negative)
{
    const unsigned char req[] = {0x22, 0xf1, 0x50}, ack[] = {0x62, 0xf1, 0x50};
    unsigned char reply[16];
    int n = exchange(link, ecu, req, sizeof req, ack, sizeof ack, reply, sizeof reply, 800, negative);
    if (length) *length = n;
    if (n < 6 || n > 10) return 0;
    for (int i = 3; i < n-3; ++i) if (reply[i]) return 0;
    return (unsigned)reply[n-3] << 16 | (unsigned)reply[n-2] << 8 | reply[n-1];
}

static struct xdrive_mode_read read_drive_mode(xdrive_link *link, int fseries, unsigned timeout)
{
    const unsigned char m = fseries ? 0x40 : 0xdb;
    const unsigned char l = fseries ? 0x02 : 0x32;
    const unsigned char req[] = {0x22, m, l}, ack[] = {0x62, m, l};
    unsigned char reply[64];
    struct xdrive_mode_read result = {0, 0, XDRIVE_UNKNOWN, 0};
    result.length = exchange(link, 0x19, req, sizeof req, ack, sizeof ack,
                             reply, sizeof reply, timeout, &result.negative);
    int index = fseries ? 5 : 10;
    if (result.length <= index) return result;
    unsigned q = reply[index];
    result.qualifier = q;
    if (fseries) {
        /* LMV 0F1480: STATUS_SOLLMOMENT target qualifier. */
        if (q == 0x20) result.mode = XDRIVE_AWD;
        else if (q == 0x28 || q == 0x70) result.mode = XDRIVE_RWD;
    } else {
        if (q == 0x20 || q == 0x21) result.mode = XDRIVE_AWD;
        else if ((q & 0xc0) == 0xc0) result.mode = XDRIVE_RWD;
    }
    return result;
}


#ifdef ID6_N57_CONTROL
#ifndef ID6_XDRIVE_OWNER
#define ID6_XDRIVE_OWNER "/var/opt/hmi/data/ID5/xdrive-owner-vin.txt"
#endif
static uint64_t parked_at;
enum { N57_PARK_SNAPSHOT_MS=750 };

static int n57_control_exchange(void *ctx, unsigned ecu, const unsigned char *req, unsigned n,
                                const unsigned char *prefix, unsigned pn, unsigned char *reply,
                                unsigned cap, unsigned timeout, unsigned *negative) {
    return exchange((xdrive_link *)ctx,ecu,req,n,prefix,pn,reply,cap,timeout,negative);
}

static int owner_consent(xdrive_link *link) {
    const char *want=getenv("NBTEVO_OWN_VIN");
    char saved[18], extra;
    unsigned char reply[32];
    const unsigned char req[]={0x22,0xf1,0x90}, ack[]={0x62,0xf1,0x90};
    unsigned negative, i;
    int n, start=3;
    if (!want) {
        struct stat st;
        FILE *file;
        if (lstat(ID6_XDRIVE_OWNER,&st) || !S_ISREG(st.st_mode) || st.st_uid!=geteuid() || (st.st_mode & 0777)!=0600)
            return 0;
        file=fopen(ID6_XDRIVE_OWNER,"r");
        if (!file) return 0;
        n=fscanf(file,"%17s %c",saved,&extra);
        fclose(file);
        if (n!=1) return 0;
        want=saved;
    }
    if (strlen(want)!=17) return 0;
    for (i=0;i<17;i++)
        if (!((want[i]>='A' && want[i]<='Z') || (want[i]>='0' && want[i]<='9')) ||
            want[i]=='I' || want[i]=='O' || want[i]=='Q') return 0;
    n=exchange(link,0x12,req,3,ack,3,reply,sizeof reply,800,&negative);
    if (n<20) return 0;
    while (n>start && (reply[n-1]==0 || reply[n-1]==' ')) n--;
    while (start<n && (reply[start]==0 || reply[start]==' ')) start++;
    return n-start==17 && !memcmp(reply+start,want,17);
}

#endif
static enum park_check check_park(xdrive_link *link, int running, unsigned n57_index)
{
#ifdef ID6_N57_CONTROL
    if (n57_index) {
        double rpm_value, speed_value;
        parked_at=bd_mono_ms();
        if (!running || n57_park(n57_control_exchange,link)!=1) return PARK_DATA_MISSING;
        if (n57_match(n57_control_exchange,link,n57_index)!=1) return ENGINE_DATA_MISSING;
        if (n57_read_drive(n57_control_exchange,link,&rpm_value,&speed_value)!=1) return SPEED_DATA_MISSING;
        if (rpm_value<=0) return ENGINE_MUST_RUN;
        if (speed_value!=0) return VEHICLE_MOVING;
        return bd_mono_ms()-parked_at<=N57_PARK_SNAPSHOT_MS ? PARK_OK : PARK_DATA_MISSING;
    }
#else
    (void)n57_index;
#endif
    const unsigned char speed[] = {1, 0x0d}, speed_ack[] = {0x41, 0x0d};
    const unsigned char gear[] = {0x22, 0xda, 0x2e}, gear_ack[] = {0x62, 0xda, 0x2e};
    const unsigned char selector[] = {0x22, 0xda, 0x27}, selector_ack[] = {0x62, 0xda, 0x27};
    const unsigned char rpm[] = {1, 0x0c}, rpm_ack[] = {0x41, 0x0c};
    unsigned char reply[16];
    unsigned negative;
    /* EGS 0F14B8 reports the same DA2E value in P, N and D while running.
       Its observed DA27 reply distinguishes the selected position. */
    if (running && read_sgbd(link, 0x18, 0, &negative) == 0x0f14b8) {
        if (exchange(link, 0x18, selector, 3, selector_ack, 3, reply, sizeof reply, 350, &negative) != 9 ||
            reply[3] != 0) return PARK_DATA_MISSING;
        if (reply[4] != 1) return PARK_NOT_SELECTED;
    } else {
        if (exchange(link, 0x18, gear, 3, gear_ack, 3, reply, sizeof reply, 350, &negative) != 5 ||
            reply[3] != 0) return PARK_DATA_MISSING;
        if (reply[4] != (running ? 1 : 6)) return PARK_NOT_SELECTED;
    }
    if (exchange(link, 0x12, rpm, 2, rpm_ack, 2, reply, sizeof reply, 350, &negative) != 4)
        return ENGINE_DATA_MISSING;
    if (((reply[2] | reply[3]) != 0) != running)
        return running ? ENGINE_MUST_RUN : ENGINE_MUST_STOP;
    if (exchange(link, 0x12, speed, 2, speed_ack, 2, reply, sizeof reply, 350, &negative) != 3)
        return SPEED_DATA_MISSING;
    return reply[2] ? VEHICLE_MOVING : PARK_OK;
}

static void set_message(struct xdrive_report *report, const char *message)
{
    snprintf(report->message, sizeof report->message, "%s", message);
}

static void park_message(struct xdrive_report *report, enum park_check check, int running, int rhmi)
{
    static const char *const messages[] = {
        "", "Could not read the gear selector.", "Park could not be confirmed.",
        "Could not read engine RPM.", "Start the engine for this DSC.",
        "Turn the engine off and leave ignition on.", "Could not read vehicle speed.",
        "Bring the vehicle to a stop."
    };
    if (rhmi) set_message(report, messages[check]);
    else set_message(report, running ? "Needs engine running, stationary, and confirmed Park."
                                    : "Needs ignition on, engine off, stationary, and confirmed Park.");
}

static void unknown_mode(struct xdrive_report *report, struct xdrive_mode_read reading,
                         int fseries, int running)
{
    if (reading.length == -2) {
        snprintf(report->message, sizeof report->message, "Transfer case read refused (NRC %02X).", reading.negative);
    } else if (reading.length < 0) {
        set_message(report, "No reply from the transfer case.");
    } else if (reading.length <= (fseries ? 5 : 10)) {
        set_message(report, "Transfer case mode reply was incomplete.");
    } else if (running && reading.qualifier == 0x60) {
        set_message(report, "Transfer case in fallback. Check mode with the engine running.");
    } else {
        snprintf(report->message, sizeof report->message,
                 "Transfer case mode unavailable (qualifier %02X).", reading.qualifier);
    }
}

static int identify_transfer_case(xdrive_link *link, unsigned expected, struct xdrive_report *report)
{
    unsigned negative;
    int length;
    const unsigned lmv = read_sgbd(link, 0x19, &length, &negative);
    if (lmv == expected) {
        const size_t used = strlen(report->controller);
        snprintf(report->controller+used, sizeof report->controller-used, " / LMV %06X", lmv);
        return 1;
    }
    if (length == -2)
        snprintf(report->message, sizeof report->message, "Transfer case identification refused (NRC %02X).", negative);
    else if (length < 0)
        set_message(report, "No transfer case reply at 0x19.");
    else if (!lmv)
        set_message(report, "Unrecognized transfer case identification reply.");
    else
        snprintf(report->message, sizeof report->message,
                 "Transfer case %06X detected. This DSC requires a verified LMV %06X.", lmv, expected);
    return 0;
}

static void write_drive_mode(xdrive_link *link, unsigned enabled, int fseries, unsigned n57_index,
                             struct xdrive_report *report)
{
    const unsigned char request[] = {0x2e, 0xdb, 0xe1, (unsigned char)enabled};
    const unsigned char ack[] = {0x6e, 0xdb, 0xe1};
    unsigned char reply[64];
    unsigned negative;
#ifdef ID6_N57_CONTROL
    if (n57_index && bd_mono_ms()-parked_at>N57_PARK_SNAPSHOT_MS) {
        set_message(report,"Park/drive snapshot expired. No mode change sent.");
        return;
    }
    if (diag_link_on_most(link)) {
        link->xdrive_write_once=(int)enabled+1;
        link->xdrive_write_until=parked_at+N57_PARK_SNAPSHOT_MS;
    }
#else
    (void)n57_index;
#endif
    const int n = exchange(link, 0x29, request, sizeof request, ack, sizeof ack,
                           reply, sizeof reply, 2400, &negative);
    if (n == -2) {
        snprintf(report->message, sizeof report->message, "DSC refused this request (NRC %02X).", negative);
        return;
    }

    const unsigned target = enabled ? XDRIVE_AWD : XDRIVE_RWD;
    const uint64_t deadline = bd_mono_ms() + 2000;
    int reconnected = 0;
    report->mode = XDRIVE_UNKNOWN;
    /* A late or lost acknowledgement is followed by readback only. Never resend the request. */
    while (diag_running) {
        const uint64_t now = bd_mono_ms();
        if (now >= deadline) break;
        unsigned timeout = (unsigned)(deadline-now);
        struct xdrive_mode_read reading = read_drive_mode(link, fseries, timeout < 800 ? timeout : 800);
        if (reading.mode != XDRIVE_UNKNOWN) report->mode = reading.mode;
        if (reading.mode == target) {
            set_message(report, enabled ? "Transfer case confirms AWD." : "Transfer case confirms RWD.");
            return;
        }

        if (reading.length == -1 && !reconnected && deadline > bd_mono_ms() + 350) {
            reconnected = 1;
            if (reconnect_link(link)) continue;
            break;
        }
        const struct timespec wait = {0, 250000000};
        if (deadline <= bd_mono_ms() + 250) break;
        nanosleep(&wait, 0);
    }
    set_message(report, n >= 3 ? "DSC accepted. Transfer case mode is unconfirmed."
                               : "DSC request could not be confirmed.");
}

static void xdrive_control(xdrive_link *link, const struct xdrive_request *command, struct xdrive_report *report)
{
    unsigned negative;
    int length;
    const unsigned index = read_sgbd(link, 0x29, &length, &negative);
    const struct dsc_control_row *row = dsc_control_row(index);
    if (length == -2) {
        snprintf(report->message, sizeof report->message, "DSC identification refused (NRC %02X).", negative);
        return;
    }
    if (length < 0) {
        set_message(report, "No DSC reply at 0x29. Check the diagnostic gateway.");
        return;
    }
    if (!index) {
        set_message(report, "DSC replied with an unrecognized identification format.");
        return;
    }
    snprintf(report->controller, sizeof report->controller, "%s %06X", row ? row->sgbd : "DSC", index);

    /* G11 DB32 is recorded on LMV 0F2180. There is no capture confirming
       the Park signal needed for control on this controller. */
    const int g11_status = command->status_only && index == 0x0f2100;
    // DSC_10 / LMV 0F1480 is also reported on the F15. Use the existing
    // LMV status decoder after identifying the exact transfer case.
    const int dsc10_status = command->status_only && index == 0x0f1bd0;
    if ((!row || !row->verified_write) && !g11_status && !dsc10_status) {
        if (command->status_only) {
            const unsigned lmv = read_sgbd(link, 0x19, 0, &negative);
            const unsigned vip = read_sgbd(link, 0x39, 0, &negative);
            char lmv_id[12] = "unknown", vip_id[12] = "unknown";
            if (lmv) snprintf(lmv_id, sizeof lmv_id, "%06X", lmv);
            if (vip) snprintf(vip_id, sizeof vip_id, "%06X", vip);
            if (row)
                snprintf(report->message, sizeof report->message,
                         "%s (%s, %06X) is identified but not yet verified for control. Transfer case %s. VIP %s.",
                         row->sgbd, row->chassis, index, lmv_id, vip_id);
            else
                snprintf(report->message, sizeof report->message,
                         "Unsupported DSC %06X. Transfer case %s. VIP %s.", index, lmv_id, vip_id);
        } else {
            set_message(report, "Mode changes are unavailable for this DSC.");
        }
        return;
    }

    const int fseries = index == 0x0f1860 || dsc10_status;
    /* A status read needs the transfer case. The extra DSC access probe is for a requested change. */
    if (!command->status_only) {
        const unsigned char req[] = {0x22, 0xdb, 0xe1}, ack[] = {0x62, 0xdb, 0xe1};
        unsigned char reply[64];
        length = exchange(link, 0x29, req, 3, ack, 3, reply, sizeof reply, 800, &negative);
        if (length < 4) {
            if (length == -2)
                snprintf(report->message, sizeof report->message, "DSC mode read refused (NRC %02X).", negative);
            else set_message(report, "DSC mode read unavailable.");
            return;
        }
    }
    if ((fseries || g11_status) && !identify_transfer_case(link, fseries ? 0x0f1480 : 0x0f2180, report)) return;

    struct xdrive_mode_read reading = read_drive_mode(link, fseries, 800);
    report->mode = reading.mode;
    if (reading.mode == XDRIVE_UNKNOWN) {
        unknown_mode(report, reading, fseries, fseries || g11_status);
        return;
    }
    if (command->status_only) {
        snprintf(report->message, sizeof report->message, "%sTransfer case reports %s.",
                 (g11_status || dsc10_status) ? "Read-only profile. " : "", reading.mode == XDRIVE_AWD ? "AWD" : "RWD");
        return;
    }
    if (reading.mode == (command->enabled ? XDRIVE_AWD : XDRIVE_RWD)) {
        set_message(report, command->enabled ? "Transfer case already reports AWD." : "Transfer case already reports RWD.");
        return;
    }
    if (command->enabled && index != 0x0f2850 && !fseries) {
        set_message(report, "Cycle the ignition to restore AWD on this DSC.");
        return;
    }
#ifdef ID6_N57_CONTROL
    if (command->n57_index && !fseries) {
        set_message(report,"N57 mode changes require DSC_25 0F1860 with LMV 0F1480. No mode change sent.");
        return;
    }
    if (!owner_consent(link)) {
        set_message(report,"Owner VIN missing, unreadable or mismatched. No mode change sent.");
        return;
    }
#endif
    enum park_check check = check_park(link, fseries, command->n57_index);
    if (check != PARK_OK) {
        park_message(report, check, fseries, command->rhmi);
        return;
    }
    write_drive_mode(link, command->enabled, fseries, command->n57_index, report);
}

static int emit_xdrive_report(const struct xdrive_request *request, const struct xdrive_report *report)
{
    if (!request->rhmi) return puts(report->message) == EOF ? 1 : 0;
    return fwrite(report, sizeof *report, 1, stdout) == 1 && fflush(stdout) == 0 ? 0 : 1;
}

#endif
