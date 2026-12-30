// BoostDeck, a native iDrive plugin for the EntryNav2. Models are touched only on the HMI dispatcher.
// Network diagnostics run in the separate collector process, never in HmiMain3D.
#include "plugin_factory.h"
#include "cds_fallback.h"
#include "gauge_core.h"
#include "dial_scales.h"
#include "diagnostic_worker.h"
#include "settings.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#if defined(__arm__)
// C++98 target ABI gates. Host builds have 64-bit pointers and cannot prove these.
typedef char bd_pointer_size[(sizeof(void*)==4) ? 1 : -1];
typedef char bd_parcel_size[(sizeof(bmw::Parcel)==20) ? 1 : -1];
typedef char bd_message_size[(sizeof(bmw::Message)==80 && __alignof__(bmw::Message)==8) ? 1 : -1];
typedef char bd_std_string_size[(sizeof(std::string)==4) ? 1 : -1];
typedef char bd_delegate_size[(sizeof(bmw::Delegate<bool,const bmw::Parcel&>)==8) ? 1 : -1];
#endif

namespace {
// In the installed AppFramework, this message reads a UInt32 key from its
// Parcel and dispatches through the primary invokeDataUpdate virtual.
const unsigned kDataUpdateMessage = 0x40000003u;
const unsigned kPollKey = 0x4244504cu; // BDPL, private to this app
// Upstream's faster timing: the screen takes a new frame every 25 ms while the collector runs.
const unsigned kActivePollIntervalMs = 25u;
const unsigned kIdlePollIntervalMs = 250u;
const char kCollector[] = ENA_BOOSTDECK_WORKER;
// The Temperature setting: C or F on one line. Fahrenheit, upstream's unit, until one is picked.
const char kTemperatureFile[] = ENA_DATA_DIR "/boostdeck-temperature";
const unsigned kCelsius = 0, kFahrenheit = 1;
typedef char dial_count_check[sizeof(kDialScales)/sizeof(kDialScales[0]) == BD_COUNT ? 1 : -1];
typedef char unit_count_check[sizeof(kTemperatureUnits)/sizeof(kTemperatureUnits[0]) == 2 ? 1 : -1];

bool temperature_reading(unsigned i) { return i==BD_IAT || i==BD_TRANS || i==BD_COOLANT; }

unsigned load_temperature_unit() { return load_setting(kTemperatureFile, 'F')=='C' ? kCelsius : kFahrenheit; }
void save_temperature_unit(unsigned unit) { save_setting(kTemperatureFile, unit==kCelsius ? "C\n" : "F\n"); }
}

class BoostDeck : public bmw::PluginApp {
    int fd_;
    unsigned poll_generation_;
    bd_frame frame_;
    CdsFallback cds_;
    uint64_t received_;
    pid_t collector_;
    bool stopping_;
    bool gauges_visible_;
    unsigned temperature_unit_;
    uint64_t retry_at_;
    void startVisibleCollector();
    void selectTemperatureUnit(unsigned unit);
    char labels_[BD_COUNT][128];
    unsigned images_[BD_COUNT];
    void postPoll();
public:
    BoostDeck(bmw::IDispatcher& d, bmw::BasicString<char> name, unsigned maj, unsigned mn,
              bmw::RHMIInterfaceVersion rhmi, const bmw::Bundle& cfg, const bmw::Bundle& res)
        : bmw::PluginApp(d,name,maj,mn,rhmi,cfg,res), fd_(-1), poll_generation_(0),
          received_(0), collector_(-1), stopping_(false), gauges_visible_(false),
          temperature_unit_(kFahrenheit), retry_at_(0) {
        resetDisplay();
    }
    virtual ~BoostDeck() { shutdown(); }
    virtual bool onInit();
    virtual bool onFinalize() { shutdown(); return true; }
    virtual bool invokeDataUpdate(unsigned key, const bmw::Parcel& data);
    bool gaugeVisibility(const bmw::Parcel&);
    template <unsigned Unit> bool changeTemperatureUnit(const bmw::Parcel&) {
        selectTemperatureUnit(Unit);
        save_temperature_unit(Unit);
        return true;
    }
    void reapCollector() {
        if (collector_ <= 0) return;
        pid_t ended = waitpid(collector_, 0, WNOHANG);
        if (ended == collector_ || (ended < 0 && errno == ECHILD)) {
            collector_ = -1;
            stopping_ = false;
        }
    }
    void stopCollector() {
        reapCollector();
        if (collector_ > 0 && !stopping_) {
            kill(collector_, SIGTERM);
            stopping_ = true;
        }
    }
    void shutdown() {
        gauges_visible_=false;
        ++poll_generation_;
        cds_.stop();
        stopCollector();
        if (fd_>=0) { close(fd_); fd_=-1; }
    }
    void resetDisplay() {
        memset(&frame_,0,sizeof frame_); memset(labels_,0,sizeof labels_);
        memset(images_,0,sizeof images_);
        received_=0;
    }
    void refresh();
    void poll();
};

bool BoostDeck::onInit() {
    shutdown();
    resetDisplay();
    struct sockaddr_in a;
    fd_=socket(AF_INET,SOCK_DGRAM,0);
    memset(&a,0,sizeof a); a.sin_family=AF_INET; a.sin_port=htons(BD_UDP_PORT);
    a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    if (fd_>=0 && (fcntl(fd_,F_SETFL,O_NONBLOCK)<0 || fcntl(fd_,F_SETFD,FD_CLOEXEC)<0 ||
        bind(fd_,reinterpret_cast<struct sockaddr*>(&a),sizeof a)<0)) {
        close(fd_); fd_=-1;
    }
    bmw::Delegate<bool,const bmw::Parcel&> action;
    action.m_obj=this;
    // BMW sends event 11 with a bool when this HMI state becomes visible or hidden.
    action.m_exec=&bmw::Delegate<bool,const bmw::Parcel&>::execImpl<BoostDeck,&BoostDeck::gaugeVisibility>;
    addHandler(100u,11u,action);
    typedef bmw::Delegate<bool,const bmw::Parcel&> Action;
    // The Temperature screen's buttons (tools/make_bars.py): Celsius is action 70, Fahrenheit 71.
    action.m_exec=&Action::execImpl<BoostDeck,&BoostDeck::changeTemperatureUnit<kCelsius> >;
    addHandler(70u,action);
    action.m_exec=&Action::execImpl<BoostDeck,&BoostDeck::changeTemperatureUnit<kFahrenheit> >;
    addHandler(71u,action);
    // Each row's name is a label too (tools/make_bars.py), so the head unit draws it in its own font.
    for (unsigned i=0;i<BD_COUNT;++i) updateModel(120u+i,bmw::BasicString<char>(kDialScales[i].name));
    selectTemperatureUnit(load_temperature_unit());
    bmw::Parcel visible(true);
    for (unsigned i=0;i<BD_COUNT;++i) setProperty(200u+i,3u,visible);
    refresh();
    cds_.start(*this,1u<<CdsFallback::TEMPERATURE,bd_mono_ms());
    postPoll();
    return true;
}

bool BoostDeck::gaugeVisibility(const bmw::Parcel& event) {
    bool visible;
    if (!event.readBool(visible) || gauges_visible_==visible) return true;
    gauges_visible_=visible;
    if (visible) {
        retry_at_=0;
        startVisibleCollector();
    } else {
        stopCollector();
        received_=0;
        memset(&frame_,0,sizeof frame_);
        refresh();
    }
    return true;
}

void BoostDeck::startVisibleCollector() {
    if (!gauges_visible_ || collector_>0 || fd_<0 ||
        bd_mono_ms()<retry_at_) return;
    char host[16];
    worker_gateway(host);
    const char *args[]={kCollector,"--host",host,"--session",0};
    collector_=launch(args,-1);
    retry_at_=bd_mono_ms()+2000;
}

void BoostDeck::selectTemperatureUnit(unsigned unit) {
    temperature_unit_=unit;
    char label[48];
    snprintf(label,sizeof label,"Selected: %s",kTemperatureUnits[unit].name);
    updateModel(111u,bmw::BasicString<char>(label));
    refresh();
}

void BoostDeck::postPoll() {
    // The framework copies the Message and Parcel into its own queue. Entries
    // carry only data, so clearing the queue needs no code from this module.
    bmw::Parcel data;
    data.writeUInt32(kPollKey);
    data.writeUInt32(poll_generation_);
    bmw::Message message(kDataUpdateMessage, data);
    post(message, collector_ > 0 ? kActivePollIntervalMs : kIdlePollIntervalMs);
}

bool BoostDeck::invokeDataUpdate(unsigned key, const bmw::Parcel& data) {
    if (key!=kPollKey) return bmw::PluginApp::invokeDataUpdate(key,data);
    unsigned generation;
    if (!data.readUInt32(generation)) return false;
    if (generation!=poll_generation_) return true;
    poll();
    if (generation==poll_generation_) postPoll();
    return true;
}

void BoostDeck::poll() {
    cds_.poll(bd_mono_ms());
    reapCollector();
    startVisibleCollector();
    // A bounded non-blocking drain: at most 8 * 512 bytes per UI tick.
    char data[BD_MAX_PACKET];
    for (unsigned n=0;fd_>=0 && n<8;++n) {
        ssize_t k=recv(fd_,data,sizeof data,0);
        if (k<=0) break;
        bd_frame next;
        if (gauges_visible_ && !stopping_ && bd_parse(data,static_cast<size_t>(k),&next) &&
            next.sent_ms && next.sent_ms<=bd_mono_ms() &&
            (!received_ || next.sent_ms>=received_)) {
            frame_=next; received_=next.sent_ms; // queued UDP does not reset sample age
        }
    }
    refresh();
}

void BoostDeck::refresh() {
    uint64_t elapsed=received_ ? bd_mono_ms()-received_ : static_cast<uint64_t>(BD_STALE_MS);
    for (unsigned i=0;i<BD_COUNT;++i) {
        char label[128];
        const DialScale& scale = kDialScales[i];
        unsigned image = kBarFirst;
        double x=frame_.value[i];
        const bool diagnostic=received_ && bd_is_fresh(&frame_,i,elapsed);
        const bool native=gauges_visible_ && !diagnostic && i==BD_COOLANT && cds_.get(CdsFallback::COOLANT,x);
        if (diagnostic || native) {
            const char *prefix = frame_.demo && i==BD_BOOST ? "Demo " : "";
            const bool celsius = temperature_reading(i) && temperature_unit_==kCelsius;
            const char *unit = temperature_reading(i) ? kTemperatureUnits[temperature_unit_].unit : scale.unit;
            const char *unit_space = *unit ? " " : "";
            // The row's name has its own label (set in onInit); this one has the value and its unit.
            const char *format = i==BD_BOOST ? "%s%+.1f%s%s" : i==BD_RAIL ? "%s%.0f%s%s" : "%s%.1f%s%s";
            double reading = bd_display_value(i,x,celsius ? 1 : 0); // metric only changes temperatures here
            if (i==BD_BOOST && fabs(reading)<0.05) reading=0;
            snprintf(label,sizeof label,format,prefix,reading,unit_space,unit);
            double fraction=(x-scale.minimum)/(scale.maximum-scale.minimum);
            if (fraction<0) fraction=0;
            if (fraction>1) fraction=1;
            unsigned step=static_cast<unsigned>(fraction*kDialSteps+.5);
            if (step) {
                image += step;
            }
        } else {
            strcpy(label,"--");
        }
        if (image!=images_[i]) {
            updateModel(60u+i,bmw::ImageID(image));
            images_[i]=image;
        }
        if (strcmp(label,labels_[i])) {
            updateModel(50u+i,bmw::BasicString<char>(label));
            strcpy(labels_[i],label);
        }
    }

}

extern "C" {
PLUGIN_EXPORT PluginAppInfo pluginAppInfo = {1, "BoostDeck", "owner-development", 1,
                              create_app<BoostDeck>, destroy_app};
}
