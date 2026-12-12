#include "plugin_factory.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {
const char bridge[] = "/var/opt/hmi/data/ID5/Plugins/WiredCarPlay/nbt_carplay";
const char pairing[] = "/var/opt/hmi/data/ID5/wired-carplay-pairing";
const char logPath[] = "/dev/shmem/idrivedeck-wired-carplay.log";
const unsigned kPoll = 0x5743504cu;
}

class WiredCarPlay : public bmw::PluginApp {
    pid_t child_;
    bool enabled_;
    bool polling_;

    void stopReceiver() {
        enabled_ = false;
        if (child_ > 0) kill(child_, SIGTERM);
    }

    void startReceiver() {
        if (mkdir(pairing, 0700) < 0 && errno != EEXIST) return;
        const int input = open("/dev/null", O_RDONLY);
        const int log = open(logPath, O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (input >= 0 && log >= 0) {
            const char *args[] = {bridge, "--auto", "--no-iap2-factory", "--state", pairing, 0};
            const char *env[] = {"PATH=/proc/boot:/bin:/usr/bin:/sbin:/usr/sbin",
                "LD_LIBRARY_PATH=/lib:/usr/lib:/boot/lib:/opt/sys/lib:/opt/mm/lib",
                "NBT_CP_PATCH=/dev/null/unused", 0};
            const int fds[] = {input, log, log};
            struct inheritance flags;
            memset(&flags, 0, sizeof flags);
            flags.flags = SPAWN_SETSIGDEF | SPAWN_SETSIGMASK;
            sigfillset(&flags.sigdefault);
            sigemptyset(&flags.sigmask);
            child_ = spawn(bridge, 3, fds, &flags, const_cast<char* const*>(args), const_cast<char* const*>(env));
        }
        if (input >= 0) close(input);
        if (log >= 0) close(log);
    }

    void poll(unsigned ms) {
        if (polling_) return;
        polling_ = true;
        bmw::Parcel data;
        data.writeUInt32(kPoll);
        post(bmw::Message(0x40000003u, data), ms);
    }

public:
    WiredCarPlay(bmw::IDispatcher& d,bmw::BasicString<char> name,unsigned major,unsigned minor,
                 bmw::RHMIInterfaceVersion v,const bmw::Bundle& cfg,const bmw::Bundle& res)
        : PluginApp(d,name,major,minor,v,cfg,res),child_(-1),enabled_(false),polling_(false) {}
    virtual ~WiredCarPlay() { stopReceiver(); }
    virtual bool onFinalize() { stopReceiver(); return true; }
    virtual bool onInit() {
        enabled_ = true;
        poll(1000);
        return true;
    }

    virtual bool invokeDataUpdate(unsigned key, const bmw::Parcel& data) {
        if (key != kPoll) return PluginApp::invokeDataUpdate(key, data);
        polling_ = false;
        if (!enabled_) return true;
        if (child_ > 0) {
            const pid_t result = waitpid(child_, 0, WNOHANG);
            if (result == child_ || (result < 0 && errno == ECHILD && kill(child_, 0) < 0 && errno == ESRCH))
                child_ = -1;
        }
        if (child_ <= 0) startReceiver();
        poll(child_ > 0 ? 3000 : 10000);
        return true;
    }
};
extern "C" {
PluginAppInfo pluginAppInfo={1,"WiredCarPlay","iDriveDeck",1,create_app<WiredCarPlay>,destroy_app};
}
