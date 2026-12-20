#ifndef ID6_LIBRARY_BOOST_LAYOUT_H
#define ID6_LIBRARY_BOOST_LAYOUT_H

#include "boost_preferences.h"
#include "boostdeck_assignments.h"
#include <string.h>

struct BoostLayout {
    unsigned char signal[2][9];
    bool diesel,hideEmissions;

    BoostLayout() : diesel(false),hideEmissions(false) {
        static const unsigned char defaults[] = {
            BD_BOOST, BD_LOAD, BD_RPM, BD_IAT, BD_TRANS, BD_RAIL, BD_MAF, BD_COOLANT, BD_MAP
        };
        for (unsigned i=0; i<9; ++i) signal[0][i]=static_cast<unsigned char>(i);
        memcpy(signal[1],defaults,sizeof defaults);
    }

    bool load(const char* path) {
        unsigned char candidate[2][kBoostDeckSlots];
        bool profile,hidden;
        if (!loadBoostDeckAssignments(path,candidate,profile,hidden)) return false;
        memcpy(signal,candidate,sizeof signal);
        diesel=profile;
        hideEmissions=hidden;
        return true;
    }

    bool save(const char* path) const {
        return saveBoostDeckAssignments(path,signal,diesel,hideEmissions);
    }
};
#endif
