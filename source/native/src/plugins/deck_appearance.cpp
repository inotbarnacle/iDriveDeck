#include "plugin_factory.h"
#include "deck_accent.h"
#include "../appearance/mtools_spawn.h"
#ifdef ID6_COMPANION
#include "companion_surface.h"
#endif
#ifndef ID6_MENU_NAME
#define ID6_MENU_NAME "DeckAppearance"
#endif

namespace {
const char kWeather[] = "/var/opt/hmi/data/ID5/Plugins/" ID6_MENU_NAME "/deck-snow-qnx";
const char kAccent[] = "/var/opt/hmi/data/ID5/Plugins/" ID6_MENU_NAME "/deck-accent-qnx";
const char kLog[] = "/dev/shmem/idrivedeck-appearance.log";
const unsigned kTick = 0x4445434bu;
const unsigned kWeatherStatus = 50;
const unsigned kFactoryStatus = 51;
const unsigned kAppStatus = 52;
const unsigned kHealthy = 0x44454348u;

}

class DeckAppearance : public bmw::PluginApp {
#ifdef ID6_COMPANION
    CompanionSurface companion_;
#endif
    pid_t weather_;
    const char* weatherMode_;
    const char* nextWeather_;
    pid_t accent_;
    pid_t restart_;
    bool weatherStopping_;
    bool startupJob_;
    bool appJob_;
    bool tickPending_;

    void displayStatus(unsigned model, const char* text) {
        updateModel(model, bmw::BasicString<char>(text));
#ifdef ID6_COMPANION
        companion_.update(model, text);
#endif
    }

    void weatherStatus(const char* text) {
        displayStatus(kWeatherStatus, text);
    }

    void accentStatus(const char* text) {
        displayStatus(appJob_ ? kAppStatus : kFactoryStatus, text);
    }

    void postCheck(unsigned key, unsigned delay) {
        bmw::Parcel data;
        data.writeUInt32(key);
        post(bmw::Message(0x40000003u, data), delay);
    }

    void schedule() {
        if (tickPending_) return;
        tickPending_ = true;
        postCheck(kTick, 100u);
    }

    void stopWeather() {
        if (weather_ > 0 && !weatherStopping_) {
            weatherStopping_ = true;
            kill(weather_, SIGTERM);
        }
    }

    void startWeather(const char* mode) {
        const char* args[] = {kWeather, "--mode", mode, "--force", "--surface", "1445", 0};
        weather_ = mtools_spawn(args, kLog);
        weatherMode_ = mode;
        weatherStopping_ = false;
        weatherStatus(weather_ > 0 ? (!strcmp(mode, "rain") ? "Rain on" : "Snow on")
                            : "Weather overlay could not start");
        if (weather_ > 0) schedule();
    }

    bool weather(const char* mode) {
        if (weather_ <= 0) startWeather(mode);
        else {
            const char* selected = weatherStopping_ ? nextWeather_ : weatherMode_;
            nextWeather_ = selected && !strcmp(selected, mode) ? 0 : mode;
            stopWeather();
            weatherStatus(nextWeather_ ? "Switching weather" : "Weather off");
        }
        return true;
    }

    bool snow(const bmw::Parcel&) { return weather("snow"); }
    bool rain(const bmw::Parcel&) { return weather("rain"); }

    void accent(const char* action, const char* color, bool startup) {
        if (restart_ > 0) return;
        if (accent_ > 0) {
            if (!startup) {
                const bool app = !strcmp(action, "--app") || !strcmp(action, "--app-default");
                displayStatus(app ? kAppStatus : kFactoryStatus, "Accent update in progress");
            }
            return;
        }
        const char* args[] = {kAccent, action, color, 0};
        accent_ = mtools_spawn(args, kLog);
        startupJob_ = startup;
        appJob_ = !strcmp(action, "--app") || !strcmp(action, "--app-default");
        if (!startup) accentStatus(accent_ > 0 ? "Updating accent…" : "Accent worker could not start");
        if (accent_ > 0) schedule();
    }

    template<unsigned Index, bool App>
    bool apply(const bmw::Parcel&) {
        accent(App ? "--app" : "--apply", id6_accent_presets[Index], false);
        return true;
    }

    template<unsigned Index>
    void addPreset() {
        typedef bmw::Delegate<bool, const bmw::Parcel&> Action;
        Action action;
        action.m_obj = this;
        action.m_exec = &Action::execImpl<DeckAppearance, &DeckAppearance::apply<Index, false> >;
        addHandler(Index < 16 ? 30u + Index : 80u + Index - 16u, action);
        action.m_exec = &Action::execImpl<DeckAppearance, &DeckAppearance::apply<Index, true> >;
        addHandler(Index < 16 ? 60u + Index : 90u + Index - 16u, action);
    }

    bool restore(const bmw::Parcel&) {
        accent("--restore", 0, false);
        return true;
    }

    bool defaultAppAccent(const bmw::Parcel&) {
        accent("--app-default", 0, false);
        return true;
    }

    void restartStatus(const char* text) {
        displayStatus(50u, text);
        displayStatus(kFactoryStatus, text);
        displayStatus(kAppStatus, text);
    }

    bool restart(const bmw::Parcel&) {
        if (restart_ > 0) return true;
        if (accent_ > 0) {
            restartStatus("Wait for the accent update to finish");
            return true;
        }
        const char* args[] = {kAccent, "--restart", 0};
        restart_ = mtools_spawn(args, kLog);
        restartStatus(restart_ > 0 ? "Restarting iDrive…" : "Could not start the iDrive restart");
        if (restart_ > 0) schedule();
        return true;
    }

    void accentResult(int code) {
        if (code == 0 || code == 17)
            accentStatus(appJob_ ? "App accent saved. Restart iDrive to refresh menus"
                           : "Restart iDrive to see the factory accent");
        else if (code == 20 || code == 21) accentStatus("Factory accent restored. Restart iDrive");
        else if (code == 12 || code == 30) accentStatus("This iDrive theme is unsupported");
        else if (code == 19) accentStatus("Accent update failed. Select Factory accent");
        else if (code == 32) accentStatus("App accent preference could not be saved");
        else if (!startupJob_) accentStatus("Accent update failed");
    }

public:
    DeckAppearance(bmw::IDispatcher& d, bmw::BasicString<char> name, unsigned major, unsigned minor,
                   bmw::RHMIInterfaceVersion version, const bmw::Bundle& cfg, const bmw::Bundle& res)
        : PluginApp(d, name, major, minor, version, cfg, res), weather_(-1), weatherMode_(0), nextWeather_(0), accent_(-1), restart_(-1),
          weatherStopping_(false),
          startupJob_(false), appJob_(false), tickPending_(false) {}

    bool onInit() {
#ifdef ID6_COMPANION
        companion_.bind(*this);
#endif
        typedef bmw::Delegate<bool, const bmw::Parcel&> Action;
        Action action;
        action.m_obj = this;
        action.m_exec = &Action::execImpl<DeckAppearance, &DeckAppearance::snow>;
        addHandler(20u, action);
        action.m_exec = &Action::execImpl<DeckAppearance, &DeckAppearance::rain>;
        addHandler(26u, action);
        addPreset<0>();
        addPreset<1>();
        addPreset<2>();
        addPreset<3>();
        addPreset<4>();
        addPreset<5>();
        addPreset<6>();
        addPreset<7>();
        addPreset<8>();
        addPreset<9>();
        addPreset<10>();
        addPreset<11>();
        addPreset<12>();
        addPreset<13>();
        addPreset<14>();
        addPreset<15>();
        addPreset<16>();
        addPreset<17>();
        addPreset<18>();
        addPreset<19>();
        action.m_exec = &Action::execImpl<DeckAppearance, &DeckAppearance::restore>;
        addHandler(46u, action);
        action.m_exec = &Action::execImpl<DeckAppearance, &DeckAppearance::defaultAppAccent>;
        addHandler(76u, action);
        action.m_exec = &Action::execImpl<DeckAppearance, &DeckAppearance::restart>;
        addHandler(47u, action);
        if (access("/var/opt/hmi/data/ID5/DeckAppearance-accent/probation", F_OK) == 0) {
            accent("--started", 0, true);
            postCheck(kHealthy, 60000u);
        }
        return true;
    }

    bool onFinalize() {
#ifdef ID6_COMPANION
        companion_.close();
#endif
        nextWeather_ = 0;
        stopWeather();
        return true;
    }

    bool invokeDataUpdate(unsigned key, const bmw::Parcel& data) {
#ifdef ID6_COMPANION
        if (companion_.poll(key)) return true;
#endif
        if (key == kHealthy) {
            if (accent_ > 0 || restart_ > 0) postCheck(kHealthy, 100u);
            else accent("--healthy", 0, true);
            return true;
        }
        if (key != kTick) return PluginApp::invokeDataUpdate(key, data);
        tickPending_ = false;
        int code;
        if (weather_ > 0 && mtools_reap(weather_, &code)) {
            weather_ = -1;
            const char* next = nextWeather_;
            nextWeather_ = 0;
            if (next) startWeather(next);
            else if (!weatherStopping_) weatherStatus("Weather overlay ended");
        }
        if (accent_ > 0 && mtools_reap(accent_, &code)) {
            accent_ = -1;
            if (!startupJob_ || code == 20 || code == 21) accentResult(code);
        }
        if (restart_ > 0 && mtools_reap(restart_, &code)) {
            restart_ = -1;
            restartStatus("iDrive did not restart");
        }
        if (weather_ > 0 || accent_ > 0 || restart_ > 0) schedule();
        return true;
    }
};

extern "C" {
PluginAppInfo pluginAppInfo = {1, ID6_MENU_NAME, "iDriveDeck", 1,
                               create_app<DeckAppearance>, destroy_app};
}
