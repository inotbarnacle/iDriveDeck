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
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>

namespace {
const char kWorker[] = "/var/opt/hmi/data/ID5/Plugins/" ID6_MENU_NAME "/sportdeck-collector-qnx";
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
    char labels_[12][96];
    unsigned barImg_[4];
    unsigned powerImg_, torqueImg_, gImg_;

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
        visible_ = false;
        ++generation_;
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

        /* Power */
        unsigned lStep = 0u;
        if (fresh(SPORT_SIG_TORQUE, now, SPORT_STALE_MS) && fresh(SPORT_SIG_RPM, now, SPORT_STALE_MS)) {
            snprintf(buf, sizeof buf, "%.0f hp", frame_.power_hp);
            lStep = sport_step(frame_.power_hp, 0.0, static_cast<double>(kHpScales[hpIdx_]), SPORT_POWER_BAR_STEPS);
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
        if (fresh(SPORT_SIG_TORQUE, now, SPORT_STALE_MS)) {
            snprintf(buf, sizeof buf, "%.0f Nm", frame_.torque_nm);
            rStep = sport_step(frame_.torque_nm, 0.0, static_cast<double>(kNmScales[nmIdx_]), SPORT_POWER_BAR_STEPS);
        } else {
            strcpy(buf, "--");
        }
        setText(1u, buf);
        if (kImgTorqueBarFirst + rStep != torqueImg_) {
            torqueImg_ = kImgTorqueBarFirst + rStep;
            updateModel(66u, bmw::ImageID(torqueImg_));
        }

        /* RPM */
        if (fresh(SPORT_SIG_RPM, now, SPORT_STALE_MS)) {
            snprintf(buf, sizeof buf, "%u RPM", frame_.rpm);
        } else {
            strcpy(buf, "-- RPM");
        }
        setText(4u, buf);

        /* Left Vitals: Oil Temp, Boost, Oil Press, Coolant */
        unsigned steps[4] = {0u, 0u, 0u, 0u};
        if (fresh(SPORT_SIG_OIL_TEMP, now, SPORT_TEMP_STALE_MS)) {
            double v = metric_ ? frame_.oil_temp_c : frame_.oil_temp_c * 1.8 + 32.0;
            snprintf(buf, sizeof buf, "%.0f %s", v, metric_ ? "\260C" : "\260F");
            steps[0] = sport_step(frame_.oil_temp_c, 50.0, 150.0, SPORT_BAR_STEPS);
        } else strcpy(buf, "--");
        setText(5u, buf);

        if (fresh(SPORT_SIG_BOOST, now, SPORT_STALE_MS)) {
            double v = metric_ ? frame_.boost_bar : frame_.boost_bar * 14.5037738;
            snprintf(buf, sizeof buf, metric_ ? "%.2f bar" : "%.1f psi", v);
            steps[1] = sport_step(frame_.boost_bar, 0.0, 2.0, SPORT_BAR_STEPS);
        } else strcpy(buf, "--");
        setText(6u, buf);

        if (fresh(SPORT_SIG_OIL_PRESS, now, SPORT_STALE_MS)) {
            double v = metric_ ? frame_.oil_press_bar : frame_.oil_press_bar * 14.5037738;
            snprintf(buf, sizeof buf, metric_ ? "%.1f bar" : "%.0f psi", v);
            steps[2] = sport_step(frame_.oil_press_bar, 0.0, 7.0, SPORT_BAR_STEPS);
        } else strcpy(buf, "--");
        setText(7u, buf);

        if (fresh(SPORT_SIG_COOLANT, now, SPORT_TEMP_STALE_MS)) {
            double v = metric_ ? frame_.coolant_c : frame_.coolant_c * 1.8 + 32.0;
            snprintf(buf, sizeof buf, "%.0f %s", v, metric_ ? "\260C" : "\260F");
            steps[3] = sport_step(frame_.coolant_c, 50.0, 130.0, SPORT_BAR_STEPS);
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
        if (fresh(SPORT_SIG_GFORCE, now, SPORT_STALE_MS)) {
            double mag = sqrt(frame_.lat_g * frame_.lat_g + frame_.lon_g * frame_.lon_g);
            if (mag > peakG_) peakG_ = mag;
            gIdx = sport_gforce_index(frame_.lat_g, frame_.lon_g);
            snprintf(buf, sizeof buf, "%+.2f g", frame_.lat_g);
            setText(9u, buf);
            snprintf(buf, sizeof buf, "%+.2f g", frame_.lon_g);
            setText(10u, buf);
            snprintf(buf, sizeof buf, "Peak  %.2f g", peakG_);
        } else {
            setText(9u, "--");
            setText(10u, "--");
            if (peakG_ > 0.0) snprintf(buf, sizeof buf, "Peak  %.2f g", peakG_);
            else strcpy(buf, "Waiting for DSC");
        }
        setText(11u, buf);
        if (kImgGForceFirst + gIdx != gImg_) {
            gImg_ = kImgGForceFirst + gIdx;
            updateModel(67u, bmw::ImageID(gImg_));
        }
    }

    void tick() {
        reap();
        if (!visible_ || socket_ < 0) return;
        const uint64_t now = bd_mono_ms();
        if (child_ <= 0 && now >= retry_) {
            const DiagnosticGateway gateway(kGatewayFile);
            const char* args[] = {kWorker, "--host", gateway.host(), 0};
            child_ = launch(args, -1);
            retry_ = now + 2000;
        }
        for (unsigned i = 0u; i < 8u; ++i) {
            sport_frame candidate;
            struct sockaddr_in peer;
            socklen_t sz = sizeof peer;
            ssize_t len = recvfrom(socket_, &candidate, sizeof candidate, 0,
                                   reinterpret_cast<struct sockaddr*>(&peer), &sz);
            if (len < 0) break;
            if (len == static_cast<ssize_t>(sizeof candidate) &&
                ntohs(peer.sin_port) == SPORT_ACTIVE_PORT && !stopping_) {
                frame_ = candidate;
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
          powerImg_(0u), torqueImg_(0u), gImg_(0u) {
        memset(&frame_, 0, sizeof frame_);
        memset(labels_, 0, sizeof labels_);
        memset(barImg_, 0, sizeof barImg_);
    }

    virtual ~SportDeck() { shutdown(); }
    virtual bool onFinalize() { shutdown(); return true; }

    bool visibility(const bmw::Parcel& e) {
        bool nv;
        if (e.readBool(nv) && nv != visible_) {
            visible_ = nv;
            memset(&frame_, 0, sizeof frame_);
            opened_ = bd_mono_ms();
            retry_ = 0u;
            if (!visible_) stopWorker();
            else tick();
        }
        return true;
    }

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
#ifdef ID6_COMPANION
        companion_.bind(*this);
#endif
        loadPrefs();
        socket_ = gauge_bind(SPORT_PORT);
        if (socket_ < 0) return false;
        typedef bmw::Delegate<bool, const bmw::Parcel&> Handler;
        Handler show;
        show.m_obj = this;
        show.m_exec = &Handler::execImpl<SportDeck, &SportDeck::visibility>;
        addHandler(100u, 11u, show);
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
        refresh();
        postPoll();
        return true;
    }

    virtual bool invokeDataUpdate(unsigned key, const bmw::Parcel& data) {
#ifdef ID6_COMPANION
        if (companion_.poll(key)) return true;
#endif
        if (key != kPollKey) return bmw::PluginApp::invokeDataUpdate(key, data);
        unsigned gen;
        if (!data.readUInt32(gen)) return false;
        if (socket_ < 0 || gen != generation_) return true;
        tick();
        if (socket_ >= 0 && gen == generation_) postPoll();
        return true;
    }
};

extern "C" {
PluginAppInfo pluginAppInfo = {1, ID6_MENU_NAME, "community-sportdeck", 1,
                               create_app<SportDeck>, destroy_app};
}
