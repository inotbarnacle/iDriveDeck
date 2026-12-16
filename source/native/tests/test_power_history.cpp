#include "power_history.h"
#include "sport_n57.h"
#include <assert.h>
#include <limits>
#include <unistd.h>

static PowerPoint point(uint64_t ms,double rpm=3000,double torque=500) {
    PowerPoint p={ms,rpm,torque,rpm*torque*6.283185307179586/60000};return p;
}

static void sport_source() {
    bd_frame frame;memset(&frame,0,sizeof frame);
    frame.sent_ms=10000;
    frame.valid=sportN57Signals();
    frame.value[BD_RPM]=3000;frame.value[BD_TORQUE]=500;frame.value[BD_POWER]=point(0).kw;
    frame.value[BD_BOOST]=14.5037738;frame.value[BD_OIL_TEMP]=80;frame.value[BD_COOLANT]=90;
    frame.age_ms[BD_RPM]=frame.age_ms[BD_TORQUE]=frame.age_ms[BD_POWER]=500;
    sport_frame display;memset(&display,0xff,sizeof display);
    assert(sportN57Frame(frame,10001,display));
    assert(display.rpm==3000 && display.torque_nm==500 && display.sample_ms[SPORT_SIG_RPM]==9500);
    assert(fabs(display.power_hp-point(0).kw/.7456998716)<.000001);
    assert(fabs(display.boost_bar-1)<.000001 && display.oil_temp_c==80 && display.coolant_c==90);
    assert(!(display.valid&((1u<<SPORT_SIG_OIL_PRESS)|(1u<<SPORT_SIG_GFORCE))));
    frame.age_ms[BD_RPM]=499;
    assert(sportN57Frame(frame,10001,display) && (display.valid&(1u<<SPORT_SIG_RPM)));
    assert(!(display.valid&(1u<<SPORT_SIG_TORQUE)) && display.power_hp==0);
    frame.age_ms[BD_RPM]=500;
    assert(sportN57Frame(frame,13000,display) && !(display.valid&(1u<<SPORT_SIG_RPM)));
    frame.valid=0;
    assert(sportN57Frame(frame,10001,display) && !display.valid && !display.rpm);
    char wire[BD_MAX_PACKET];const int length=bd_encode(&frame,wire,sizeof wire);
    bd_frame decoded;assert(length>0 && sportN57Packet(wire,length,10001,9999,decoded,display));
    assert(!sportN57Packet(wire,length,9999,0,decoded,display));
    assert(!sportN57Packet(wire,length,10001,10001,decoded,display));
    frame.demo=1;assert(!sportN57Frame(frame,10001,display));
}

int main() {
    sport_source();
    PowerHistory history;
    assert(history.push(point(1000)) && !history.push(point(1000)) && !history.push(point(999)));
    PowerPoint invalid=point(2000);invalid.rpm=std::numeric_limits<double>::quiet_NaN();
    assert(!history.push(invalid));
    invalid=point(2000);invalid.kw+=1;assert(!history.push(invalid));
    for(unsigned i=1;i<PowerHistory::Capacity;++i) assert(history.push(point(1000+i*250)));
    assert(!history.push(point(200000)) && history.size()==PowerHistory::Capacity);
    assert(history.at(0).ms==1000 && history.at(599).ms==150750);
    char path[]="/tmp/id6-power-history-XXXXXX";int fd=mkstemp(path);assert(fd>=0);close(fd);
    assert(history.save(path));PowerHistory restored;assert(restored.load(path));
    assert(restored.size()==history.size() && restored.at(0).ms==0);
    assert(restored.at(599).ms==history.at(599).ms-history.at(0).ms);
    FILE* file=fopen(path,"ab");assert(file);fputs("bad row\n",file);fclose(file);
    assert(!restored.load(path) && restored.size()==600);unlink(path);
    const char* invalidTimes[]={"4294967296","-1","18446744073709551616","0junk"};
    for(unsigned i=0;i<4;++i) {
        file=fopen(path,"wb");assert(file);
        fprintf(file,"elapsed_ms,rpm,torque_nm,power_kw\n%s,3000,500,157.079633\n",invalidTimes[i]);fclose(file);
        assert(!restored.load(path));
    }
    unlink(path);
    history.clear();assert(!history.save(path));
    bd_frame frame;memset(&frame,0,sizeof frame);frame.sent_ms=10000;
    const unsigned channels[]={BD_RPM,BD_TORQUE,BD_POWER};
    for(unsigned i=0;i<3;++i){frame.valid|=BD_BIT(channels[i]);frame.age_ms[channels[i]]=500;}
    frame.value[BD_RPM]=3000;frame.value[BD_TORQUE]=500;frame.value[BD_POWER]=point(0).kw;
    PowerPoint sample;
    assert(powerPointFromFrame(frame,10001,sample) && sample.ms==9500);
    frame.age_ms[BD_RPM]=499;assert(!powerPointFromFrame(frame,10001,sample));frame.age_ms[BD_RPM]=500;
    assert(!powerPointFromFrame(frame,13000,sample) && !powerPointFromFrame(frame,9999,sample));
    frame.demo=1;assert(!powerPointFromFrame(frame,10001,sample));
    puts("Power history: coherent N57 SportDeck conversion, bounded recording, CSV roundtrip/rejection OK");
}
