/* The head unit's MOST client library, libvmostclient.so.1, which talks to its MOST service, vmostd. It is loaded at
 * run time, and nothing of BMW's is included. The functions and the message are the ones that CarPlayDeck's hud_bridge
 * uses. How they behave is known from other EntryNav2 projects that use them on cars (EntryNav2-Android-Auto, MINIStats
 * and the MINI fork of iDriveDeck), whose code is not used here:
 *   int vmostConnect(void (*received)(const struct vmost_message *, void *user), void *user, uint8_t glib_loop)
 *     Without vmostd's socket it never returns.
 *   int vmostFileDescriptorGet(int *fd); int vmostProcessMessages(void)
 *     To poll, and to have the messages that are there handed to received().
 *   int vmostFblockShadowRegister(uint8_t fblock, uint8_t instance); int vmostFblockShadowDeregister(same)
 *     To get that function block's messages.
 *   int vmostMostMsgSend(struct vmost_message *); int vmostDisconnect(void)
 *   int connected
 *     1 while connected. A failed read or write disconnects, and to disconnect or (de)register after that aborts.
 * The functions return 0 when they worked. */
#ifndef VMOST_ABI_H
#define VMOST_ABI_H

#include <stdint.h>

struct vmost_message {
    uint16_t device;              /* VMOST_ANY_DEVICE: vmostd looks up which device has the function block */
    uint8_t fblock, instance;
    uint16_t function, unused1;
    uint32_t operation;
    uint16_t length, unused2;
    const uint8_t *data;
    uint32_t channel;             /* 0: a single message */
};
enum { VMOST_ANY_DEVICE = 0xffff, VMOST_SET = 0x0, VMOST_STATUS = 0xc };
#ifdef __arm__
typedef char vmost_message_is_24_bytes[sizeof(struct vmost_message) == 24 ? 1 : -1];
#endif

#endif
