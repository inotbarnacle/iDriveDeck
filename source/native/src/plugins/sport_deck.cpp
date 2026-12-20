// Native NBT EVO RA plugin for SportDeck (power, torque, vitals, and G-force).
#include "plugin_factory.h"
#ifdef ID6_COMPANION
#include "companion_surface.h"
#else
#define ID6_MENU_NAME "SportDeck"
#endif

#include "diagnostic_gateway.h"
#include "diagnostic_worker.h"
#include "gauge_coexistence.h"
#include "gauge_core.h"
#include "gauge_preferences.h"
#include "sport_frame.h"
#include "sport_n57.h"
#include "n57.h"
#include "hmi_state_activity.h"
#include "power_history.h"
#include "power_rpm_plot.h"
#include "../../../entrynav/src/cds_fallback.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>

namespace {
const char kWorker[] = "/var/opt/hmi/data/ID5/Plugins/" ID6_MENU_NAME "/sportdeck-collector-qnx";
const char kN57Worker[] = "/var/opt/hmi/data/ID5/Plugins/" ID6_MENU_NAME "/boostdeck-collector-qnx";
const char kGatewayFile[] = "/var/opt/hmi/data/ID5/Plugins/" ID6_MENU_NAME "/gateway-ip.txt";
const char kPrefsFile[] = "/var/opt/hmi/data/ID5/sportdeck-prefs.bin";
const unsigned kPollKey = 0x5350444bu; // SPDK

const unsigned kImgBarFirst = 59100u;
const unsigned kImgPowerBarFirst = 59200u;
const unsigned kImgTorqueBarFirst = 59300u;
const unsigned kImgGForceFirst = 59400u;

const unsigned kHpScales[] = {240u, 320u, 360u, 480u, 600u, 800u};
const unsigned kNmScales[] = {350u, 450u, 500u, 650u, 800u, 1000u};
const unsigned kHpCount = sizeof(kHpScales) / sizeof(kHpScales[0]);
const unsigned kNmCount = sizeof(kNmScales) / sizeof(kNmScales[0]);
}

class SportDeck : public bmw::PluginApp {
#ifdef ID6_COMPANION
    CompanionSurface companion_;
#endif
    int socket_;
    pid_t child_;
    unsigned generation_;
    bool visible_, stopping_, metric_;
    unsigned hpIdx_, nmIdx_;
    double peakG_;
    uint64_t opened_, retry_;
    sport_frame frame_;
    CdsFallback cds_;
    char labels_[12][96];
    unsigned barImg_[4];
    unsigned powerImg_, torqueImg_, gImg_;

    PowerHistory recorded_, saved_;
    bool recording_, saved_review_, saved_blocked_;
    unsigned shown_, focused_, valid_states_, hidden_generation_;
    int n57_setting_;
    unsigned n57_index_;
    uint64_t received_;
    enum { LineCount = PowerRpmPlot::Segments * 2 };
    int line_image_[LineCount], line_y_[LineCount], line_height_[LineCount];
    char graph_caption_[192], measurement_status_[96];

    // Keep the existing CSV path so SportDeck can open PowerDeck measurements.
    const char* savedPath() const { return "/var/opt/hmi/data/ID5/PowerDeck.last.csv"; }
    void setMeasurementStatus(const char* text) {
        snprintf(measurement_status_, sizeof measurement_status_, "%s", text);
        updateModel(112u, bmw::BasicString<char>(measurement_status_));
#ifdef ID6_COMPANION
        companion_.update(112u, measurement_status_);
#endif
    }
    void invalidateGraph() {
        for (unsigned i=0; i<LineCount; ++i) line_image_[i]=line_y_[i]=line_height_[i]=-1;
        graph_caption_[0]=0;
    }
    bool saveMeasurement() {
        recording_=false;
        const bool have_data=recorded_.size()!=0;
        const bool saved=have_data && recorded_.save(savedPath());
        setMeasurementStatus(!have_data ? "No data to save" : saved ? "Measurement saved" : "Could not save measurement");
        updateCollection();
        return saved;
    }
    bool startMeasurement(const bmw::Parcel&) {
        if (saved_review_ || saved_blocked_ || !(shown_&valid_states_&1u)) return true;
        if (n57_setting_!=1) {
            setMeasurementStatus("Recording requires a valid N57 profile");
            return true;
        }
        recorded_.clear();
        recording_=true;
        setMeasurementStatus("REC | Recording N57 data");
        updateCollection();
        return true;
    }
    bool stopMeasurement(const bmw::Parcel&) { saveMeasurement(); return true; }
    void updateCollection() {
        const bool active=!saved_review_ && !saved_blocked_ && (shown_&valid_states_&1u) &&
                          ((focused_&1u) || recording_);
        if (active==visible_) return;
        visible_=active;
        ++hidden_generation_;
        memset(&frame_, 0, sizeof frame_);
        received_=0;
        opened_=bd_mono_ms();
        retry_=0;
        if (!active) {
            stopWorker();
            if (recording_) {
                bmw::Parcel data;
                data.writeUInt32(0x50575356u); data.writeUInt32(hidden_generation_);
                post(bmw::Message(0x40000003u, data), 1000u);
            }
        }
        refresh();
    }
    template <unsigned Bit, unsigned Key> bool stateActivity(const bmw::Map<unsigned,bmw::Variant>& event) {
        bool value=false;
        const bool valid=hmiStateBool(event,Key,value);
#ifdef ID6_COMPANION
        if (Key==4u) companion_.focus(Bit==1u ? 100u : 111u,valid && value);
#endif
        if (valid) valid_states_|=Bit;
        else valid_states_&=~Bit;
        if (Bit==2u) {
            if (!valid) saved_blocked_=true;
            else if (Key==23u && !value) saved_blocked_=false;
        }
        hmiStateActivity(shown_,focused_,Bit,Key,event);
        if (Bit==2u && Key==23u) {
            const bool review=(shown_&valid_states_&2u)!=0;
            if (review && !saved_review_) {
                if (recording_) saveMeasurement();
                saved_.clear(); saved_.load(savedPath());
                invalidateGraph();
            }
            saved_review_=review;
        }
        updateCollection();
        if (saved_review_) drawSavedGraph();
        return true;
    }

    void property(unsigned component,unsigned key,unsigned value) {
        bmw::Parcel parcel; parcel.writeUInt32(value); setProperty(component,key,parcel);
    }
    void graphLine(unsigned index,unsigned component,unsigned model,int asset,int y,int height) {
        if (y!=line_y_[index]) { property(component,21u,static_cast<unsigned>(y));line_y_[index]=y; }
        if (height!=line_height_[index]) { property(component,10u,static_cast<unsigned>(height));line_height_[index]=height; }
        if (asset!=line_image_[index]) { updateModel(model,bmw::ImageID(static_cast<unsigned>(asset)));line_image_[index]=asset; }
    }
    void graphCaption(unsigned model,const char* text) {
        if (strcmp(text,graph_caption_)) {
            updateModel(model,bmw::BasicString<char>(text));
            snprintf(graph_caption_,sizeof graph_caption_,"%s",text);
        }
    }
    void drawSavedGraph() {
        if (*graph_caption_) return; /* The loaded CSV is immutable while review is open. */
        PowerRpmPlot plot;plot.build(saved_);
        for(unsigned series=0;series<2;++series) for(unsigned line=0;line<PowerRpmPlot::Segments;++line) {
            const unsigned i=series*PowerRpmPlot::Segments+line;
            int a=0,b=0,asset=64202,y=PowerRpmPlot::Top,height=3;
            if (plot.segment(series,line,a,b)) {
                asset=63000+static_cast<int>(series)*(PowerRpmPlot::Height*2+1)+(b-a)+PowerRpmPlot::Height;
                y+=a<b ? a : b;height=abs(b-a)+3;
            }
            graphLine(i,4000u+i,2400u+i,asset,y,height);
        }
        updateModel(2499u,bmw::ImageID(64300u));
        char caption[192];
        if (!saved_.size()) snprintf(caption,sizeof caption,"No saved measurement");
        else if (!plot.validRun) snprintf(caption,sizeof caption,"Need a continuous rise in RPM");
        else if (!plot.drawableSegments()) snprintf(caption,sizeof caption,"Not enough RPM coverage");
        else if (plot.peakKw>plot.kwMax)
            snprintf(caption,sizeof caption,
                     "Peaks: %.0f Nm @ %.0f RPM | %.0f kW / %.0f PS (off scale)",
                     plot.peakNm,plot.peakNmRpm,plot.peakKw,
                     PowerRpmPlot::metricHorsepower(plot.peakKw));
        else snprintf(caption,sizeof caption,
                      "Peaks: %.0f Nm @ %.0f RPM | %.0f kW / %.0f PS @ %.0f RPM",
                      plot.peakNm,plot.peakNmRpm,plot.peakKw,
                      PowerRpmPlot::metricHorsepower(plot.peakKw),plot.peakKwRpm);
        graphCaption(2500u,caption);
    }
    void loadPrefs() {
        FILE* f = fopen(kPrefsFile, "rb");
        if (!f) return;
        unsigned char d[5];
        if (fread(d, 1, sizeof d, f) == sizeof d && fgetc(f) == EOF && !ferror(f) &&
            d[0] == 'S' && d[1] == 1 && d[2] < kHpCount && d[3] < kNmCount && d[4] <= 1) {
            hpIdx_ = d[2];
            nmIdx_ = d[3];
            metric_ = d[4] != 0;
        }
        fclose(f);
    }

    void savePrefs() {
        const unsigned char d[5] = {
            'S', 1, static_cast<unsigned char>(hpIdx_),
            static_cast<unsigned char>(nmIdx_), static_cast<unsigned char>(metric_ ? 1 : 0)
        };
        savePersistentBytes(kPrefsFile, d, sizeof d);
    }

    void reap() {
        if (child_ <= 0) return;
        pid_t ended = waitpid(child_, 0, WNOHANG);
        if (ended == child_ || (ended < 0 && errno == ECHILD && kill(child_, 0) < 0 && errno == ESRCH)) {
            child_ = -1;
            stopping_ = false;
        }
    }

    void stopWorker() {
        reap();
        if (child_ > 0 && !stopping_) {
            kill(child_, SIGTERM);
            stopping_ = true;
        }
    }

    void shutdown() {
#ifdef ID6_COMPANION
        companion_.close();
#endif
        if (recording_ && recorded_.size()) recorded_.save(savedPath());
        recording_=false;
        saved_review_=saved_blocked_=false;
        shown_=focused_=valid_states_=0;
        visible_ = false;
        ++generation_;
        cds_.stop();
        stopWorker();
        if (socket_ >= 0) close(socket_);
        socket_ = -1;
    }

    void postPoll() {
        bmw::Parcel parcel;
        parcel.writeUInt32(kPollKey);
        parcel.writeUInt32(generation_);
        post(bmw::Message(0x40000003u, parcel), visible_ ? 50u : 250u);
    }

    void setText(unsigned idx, const char* value) {
        if (idx >= 12u) return;
        if (strcmp(labels_[idx], value)) {
            snprintf(labels_[idx], sizeof labels_[idx], "%s", value);
            const unsigned model = idx < 10 ? 50u + idx : 68u + (idx-10);
            updateModel(model, bmw::BasicString<char>(value));
#ifdef ID6_COMPANION
            companion_.update(model, value);
#endif
        }
    }

    void updateScaleLabels() {
        char buf[32];
        snprintf(buf, sizeof buf, "Max %u", kHpScales[hpIdx_]);
        setText(2u, buf);
        snprintf(buf, sizeof buf, "Max %u", kNmScales[nmIdx_]);
        setText(3u, buf);
    }

    bool fresh(unsigned sig, uint64_t now, uint64_t limit) const {
        return (frame_.valid & (1u << sig)) != 0u &&
               frame_.sample_ms[sig] >= opened_ &&
               frame_.sample_ms[sig] <= now &&
               (now - frame_.sample_ms[sig]) < limit;
    }

    void refresh() {
        const uint64_t now = bd_mono_ms();
        char buf[96];
        sport_frame display = frame_;
        bool rpm = fresh(SPORT_SIG_RPM, now, SPORT_STALE_MS);
        bool torque = fresh(SPORT_SIG_TORQUE, now, SPORT_STALE_MS);
        bool oil = fresh(SPORT_SIG_OIL_TEMP, now, SPORT_TEMP_STALE_MS);
        bool coolant = fresh(SPORT_SIG_COOLANT, now, SPORT_TEMP_STALE_MS);
        bool lateral = fresh(SPORT_SIG_GFORCE, now, SPORT_STALE_MS);
        bool longitudinal = lateral;
        if (n57_setting_==0) {
            double value;
            if (!rpm && cds_.get(CdsFallback::RPM, value)) {
                display.rpm = static_cast<unsigned>(value);
                rpm = true;
            }
            if (!torque) torque = cds_.get(CdsFallback::TORQUE, display.torque_nm);
            if (!oil) oil = cds_.get(CdsFallback::OIL, display.oil_temp_c);
            if (!coolant) coolant = cds_.get(CdsFallback::COOLANT, display.coolant_c);
            if (!lateral && cds_.get(CdsFallback::LAT_ACCEL, value)) {
                display.lat_g = value / 9.80665;
                lateral = true;
            }
            if (!longitudinal && cds_.get(CdsFallback::LON_ACCEL, value)) {
                display.lon_g = value / 9.80665;
                longitudinal = true;
            }
            display.power_hp = sport_compute_hp(display.torque_nm, display.rpm);
        }

        /* Power */
        unsigned lStep = 0u;
        if (torque && rpm) {
            snprintf(buf, sizeof buf, "%.0f hp", display.power_hp);
            lStep = sport_step(display.power_hp, 0.0, static_cast<double>(kHpScales[hpIdx_]), SPORT_POWER_BAR_STEPS);
        } else {
            strcpy(buf, "--");
        }
        setText(0u, buf);
        if (kImgPowerBarFirst + lStep != powerImg_) {
            powerImg_ = kImgPowerBarFirst + lStep;
            updateModel(65u, bmw::ImageID(powerImg_));
        }

        /* Torque */
        unsigned rStep = 0u;
        if (torque) {
            snprintf(buf, sizeof buf, "%.0f Nm", display.torque_nm);
            rStep = sport_step(display.torque_nm, 0.0, static_cast<double>(kNmScales[nmIdx_]), SPORT_POWER_BAR_STEPS);
        } else {
            strcpy(buf, "--");
        }
        setText(1u, buf);
        if (kImgTorqueBarFirst + rStep != torqueImg_) {
            torqueImg_ = kImgTorqueBarFirst + rStep;
            updateModel(66u, bmw::ImageID(torqueImg_));
        }

        /* RPM */
        if (rpm) {
            snprintf(buf, sizeof buf, "%u RPM", display.rpm);
        } else {
            strcpy(buf, "-- RPM");
        }
        setText(4u, buf);

        /* Left Vitals: Oil Temp, Boost, Oil Press, Coolant */
        unsigned steps[4] = {0u, 0u, 0u, 0u};
        if (oil) {
            double v = metric_ ? display.oil_temp_c : display.oil_temp_c * 1.8 + 32.0;
            snprintf(buf, sizeof buf, "%.0f %s", v, metric_ ? "\260C" : "\260F");
            steps[0] = sport_step(display.oil_temp_c, 50.0, 150.0, SPORT_BAR_STEPS);
        } else strcpy(buf, "--");
        setText(5u, buf);

        if (fresh(SPORT_SIG_BOOST, now, SPORT_STALE_MS)) {
            double v = metric_ ? display.boost_bar : display.boost_bar * 14.5037738;
            snprintf(buf, sizeof buf, metric_ ? "%.2f bar" : "%.1f psi", v);
            steps[1] = sport_step(display.boost_bar, 0.0, 2.0, SPORT_BAR_STEPS);
        } else strcpy(buf, "--");
        setText(6u, buf);

        if (fresh(SPORT_SIG_OIL_PRESS, now, SPORT_STALE_MS)) {
            double v = metric_ ? display.oil_press_bar : display.oil_press_bar * 14.5037738;
            snprintf(buf, sizeof buf, metric_ ? "%.1f bar" : "%.0f psi", v);
            steps[2] = sport_step(display.oil_press_bar, 0.0, 7.0, SPORT_BAR_STEPS);
        } else strcpy(buf, "--");
        setText(7u, buf);

        if (coolant) {
            double v = metric_ ? display.coolant_c : display.coolant_c * 1.8 + 32.0;
            snprintf(buf, sizeof buf, "%.0f %s", v, metric_ ? "\260C" : "\260F");
            steps[3] = sport_step(display.coolant_c, 50.0, 130.0, SPORT_BAR_STEPS);
        } else strcpy(buf, "--");
        setText(8u, buf);

        for (unsigned i = 0u; i < 4u; ++i) {
            unsigned img = kImgBarFirst + steps[i];
            if (img != barImg_[i]) {
                barImg_[i] = img;
                updateModel(61u + i, bmw::ImageID(img));
            }
        }

        /* Right Panel: 2D G-Force */
        unsigned gIdx = SPORT_G_GRID * SPORT_G_GRID; // transparent when DSC has no sample
        if (lateral && longitudinal) {
            double mag = sqrt(display.lat_g * display.lat_g + display.lon_g * display.lon_g);
            if (mag > peakG_) peakG_ = mag;
            gIdx = sport_gforce_index(display.lat_g, display.lon_g);
            snprintf(buf, sizeof buf, "%+.2f g", display.lat_g);
            setText(9u, buf);
            snprintf(buf, sizeof buf, "%+.2f g", display.lon_g);
            setText(10u, buf);
            snprintf(buf, sizeof buf, "Peak  %.2f g", peakG_);
        } else {
            if (lateral) {
                snprintf(buf, sizeof buf, "%+.2f g", display.lat_g);
                setText(9u, buf);
            } else setText(9u, "--");
            if (longitudinal) {
                snprintf(buf, sizeof buf, "%+.2f g", display.lon_g);
                setText(10u, buf);
            } else setText(10u, "--");
            if (peakG_ > 0.0) snprintf(buf, sizeof buf, "Peak  %.2f g", peakG_);
            else strcpy(buf, "Waiting for motion data");
        }
        setText(11u, buf);
        if (kImgGForceFirst + gIdx != gImg_) {
            gImg_ = kImgGForceFirst + gIdx;
            updateModel(67u, bmw::ImageID(gImg_));
        }
    }

    void tick() {
        reap();
        if (saved_review_) { drawSavedGraph(); return; }
        const uint64_t now = bd_mono_ms();
        cds_.poll(now);
        if (!visible_) return;
        if (socket_ < 0) { refresh(); return; }
        if (child_ <= 0 && now >= retry_) {
            const DiagnosticGateway gateway(kGatewayFile);
            retry_=now+2000;
            if (n57_setting_==1) {
                unsigned current=0;
                if (n57_settings(&current)==1 && current==n57_index_) {
                    char pin[9], port[6], signals[24];
                    snprintf(pin,sizeof pin,"%06X",n57_index_);
                    snprintf(port,sizeof port,"%u",SPORT_N57_PORT);
                    snprintf(signals,sizeof signals,"%llu",static_cast<unsigned long long>(sportN57Signals()));
                    const char* args[]={kN57Worker,"--host",gateway.host(),"--session","--diesel",
                                        "--n57-sgbd",pin,"--signals",signals,"--udp-port",port,0};
                    child_=launch(args,-1);
                }
            } else if (n57_setting_==0) {
                const char* args[]={kWorker,"--host",gateway.host(),0};
                child_=launch(args,-1);
            }
        }
        for (unsigned i=0; i<8u; ++i) {
            char packet[BD_MAX_PACKET];
            struct sockaddr_in peer;
            socklen_t size=sizeof peer;
            const ssize_t length=recvfrom(socket_,packet,sizeof packet,0,
                                          reinterpret_cast<struct sockaddr*>(&peer),&size);
            if (length<0) break;
            if (stopping_) continue;
            if (n57_setting_==1) {
                bd_frame source;
                sport_frame converted;
                if (sportN57Packet(packet,static_cast<size_t>(length),now,received_,source,converted)) {
                    frame_=converted;
                    received_=source.sent_ms;
                    PowerPoint sample;
                    if (recording_ && powerPointFromFrame(source,now,sample)) {
                        recorded_.push(sample);
                        if (recorded_.size()==PowerHistory::Capacity) saveMeasurement();
                    }
                }
            } else if (n57_setting_==0 && length==static_cast<ssize_t>(sizeof(sport_frame)) &&
                       ntohs(peer.sin_port)==SPORT_ACTIVE_PORT) {
                memcpy(&frame_,packet,sizeof frame_);
            }
        }
        refresh();
    }

public:
    SportDeck(bmw::IDispatcher& d, bmw::BasicString<char> name, unsigned maj, unsigned mn,
              bmw::RHMIInterfaceVersion rhmi, const bmw::Bundle& cfg, const bmw::Bundle& res)
        : bmw::PluginApp(d, name, maj, mn, rhmi, cfg, res),
          socket_(-1), child_(-1), generation_(0u), visible_(false), stopping_(false),
          metric_(true), hpIdx_(2u), nmIdx_(2u), peakG_(0.0), opened_(0u), retry_(0u),
          powerImg_(0u), torqueImg_(0u), gImg_(0u), recording_(false), saved_review_(false), saved_blocked_(false),
          shown_(0), focused_(0), valid_states_(0), hidden_generation_(0), n57_setting_(0),
          n57_index_(0), received_(0) {
        memset(&frame_, 0, sizeof frame_);
        memset(labels_, 0, sizeof labels_);
        memset(barImg_, 0, sizeof barImg_);
        measurement_status_[0]=0;
        invalidateGraph();
    }

    virtual ~SportDeck() { shutdown(); }
    virtual bool onFinalize() { shutdown(); return true; }

    template <unsigned Idx> bool selectHp(const bmw::Parcel&) {
        hpIdx_ = Idx;
        savePrefs();
        updateScaleLabels();
        char msg[48];
        snprintf(msg, sizeof msg, "Power max: %u HP", kHpScales[hpIdx_]);
        updateModel(110u, bmw::BasicString<char>(msg));
#ifdef ID6_COMPANION
        companion_.update(70u, msg);
#endif
        refresh();
        return true;
    }

    template <unsigned Idx> bool selectNm(const bmw::Parcel&) {
        nmIdx_ = Idx;
        savePrefs();
        updateScaleLabels();
        char msg[48];
        snprintf(msg, sizeof msg, "Torque max: %u Nm", kNmScales[nmIdx_]);
        updateModel(110u, bmw::BasicString<char>(msg));
#ifdef ID6_COMPANION
        companion_.update(70u, msg);
#endif
        refresh();
        return true;
    }

    template <bool Metric> bool selectUnits(const bmw::Parcel&) {
        metric_ = Metric;
        savePrefs();
        refresh();
        return true;
    }

    bool resetPeakG(const bmw::Parcel&) {
        peakG_ = 0.0;
        refresh();
        return true;
    }

    template <bool (SportDeck::*Fn)(const bmw::Parcel&)> void bindAction(unsigned id) {
        typedef bmw::Delegate<bool, const bmw::Parcel&> Handler;
        Handler h;
        h.m_obj = this;
        h.m_exec = &Handler::execImpl<SportDeck, Fn>;
        addHandler(id, h);
    }

    virtual bool onInit() {
        shutdown();
        recorded_.clear(); saved_.clear();
        memset(&frame_,0,sizeof frame_);
        memset(labels_,0,sizeof labels_);
        memset(barImg_,0,sizeof barImg_);
        received_=0; powerImg_=torqueImg_=gImg_=0;
        invalidateGraph();
#ifdef ID6_COMPANION
        companion_.bind(*this,100u,111u);
#endif
        loadPrefs();
        n57_setting_=n57_settings(&n57_index_);
        socket_=gauge_bind(n57_setting_ ? static_cast<unsigned>(SPORT_N57_PORT) : static_cast<unsigned>(SPORT_PORT));
        if (n57_setting_!=0 && socket_<0) return false;
        // A pinned or invalid N57 profile must never substitute CDS for DDE data.
        if (n57_setting_==0)
            cds_.start(*this, (1u << CdsFallback::ENGINE_RPM) | (1u << CdsFallback::ENGINE_TORQUE) |
                              (1u << CdsFallback::TEMPERATURE) | (1u << CdsFallback::ACCELERATION), bd_mono_ms());
        typedef bmw::Delegate<bool,const bmw::Map<unsigned,bmw::Variant>&> StateAction;
        StateAction state; state.m_obj=this;
        state.m_exec=&StateAction::execImpl<SportDeck,&SportDeck::stateActivity<1u,23u> >; addHandlerWithMap(100u,11u,state);
        state.m_exec=&StateAction::execImpl<SportDeck,&SportDeck::stateActivity<1u,4u> >; addHandlerWithMap(100u,1u,state);
        state.m_exec=&StateAction::execImpl<SportDeck,&SportDeck::stateActivity<2u,23u> >; addHandlerWithMap(111u,11u,state);
        state.m_exec=&StateAction::execImpl<SportDeck,&SportDeck::stateActivity<2u,4u> >; addHandlerWithMap(111u,1u,state);
        bindAction<&SportDeck::startMeasurement>(160u);
        bindAction<&SportDeck::stopMeasurement>(161u);
        bindAction<&SportDeck::selectHp<0u> >(20u);
        bindAction<&SportDeck::selectHp<1u> >(21u);
        bindAction<&SportDeck::selectHp<2u> >(22u);
        bindAction<&SportDeck::selectHp<3u> >(23u);
        bindAction<&SportDeck::selectHp<4u> >(24u);
        bindAction<&SportDeck::selectHp<5u> >(25u);
        bindAction<&SportDeck::selectNm<0u> >(30u);
        bindAction<&SportDeck::selectNm<1u> >(31u);
        bindAction<&SportDeck::selectNm<2u> >(32u);
        bindAction<&SportDeck::selectNm<3u> >(33u);
        bindAction<&SportDeck::selectNm<4u> >(34u);
        bindAction<&SportDeck::selectNm<5u> >(35u);
        bindAction<&SportDeck::selectUnits<true> >(40u);
        bindAction<&SportDeck::selectUnits<false> >(41u);
        bindAction<&SportDeck::resetPeakG>(42u);
        updateScaleLabels();
        setMeasurementStatus(n57_setting_<0 ? "Invalid N57 profile" : n57_setting_==1 ? "Power calculated from DDE torque" : "");
        refresh();
        postPoll();
        return true;
    }

    virtual bool invokeDataUpdate(unsigned key, const bmw::Parcel& data) {
#ifdef ID6_COMPANION
        if (companion_.poll(key)) return true;
#endif
        if (key==0x50575356u) {
            unsigned generation;
            if (data.readUInt32(generation) && generation==hidden_generation_ && !visible_ && recording_)
                saveMeasurement();
            return true;
        }
        if (key != kPollKey) return bmw::PluginApp::invokeDataUpdate(key, data);
        unsigned gen;
        if (!data.readUInt32(gen)) return false;
        if (gen != generation_) return true;
        tick();
        if (gen == generation_) postPoll();
        return true;
    }
};

extern "C" {
PluginAppInfo pluginAppInfo = {1, ID6_MENU_NAME, "community-sportdeck", 1,
                               create_app<SportDeck>, destroy_app};
}
