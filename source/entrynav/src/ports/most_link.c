#define _POSIX_C_SOURCE 200809L
#include "most_link.h"
#include "most_proto.h"
#include "vmost_abi.h"
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* The gateway's diagnostic tunnel: function 0x050 of function block 0x06, instance 0xF0. */
enum { FBLOCK = 0x06, INSTANCE = 0xf0, FUNCTION = 0x050, ROUTINE = 0x0f0b, HEAD_UNIT = 0x63, ENGINE = 0x12 };
enum { WAIT_MS = 1000,       /* the shortest wait for a reply: this way is slower than Ethernet */
       PENDING_MS = 5000,    /* "still working on it" may stretch a request this long in all */
       REPEAT_MS = 60,       /* before a request is sent again that the tunnel was too busy for */
       LOOK_MS = 5000,       /* between two looks at MOST while neither way answers */
       WATCHDOG_S = 6 };     /* the library's calls have no time limit: past this one, the process ends */
enum { READ_DID = 0x22, REFUSED = 0x7f, BUSY = 0x21, PENDING = 0x78 };
enum { IDLE = 0, WAITING = -3, UDS_MAX = 64, REPLY_MAX = 4096 };

static struct {
    void *library;
    int (*connect)(void (*)(const struct vmost_message *, void *), void *, uint8_t);
    int (*disconnect)(void);
    int (*descriptor)(int *);
    int (*process)(void);
    int (*register_block)(uint8_t, uint8_t);
    int (*deregister_block)(uint8_t, uint8_t);
    int (*send)(struct vmost_message *);
    const volatile int *connected;
    int open, lost, fd;
} most;

/* The request that waits for its reply, for received(). */
static struct {
    const unsigned char *uds, *prefix;
    unsigned char *reply;
    unsigned ecu, prefix_size, cap, negative;
    int result;              /* IDLE, WAITING or what most_exchange() returns */
    int pending;
    unsigned refusal;        /* the tunnel's own refusal: the request never reached a computer */
} wanted;

static struct {
    unsigned silent;         /* failures over Ethernet in a row */
    int active, remembered;  /* remembered: 1 yes, -1 no, 0 not looked up yet */
    uint64_t look_at;
} route;
static const volatile sig_atomic_t *process_running;

static uint64_t now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
}

void most_set_running(const volatile sig_atomic_t *running) { process_running = running; }

/* The file called name in directory or, for the tests, in $ENTRYNAV_APPS_MOST. The apps start their workers in an
 * environment of their own (launch), so on a car it is never set. */
static const char *located(const char *directory, const char *name, char path[256]) {
    const char *test = getenv("ENTRYNAV_APPS_MOST");
    snprintf(path, 256, "%s/%s", test ? test : directory, name);
    return path;
}

/* ---- the library ---- */

static int service_runs(void) {
    char path[256];
    struct stat status;
    return (!stat(located("/var/run", "vmost_sockstream", path), &status) && S_ISSOCK(status.st_mode)) ||
           (!stat(located("/tmp", "vmost_sockstream", path), &status) && S_ISSOCK(status.st_mode));
}

static int load_library(void) {
    static const char *const names[] = {"vmostConnect", "vmostDisconnect", "vmostFileDescriptorGet",
        "vmostProcessMessages", "vmostFblockShadowRegister", "vmostFblockShadowDeregister", "vmostMostMsgSend"};
    void *found[sizeof names / sizeof names[0]];
    char path[256];
    unsigned i;
    if (most.library) return 1;
    /* Firmware 202306092158: libvmost needs the logging library, but does not say so. */
    dlopen("libdlt.so.2", RTLD_NOW | RTLD_GLOBAL);
    dlopen(located("/usr/local/lib", "libvmost.so.1", path), RTLD_NOW | RTLD_GLOBAL);
    most.library = dlopen(located("/usr/local/lib", "libvmostclient.so.1", path), RTLD_NOW | RTLD_LOCAL);
    if (!most.library) { fprintf(stderr, "MOST: %s\n", dlerror()); return 0; }
    for (i = 0; i < sizeof names / sizeof names[0]; ++i) {
        found[i] = dlsym(most.library, names[i]);
        if (found[i]) continue;
        fprintf(stderr, "MOST: the library has no %s\n", names[i]);
        dlclose(most.library);
        most.library = 0;
        return 0;
    }
    memcpy(&most.connect, &found[0], sizeof found[0]);
    memcpy(&most.disconnect, &found[1], sizeof found[0]);
    memcpy(&most.descriptor, &found[2], sizeof found[0]);
    memcpy(&most.process, &found[3], sizeof found[0]);
    memcpy(&most.register_block, &found[4], sizeof found[0]);
    memcpy(&most.deregister_block, &found[5], sizeof found[0]);
    memcpy(&most.send, &found[6], sizeof found[0]);
    most.connected = dlsym(most.library, "connected");
    return 1;
}

/* Whether the library may be told to deregister or disconnect. After a failure of its own that aborts the process. */
static int still_connected(void) { return most.connected ? *most.connected != 0 : !most.lost; }

/* A message of the tunnel's: [source] [target], and then 7F 31 <code> when the tunnel itself refuses, or
 * 71 01 0F 0B <computer> <length:2> and that computer's reply. Replies to other programs come in here too. */
static void received(const struct vmost_message *message, void *user) {
    static unsigned char inner[REPLY_MAX];
    const uint8_t *p;
    size_t size;
    (void)user;
    if (wanted.result != WAITING || !message || message->fblock != FBLOCK || message->instance != INSTANCE ||
        message->function != FUNCTION || !message->data || message->length < 5) return;
    p = message->data;
    if (p[2] == REFUSED && p[3] == 0x31) {
        if (p[4] == PENDING) wanted.pending = 1;
        else wanted.refusal = p[4];
        return;
    }
    if (most_tunnel_parse(p + 2, message->length - 2u, ROUTINE, inner, sizeof inner, &size) || p[6] != wanted.ecu)
        return;
    if (size == 3 && inner[0] == REFUSED && inner[1] == wanted.uds[0]) {
        if (inner[2] == PENDING) wanted.pending = 1;
        else {
            wanted.negative = inner[2];
            wanted.result = -2;
        }
        return;
    }
    if (size < wanted.prefix_size || memcmp(inner, wanted.prefix, wanted.prefix_size)) return;
    if (size <= wanted.cap) memcpy(wanted.reply, inner, size);
    wanted.result = size <= wanted.cap ? (int)size : -1;
}

int most_open(void) {
    if (most.open || most.lost || !service_runs()) return most.open && !most.lost;
    alarm(WATCHDOG_S);
    most.open = load_library() && most.connect(received, 0, 0) == 0;
    most.lost = most.open && (most.descriptor(&most.fd) || most.fd < 0 || most.register_block(FBLOCK, INSTANCE));
    if (!most.open || most.lost) {
        most_close();
        most.lost = 0; /* there was no link to lose: the next look starts over */
    }
    alarm(0);
    return most.open;
}

void most_close(void) {
    if (most.library) {
        alarm(WATCHDOG_S);
        if (most.open && still_connected()) most.deregister_block(FBLOCK, INSTANCE);
        if (most.open && still_connected()) most.disconnect();
        dlclose(most.library); /* it keeps state between two connections */
        most.library = 0;
        alarm(0);
    }
    most.open = route.active = 0;
}

int most_end(void) {
    const int broke = most_lost();
    most_close();
    return broke;
}

/* Has the library hand over what came in, after waiting for it up to wait_ms. 1 when it did, 0 when nothing came, -1
 * when the link broke. */
static int read_messages(int wait_ms) {
    struct pollfd p;
    int count;
    p.fd = most.fd; p.events = POLLIN; p.revents = 0;
    count = poll(&p, 1, wait_ms);
    if (count <= 0) return count < 0 && errno != EINTR ? -1 : 0;
    return (p.revents & POLLIN) && most.process() == 0 ? 1 : -1;
}

int most_exchange(unsigned ecu, const unsigned char *uds, unsigned n, const unsigned char *prefix, unsigned pn,
                  unsigned char *reply, unsigned cap, unsigned timeout_ms, unsigned *negative) {
    unsigned char frame[UDS_MAX + 9];
    struct vmost_message message;
    uint64_t deadline, limit, repeat_at = 0;
    unsigned earlier;
    int result;
    *negative = 0;
    /* As on the NBT Evo: every other computer is only read. */
    if (!most.open || most.lost || !n || n > UDS_MAX || (ecu != ENGINE && uds[0] != READ_DID)) return -1;
    if (timeout_ms < WAIT_MS) timeout_ms = WAIT_MS;
    memset(&message, 0, sizeof message);
    message.device = VMOST_ANY_DEVICE;
    message.fblock = FBLOCK;
    message.instance = INSTANCE;
    message.function = FUNCTION;
    message.operation = VMOST_SET;
    message.length = (uint16_t)most_tunnel_build(frame, sizeof frame, HEAD_UNIT, INSTANCE, ROUTINE, (uint8_t)ecu,
                                                 uds, n);
    message.data = frame;
    limit = timeout_ms > PENDING_MS ? timeout_ms : PENDING_MS;
    alarm((unsigned)limit / 1000 + WATCHDOG_S);
    /* What is there already answers an earlier request, or another program's. */
    for (earlier = 0; earlier < 32 && !most.lost; ++earlier) {
        const int read = read_messages(0);
        if (!read) break;
        most.lost = read < 0;
    }
    memset(&wanted, 0, sizeof wanted);
    wanted.uds = uds; wanted.prefix = prefix; wanted.reply = reply;
    wanted.ecu = ecu; wanted.prefix_size = pn; wanted.cap = cap;
    wanted.result = WAITING;
    deadline = now_ms() + timeout_ms;
    limit += now_ms();
    if (!most.lost) most.lost = most.send(&message) != 0;
    while (!most.lost && wanted.result == WAITING && (!process_running || *process_running)) {
        const uint64_t now = now_ms();
        if (wanted.pending) {
            wanted.pending = 0;
            deadline = now + timeout_ms < limit ? now + timeout_ms : limit;
        }
        if (wanted.refusal == BUSY) {
            wanted.refusal = 0;
            repeat_at = now + REPEAT_MS;
        }
        if (wanted.refusal || now >= deadline) break;
        if (repeat_at && now >= repeat_at) {
            repeat_at = 0;
            most.lost = most.send(&message) != 0;
        } else most.lost = read_messages((int)((repeat_at && repeat_at < deadline ? repeat_at : deadline) - now)) < 0;
    }
    alarm(0);
    result = wanted.result == WAITING ? -1 : wanted.result;
    wanted.result = IDLE;
    *negative = wanted.negative;
    return result;
}

int most_engine_answers(void) {
    static const unsigned char request[] = {0x01, 0x00}, prefix[] = {0x41, 0x00};
    unsigned char reply[16];
    unsigned negative;
    return most_exchange(ENGINE, request, 2, prefix, 2, reply, sizeof reply, WAIT_MS, &negative) != -1;
}

/* ---- the route ---- */

/* A file says that MOST was the way since the head unit started: /tmp is empty then. */
static int remembered(void) {
    char path[256];
    if (!route.remembered) route.remembered = access(located("/tmp", "entrynav-apps-most", path), F_OK) ? -1 : 1;
    return route.remembered > 0;
}

static void remember(void) {
    char path[256];
    const int fd = open(located("/tmp", "entrynav-apps-most", path), O_WRONLY | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (fd >= 0) close(fd);
    route.remembered = 1;
}

static void forget(void) {
    char path[256];
    unlink(located("/tmp", "entrynav-apps-most", path));
    route.remembered = -1;
}

void most_ethernet_result(int replied) {
    route.silent = replied ? 0 : route.silent + 1;
    if (replied && remembered()) forget();
}

int most_active(void) { return route.active; }
int most_remembered(void) { return remembered(); }
int most_lost(void) { return most.lost; }
int most_descriptor(void) { return fcntl(most.fd, F_DUPFD_CLOEXEC, 0); }

int most_route(int fd, unsigned tries, int (*gateway_answers)(int fd)) {
    if (fd < 0) ++route.silent;
    if (route.silent < (remembered() ? 1 : tries) || now_ms() < route.look_at) return fd;
    /* With the ignition off neither way answers. Once one does, the gateway is asked again: it is the faster one. */
    if (!most_open() || !most_engine_answers() || (fd >= 0 && gateway_answers(fd))) {
        most_close();
        route.look_at = now_ms() + LOOK_MS;
        route.remembered = -1; /* for this process: so that it also looks for a gateway that moved */
        return fd;
    }
    if (fd >= 0) close(fd);
    remember();
    route.active = 1;
    fputs("The gateway gives nothing: using MOST\n", stderr);
    return most_descriptor();
}
