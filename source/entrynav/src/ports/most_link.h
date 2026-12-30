/* Requests to the engine and gearbox computers through the head unit's MOST service, for a car whose gateway cannot
 * be reached over Ethernet from the head unit, like a MINI once the ENET cable is unplugged. The NBT Evo apps send the
 * same messages through another library. One link per process, used from one thread. */
#ifndef MOST_LINK_H
#define MOST_LINK_H

#include <signal.h>

/* Once *running reads 0, a request stops waiting. */
void most_set_running(const volatile sig_atomic_t *running);

/* ---- choosing the route: Ethernet as long as it answers ---- */

/* The result of each request over Ethernet: replied is 0 when nothing came back. */
void most_ethernet_result(int replied);
/* fd is a new connection to the gateway, or -1 when there is none. Returns it, or a descriptor that stands for MOST
 * when Ethernet gave nothing `tries` times in a row and the engine computer answers over MOST but not on fd.
 * gateway_answers asks it on fd. Once MOST worked since the head unit started, one failure is enough.
 * From then on most_active() is 1, most_exchange() is to be used, and closing the descriptor ends nothing. */
int most_route(int fd, unsigned tries, int (*gateway_answers)(int fd));
int most_active(void);
int most_remembered(void);
int most_descriptor(void);         /* a new one for the active link */
int most_lost(void);               /* the link broke. Only a new process can open another. */
int most_end(void);                /* closes the link at the end of a process: its exit status, 1 when the link broke */

/* ---- the link itself ---- */

int most_open(void);               /* 1 when the link is up. It says nothing about the car's computers. */
/* The reply's length, -1 without a reply, or -2 for a negative reply with its code in *negative. */
int most_exchange(unsigned ecu, const unsigned char *uds, unsigned n, const unsigned char *prefix, unsigned pn,
                  unsigned char *reply, unsigned cap, unsigned timeout_ms, unsigned *negative);
int most_engine_answers(void);     /* asks for the list of standard readings (OBD 01 00) */
void most_close(void);

#endif
