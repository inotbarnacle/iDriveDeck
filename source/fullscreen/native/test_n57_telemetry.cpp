// Exercise the full-screen plugin without starting a diagnostic worker or renderer.
#include <assert.h>
#include <stdio.h>
#define ID6_PLUGIN_NAME "ID6FullShiftDeck"
#define ID6_ENTRY_PAGE surface_shift
#include "src/library.cpp"

static int profile;
extern "C" int n57_settings(unsigned* index) {
    *index=profile==1 ? 0x010203u : 0u;
    return profile;
}

static void openPage(ID6LibraryLab& app, unsigned page, int setting) {
    profile=setting;
    app.focusPage(page,true);
    app.cds_.poll(UINT64_MAX);
    assert(app.cds.empty()==(profile!=0));
    // Even a late callback from a previous subscription cannot fill pinned fields.
    app.cds_.apply(CdsFallback::ENGINE_RPM,"{\"RPMSpeed\":1700}",1000);
    app.cds_.apply(CdsFallback::ROAD_SPEED,"{\"speedActual\":62}",1000);
    app.renderNativeOnly(1000);
}

int main() {
    bmw::IDispatcher dispatcher;
    bmw::Bundle bundle;
    bmw::RHMIInterfaceVersion version={1};
    ID6LibraryLab app(dispatcher,bmw::BasicString<char>(ID6_PLUGIN_NAME),1,0,version,bundle,bundle);
    assert(app.onInit());
    app.boostLayout_.diesel=true;
    for (int setting=-1;setting<=1;++setting) {
        openPage(app,boost,setting);
        assert((app.texts[1402].find("1700")!=std::string::npos)==(setting==0));
        if (setting==1) {
            assert(app.boostLayout_.signal[1][1]==BD_TORQUE);
            app.boostPrefs_.choice[BOOST_PRESSURE]=2;
            bd_frame data={};
            data.sent_ms=1000;
            data.valid=BD_BIT(BD_RAIL);
            data.value[BD_RAIL]=1800;
            assert(app.renderBoost(&data,1000));
            assert(app.texts[1405]=="180.0 MPa" && app.boostLevels_[5]==900);
            app.boostLayout_.hideEmissions=true;
            app.refreshBoostSettings();
            assert(app.properties[std::make_pair(3000u+BD_ADBLUE,3u)]==0u);
            assert(app.properties[std::make_pair(3000u+BD_TORQUE,3u)]==1u);
        }
        openPage(app,shift,setting);
        assert(app.texts[1420]==(setting==0 ? "62 km/h" : "--"));
        assert(app.texts[1421]==(setting==0 ? "1700 rpm" : "--"));
        assert(app.properties[std::make_pair(3700u,3u)]==unsigned(setting==0));
        assert(app.properties[std::make_pair(3731u,3u)]==unsigned(setting==1));
        if (setting==1) assert(app.texts[1883]=="Warning 4600 / strong 4800 RPM");
        drive_frame legacy={1050,2500,45};
        app.render(reinterpret_cast<const char*>(&legacy),sizeof legacy,1050);
        assert(app.texts[1421]==(setting==0 ? "2500 rpm" : "--"));
        drive_n57_frame dde={DRIVE_N57_MAGIC,1100,1840,42560};
        app.render(reinterpret_cast<const char*>(&dde),sizeof dde,1100);
        assert(app.texts[1421]==(setting==1 ? "1840 rpm" : setting==0 ? "2500 rpm" : "--"));
        if (setting==1) {
            assert(app.texts[1420]=="43 km/h");
            dde.rpm=2000;dde.sampled_ms=1099;
            app.render(reinterpret_cast<const char*>(&dde),sizeof dde,1100);
            dde.sampled_ms=1150;
            app.render(reinterpret_cast<const char*>(&dde),sizeof dde,2000);
            assert(app.texts[1421]=="1840 rpm");
        }
        openPage(app,launchPage,setting);
        assert(app.texts[1520]==(setting==0 ? "62 km/h" : "--"));
        if (setting==1) {
            dde.sampled_ms=1050;dde.mkph=0;
            app.render(reinterpret_cast<const char*>(&dde),sizeof dde,1050);
            assert(app.timer_.state==LT_ARMED);
            dde.sampled_ms=1100;dde.mkph=5;
            app.render(reinterpret_cast<const char*>(&dde),sizeof dde,1100);
            assert(app.timer_.state==LT_RUNNING && app.timer_.last_mkph==5);
            dde.sampled_ms+=DRIVE_STALE_MS;dde.mkph=20000;
            app.render(reinterpret_cast<const char*>(&dde),sizeof dde,dde.sampled_ms);
            assert(app.timer_.state==LT_ABORTED);
        }
    }
    assert(app.onFinalize());
    puts("Full-screen Boost/Shift/Launch: pinned DDE, fractional speed, stale gap and generic CDS OK");
}
