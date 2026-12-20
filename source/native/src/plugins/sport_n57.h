#ifndef ID6_SPORT_N57_H
#define ID6_SPORT_N57_H

#include "n57_dashboard_values.h"
#include "power_history.h"
#include "sport_frame.h"

inline bd_mask sportN57Signals() {
    return BD_BIT(BD_RPM)|BD_BIT(BD_TORQUE)|BD_BIT(BD_POWER)|
           BD_BIT(BD_BOOST)|BD_BIT(BD_OIL_TEMP)|BD_BIT(BD_COOLANT);
}

/* Convert only the verified pinned-N57 channels. Gasoline oil-pressure and
 * motion identifiers are not evidence for an N57, so those tiles stay blank. */
inline bool sportN57Frame(const bd_frame& frame, uint64_t now, sport_frame& out) {
    if (frame.demo || !frame.sent_ms || frame.sent_ms>now) return false;
    sport_frame next;
    memset(&next,0,sizeof next);
    next.sampled_ms=frame.sent_ms;
    const unsigned bd_channels[]={BD_RPM,BD_TORQUE,BD_OIL_TEMP,BD_COOLANT};
    const unsigned sport_channels[]={SPORT_SIG_RPM,SPORT_SIG_TORQUE,SPORT_SIG_OIL_TEMP,SPORT_SIG_COOLANT};
    double values[4]={0,0,0,0};
    for (unsigned i=0;i<4;++i) {
        double value=0;
        if (!n57DashboardValue(frame,bd_channels[i],now,value) ||
            frame.age_ms[bd_channels[i]]>=frame.sent_ms) continue;
        values[i]=value;
        next.valid|=1u<<sport_channels[i];
        next.sample_ms[sport_channels[i]]=frame.sent_ms-frame.age_ms[bd_channels[i]];
    }
    next.rpm=static_cast<unsigned>(values[0]+0.5);
    next.torque_nm=values[1];
    next.oil_temp_c=values[2];
    next.coolant_c=values[3];
    PowerPoint pair;
    if (powerPointFromFrame(frame,now,pair)) next.power_hp=pair.kw/.7456998716;
    else next.valid&=~(1u<<SPORT_SIG_TORQUE);
    const double boost=frame.value[BD_BOOST];
    if (bd_is_fresh(&frame,BD_BOOST,now-frame.sent_ms) && isfinite(boost) &&
        boost>=-87 && boost<=508 && frame.age_ms[BD_BOOST]<frame.sent_ms) {
        next.boost_bar=boost/14.5037738;
        next.valid|=1u<<SPORT_SIG_BOOST;
        next.sample_ms[SPORT_SIG_BOOST]=frame.sent_ms-frame.age_ms[BD_BOOST];
    }
    out=next;
    return true;
}

inline bool sportN57Packet(const char* bytes, size_t length, uint64_t now,
                           uint64_t previous, bd_frame& frame, sport_frame& out) {
    bd_frame candidate;
    sport_frame display;
    if (!n57DashboardPacket(bytes,length,now,previous,candidate) ||
        !sportN57Frame(candidate,now,display)) return false;
    frame=candidate;
    out=display;
    return true;
}

#endif
