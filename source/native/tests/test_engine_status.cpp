// Exercise the standard ID6 plugin's actual model updates, without a car or a worker.
#include "fake_bmw.h"
#include "engine_codes.cpp"
#include <assert.h>

static std::string model(unsigned id) {
    for (size_t i=fake_updates.size();i;--i)
        if (fake_updates[i-1].model==id) return fake_updates[i-1].text;
    assert(false);
    return "";
}

static void show(EngineCodes &app,const char *result,unsigned page=0) {
    fake_updates.clear();
    app.code_size_=strlen(result);
    assert(app.code_size_<sizeof app.code_result_);
    strcpy(app.code_result_,result);
    app.code_page_=page;
    app.renderCodes();
}

int main() {
    static char dispatcher[16], bundle[16];
    const bmw::Bundle &b=*reinterpret_cast<const bmw::Bundle*>(bundle);
    bmw::RHMIInterfaceVersion version={1};
    EngineCodes app(*reinterpret_cast<bmw::IDispatcher*>(dispatcher),
                    bmw::BasicString<char>("EngineCodes"),1,0,version,b,b);
    show(app,"DTC1 AF FF 4\nABC123  status 09\nABC124  status 08\nABC125  status 0C\nABC126  status 89\n");
    assert(model(80)=="4 matches | Scan AF | ECU FF  (1/2)");
    assert(model(81)=="ABC123  [0x09]" && model(91)=="Last test failed, Confirmed");
    assert(model(92)=="Confirmed" && model(93)=="Pending, Confirmed");
    assert(model(84)=="ABC126  [0x89]" && model(94)==model(91));
    app.nextCodes(bmw::Parcel());
    assert(model(81)=="ABC126  [0x89]" && model(91)=="Warning indicator requested");
    assert(model(82).empty() && model(92).empty());
    app.nextCodes(bmw::Parcel());
    assert(model(81)=="ABC123  [0x09]");
    // Bit 20 selects the record. Bit 40 is outside AF but the ECU supports it.
    show(app,"DTC1 AF FF 1\nABC123  status 60\n");
    assert(model(81)=="ABC123  [0x60]" && model(91)=="Failed since clear");
    assert(model(92)=="Test incomplete this cycle");
    show(app,"DTC1 AF 2F 1\nABC123  status 60\n");
    assert(model(80)=="1 match | Limited AF | ECU 2F");
    assert(model(91)=="Failed since clear" && model(92).empty());
    show(app,"DTC1 0C 04 0\n");
    assert(model(80)=="0 | Pending only");
    show(app,"DTC1 AF FF 0");
    assert(model(80)=="Invalid diagnostic result");
    show(app,"DTC1 AF FF 2\nABC123  status 08\n");
    assert(model(80)=="Incomplete diagnostic result" && model(81).empty());
    std::string capped="DTC1 AF FF 200\n";
    for (int i=0;i<128;++i) capped+="ABC123  status 08\n";
    capped+="More codes returned; first 128 shown\n";
    show(app,capped.c_str(),32);
    assert(model(91)=="More codes returned; first 128 shown");
    show(app,"DTC1 AF 08 1\nABC123  status 89\n");
    assert(model(91)=="Confirmed" && model(92).empty() && model(80)=="1 | Confirmed only");
    show(app,"DTC1 0C FF 1\nABC123  status 89\n");
    assert(model(80)=="1 | Pending/confirmed only" && model(92)=="Warning indicator requested");
    show(app,"DTC1 0C 0C 0\n");
    assert(model(80)=="Limited: no pending/confirmed codes" && model(81).empty());
    show(app,"DTC1 AF 00 0\n");
    assert(model(80)=="No scan flags supported (ECU 00)");
    show(app,"DTC1 AF FF 0\n");
    assert(model(80)=="0 matches | Scan AF | ECU FF");
    show(app,"Engine: 1 code\nABC123  status 09\n");
    assert(model(81)=="ABC123  [0x09]" && model(91)=="Description unavailable");
    show(app,"No valid code response\n");
    assert(model(80)=="No valid code response" && model(81).empty());
    show(app,"DTC1 AF FF 1\n02FF12  status 08\nMore codes may exist\n");
    assert(model(91)=="Confirmed" && model(92)==dme_code_description(0x02ff12));
    assert(model(93)=="More codes may exist");
    for (unsigned status=0;status<256;++status) {
        unsigned flags=status;
        char text[engine_status::width+1];
        while (flags) {
            unsigned before=flags;
            engine_status::next_flags(text,flags);
            assert(flags<before && strlen(text)<=engine_status::width);
        }
    }
    puts("EngineCodes: raw status, availability, coverage, descriptions and paging passed");
}
