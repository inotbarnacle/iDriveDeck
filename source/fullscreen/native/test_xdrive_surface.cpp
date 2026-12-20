/* Exercise the production companion with a recording Screen channel. */
#include "bmw_list.h"
#include "src/surface_protocol.h"
#include "gauge_core.h"
#include <stdio.h>
#include <string.h>

static surface_state frame;
static unsigned opens;
static uint64_t fixture_now() { return 1; }
#define bd_mono_ms fixture_now
#define ID6_SURFACE_SESSION_H
#define ID6_MENU_SURFACE 42
class SurfaceSession {
public:
    void reap() {}
    bool running() const { return opens!=0; }
    bool wide() const { return true; }
    bool open(const char*,uint64_t) { ++opens;return true; }
    void closeChannel() {}
    bool sendState(const surface_state& state,uint64_t) { frame=state;return true; }
};
#include "src/companion_surface.h"

static void show(CompanionSurface& screen,const std::string& text) {
    screen.update(50,text.c_str());
    assert(screen.poll(0x49443655u));
}

int main() {
    bmw::IDispatcher dispatcher;
    bmw::Bundle bundle;
    bmw::RHMIInterfaceVersion version={1};
    bmw::PluginApp app(dispatcher,bmw::BasicString<char>("ID6FullXDriveControl"),1,0,version,bundle,bundle);
    CompanionSurface screen;
    screen.bind(app,100);
    screen.update(51,"Mode unavailable");
    screen.update(52,"DSC_25 0F1F30 / LMV 0F1480");
    const std::string refusal="DSC_25 (F80, 0F1F30) is identified but not yet verified for control. Transfer case 0F1480. VIP unknown.";
    for (unsigned page=100;page<=102;++page) {
        screen.focus(page,true);
        show(screen,refusal);
        assert(frame.page==surface_xdrive && frame.launch_mode==page);
        assert(!strcmp(frame.xdrive.mode,"Mode unavailable"));
        assert(!strcmp(frame.xdrive.controller,"DSC_25 0F1F30 / LMV 0F1480"));
        assert(frame.xdrive.more[0][0] && std::string(frame.status)+" "+frame.xdrive.more[0]==refusal);
        assert(strstr(frame.xdrive.more[0],"VIP unknown."));
        show(screen,"No change sent.\r\nPark not confirmed.\nRead again.");
        assert(!strcmp(frame.status,"No change sent.") && !strcmp(frame.xdrive.more[0],"Park not confirmed."));
        assert(!strcmp(frame.xdrive.more[1],"Read again."));
        show(screen,"One\r\rThree");
        assert(!*frame.xdrive.more[0] && !strcmp(frame.xdrive.more[1],"Three"));
        show(screen,std::string(120,'W'));
        assert(frame.page==surface_xdrive);
        assert(std::string(frame.status)+frame.xdrive.more[0]+frame.xdrive.more[1]==std::string(120,'W'));
        show(screen,"One\nTwo\nThree\nFour");
        assert(frame.page==surface_xdrive && strstr(frame.xdrive.more[1],"Full status"));
        show(screen,std::string(4095,'i'));
        assert(frame.page==surface_xdrive && strstr(frame.xdrive.more[1],"Full status"));
        app.testAction(xdrive_status_select+page);
        assert(frame.selection==xdrive_status_select+page);
        screen.focus(page,false);
        assert(frame.page==surface_hidden);
        screen.focus(page,true);
        assert(frame.selection==xdrive_status_select+page);
        show(screen,std::string(95,'i'));
        assert(frame.page==surface_xdrive && strlen(frame.status)==95 && !*frame.xdrive.more[0]);
        show(screen,"Transfer case confirms AWD.");
        assert(!strcmp(frame.status,"Transfer case confirms AWD."));
        assert(!*frame.xdrive.more[0] && !*frame.xdrive.more[1]);
        show(screen,"UTF-8 \xc2\xb0");
        assert(frame.page==surface_xdrive && strstr(frame.xdrive.more[1],"Full status"));
        screen.focus(page,false);
        show(screen,"");
        assert(frame.page==surface_hidden);
    }
    // BACK from a confirmation also restores the request button on the main page.
    screen.focus(100,true);
    const companion_page *mainPage=companion_lookup(surface_xdrive,100);
    const unsigned request=companion_buttons[mainPage->first+1].select;
    app.testAction(request);
    screen.focus(100,false);
    screen.focus(101,true);
    assert(frame.selection==xdrive_status_select+101);
    screen.focus(101,false);
    screen.focus(100,true);
    assert(frame.selection==request);
    puts("xDrive fullscreen: status, confirmations, native overflow and recovery OK");
}
