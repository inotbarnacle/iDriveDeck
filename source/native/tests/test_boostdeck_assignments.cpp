#include "boostdeck_assignments.h"
#include "../../fullscreen/native/src/boost_layout.h"
#include <assert.h>
#include <unistd.h>

int main() {
    char path[]="/tmp/boost-assign-XXXXXX";
    int fd=mkstemp(path);assert(fd>=0);close(fd);
    unsigned char signals[2][kBoostDeckSlots];bool diesel,hidden;
    loadBoostDeckAssignments("/not-present",signals,diesel,hidden,true);
    assert(!diesel && !hidden && signals[1][1]==BD_TORQUE);
    unsigned char b4[59]={'B',4,1,1,1};
    for (unsigned p=0;p<2;++p) for (unsigned page=0;page<3;++page)
        for (unsigned i=0;i<9;++i) b4[5+(p*3+page)*9+i]=static_cast<unsigned char>(page==1 ? BD_REL_TORQUE_DDE : BD_RPM);
    assert(savePersistentBytes(path,b4,sizeof b4));
    loadBoostDeckAssignments(path,signals,diesel,hidden,true);
    assert(diesel && hidden && signals[1][8]==BD_REL_TORQUE_DDE);
    assert(boostDeckSelectionMask(signals[1],true,false,true)==BD_BIT(BD_REL_TORQUE_DDE));
    assert(saveBoostDeckAssignments(path,signals,diesel,hidden));
    unsigned char bytes[22];FILE* f=fopen(path,"rb");
    assert(f && fread(bytes,1,sizeof bytes,f)==sizeof bytes && fgetc(f)==EOF);fclose(f);
    assert(bytes[1]==5);
    loadBoostDeckAssignments(path,signals,diesel,hidden,true);
    assert(diesel && hidden && signals[1][8]==BD_REL_TORQUE_DDE);
    b4[4]=3;assert(savePersistentBytes(path,b4,sizeof b4));
    loadBoostDeckAssignments(path,signals,diesel,hidden,true);
    assert(!diesel && !hidden && signals[1][1]==BD_TORQUE);
    signals[0][0]=BD_LOAD;signals[1][0]=BD_LOAD;
    assert(migrateN57EngineLoad(signals) && signals[0][0]==BD_LOAD && signals[1][0]==BD_TORQUE);
    assert(boostDeckSignalHidden(BD_LOAD,true,false,true));
    assert(!boostDeckSignalHidden(BD_LOAD,false,false,true));
    assert(boostDeckSignalHidden(BD_ADBLUE,true,true,true));
    assert(!boostDeckSignalHidden(BD_ADBLUE,true,false,true));
    for (unsigned version=1;version<=3;++version) {
        unsigned char legacy[25]={'B',static_cast<unsigned char>(version),1,1};
        const unsigned offset=version==3 ? 4 : 3,stride=version==1 ? 11 : 9;
        const size_t length=offset+2*stride;
        for (unsigned p=0;p<2;++p) for (unsigned i=0;i<stride;++i)
            legacy[offset+p*stride+i]=static_cast<unsigned char>(i==0 ? BD_BATTERY : BD_RPM);
        assert(savePersistentBytes(path,legacy,length));
        loadBoostDeckAssignments(path,signals,diesel,hidden,true);
        assert(diesel && hidden==(version==3) && signals[1][0]==BD_BATTERY);
        assert(savePersistentBytes(path,legacy,length-1));
        loadBoostDeckAssignments(path,signals,diesel,hidden,true);
        assert(!diesel && !hidden && signals[1][0]==BD_BOOST);
    }
    /* Upstream B1/B2 appended intercooler coolant at 31, independently of
     * whether this car later acquires an N57 pin. Persist it as the new IC ID. */
    for (unsigned version=1;version<=2;++version) {
        unsigned char legacy[25]={'B',static_cast<unsigned char>(version),1};
        const unsigned stride=version==1 ? 11 : 9;
        const size_t length=3+2*stride;
        for (unsigned p=0;p<2;++p) for (unsigned i=0;i<stride;++i)
            legacy[3+p*stride+i]=static_cast<unsigned char>(i==0 ? 31 : BD_RPM);
        assert(savePersistentBytes(path,legacy,length));
        assert(loadBoostDeckAssignments(path,signals,diesel,hidden,true));
        assert(signals[0][0]==BD_IC_COOLANT && signals[1][0]==BD_IC_COOLANT);
        BoostLayout fullscreen;
        assert(fullscreen.load(path));
        assert(fullscreen.signal[0][0]==BD_IC_COOLANT && fullscreen.signal[1][0]==BD_IC_COOLANT);
        assert(fullscreen.save(path));
        assert(loadBoostDeckAssignments(path,signals,diesel,hidden));
        assert(signals[0][0]==BD_IC_COOLANT && signals[1][0]==BD_IC_COOLANT);
        legacy[3]=32;assert(savePersistentBytes(path,legacy,length));
        assert(!loadBoostDeckAssignments(path,signals,diesel,hidden));
        assert(!fullscreen.load(path) && fullscreen.signal[0][0]==BD_IC_COOLANT);
    }
    /* The N57 fork introduced DPF 31 together with B3. B3/B4/B5 must not
     * be reinterpreted as upstream IC, including fullscreen read/save. */
    for (unsigned version=3;version<=5;++version) {
        unsigned char saved[59]={'B',static_cast<unsigned char>(version),1,1,0};
        const unsigned offset=version==4 ? 5 : 4,pages=version==4 ? 3 : 1;
        const size_t length=offset+2*pages*kBoostDeckSlots;
        for (unsigned i=offset;i<length;++i) saved[i]=BD_DPF_SOOT;
        assert(savePersistentBytes(path,saved,length));
        assert(loadBoostDeckAssignments(path,signals,diesel,hidden,true));
        assert(diesel && hidden && signals[0][0]==BD_DPF_SOOT && signals[1][0]==BD_DPF_SOOT);
        BoostLayout fullscreen;
        assert(fullscreen.load(path) && fullscreen.hideEmissions);
        assert(fullscreen.signal[0][0]==BD_DPF_SOOT && fullscreen.signal[1][0]==BD_DPF_SOOT);
        assert(fullscreen.save(path));
        assert(loadBoostDeckAssignments(path,signals,diesel,hidden));
        assert(diesel && hidden && signals[0][0]==BD_DPF_SOOT && signals[1][0]==BD_DPF_SOOT);
    }
    assert(unlink(path)==0);
    puts("BoostDeck settings: B1/B2 IC migration, B3-B5 DPF and fullscreen roundtrips, B4 startup migration and N57 availability OK");
}
