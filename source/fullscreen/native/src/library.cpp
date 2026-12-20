#include "plugin_factory.h"
#include "diagnostic_gateway.h"
#include "diagnostic_worker.h"
#include "dct_settings.h"
#include "warm_units.h"
#include "drive_frame.h"
#include "boost_layout.h"
#include "boost_files.h"
#include "boost_settings_assets.h"
#include "gauge_core.h"
#include "n57.h"
#include "boost_rail_scale.h"
#include "shift_window.h"
#include "warm_frame.h"
#include "road_jet_frame.h"
#include "launch_records.h"
#include "surface_session.h"
#include "../../../entrynav/src/cds_fallback.h"
#include <arpa/inet.h>
#include <stdio.h>
#include <sys/socket.h>
#include <sys/wait.h>

namespace {
enum { boost = surface_boost, shift = surface_shift, mhd = surface_mhd, codes = surface_codes,
       road = surface_road, beamer = surface_beamer, launchPage = surface_launch,
       warm = surface_warm, home = surface_home,
       updates = surface_updates, systemPage = surface_system,
       updateConfirm = surface_update_confirm, installConfirm = surface_install_confirm, inactive = surface_hidden,
       boostSettings, shiftSettings, codesConfirm, poll_key = 0x4944364cu };
enum { live_poll_ms = 16, working_poll_ms = 40, idle_poll_ms = 100 };
const unsigned kEntryPage = ID6_ENTRY_PAGE;
enum { shift_target_min=6000, shift_target_step=100, shift_target_count=21 };
const char kShiftPreferences[] = "/var/opt/hmi/data/ID5/ID6FullShiftDeck.prefs";
const char kShiftWindow[] = ID6_BOOST_DATA_DIR "ShiftDeck.n57.window.prefs";
const char kRailScale[] = ID6_BOOST_DATA_DIR "BoostDeck.rail-scale";
enum { engineProfile=BOOST_SETTING_COUNT, railScale, emissions };
const char kLaunchPreferences[] = "/var/opt/hmi/data/ID5/ID6LibraryLab.launch.prefs";
const char kBoostPrefs[] = ID6_BOOST_PREFS;
const char kBoostLayout[] = ID6_BOOST_LAYOUT;
const unsigned kAlertSignals[] = {BD_COOLANT, BD_OIL_TEMP, BD_OIL};
const char kRoot[] = "/var/opt/hmi/data/ID5/Plugins/ID6LibraryLab";
const char *worker(unsigned page) {
    switch (page) {
        case road: return "road-jet-qnx";
        case boost: return "boostdeck-collector-qnx";
        case shift: case launchPage: return "shift-deck-qnx";
        default: return "warmdeck-collector-qnx";
    }
}
unsigned port(unsigned page) {
    if (page == road) return ROAD_JET_PORT;
    return page == boost ? 42910u : page == shift ? 42911u : page == launchPage ? 42913u : 42912u;
}
unsigned fields(unsigned page) {
    return page == boost ? 9u : page == shift ? 2u : page == launchPage ? 5u : 3u;
}
bool usbPage(unsigned page) { return page == updates || page == updateConfirm || page == installConfirm; }
bool usesWorker(unsigned page) { return page == boost || page == shift || page == launchPage || page == warm || page == road; }
bool fresh(uint64_t now, uint64_t sample, unsigned age) {
    return sample && sample <= now && now - sample <= age;
}
}

class ID6LibraryLab : public bmw::PluginApp {
    unsigned page_, workerPage_;
    int socket_;
    pid_t child_;
    bool queued_, childStopping_, received_, telemetryFailed_;
    uint64_t lastPacket_;
    CdsFallback cds_;
    bool cdsLaunch_;
    int n57Setting_;
    char last_[9][surface_text_size];
    char surfaceStatus_[96];
    BoostPreferences boostPrefs_;
    BoostLayout boostLayout_;
    BoostRailScale railScale_;
    ShiftWindow window_;
    BoostAlerts boostAlerts_;
    uint16_t boostLevels_[9];
    unsigned boostSlot_;
    pid_t tone_;
    uint64_t lastTone_;
    SurfaceSession surface_;
    unsigned shiftTarget_;
    bool shiftMph_;
    bool warmFahrenheit_;
    launch_timer timer_;
    lt_mode launchMode_;
    LaunchRecords records_;
    bool codesStarted_;
    unsigned codeSize_;
    unsigned codeOffset_;
    char codeBuffer_[3072];
    unsigned controlFocus_, lamps_, map_, controlUsed_;
    int cooling_;
    char controlReply_[128];
    pid_t usbChild_;
    int usbRead_;
    unsigned usbUsed_;
    char usbReply_[96];
    uint64_t roadSample_, roadRetryAt_;
    unsigned roadMode_, roadDistance_, roadLane_, roadAltitude_;
    bool roadHasScene_, codesClearPending_;

    void loadBoostConfiguration() {
        railScale_.load(kRailScale);
        boostPrefs_.load(access(kBoostPrefs,F_OK)==0 ? kBoostPrefs :
                         "/var/opt/hmi/data/ID5/BoostDeck.prefs");
        if (!boostLayout_.load(kBoostLayout))
            boostLayout_.load("/var/opt/hmi/data/ID5/BoostDeck.signals");
    }

    void refreshBoostSettings() {
        char label[72];
        for (unsigned i=0;i<=emissions;++i) {
            const unsigned choice=i<BOOST_SETTING_COUNT ? boostPrefs_.choice[i] :
                i==engineProfile ? boostLayout_.diesel : i==railScale ? railScale_.choice : boostLayout_.hideEmissions;
            snprintf(label,sizeof label,"%s: %s",boost_option_names[i],boost_option_values[i][choice]);
            updateModel(1800u+i,bmw::BasicString<char>(label));
        }
        const bmw::Parcel diesel(boostLayout_.diesel);
        setProperty(930+railScale,3u,diesel);
        setProperty(930+emissions,3u,diesel);
        for (unsigned i=0;i<BD_COUNT;++i) {
            const bool hidden=boostDeckSignalHidden(i,boostLayout_.diesel,boostLayout_.hideEmissions,n57Setting_==1);
            setProperty(3000u+i,3u,bmw::Parcel(!hidden));
        }
        for (unsigned i=0;i<9;++i) {
            snprintf(label,sizeof label,"Gauge %u: %s",i+1,bd_name(boostLayout_.signal[boostLayout_.diesel][i]));
            updateModel(1820u+i,bmw::BasicString<char>(label));
        }
    }

    bool boostSaveError() {
        updateModel(1899u,bmw::BasicString<char>("Could not save BoostDeck settings"));
        return true;
    }

    template<unsigned Setting, unsigned Choice> bool boostOption(const bmw::Parcel&) {
        return changeBoostOption(Setting,Choice);
    }

    bool changeBoostOption(unsigned setting,unsigned choice) {
        if (setting==railScale) {
            BoostRailScale next=railScale_;
            next.choice=choice;
            if (!next.save(kRailScale)) return boostSaveError();
            railScale_=next;
        } else if (setting==engineProfile || setting==emissions) {
            BoostLayout next=boostLayout_;
            if (setting==engineProfile) next.diesel=choice!=0;
            else next.hideEmissions=choice!=0;
            if (!next.save(kBoostLayout)) return boostSaveError();
            boostLayout_=next;
        } else {
            BoostPreferences next=boostPrefs_;
            next.choice[setting]=choice;
            if (!next.save(kBoostPrefs)) return boostSaveError();
            boostPrefs_=next;
        }
        updateModel(1899u,bmw::BasicString<char>(""));
        refreshBoostSettings();
        return true;
    }

    template<unsigned Slot> bool boostPicker(const bmw::Parcel&) {
        boostSlot_=Slot;
        char title[64];
        snprintf(title,sizeof title,"Gauge %u: %s",Slot+1,bd_name(boostLayout_.signal[boostLayout_.diesel][Slot]));
        updateModel(1898u,bmw::BasicString<char>(title));
        return true;
    }

    template<unsigned Signal> bool boostGauge(const bmw::Parcel&) {
        if (boostSlot_>=9 || boostDeckSignalHidden(Signal,boostLayout_.diesel,
                boostLayout_.hideEmissions,n57Setting_==1)) return true;
        BoostLayout next=boostLayout_;
        next.signal[next.diesel][boostSlot_]=Signal;
        if (!next.save(kBoostLayout)) return boostSaveError();
        boostLayout_=next;
        updateModel(1899u,bmw::BasicString<char>(""));
        refreshBoostSettings();
        return true;
    }

    void reapTone() {
        if (tone_<=0) return;
        const pid_t ended=waitpid(tone_,0,WNOHANG);
        if (ended==tone_ || (ended<0 && errno==ECHILD && kill(tone_,0)<0 && errno==ESRCH)) tone_=-1;
    }

    void checkBoostAlerts(const bd_frame& data, uint64_t now) {
        static const char* const warnings[]={"Coolant high","Oil temperature high","Oil pressure low"};
        const uint64_t elapsed=now-data.sent_ms;
        bool chime=false;
        char warning[96]="";
        for (unsigned i=0;i<3;++i) {
            const unsigned option=boostPrefs_.choice[BOOST_COOLANT_ALERT+i];
            const unsigned signal=kAlertSignals[i];
            const bool rpmValid=bd_is_fresh(&data,BD_RPM,elapsed);
            if (i==2 && rpmValid && data.value[BD_RPM]<600) boostAlerts_.reset(i);
            const bool valid=bd_is_fresh(&data,signal,elapsed) &&
                             (i!=2 || (rpmValid && data.value[BD_RPM]>=600));
            const uint64_t sampled=valid && data.sent_ms>data.age_ms[signal] ?
                                   data.sent_ms-data.age_ms[signal] : 0;
            bool entered=false;
            if (boostAlerts_.evaluate(i,option!=0,sampled!=0,data.value[signal],
                                      option ? boostAlertThreshold(i,option) : 0,sampled,entered)) {
                if (*warning) strcat(warning,"  /  ");
                strcat(warning,warnings[i]);
            }
            chime=chime || entered;
        }
        status(boost,*warning ? warning : "");
        if (chime && !boostPrefs_.choice[BOOST_CHIME] && tone_<0 &&
            (!lastTone_ || now-lastTone_>=12000)) {
            char path[176];
            snprintf(path,sizeof path,"%s/boostdeck-collector-qnx",kRoot);
            const char* args[]={path,"--alert-tone",0};
            tone_=launch(args,-1);
            lastTone_=now;
        }
        (void)chime;
        (void)lastTone_;
    }

    void showMhdSettings() {
        char text[36], map[11] = "--";
        if (map_) snprintf(map,sizeof map,"%u",map_);
        snprintf(text,sizeof text,"Map %s  |  Max cooling %s",map,
                 cooling_ < 0 ? "--" : cooling_ ? "on" : "off");
        display(mhd,0,text);
    }
    bool startControl(const char* executable, const char* mode, unsigned value) {
        reap();
        if (child_ > 0 || socket_ >= 0) return false;
        int ends[2];
        if (pipe(ends) < 0) { status(page_,"Cannot open diagnostics"); return false; }
        char path[176], gatewayPath[176], gateway[16] = "auto";
        snprintf(path,sizeof path,"%s/%s",kRoot,executable);
        snprintf(gatewayPath,sizeof gatewayPath,"%s/gateway-ip.txt",kRoot);
        if (!readDiagnosticGateway(gatewayPath,gateway)) readDiagnosticGateway(ID6_GATEWAY_SETTINGS,gateway);
        const char argument[] = {static_cast<char>('0'+value),0};
        const char *args[] = {path,"--host",gateway,mode ? mode : argument,mode ? argument : 0,0};
        if (fcntl(ends[0],F_SETFL,O_NONBLOCK) == 0 &&
            fcntl(ends[0],F_SETFD,FD_CLOEXEC) == 0 && fcntl(ends[1],F_SETFD,FD_CLOEXEC) == 0)
            child_ = launch(args,ends[1]);
        close(ends[1]);
        if (child_ <= 0) {
            close(ends[0]);
            status(page_,"Cannot start diagnostics");
            return false;
        }
        socket_ = ends[0];
        workerPage_ = page_;
        childStopping_ = false;
        controlUsed_ = 0;
        controlReply_[0] = 0;
        status(page_,beamer == page_ ? "Checking lighting module and speed" : "Sending request to DME");
        schedule();
        return true;
    }
    template<unsigned Action> bool mhdAction(const bmw::Parcel&) {
        if (page_ != mhd) return true;
        const unsigned index = Action - 240;
        if (index < 4) startControl("mhd-maps-qnx","--map",index+1);
        else if (index < 7) startControl("exhaust-flap-worker-qnx","--flap",index-4);
        else startControl("mhd-maps-qnx","--cooling",index-7);
        return true;
    }
    template<unsigned Action> bool beamAction(const bmw::Parcel&) {
        if (page_ != beamer) return true;
        if (Action == 254) {
            stopWorker();
            lamps_ = 0;
            status(beamer,"Stopped");
        } else {
            startControl("beamer-qnx",0,Action-250);
        }
        return true;
    }
    template<unsigned Page, unsigned Action> bool selectControl(const bmw::Parcel&) {
        if (page_ == Page && controlFocus_ != Action) {
            controlFocus_ = Action;
            syncSurface();
        }
        return true;
    }
    template<unsigned Page, unsigned Action> void registerSelection() {
        typedef bmw::Delegate<bool,const bmw::Parcel&> Delegate;
        Delegate action;
        action.m_obj=this;
        action.m_exec=&Delegate::execImpl<ID6LibraryLab,&ID6LibraryLab::selectControl<Page,Action> >;
        addHandler(6000+Action,action);
    }
    template<unsigned Page, unsigned Action, bool (ID6LibraryLab::*Run)(const bmw::Parcel&)>
    void registerControl() {
        typedef bmw::Delegate<bool,const bmw::Parcel&> Delegate;
        Delegate action;
        action.m_obj=this;
        action.m_exec=&Delegate::execImpl<ID6LibraryLab,Run>;
        addHandler(Action,action);
        if (Page != updateConfirm && Page != installConfirm) registerSelection<Page,Action>();
    }
    void closeControl() {
        close(socket_);
        socket_ = -1;
    }
    void finishMhd() {
        while (controlUsed_ && (controlReply_[controlUsed_-1] == '\n' || controlReply_[controlUsed_-1] == '\r'))
            --controlUsed_;
        controlReply_[controlUsed_]=0;
        const char prefix[] = "Accepted by DME: Map ";
        if (controlUsed_ == sizeof prefix && !strncmp(controlReply_,prefix,sizeof prefix-1) &&
            controlReply_[sizeof prefix-1] >= '1' && controlReply_[sizeof prefix-1] <= '4')
            map_ = unsigned(controlReply_[sizeof prefix-1] - '0');
        if (!strcmp(controlReply_,"Accepted by DME: Max Cooling on")) cooling_ = 1;
        if (!strcmp(controlReply_,"Accepted by DME: Max Cooling off")) cooling_ = 0;
        showMhdSettings();
        status(mhd,controlUsed_ ? controlReply_ : "No result from diagnostics");
    }
    void beamStatus(unsigned char signal) {
        if (signal <= 15) { lamps_ = signal; return; }
        lamps_ = 0;
        const char* message;
        switch (signal) {
            case 'S': status(beamer,"Playing exterior light pattern"); return;
            case 'D': message="Pattern finished"; break;
            case 'M': message="Slow to 5 mph / 8 km/h or less"; break;
            case 'V': message="Vehicle speed unavailable"; break;
            case 'K': message="Pattern finished. Unsupported lamps skipped."; break;
            case 'L': message="Selected lamps are unsupported"; break;
            case 'E': message="Lighting diagnostic session unavailable"; break;
            case 'U': message="Lighting module profile unavailable"; break;
            case 'B': message="Diagnostics busy. Try again."; break;
            case 'G': message="Lighting gateway unavailable"; break;
            default: message="Lighting module did not confirm the pulse"; break;
        }
        status(beamer,message);
        closeControl();
    }
    void pollControl() {
        if (socket_ < 0 || workerPage_ != page_) return;
        if (page_ == mhd) {
            ssize_t n = read(socket_,controlReply_+controlUsed_,sizeof controlReply_-controlUsed_-1);
            if (n > 0) { controlUsed_ += unsigned(n); return; }
            if (n < 0 && (errno == EINTR || errno == EAGAIN)) return;
            closeControl();
            finishMhd();
            return;
        }
        for (unsigned i=0; i<24 && socket_>=0; ++i) {
            unsigned char signal;
            ssize_t n = read(socket_,&signal,1);
            if (n == 1) beamStatus(signal);
            else {
                if (!n || (errno != EINTR && errno != EAGAIN)) {
                    lamps_ = 0;
                    status(beamer,"Lighting connection ended");
                    closeControl();
                }
                break;
            }
        }
    }
    template<unsigned Action> bool usbAction(const bmw::Parcel&) {
        const unsigned expected = Action == 261 ? installConfirm : updateConfirm;
        if (page_ != expected || usbChild_ > 0 || usbRead_ >= 0) return true;
        int ends[2];
        if (pipe(ends) < 0) { status(page_,"Could not open the USB worker channel."); return true; }
        char path[176];
        snprintf(path,sizeof path,"%s/library-usb-update-qnx",kRoot);
        const char *args[] = {path, Action == 261 ? "--install-fullscreen" : "--update", 0};
        if (fcntl(ends[0],F_SETFL,O_NONBLOCK) == 0 &&
            fcntl(ends[0],F_SETFD,FD_CLOEXEC) == 0 && fcntl(ends[1],F_SETFD,FD_CLOEXEC) == 0)
            usbChild_ = launch(args,ends[1]);
        close(ends[1]);
        if (usbChild_ <= 0) {
            close(ends[0]);
            status(page_,"Could not start the USB worker.");
            return true;
        }
        usbRead_ = ends[0];
        usbUsed_ = 0;
        usbReply_[0] = 0;
        status(page_,"Checking the signed USB package...");
        schedule();
        return true;
    }

    void pollUsb() {
        if (usbChild_ > 0) {
            pid_t exited = waitpid(usbChild_,0,WNOHANG);
            if (exited == usbChild_ || (exited < 0 && errno == ECHILD && kill(usbChild_,0) < 0 && errno == ESRCH))
                usbChild_ = -1;
        }
        if (usbRead_ < 0) return;
        char discard[64];
        char *destination = usbUsed_ < sizeof usbReply_-1 ? usbReply_+usbUsed_ : discard;
        const unsigned room = destination == discard ? sizeof discard : sizeof usbReply_-1-usbUsed_;
        const ssize_t n = read(usbRead_,destination,room);
        if (n > 0) {
            if (destination != discard) usbUsed_ += unsigned(n);
            return;
        }
        if (n < 0 && (errno == EINTR || errno == EAGAIN)) return;
        close(usbRead_);
        usbRead_ = -1;
        while (usbUsed_ && (usbReply_[usbUsed_-1] == '\n' || usbReply_[usbUsed_-1] == '\r'))
            --usbUsed_;
        usbReply_[usbUsed_] = 0;
        if (!usbUsed_) snprintf(usbReply_,sizeof usbReply_,"USB worker ended without a result.");
        if (usbPage(page_)) status(page_,usbReply_);
    }

    void setRoadMode(unsigned mode) {
        if (roadMode_ == mode) return;
        roadMode_ = mode;
        switch (mode) {
            case ROAD_JET_ACTIVE: status(road,"Pedal climbs. Steering changes lanes."); break;
            case ROAD_JET_MOST_PEDAL:
            case ROAD_JET_PEDAL_ONLY: status(road,"Pedal only. Steering data unavailable."); break;
            default: status(road,roadHasScene_ ? "Paused. Checking vehicle data." : "Waiting for vehicle data"); break;
        }
    }
    void updateRoad(const road_jet_frame& frame, uint64_t now) {
        const unsigned timeout = frame.mode == ROAD_JET_MOST_PEDAL ? ROAD_JET_MOST_STALE_MS : ROAD_JET_STALE_MS;
        if (!road_jet_has_input(frame.mode) || !fresh(now,frame.started_ms,timeout) ||
            frame.started_ms <= roadSample_ || frame.pedal < 0 || frame.pedal > 1000 ||
            frame.steering < -90000 || frame.steering > 90000) return;
        unsigned step = roadSample_ && frame.started_ms-roadSample_ < 300 ?
            unsigned(frame.started_ms-roadSample_) : 100;
        roadSample_ = frame.started_ms;
        lastPacket_ = now;
        int lane = int(roadLane_);
        if (frame.mode == ROAD_JET_ACTIVE) {
            while (lane < 4 && frame.steering >= (lane-2)*3000+1800) ++lane;
            while (lane > 0 && frame.steering <= (lane-2)*3000-1800) --lane;
        }
        roadLane_ = unsigned(lane);
        roadAltitude_ = (roadAltitude_*2+unsigned(frame.pedal)+1)/3;
        roadHasScene_ = true;
        if (!frame.pedal && roadAltitude_ <= 2) roadAltitude_=0;
        roadDistance_ = (roadDistance_ + step*(72+unsigned(frame.pedal)*220/1000)) % 3600000u;
        setRoadMode(unsigned(frame.mode));
    }

    void syncSurface() {
        const uint64_t now = bd_mono_ms();
        surface_state state;
        memset(&state,0,sizeof state);
        state.magic = surface_magic;
        state.page = page_;
        state.selection = controlFocus_;
        state.lamps = lamps_;
        state.road_mode = roadMode_;
        state.road_distance = roadDistance_;
        state.road_lane = roadLane_;
        state.road_altitude = roadAltitude_;
        state.road_has_scene = roadHasScene_;
        state.shift_target = shift_target_min + shiftTarget_ * shift_target_step;
        if (page_==shift && n57Setting_==1) {
            state.shift_target=window_.upper;
            state.reserved=static_cast<uint8_t>(window_.lower/ShiftWindow::Step);
        }
        state.warm_fahrenheit = warmFahrenheit_;
        state.launch_mode = launchMode_;
        if (page_ < home || usbPage(page_)) {
            memcpy(state.status,surfaceStatus_,sizeof state.status);
            memcpy(state.values,last_,sizeof state.values);
        }
        if (page_ == boost) {
            memcpy(state.boost_signal,boostLayout_.signal[boostLayout_.diesel],sizeof state.boost_signal);
            memcpy(state.boost_level,boostLevels_,sizeof state.boost_level);
            state.boost_style=boostPrefs_.choice[BOOST_STYLE];
        }
        if (page_ == launchPage) state.launch_run_state=timer_.state;
        if (page_==codesConfirm) {
            state.page=codes;
        } else if (page_ >= surface_hidden) {
            state.page=surface_hidden;
            state.selection=kEntryPage;
            surface_.sendState(state, now);
            return;
        }
        // RHMI stays usable while a previous app releases the common Screen surface.
        if (surface_.open(kRoot, now)) surface_.sendState(state, now);
    }

    void status(unsigned page, const char *text) {
        if (!strcmp(surfaceStatus_,text)) return;
        snprintf(surfaceStatus_,sizeof surfaceStatus_,"%.*s",static_cast<int>(sizeof surfaceStatus_)-1,text);
        updateModel(600u + page, bmw::BasicString<char>(text));
    }
    void display(unsigned page, unsigned index, const char *text) {
        if (!strcmp(last_[index], text)) return;
        snprintf(last_[index], sizeof last_[index], "%s", text);
        updateModel(1400u + page * 20u + index, bmw::BasicString<char>(text));
    }
    void clear(unsigned page) {
        memset(last_, 0, sizeof last_);
        for (unsigned i = 0; i < fields(page); ++i) display(page, i, "--");
    }
    void reap() {
        if (child_ < 0) return;
        pid_t exited = waitpid(child_, 0, WNOHANG);
        if (exited == child_ || (exited < 0 && errno == ECHILD && kill(child_,0) < 0 && errno == ESRCH))
            child_ = -1;
    }
    void stopWorker() {
        if (socket_ >= 0) { close(socket_); socket_ = -1; }
        reap();
        if (child_ > 0 && !childStopping_) {
            kill(child_, SIGTERM);
            childStopping_ = true;
        }
    }
    bool changeDctTemperature(const bmw::Parcel&) {
        const bool saved=toggleDctTemperature();
        if (saved && (page_==boost || page_==warm)) {
            stopWorker();
            clear(page_);
            received_=false;
        }
        updateModel(1880u,bmw::BasicString<char>(saved ? dctTemperatureLabel() : "Could not save DCT setting"));
        return true;
    }
    bool toggleWarmUnits(const bmw::Parcel&) {
        const bool saved=saveWarmFahrenheit(!warmFahrenheit_);
        if (saved) warmFahrenheit_=!warmFahrenheit_;
        updateModel(1882u,bmw::BasicString<char>(saved ? warmUnitsLabel(warmFahrenheit_) :
                                                "Could not save temperature units"));
        return true;
    }
    void schedule() {
        if (queued_) return;
        queued_ = true;
        bmw::Parcel event;
        event.writeUInt32(poll_key);
        unsigned delay = idle_poll_ms;
        if (usesWorker(page_) && !telemetryFailed_) delay = live_poll_ms;
        else if (child_ > 0 || socket_ >= 0 || usbRead_ >= 0 || (page_ == codes && !codesStarted_))
            delay = working_poll_ms;
        post(bmw::Message(0x40000003u, event), delay);
    }
    void finishPoll() {
        syncSurface();
        schedule();
    }
    bool startWorker() {
        if (n57Setting_<0) return false;
        socket_ = socket(AF_INET, SOCK_DGRAM, 0);
        struct sockaddr_in address;
        memset(&address, 0, sizeof address);
#ifdef __QNX__
        address.sin_len = sizeof address;
#endif
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address.sin_port = htons(port(page_));
        if (socket_ < 0 || fcntl(socket_, F_SETFL, O_NONBLOCK) < 0 ||
            fcntl(socket_, F_SETFD, FD_CLOEXEC) < 0 ||
            bind(socket_, reinterpret_cast<const struct sockaddr*>(&address), sizeof address) < 0) {
            stopWorker();
            return false;
        }
        char path[176], gatewayPath[176], udp[12], mask[24];
        snprintf(path, sizeof path, "%s/%s", kRoot, worker(page_));
        snprintf(gatewayPath, sizeof gatewayPath, "%s/gateway-ip.txt", kRoot);
        snprintf(udp, sizeof udp, "%u", port(page_));
        char gateway[16] = "auto";
        if (!readDiagnosticGateway(gatewayPath, gateway))
            readDiagnosticGateway(ID6_GATEWAY_SETTINGS, gateway);
        bd_mask selected=boostDeckSelectionMask(boostLayout_.signal[boostLayout_.diesel],boostLayout_.diesel,
                                                boostLayout_.hideEmissions,n57Setting_==1);
        for (unsigned i=0;i<3;++i)
            if (boostPrefs_.choice[BOOST_COOLANT_ALERT+i] &&
                !boostDeckSignalHidden(kAlertSignals[i],boostLayout_.diesel,boostLayout_.hideEmissions,n57Setting_==1))
                selected|=BD_BIT(kAlertSignals[i]);
        if (boostPrefs_.choice[BOOST_OIL_PRESSURE_ALERT] && (!boostLayout_.diesel || n57Setting_==0)) selected|=BD_BIT(BD_RPM);
        snprintf(mask,sizeof mask,"%llu",static_cast<unsigned long long>(selected));
        const char *base[] = {path, "--host", gateway, "--udp-port", udp, 0};
        const char *launchArgs[] = {path, "--host", gateway, "--udp-port", udp, "--speed-only", 0};
        const char *roadArgs[] = {path, "--host", gateway, 0};
        const char *boostArgs[] = {path, "--host", gateway, "--udp-port", udp,
                                  "--session", "--signals", mask, 0, 0, 0};
        unsigned next=8;
        if (selected&BD_BIT(BD_ETHANOL)) boostArgs[next++]="--ethanol";
        if (boostLayout_.diesel) boostArgs[next]="--diesel";
        child_ = launch(page_ == boost ? boostArgs : page_ == launchPage ? launchArgs : page_ == road ? roadArgs : base, -1);
        if (child_ <= 0) { stopWorker(); return false; }
        workerPage_ = page_;
        childStopping_ = false;
        received_ = false;
        lastPacket_ = bd_mono_ms();
        return true;
    }
    bool nativeBoostValue(unsigned signal,double& value) const {
        if (n57Setting_!=0) return false;
        switch (signal) {
        case BD_RPM: return cds_.get(CdsFallback::RPM,value);
        case BD_COOLANT: return cds_.get(CdsFallback::COOLANT,value);
        case BD_OIL_TEMP: return cds_.get(CdsFallback::OIL,value);
        default: return false;
        }
    }
    bool renderBoost(const bd_frame* frame,uint64_t now) {
        char value[36];
        bool live=false;
        for (unsigned i=0;i<9;++i) {
            const unsigned signal=boostLayout_.signal[boostLayout_.diesel][i];
            double sample=0;
            const bool diagnostic=frame && !boostDeckSignalHidden(signal,boostLayout_.diesel,boostLayout_.hideEmissions,n57Setting_==1) &&
                                  bd_is_fresh(frame,signal,now-frame->sent_ms);
            if (diagnostic) sample=frame->value[signal];
            if (diagnostic || nativeBoostValue(signal,sample)) {
                const unsigned units=boostPrefs_.units(signal);
                const bool railSI=boostLayout_.diesel && signal==BD_RAIL && units==2;
                const char* unit=railSI ? BoostRailScale::unit(units) : bd_unit_selected(signal,units);
                const int digits=signal==BD_BATTERY || signal==BD_LAMBDA_TARGET ? 2 :
                                 signal==BD_RPM || (signal==BD_RAIL && !railSI) || signal==BD_ETHANOL ? 0 : 1;
                snprintf(value,sizeof value,"%.*f%s%s",digits,
                         railSI ? BoostRailScale::display(sample,units) : bd_display_selected(signal,sample,units),
                         *unit && *unit!='%' ? " " : "",unit);
                boostLevels_[i]=railScale_.bar(signal,sample,boostLayout_.diesel);
                live=true;
            } else {
                strcpy(value,"--");
                boostLevels_[i]=0;
            }
            display(boost,i,value);
        }
        if (frame) checkBoostAlerts(*frame,now);
        return live;
    }
    bool renderDrive(const drive_sample* frame,uint64_t now) {
        char value[36];
        const bool mph=page_==shift ? shiftMph_ : launchMode_<LT_0_100;
        int mkph=frame ? frame->mkph : -1;
        int rpm=frame ? frame->rpm : -1;
        double sample;
        const bool nativeSpeed=n57Setting_==0 && mkph<0 && cds_.get(CdsFallback::SPEED,sample);
        if (nativeSpeed) mkph=static_cast<int>(sample)*1000;
        if (n57Setting_==0 && rpm<0 && cds_.get(CdsFallback::RPM,sample)) rpm=static_cast<int>(sample);
        if (mkph>=0)
            snprintf(value,sizeof value,"%d %s",drive_display_speed(mkph,!mph),mph ? "mph" : "km/h");
        else strcpy(value,"--");
        display(page_,0,value);
        if (page_==launchPage) {
            // A timed run must use one speed source throughout.
            if (nativeSpeed!=cdsLaunch_) {
                lt_set_mode(&timer_,launchMode_);
                cdsLaunch_=nativeSpeed;
            }
            const uint64_t time=frame && !nativeSpeed ? frame->sampled_ms : now;
            if (lt_update_mkph(&timer_,time,mkph)==LT_EV_FINISHED) {
                records_=withFinishedRun(records_,timer_.result_ms);
                saveLaunchRecords(recordPath(),records_);
            }
            if (timer_.state==LT_ARMED) strcpy(value,"Ready");
            else lt_format_seconds(lt_elapsed(&timer_,time),value,sizeof value);
            display(page_,1,value);
            if (records_.last_ms) lt_format_seconds(records_.last_ms,value,sizeof value);
            else strcpy(value,"--");
            display(page_,2,value);
            const uint32_t history[]={records_.previous_ms,records_.third_ms};
            for (unsigned i=0;i<2;++i) {
                if (history[i]) lt_format_seconds(history[i],value,sizeof value);
                else strcpy(value,"--");
                display(page_,i+3,value);
            }
            return mkph>=0;
        }
        if (rpm>=0) snprintf(value,sizeof value,"%d rpm",rpm);
        else strcpy(value,"--");
        display(page_,1,value);
        return mkph>=0 || rpm>=0;
    }
    bool renderWarm(const warm_frame* frame,uint64_t now) {
        char value[36];
        bool live=false;
        for (unsigned i=0;i<WARM_COUNT;++i) {
            double sample=0;
            const bool diagnostic=frame && fresh(now,frame->sample[i],WARM_STALE_MS) &&
                                  frame->celsius[i]>=-48 && frame->celsius[i]<=180;
            if (diagnostic) sample=frame->celsius[i];
            const CdsFallback::Signal signal=i==WARM_OIL ? CdsFallback::OIL : CdsFallback::COOLANT;
            if (diagnostic || (i!=WARM_TRANS && cds_.get(signal,sample))) {
                snprintf(value,sizeof value,"%.1f %c",warm_display_temperature(sample,warmFahrenheit_),
                         warmFahrenheit_ ? 'F' : 'C');
                live=true;
            } else strcpy(value,"--");
            display(page_,i,value);
        }
        return live;
    }
    void renderNativeOnly(uint64_t now) {
        bool live=false;
        if (page_==boost) live=renderBoost(0,now);
        else if (page_==shift || page_==launchPage) live=renderDrive(0,now);
        else if (page_==warm) live=renderWarm(0,now);
        else return;
        status(page_,n57Setting_<0 ? "Invalid N57 profile" : live ? "Car Data Service" : "Waiting for valid telemetry");
    }
    void render(const char *bytes,unsigned size,uint64_t now) {
        if (n57Setting_<0) return;
        uint64_t sampled=now;
        if (page_==boost) {
            bd_frame frame;
            if (!bd_parse(bytes,size,&frame) || frame.demo || !fresh(now,frame.sent_ms,BD_STALE_MS)) return;
            renderBoost(&frame,now);
        } else if (page_==shift || page_==launchPage) {
            drive_sample frame;
            if (!drive_parse(bytes,size,&frame) || frame.n57!=n57Setting_ ||
                !fresh(now,frame.sampled_ms,DRIVE_STALE_MS) ||
                (received_ && frame.sampled_ms<=lastPacket_)) return;
            if (page_==launchPage && received_ && frame.sampled_ms-lastPacket_>=DRIVE_STALE_MS)
                lt_update_mkph(&timer_,lastPacket_+1,-1);
            renderDrive(&frame,now);
            sampled=frame.sampled_ms;
        } else {
            warm_frame frame;
            if (size!=sizeof frame) return;
            memcpy(&frame,bytes,sizeof frame);
            renderWarm(&frame,now);
        }
        if (!received_) { if (page_!=boost) status(page_,"Worker connected"); received_=true; }
        lastPacket_=sampled;
    }
    const char* recordPath() const {
        static const char* const paths[] = {
            "/var/opt/hmi/data/ID5/ID6LibraryLab.0-60",
            "/var/opt/hmi/data/ID5/ID6LibraryLab.60-130",
            "/var/opt/hmi/data/ID5/ID6LibraryLab.0-100",
            "/var/opt/hmi/data/ID5/ID6LibraryLab.100-200"
        };
        return paths[launchMode_];
    }
    void resetLaunch() {
        cdsLaunch_=false;
        lt_set_mode(&timer_,launchMode_);
        records_ = loadLaunchRecords(recordPath());
        static const char* const modeNames[] = {"0-60 mph","60-130 mph","0-100 km/h","100-200 km/h"};
        updateModel(615u,bmw::BasicString<char>(modeNames[launchMode_]));
    }
    bool nextLaunchMode(const bmw::Parcel&) {
        if (page_ != launchPage) return true;
        launchMode_ = static_cast<lt_mode>((unsigned(launchMode_)+1) % LT_MODE_COUNT);
        saveGaugePreferences(kLaunchPreferences,launchMode_,launchMode_ >= LT_0_100);
        clear(launchPage);
        resetLaunch();
        return true;
    }
    void showCodes() {
        const char* row = strchr(codeBuffer_, '\n');
        if (row) ++row;
        for (unsigned skip = 0; row && *row && skip < codeOffset_; ++skip) {
            row = strchr(row, '\n');
            if (row) ++row;
        }
        if (codeOffset_ && (!row || !*row)) {
            codeOffset_ = 0;
            showCodes();
            return;
        }
        for (unsigned i = 0; i < 4; ++i) {
            char line[36];
            size_t size = row ? strcspn(row,"\r\n") : 0;
            if (size >= sizeof line) size = sizeof line - 1;
            snprintf(line,sizeof line,"%.*s",int(size),row ? row : "");
            display(codes,i,line);
            if (row) { row = strchr(row,'\n'); if (row) ++row; }
        }
        int length = int(strcspn(codeBuffer_,"\r\n"));
        char heading[96];
        snprintf(heading,sizeof heading,"%.*s",length,codeBuffer_);
        status(codes,heading[0] ? heading : "No diagnostic result");
    }
    void startCodes(bool clear) {
        codesStarted_ = true;
        codeSize_ = codeOffset_ = 0;
        codeBuffer_[0] = 0;
        int channel[2];
        if (pipe(channel) < 0) { status(codes,"Cannot open diagnostics"); return; }
        char path[176], gatewayPath[176], gateway[16] = "auto";
        snprintf(path,sizeof path,"%s/engine-codes-qnx",kRoot);
        snprintf(gatewayPath,sizeof gatewayPath,"%s/gateway-ip.txt",kRoot);
        if (!readDiagnosticGateway(gatewayPath,gateway))
            readDiagnosticGateway(ID6_GATEWAY_SETTINGS,gateway);
        const char *args[] = {path,"--host",gateway,clear ? "--clear" : "--codes",0};
        if (fcntl(channel[0],F_SETFL,O_NONBLOCK) == 0 &&
            fcntl(channel[0],F_SETFD,FD_CLOEXEC) == 0 &&
            fcntl(channel[1],F_SETFD,FD_CLOEXEC) == 0)
            child_ = launch(args,channel[1]);
        close(channel[1]);
        if (child_ <= 0) {
            close(channel[0]);
            status(codes,"Cannot start diagnostics");
            return;
        }
        socket_ = channel[0];
        workerPage_ = codes;
        childStopping_ = false;
        status(codes,clear ? "Clearing engine fault memory" : "Reading engine fault memory");
    }
    void pollCodes() {
        if (!codesStarted_ && child_ < 0) {
            const bool clear=codesClearPending_;
            codesClearPending_=false;
            startCodes(clear);
        }
        if (socket_ < 0 || workerPage_ != codes) return;
        if (codeSize_ < sizeof codeBuffer_ - 1) {
            ssize_t count = read(socket_,codeBuffer_+codeSize_,sizeof codeBuffer_-codeSize_-1);
            if (count > 0) {
                codeSize_ += unsigned(count);
                codeBuffer_[codeSize_] = 0;
                return;
            }
            if (count < 0 && (errno == EINTR || errno == EAGAIN)) return;
        }
        close(socket_);
        socket_ = -1;
        showCodes();
    }
    bool nextCodes(const bmw::Parcel&) {
        if (page_ == codes && socket_ < 0 && codeSize_) {
            codeOffset_ += 4;
            showCodes();
        }
        return true;
    }
    bool confirmClearCodes(const bmw::Parcel&) {
        if (page_==codesConfirm) codesClearPending_=true;
        return true;
    }
    template <unsigned Page> bool preview(const bmw::Parcel& payload) {
        bool visible;
        // Previews track the highlighted tile while the Library itself owns focus.
        // They must never open pages, start a worker, or take over the display.
        if (!payload.readBool(visible) || !visible) return true;
        if (page_ == boost && Page == boostSettings) controlFocus_ = 214;
        else if (page_ == shift && Page == shiftSettings) controlFocus_ = 216;
        else if (page_ == updates && Page == updateConfirm) controlFocus_ = 260;
        else if (page_ == updates && Page == installConfirm) controlFocus_ = 261;
        else if (Page >= home && Page <= systemPage && Page != page_ &&
                 (page_ == updates || page_ == systemPage)) controlFocus_ = Page;
        return true;
    }

    template <unsigned Page> bool pageFocus(const bmw::Parcel& payload) {
        bool focused;
        if (payload.readBool(focused)) focusPage(Page,focused);
        return true;
    }

    void configureTelemetry() {
        // A configured or malformed pin must never fall back to generic CDS readings.
        if (page_==boost || page_==shift || page_==launchPage) {
            unsigned index=0;
            n57Setting_=n57_settings(&index);
            if (page_==shift) {
                window_=ShiftWindow();
                if (n57Setting_==1) window_.load(kShiftWindow);
                showWindow("");
            }
            if (n57Setting_!=0) {
                cds_.stop();
                if (page_==boost && n57Setting_==1) migrateN57EngineLoad(boostLayout_.signal);
                return;
            }
        }
        unsigned properties=0;
        if (page_==boost) properties=(1u<<CdsFallback::TEMPERATURE)|(1u<<CdsFallback::ENGINE_RPM);
        else if (page_==warm) properties=1u<<CdsFallback::TEMPERATURE;
        else if (page_==shift) properties=(1u<<CdsFallback::ENGINE_RPM)|(1u<<CdsFallback::ROAD_SPEED);
        else if (page_==launchPage) properties=1u<<CdsFallback::ROAD_SPEED;
        if (properties) cds_.start(*this,properties,bd_mono_ms());
    }

    void focusPage(unsigned Page,bool focused) {
        if (focused && page_ != Page) {
            stopWorker();
            page_ = Page;
            if (Page==boostSettings) refreshBoostSettings();
            if (Page==boostSettings || Page==warm)
                updateModel(1880u,bmw::BasicString<char>(dctTemperatureLabel()));
            if (Page==warm) {
                warmFahrenheit_=loadWarmFahrenheit();
                updateModel(1882u,bmw::BasicString<char>(warmUnitsLabel(warmFahrenheit_)));
            }
            if (Page==boost) for (unsigned i=0;i<3;++i) boostAlerts_.reset(i);
            switch (Page) {
                case boost: controlFocus_ = 214; break;
                case shift: controlFocus_ = 216; break;
                case mhd: controlFocus_ = 240; break;
                case beamer: controlFocus_ = 250; break;
                case codes: controlFocus_ = 230; break;
                case codesConfirm: controlFocus_ = 236; break;
                case launchPage: controlFocus_ = 231; break;
                case updates: controlFocus_ = systemPage; break;
                case systemPage: controlFocus_ = updates; break;
                default: controlFocus_ = 0; break;
            }
            lamps_ = 0;
            if (Page == road) {
                roadSample_ = roadRetryAt_ = roadDistance_ = roadAltitude_ = 0;
                roadLane_ = 2;
                roadMode_ = ROAD_JET_WAITING;
                roadHasScene_ = false;
            }
            if (Page == codes) codesStarted_ = false;
            telemetryFailed_ = false;
            lastPacket_ = 0;
            received_ = false;
            memset(last_,0,sizeof last_);
            memset(surfaceStatus_,0,sizeof surfaceStatus_);
            if (usesWorker(Page)) {
                configureTelemetry();
                if (Page != road) clear(Page);
                if (Page == launchPage) resetLaunch();
                status(Page,"Connecting to diagnostics");
            } else if (Page == mhd) {
                showMhdSettings();
                status(mhd,"Select a setting");
            } else if (Page == beamer) status(beamer,"Select a lighting pattern");
            else if (usbPage(Page)) {
                status(Page,usbRead_ >= 0 ? "Checking the signed USB package..." :
                            Page == updates && usbReply_[0] ? usbReply_ : "");
            }
            else if (Page == codes) {
                for (unsigned i=0; i<4; ++i) {
                    memset(last_[i],0,sizeof last_[i]);
                    updateModel(1400u+20u*codes+i,bmw::BasicString<char>(""));
                }
                status(codes,"Waiting for diagnostics");
            }

            syncSurface();
            schedule();
        } else if (!focused && page_ == Page) {
            page_ = inactive;
            if (Page==boost && tone_>0) kill(tone_,SIGTERM);
            syncSurface();
            stopWorker();
            schedule();
        }
    }

    template<unsigned Page> void registerPage(unsigned state) {
        typedef bmw::Delegate<bool, const bmw::Parcel&> Action;
        Action action;
        action.m_obj = this;
        // RHMI previews are visible without being selected. Only the focused
        // state owns the fullscreen layer and live diagnostic worker.
        action.m_exec = &Action::execImpl<ID6LibraryLab, &ID6LibraryLab::pageFocus<Page> >;
        addHandler(state, 1u, action);
        action.m_exec = &Action::execImpl<ID6LibraryLab, &ID6LibraryLab::preview<Page> >;
        addHandler(state, 11u, action);
    }

    bool saveShiftSettings(unsigned target, bool mph) {
        const unsigned char value[] = {'G', 1, static_cast<unsigned char>(target), static_cast<unsigned char>(mph)};
        return savePersistentBytes(kShiftPreferences, value, sizeof value);
    }

    template<unsigned Target> bool saveShiftTarget(const bmw::Parcel&) {
        if (!n57Setting_ && saveShiftSettings(Target, shiftMph_)) shiftTarget_ = Target;
        return true;
    }

    void showShiftUnits(bool saved) {
        updateModel(1881u,bmw::BasicString<char>(!saved ? "Could not save speed units" :
                    shiftMph_ ? "Speed units: mph" : "Speed units: km/h"));
    }

    bool toggleShiftUnits(const bmw::Parcel&) {
        const bool saved = saveShiftSettings(shiftTarget_, !shiftMph_);
        if (saved) {
            shiftMph_ = !shiftMph_;
            display(shift,0,"--");
        }
        showShiftUnits(saved);
        return true;
    }

    void showWindow(const char* message) {
        const bmw::Parcel gasoline(n57Setting_==0), diesel(n57Setting_==1);
        for (unsigned i=0;i<shift_target_count;++i) setProperty(3700u+i,3u,gasoline);
        for (unsigned i=0;i<6;++i) setProperty(3730u+i,3u,diesel);
        char text[72];
        snprintf(text,sizeof text,"%sWarning %u / strong %u RPM",message,window_.lower,window_.upper);
        updateModel(1883u,bmw::BasicString<char>(text));
    }

    template<int Low,int High> bool changeWindow(const bmw::Parcel&) {
        if (n57Setting_!=1) return true;
        ShiftWindow next;
        if (Low || High) next=window_;
        if ((Low && !next.adjustLower(Low)) || (High && !next.adjustUpper(High)))
            showWindow("Limit reached. ");
        else if (!next.save(kShiftWindow)) showWindow("Save failed. ");
        else { window_=next; showWindow(""); }
        return true;
    }

    void registerShiftMenu() {
        registerPage<shiftSettings>(216);
        typedef bmw::Delegate<bool,const bmw::Parcel&> Action;
        typedef bool (*Handler)(void*,const bmw::Parcel&);
        Action action;
        action.m_obj = this;
#define TARGET(i) &Action::execImpl<ID6LibraryLab,&ID6LibraryLab::saveShiftTarget<i> >
        const Handler targets[] = {
            TARGET(0), TARGET(1), TARGET(2), TARGET(3), TARGET(4), TARGET(5), TARGET(6),
            TARGET(7), TARGET(8), TARGET(9), TARGET(10), TARGET(11), TARGET(12), TARGET(13),
            TARGET(14), TARGET(15), TARGET(16), TARGET(17), TARGET(18), TARGET(19), TARGET(20)
        };
#undef TARGET
        for (unsigned i=0; i<shift_target_count; ++i) {
            action.m_exec=targets[i];
            addHandler(5700+i,action);
        }
#define WINDOW(lo,hi) &Action::execImpl<ID6LibraryLab,&ID6LibraryLab::changeWindow<lo,hi> >
        const Handler adjust[]={WINDOW(-100,0),WINDOW(100,0),WINDOW(0,-100),WINDOW(0,100),WINDOW(0,0)};
#undef WINDOW
        for (unsigned i=0;i<sizeof adjust/sizeof adjust[0];++i) {
            action.m_exec=adjust[i];
            addHandler(5760u+i,action);
        }
        action.m_exec=&Action::execImpl<ID6LibraryLab,&ID6LibraryLab::toggleShiftUnits>;
        addHandler(5751u,action);
        showShiftUnits(true);
    }

    void registerBoostMenu() {
        registerPage<boostSettings>(214);
        registerPage<boostSettings>(215);
        registerPage<boostSettings>(2180);
        for (unsigned i=0;i<=emissions;++i) registerPage<boostSettings>(2160+i);
        typedef bmw::Delegate<bool,const bmw::Parcel&> Action;
        typedef bool (*Handler)(void*,const bmw::Parcel&);
        Action action;
        action.m_obj=this;
#define G(index) &Action::execImpl<ID6LibraryLab,&ID6LibraryLab::boostPicker<index> >
        const Handler pickers[]={G(0),G(1),G(2),G(3),G(4),G(5),G(6),G(7),G(8)};
#undef G
        for (unsigned i=0;i<9;++i) {
            action.m_exec=pickers[i];
            addHandler(5580u+i,action);
        }
#define SIGNAL(id, name, lo, hi, unit, wide, narrow) &Action::execImpl<ID6LibraryLab,&ID6LibraryLab::boostGauge<BD_##id> >,
        const Handler signals[]={
#include "boost_signals.def"
        };
#undef SIGNAL
        for (unsigned i=0;i<BD_COUNT;++i) {
            action.m_exec=signals[i];
            addHandler(5500u+i,action);
        }
#define C(row, n) &Action::execImpl<ID6LibraryLab,&ID6LibraryLab::boostOption<row,n> >
#define TWO(row) C(row,0),C(row,1)
#define SIX(row) TWO(row),C(row,2),C(row,3),C(row,4),C(row,5)
#define NINE(row) SIX(row),C(row,6),C(row,7),C(row,8)
#define TEN(row) NINE(row),C(row,9)
        const Handler settings[][10]={
            {TWO(0),C(0,2)},{TWO(1)},{TWO(2)},{TWO(3)},{TWO(4)},
            {TEN(5)},{TEN(6)},{SIX(7)},{TWO(8)},{TWO(9),C(9,2),C(9,3)},{TWO(10)}
        };
#undef TEN
#undef NINE
#undef SIX
#undef TWO
#undef C
        for (unsigned row=0;row<sizeof settings/sizeof settings[0];++row)
            for (unsigned i=0;i<10 && settings[row][i];++i) {
                action.m_exec=settings[row][i];
                addHandler(5000u+row*16+i,action);
            }
    }

public:
    ID6LibraryLab(bmw::IDispatcher& dispatcher, bmw::BasicString<char> name,
                  unsigned major, unsigned minor, bmw::RHMIInterfaceVersion version,
                  const bmw::Bundle& cfg, const bmw::Bundle& res)
        : bmw::PluginApp(dispatcher, name, major, minor, version, cfg, res),
          page_(inactive), workerPage_(inactive), socket_(-1), child_(-1),
          queued_(false), childStopping_(false), received_(false), telemetryFailed_(false), lastPacket_(0),
          cdsLaunch_(false), n57Setting_(0), boostSlot_(9), tone_(-1), lastTone_(0),
          shiftTarget_(5), shiftMph_(false), warmFahrenheit_(false), launchMode_(LT_0_100), codesStarted_(false),
          codeSize_(0), codeOffset_(0), controlFocus_(0), lamps_(0), map_(0),
          controlUsed_(0), cooling_(-1), usbChild_(-1), usbRead_(-1), usbUsed_(0), roadSample_(0), roadRetryAt_(0), roadMode_(ROAD_JET_WAITING),
          roadDistance_(0), roadLane_(2), roadAltitude_(0), roadHasScene_(false), codesClearPending_(false) {
        memset(last_,0,sizeof last_);
        memset(surfaceStatus_,0,sizeof surfaceStatus_);
        usbReply_[0] = 0;
        memset(boostLevels_,0,sizeof boostLevels_);
        lt_init(&timer_);
    }
    virtual ~ID6LibraryLab() { cds_.stop(); stopWorker(); if (usbRead_ >= 0) close(usbRead_); }
    virtual bool onInit() {
        if (kEntryPage == updates) {
            registerPage<updates>(210);
            registerPage<systemPage>(211);
            registerPage<updateConfirm>(212);
            registerPage<installConfirm>(213);
            registerSelection<updates,systemPage>();
            registerSelection<systemPage,updates>();
            registerSelection<updates,260>();
            registerSelection<updates,261>();
            registerControl<updateConfirm,260,&ID6LibraryLab::usbAction<260> >();
            registerControl<installConfirm,261,&ID6LibraryLab::usbAction<261> >();
        } else {
            registerPage<kEntryPage>(200 + kEntryPage);
        }
        if (kEntryPage == boost) {
            loadBoostConfiguration();
            registerBoostMenu();
            registerSelection<boost,214>();
        }
        if (kEntryPage==boost || kEntryPage==warm) {
            typedef bmw::Delegate<bool,const bmw::Parcel&> Action;
            Action action;
            action.m_obj=this;
            action.m_exec=&Action::execImpl<ID6LibraryLab,&ID6LibraryLab::changeDctTemperature>;
            addHandler(5750u,action);
            updateModel(1880u,bmw::BasicString<char>(dctTemperatureLabel()));
            if (kEntryPage==warm) {
                warmFahrenheit_=loadWarmFahrenheit();
                action.m_exec=&Action::execImpl<ID6LibraryLab,&ID6LibraryLab::toggleWarmUnits>;
                addHandler(5752u,action);
                updateModel(1882u,bmw::BasicString<char>(warmUnitsLabel(warmFahrenheit_)));
            }
        }
        if (kEntryPage == shift) {
            loadGaugePreferences(kShiftPreferences,shift_target_count,shiftTarget_,shiftMph_);
            registerShiftMenu();
            registerSelection<shift,216>();
        }
        if (kEntryPage == launchPage) {
            unsigned mode;
            bool metric;
            if (loadGaugePreferences(kLaunchPreferences,LT_MODE_COUNT,mode,metric))
                launchMode_ = static_cast<lt_mode>(mode);
            registerControl<launchPage,231,&ID6LibraryLab::nextLaunchMode>();
        }
        if (kEntryPage == codes) {
            registerControl<codes,230,&ID6LibraryLab::nextCodes>();
            registerSelection<codes,232>();
            registerPage<codesConfirm>(217);
            registerSelection<codesConfirm,234>();
            registerSelection<codesConfirm,236>();
            typedef bmw::Delegate<bool,const bmw::Parcel&> Action;
            Action action;
            action.m_obj=this;
            action.m_exec=&Action::execImpl<ID6LibraryLab,&ID6LibraryLab::confirmClearCodes>;
            addHandler(234u,action);
        }
        if (kEntryPage == mhd) {
            registerControl<mhd,240,&ID6LibraryLab::mhdAction<240> >();
            registerControl<mhd,241,&ID6LibraryLab::mhdAction<241> >();
            registerControl<mhd,242,&ID6LibraryLab::mhdAction<242> >();
            registerControl<mhd,243,&ID6LibraryLab::mhdAction<243> >();
            registerControl<mhd,244,&ID6LibraryLab::mhdAction<244> >();
            registerControl<mhd,245,&ID6LibraryLab::mhdAction<245> >();
            registerControl<mhd,246,&ID6LibraryLab::mhdAction<246> >();
            registerControl<mhd,247,&ID6LibraryLab::mhdAction<247> >();
            registerControl<mhd,248,&ID6LibraryLab::mhdAction<248> >();
        }
        if (kEntryPage == beamer) {
            registerControl<beamer,250,&ID6LibraryLab::beamAction<250> >();
            registerControl<beamer,251,&ID6LibraryLab::beamAction<251> >();
            registerControl<beamer,252,&ID6LibraryLab::beamAction<252> >();
            registerControl<beamer,253,&ID6LibraryLab::beamAction<253> >();
            registerControl<beamer,254,&ID6LibraryLab::beamAction<254> >();
        }
        return true;
    }
    virtual bool onFinalize() { cds_.stop(); page_=inactive; syncSurface(); surface_.closeChannel(); stopWorker(); return true; }
    virtual bool invokeDataUpdate(unsigned key, const bmw::Parcel& data) {
        if (key != poll_key) return bmw::PluginApp::invokeDataUpdate(key, data);
        queued_ = false;
        surface_.reap();
        pollUsb();
        reapTone();
        const bool wasRunning = child_ > 0 && !childStopping_;
        reap();
        if (page_ == inactive) {
            if (surface_.running()) syncSurface();
            if (surface_.running() || child_ > 0 || usbChild_ > 0 || usbRead_ >= 0 || tone_>0) schedule();
            return true;
        }
        if (page_ == codes) { pollCodes(); finishPoll(); return true; }
        if (page_ == mhd || page_ == beamer) { pollControl(); finishPoll(); return true; }
        cds_.poll(bd_mono_ms());
        if (!usesWorker(page_) || telemetryFailed_) {
            if (telemetryFailed_) renderNativeOnly(bd_mono_ms());
            finishPoll(); return true;
        }
        if (page_ == road) {
            const uint64_t now = bd_mono_ms();
            if (child_ < 0 && wasRunning) stopWorker();
            if (child_ < 0 && now >= roadRetryAt_) {
                startWorker();
                roadRetryAt_ = now + 1500;
            }
            if (socket_ >= 0 && !childStopping_) {
                for (unsigned i = 0; i < 8; ++i) {
                    road_jet_frame packet;
                    const ssize_t got = recv(socket_, &packet, sizeof packet, 0);
                    if (got <= 0) break;
                    if (got == static_cast<ssize_t>(sizeof packet)) updateRoad(packet, bd_mono_ms());
                }
            }
            const unsigned timeout = roadMode_ == ROAD_JET_MOST_PEDAL ? ROAD_JET_MOST_STALE_MS : ROAD_JET_STALE_MS;
            if (!fresh(bd_mono_ms(),roadSample_,timeout)) setRoadMode(ROAD_JET_WAITING);
            finishPoll();
            return true;
        }
        if (child_ < 0 && wasRunning) {
            stopWorker();
            status(page_, "Worker stopped. Reopen the page to retry.");
            clear(page_);
            telemetryFailed_ = true;
            renderNativeOnly(bd_mono_ms());
            finishPoll();
            return true;
        }
        if (child_ < 0 && !startWorker()) {
            status(page_, "Cannot start local telemetry.");
            telemetryFailed_ = true;
            renderNativeOnly(bd_mono_ms());
            finishPoll();
            return true;
        }
        if (socket_ >= 0 && workerPage_ == page_) {
            char packet[BD_MAX_PACKET];
            const uint64_t now = bd_mono_ms();
            for (unsigned i = 0; i < 8; ++i) {
                const ssize_t got = recv(socket_, packet, sizeof packet, 0);
                if (got <= 0) break;
                render(packet, static_cast<unsigned>(got), now);
            }
            const unsigned timeout=page_==warm ? unsigned(WARM_STALE_MS) :
                                   page_==shift || page_==launchPage ? unsigned(DRIVE_STALE_MS) : unsigned(BD_STALE_MS);
            if (!fresh(now,lastPacket_,timeout)) {
                if (received_) {
                    clear(page_);
                    received_ = false;
                }
                lastPacket_ = now;
            }
            if (!received_) renderNativeOnly(now);
        }
        finishPoll();
        return true;
    }
};

extern "C" {
PluginAppInfo pluginAppInfo = {1, ID6_PLUGIN_NAME, "local-development", 1,
                              create_app<ID6LibraryLab>, destroy_app};
}
