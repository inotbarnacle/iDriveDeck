/* Which transmission-temperature read fits this car's gearbox computer (EGS, 0x18), and whether the car has one.
 * No I/O here: the BoostDeck and WarmDeck workers send the request egs_did() names and report what came back.
 * Keep one state per process: WarmDeck opens a new connection every second, and what the EGS said stays true.
 *
 * The EGS is asked for its index (22 F150) first. A gearbox with a row in egs_signal_table.h is read with that row,
 * any other with DA12. An EGS may ignore F150 and still answer DA12, and hardly any row has been read on a car, so
 * DA12 takes over from either after it gave nothing three times in a row. Only an EGS that is awake counts: an
 * unanswered request is followed by DA12, and any reply to that proves it. DA12 may mean something else on a gearbox
 * with a row, so its value is not used before it took over. A row that ever gave a temperature stays.
 *
 * A manual gearbox has no EGS. An unanswered request holds up every other reading for its whole timeout, so an EGS
 * that never replied to three requests in a row, while the engine computer did reply in between, counts as not
 * fitted and is asked less and less often, down to once a minute. An EGS that replied before is never given up on.
 *
 * Include gauge_core.h first (EntryNav2 has two versions of it, and this header fits both). */
#ifndef EGS_STATE_H
#define EGS_STATE_H
#include "egs_signal_table.h"
#include "f150_table.h"
#include <stddef.h>
#include <stdint.h>

enum { EGS_ECU = 0x18, EGS_INDEX_DID = 0xF150, EGS_DEFAULT_DID = 0xDA12,
       EGS_TRIES = 3, EGS_FIRST_PAUSE_MS = 10000, EGS_LAST_PAUSE_MS = 60000 };

/* What egs_reply() makes of a reply: no temperature, a temperature, or request the new egs_did() at once. */
enum { EGS_NOTHING, EGS_CELSIUS, EGS_ASK_NEXT };

struct egs_state {
    const struct egs_signal_slot *slot; /* this gearbox's own row, or 0 for DA12 */
    unsigned char replied;              /* the EGS answered something, even a refusal */
    unsigned char settled;              /* F150 is not asked any more */
    unsigned char slot_works;           /* the own row gave a temperature */
    unsigned char probe;                /* F150 or the own DID just went unanswered: DA12 tells if the EGS is awake */
    unsigned char misses;               /* times in a row an EGS that is awake gave nothing for F150 or the own DID */
    unsigned char silent;               /* requests in a row without a reply, for an EGS that never replied */
    uint64_t retry_at;                  /* no request before this */
};

/* Refusals that stay the same however often the request is repeated, unlike "busy" or "conditions not correct". */
static inline int uds_refused_for_good(unsigned nrc) {
    return nrc == 0x11 || nrc == 0x12 || nrc == 0x13 || nrc == 0x31 || nrc == 0x33 || nrc == 0x7E || nrc == 0x7F;
}

static inline int egs_due(const struct egs_state *s, uint64_t now) { return now >= s->retry_at; }
static inline int egs_absent(const struct egs_state *s) { return !s->replied && s->silent >= EGS_TRIES; }

/* The DID to request from the EGS now: F150, or the transmission temperature. */
static inline unsigned egs_did(const struct egs_state *s) {
    if (s->probe) return EGS_DEFAULT_DID;
    if (!s->settled) return EGS_INDEX_DID;
    return s->slot ? s->slot->did : EGS_DEFAULT_DID;
}

/* Returns 1 when this was the last try and DA12 took over. */
static inline int egs_miss(struct egs_state *s) {
    if (++s->misses < EGS_TRIES) return 0;
    s->slot = 0;
    s->settled = 1;
    return 1;
}

/* The EGS replied to egs_did(): size bytes of data after 62 and the DID, or a refusal (its NRC, and size 0). */
static inline int egs_reply(struct egs_state *s, const unsigned char *data, size_t size, unsigned nrc,
                            double *celsius) {
    const struct egs_signal_slot *slot = s->slot;
    const int probe = s->probe, busy = nrc && !uds_refused_for_good(nrc);
    s->replied = 1;
    s->silent = s->probe = 0;
    s->retry_at = 0;
    if (probe) {
        if (!egs_miss(s)) return EGS_ASK_NEXT;
        slot = 0;
    } else if (!s->settled) {
        const struct egs_sgbd_row *row;
        if (busy) return egs_miss(s) ? EGS_ASK_NEXT : EGS_NOTHING;
        row = size < 3 ? 0 : egs_signal_row(f150_sgbd(EGS_ECU,
            ((unsigned)data[size-3] << 16) | ((unsigned)data[size-2] << 8) | data[size-1]));
        if (row && row->trans_temp.present) s->slot = &row->trans_temp;
        s->settled = 1;
        s->misses = 0;
        return EGS_ASK_NEXT;
    }
    if (!slot) return size && bd_decode_did(EGS_DEFAULT_DID, data, size, celsius) ? EGS_CELSIUS : EGS_NOTHING;
    if (size == slot->width) { /* the right DID, even while it has no reading yet */
        s->misses = 0;
        if (!bd_decode_scaled(slot->width, slot->is_signed, data, size, slot->mul, slot->div, slot->add, slot->lo,
                              slot->hi, celsius)) return EGS_NOTHING;
        s->slot_works = 1;
        return EGS_CELSIUS;
    }
    return !busy && !s->slot_works && egs_miss(s) ? EGS_ASK_NEXT : EGS_NOTHING;
}

/* No reply to egs_did(). engine_replied: the engine computer answered since the previous EGS request, so this is the
 * gearbox's own silence, and not a sleeping car or a lost link. */
static inline void egs_no_reply(struct egs_state *s, int engine_replied, uint64_t now) {
    unsigned pause;
    s->probe = !s->probe && (!s->settled || (s->slot && !s->slot_works && engine_replied));
    if (!engine_replied || s->replied) return;
    if (s->silent < EGS_TRIES + 3) ++s->silent;
    if (s->silent < EGS_TRIES) return;
    pause = (unsigned)EGS_FIRST_PAUSE_MS << (s->silent - EGS_TRIES);
    s->retry_at = now + (pause < EGS_LAST_PAUSE_MS ? pause : EGS_LAST_PAUSE_MS);
}

#endif
