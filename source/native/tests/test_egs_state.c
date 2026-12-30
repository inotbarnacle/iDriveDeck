/* The gearbox identification both temperature workers share (egs_state.h), one request at a time. */
#include "gauge_core.h"
#include "egs_state.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

enum { BUSY = 0x21, NOT_CORRECT_NOW = 0x22, NO_SUCH_DID = 0x31 };
static double c;

static struct egs_state fresh(void) {
    struct egs_state s;
    memset(&s, 0, sizeof s);
    return s;
}
#define ANSWER(s, data) egs_reply(s, data, sizeof data, 0, &c)
static int refusal(struct egs_state *s, unsigned nrc) { return egs_reply(s, 0, 0, nrc, &c); }
static void silence(struct egs_state *s, uint64_t now) { egs_no_reply(s, 1, now); }

int main(void) {
    static const unsigned char aisin[]={0x0f,0x1c,0x80}, double_clutch[]={0x0f,0x23,0x80}, zf[]={0x0f,0x14,0xb8};
    static const unsigned char unknown[]={0,0,0}, cut_off[]={0x0f,0x1c}, warm_da12[]={0,0x8e}, warm_403d[]={0x7d};
    static const unsigned char warm_40a0[]={0x01,0x54}, below_zero[]={0xff,0xd8}, no_reading[]={0xff}, too_long[]={0,0x7d};
    struct egs_state s;
    unsigned i, way;

    /* The MINI F56 six-speed automatic and seven-speed double clutch: their own DID, asked right after F150. */
    s=fresh(); c=0;
    assert(egs_due(&s,0) && !egs_absent(&s) && egs_did(&s)==0xF150);
    assert(ANSWER(&s,aisin)==EGS_ASK_NEXT && egs_did(&s)==0x403D);
    assert(ANSWER(&s,warm_403d)==EGS_CELSIUS && c==85 && egs_did(&s)==0x403D);
    c=-1;
    assert(ANSWER(&s,no_reading)==EGS_NOTHING && c==-1);
    s=fresh();
    assert(ANSWER(&s,double_clutch)==EGS_ASK_NEXT && egs_did(&s)==0x40A0);
    assert(ANSWER(&s,warm_40a0)==EGS_CELSIUS && c==85);
    assert(ANSWER(&s,below_zero)==EGS_CELSIUS && c==-10);

    /* An 8HP without a row, an unknown index, a refused F150 and a cut-off one: DA12 at once, and for good. */
    for (way=0;way<4;++way) {
        s=fresh();
        assert((way==0 ? ANSWER(&s,zf) : way==1 ? ANSWER(&s,unknown) : way==2 ? ANSWER(&s,cut_off) :
                refusal(&s,NO_SUCH_DID))==EGS_ASK_NEXT && egs_did(&s)==0xDA12);
        assert(ANSWER(&s,warm_da12)==EGS_CELSIUS && fabs(c-94)<1e-9 && egs_did(&s)==0xDA12);
        for (i=0;i<5;++i) {
            assert(refusal(&s,NO_SUCH_DID)==EGS_NOTHING && egs_did(&s)==0xDA12);
            silence(&s,1000*i);
            assert(egs_did(&s)==0xDA12 && egs_due(&s,1000*i) && !egs_absent(&s));
        }
    }

    /* A wrong row, refused or of another length: DA12 takes over the third time, in the same turn. */
    for (way=0;way<2;++way) {
        s=fresh(); c=-1;
        assert(ANSWER(&s,aisin)==EGS_ASK_NEXT);
        for (i=0;i<3;++i) {
            assert(egs_did(&s)==0x403D);
            assert((way ? ANSWER(&s,too_long) : refusal(&s,NO_SUCH_DID))==(i<2 ? EGS_NOTHING : EGS_ASK_NEXT) && c==-1);
        }
        assert(egs_did(&s)==0xDA12 && ANSWER(&s,warm_da12)==EGS_CELSIUS && egs_did(&s)==0xDA12);
    }
    /* One that is left unanswered: DA12 shows the gearbox is awake. Its value is not used before it took over. */
    s=fresh(); c=-1;
    assert(ANSWER(&s,aisin)==EGS_ASK_NEXT);
    for (i=0;i<2;++i) {
        assert(egs_did(&s)==0x403D);
        silence(&s,1000*i);
        assert(egs_did(&s)==0xDA12 && egs_due(&s,1000*i));
        assert(ANSWER(&s,warm_da12)==EGS_ASK_NEXT && c==-1);
    }
    silence(&s,3000);
    assert(egs_did(&s)==0xDA12 && ANSWER(&s,warm_da12)==EGS_CELSIUS && fabs(c-94)<1e-9 && egs_did(&s)==0xDA12);

    /* A lost, refused or "busy" reply, or no reading yet, never costs a gearbox its row, whatever DA12 says. */
    s=fresh();
    assert(ANSWER(&s,aisin)==EGS_ASK_NEXT);
    silence(&s,1000);
    assert(ANSWER(&s,warm_da12)==EGS_ASK_NEXT && egs_did(&s)==0x403D);
    assert(refusal(&s,NO_SUCH_DID)==EGS_NOTHING && egs_did(&s)==0x403D);
    for (i=0;i<20;++i) {
        assert(refusal(&s,i&1 ? BUSY : NOT_CORRECT_NOW)==EGS_NOTHING && egs_did(&s)==0x403D);
        assert(ANSWER(&s,no_reading)==EGS_NOTHING && egs_did(&s)==0x403D);
    }
    assert(ANSWER(&s,warm_403d)==EGS_CELSIUS && c==85);
    /* Once it gave a temperature nothing does. */
    for (i=0;i<5;++i) {
        assert(refusal(&s,NO_SUCH_DID)==EGS_NOTHING && ANSWER(&s,too_long)==EGS_NOTHING && egs_did(&s)==0x403D);
        silence(&s,1000*i);
        assert(egs_did(&s)==0x403D && egs_due(&s,1000*i));
    }
    /* A lost link or a gearbox that is off too says nothing about the row. */
    s=fresh();
    assert(ANSWER(&s,aisin)==EGS_ASK_NEXT);
    for (i=0;i<5;++i) { egs_no_reply(&s,0,1000*i); assert(egs_did(&s)==0x403D); }
    for (i=0;i<5;++i) {
        silence(&s,1000*i); assert(egs_did(&s)==0xDA12);
        silence(&s,1000*i); assert(egs_did(&s)==0x403D);
    }

    /* F150 went unanswered once: the gearbox is awake, so F150 again in the same turn, and nothing is lost. */
    for (way=0;way<2;++way) {
        s=fresh(); c=-1;
        egs_no_reply(&s,(int)way,1000);
        assert(egs_did(&s)==0xDA12 && egs_due(&s,1000));
        assert(ANSWER(&s,warm_da12)==EGS_ASK_NEXT && c==-1 && egs_did(&s)==0xF150);
        assert(ANSWER(&s,aisin)==EGS_ASK_NEXT && egs_did(&s)==0x403D);
        for (i=0;i<2;++i) assert(refusal(&s,NO_SUCH_DID)==EGS_NOTHING); /* the row still has its own three tries */
        assert(ANSWER(&s,warm_403d)==EGS_CELSIUS && c==85);
    }
    /* The same for "busy", but later. Three times is enough: DA12. */
    s=fresh();
    assert(refusal(&s,BUSY)==EGS_NOTHING && egs_did(&s)==0xF150);
    assert(refusal(&s,BUSY)==EGS_NOTHING && egs_did(&s)==0xF150);
    assert(ANSWER(&s,double_clutch)==EGS_ASK_NEXT && egs_did(&s)==0x40A0);
    s=fresh();
    for (i=0;i<3;++i) {
        assert(egs_did(&s)==0xF150);
        assert(refusal(&s,BUSY)==(i<2 ? EGS_NOTHING : EGS_ASK_NEXT));
    }
    assert(egs_did(&s)==0xDA12 && ANSWER(&s,warm_da12)==EGS_CELSIUS);
    /* A gearbox that ignores F150 altogether, and gives DA12 or refuses that as well. */
    for (way=0;way<2;++way) {
        s=fresh(); c=-1;
        for (i=0;i<3;++i) {
            assert(egs_did(&s)==0xF150);
            silence(&s,1000*i);
            assert(egs_did(&s)==0xDA12 && c==-1);
            assert((way ? refusal(&s,NO_SUCH_DID) : ANSWER(&s,warm_da12))==
                   (i<2 ? EGS_ASK_NEXT : way ? EGS_NOTHING : EGS_CELSIUS));
        }
        assert(egs_did(&s)==0xDA12);
        for (i=0;i<9;++i) silence(&s,1000*i);
        assert(!egs_absent(&s) && egs_due(&s,9000) && egs_did(&s)==0xDA12); /* it replied before */
    }

    /* A manual gearbox: three requests without a reply, then after 10, 20 and 40 seconds, and then one a minute. */
    s=fresh();
    silence(&s,1000); assert(egs_did(&s)==0xDA12 && egs_due(&s,1000));
    silence(&s,2000); assert(egs_did(&s)==0xF150 && egs_due(&s,2000) && !egs_absent(&s));
    {
        static const unsigned pauses[]={10000,20000,40000,60000,60000,60000};
        uint64_t now=3000;
        for (i=0;i<sizeof pauses/sizeof *pauses;++i) {
            silence(&s,now);
            assert(egs_absent(&s) && !egs_due(&s,now+pauses[i]-1) && egs_due(&s,now+pauses[i]));
            now+=pauses[i];
        }
    }
    /* A gearbox computer that wakes up later is used after all, whichever request it answers first. */
    for (way=0;way<2;++way) {
        struct egs_state late=s;
        if ((egs_did(&late)==0xF150)==(int)way) silence(&late,500000);
        if (egs_did(&late)==0xDA12) assert(ANSWER(&late,warm_da12)==EGS_ASK_NEXT && egs_did(&late)==0xF150);
        assert(ANSWER(&late,aisin)==EGS_ASK_NEXT && !egs_absent(&late) && egs_due(&late,0) && egs_did(&late)==0x403D);
    }

    /* A sleeping car or a lost link says nothing about the gearbox. */
    s=fresh();
    for (i=0;i<20;++i) egs_no_reply(&s,0,1000*i);
    assert(!egs_absent(&s) && egs_due(&s,0));

    puts("Gearbox: identification, fallback, back-off and manual gearbox passed.");
    return 0;
}
