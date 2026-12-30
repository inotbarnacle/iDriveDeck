/* A stand-in for the head unit's MOST library (src/ports/vmost_abi.h), for test_most.py. It passes each message to
 * SimulatedMost (simulated_car.py) and back, through the socket that vmostd has on a car. Where the car's library would
 * never return or would abort the process, this one does too. */
#define _POSIX_C_SOURCE 200809L
#include "../src/ports/vmost_abi.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

enum { NOT_CONNECTED = 26, HEADER = 11 };
int connected;
static int service = -1, used;
static void (*callback)(const struct vmost_message *, void *);
static void *callback_user;

int vmostConnect(void (*received)(const struct vmost_message *, void *), void *user, uint8_t glib_loop) {
    struct sockaddr_un address;
    const char *directory = getenv("ENTRYNAV_APPS_MOST");
    char welcome;
    if (used || glib_loop) abort(); /* for a second connection the car's has to be loaded again */
    used = 1;
    memset(&address, 0, sizeof address);
    address.sun_family = AF_UNIX;
    snprintf(address.sun_path, sizeof address.sun_path, "%s/vmost_sockstream", directory ? directory : "/var/run");
    service = socket(AF_UNIX, SOCK_STREAM, 0);
    while (connect(service, (struct sockaddr *)&address, sizeof address) < 0) sleep(1);
    if (recv(service, &welcome, 1, 0) != 1) return close(service), 1;
    callback = received;
    callback_user = user;
    connected = 1;
    return 0;
}

int vmostDisconnect(void) {
    if (!connected) abort();
    connected = 0;
    return close(service);
}

static int broke(void) {
    vmostDisconnect();
    return 1;
}

/* [kind] [function block] [instance] [function:2] [operation:4] [length:2] and the data. */
static int give(char kind, uint8_t fblock, uint8_t instance, uint16_t function, uint32_t operation,
                const uint8_t *data, uint16_t length) {
    uint8_t message[HEADER + 4096] = {(uint8_t)kind, fblock, instance, (uint8_t)(function >> 8), (uint8_t)function,
        (uint8_t)(operation >> 24), (uint8_t)(operation >> 16), (uint8_t)(operation >> 8), (uint8_t)operation,
        (uint8_t)(length >> 8), (uint8_t)length};
    if (length > 4096) abort();
    if (length) memcpy(message + HEADER, data, length);
    return send(service, message, HEADER + (size_t)length, 0) == HEADER + length ? 0 : broke();
}

int vmostFblockShadowRegister(uint8_t fblock, uint8_t instance) {
    if (!connected) abort();
    return give('R', fblock, instance, 0, 0, 0, 0);
}

int vmostFblockShadowDeregister(uint8_t fblock, uint8_t instance) {
    if (!connected) abort();
    return give('D', fblock, instance, 0, 0, 0, 0);
}

int vmostMostMsgSend(struct vmost_message *m) {
    if (!connected) return NOT_CONNECTED;
    if (m->device != VMOST_ANY_DEVICE || m->channel) abort();
    return give('M', m->fblock, m->instance, m->function, m->operation, m->data, m->length);
}

int vmostFileDescriptorGet(int *fd) {
    *fd = service;
    return connected ? 0 : NOT_CONNECTED;
}

int vmostProcessMessages(void) {
    static uint8_t data[65536];
    uint8_t h[HEADER];
    struct vmost_message m;
    if (!connected) return NOT_CONNECTED;
    if (recv(service, h, HEADER, MSG_WAITALL) != HEADER) return broke();
    memset(&m, 0, sizeof m);
    m.fblock = h[1];
    m.instance = h[2];
    m.function = (uint16_t)(h[3] << 8 | h[4]);
    m.operation = (uint32_t)h[5] << 24 | (uint32_t)h[6] << 16 | (uint32_t)h[7] << 8 | h[8];
    m.length = (uint16_t)(h[9] << 8 | h[10]);
    m.data = data;
    if (m.length && recv(service, data, m.length, MSG_WAITALL) != m.length) return broke();
    callback(&m, callback_user);
    return 0;
}
