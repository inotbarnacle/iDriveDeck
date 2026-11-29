#include "plugin_factory.h"
#ifdef ID6_COMPANION
#include "companion_surface.h"
#else
#define ID6_MENU_NAME "XDriveControl"
#endif
#include "diagnostic_worker.h"
#include "diagnostic_gateway.h"
#include <stdio.h>
#include <sys/wait.h>

namespace {
const unsigned kMapPoll = 0x4d48444du;
const unsigned kMapClear = 0x4d484443u;
const char kMapWorker[] = "/var/opt/hmi/data/ID5/Plugins/" ID6_MENU_NAME "/xdrive-control-qnx";
}

class XDriveControlApp : public bmw::PluginApp {
#ifdef ID6_COMPANION
    CompanionSurface companion_;
#endif
    pid_t child_;
    int pipe_;
    unsigned generation_;
    char result_[4096];
    size_t used_;
    bool overflow_;

    void text(unsigned model,const char* value) {
        bmw::DataTable<1> table;
        table.at(0,0).m_impl=new bmw::Variant::ObjectContainer<bmw::BasicString<char> >(bmw::BasicString<char>(value));
        updateModel(model,table);
    }
    void status(const char* value) {
        text(50u,value);
#ifdef ID6_COMPANION
        companion_.update(50u,value);
#endif
    }
    void reap() {
        if (child_<=0) return;
        pid_t ended=waitpid(child_,0,WNOHANG);
        if (ended==child_ || (ended<0 && errno==ECHILD && kill(child_,0)!=0 && errno==ESRCH)) child_=-1;
    }
    void stopWorker() {
        ++generation_;
        if (pipe_>=0) { close(pipe_); pipe_=-1; }
        reap();
        if (child_>0) kill(child_,SIGTERM);
    }
    void postStatusEvent(unsigned key, unsigned delay) {
        bmw::Parcel data;
        data.writeUInt32(key);
        data.writeUInt32(generation_);
        post(bmw::Message(0x40000003u,data),delay);
    }
    void postPoll() { postStatusEvent(kMapPoll,100u); }

    template <unsigned Value, unsigned Function> bool selectMap(const bmw::Parcel&) {
        reap();
        if (pipe_>=0 || child_>0) return true;
        ++generation_; // a prior result's dismissal cannot erase this request
        int channel[2];
        if (pipe(channel)<0) { status("Could not start xDrive request"); return true; }
        const char argument[]={static_cast<char>('0'+Value),0};
        const char* mode=Function==1 ? "--status" : "--drive-mode";
        const DiagnosticGateway gateway("/var/opt/hmi/data/ID5/Plugins/" ID6_MENU_NAME "/gateway-ip.txt");
        const char* worker=kMapWorker;
        const char* args[]={worker,"--host",gateway.host(),mode,argument,0};
        if (fcntl(channel[0],F_SETFL,O_NONBLOCK)>=0 &&
            fcntl(channel[0],F_SETFD,FD_CLOEXEC)>=0 && fcntl(channel[1],F_SETFD,FD_CLOEXEC)>=0)
            child_=launch(args,channel[1]);
        close(channel[1]);
        if (child_<0) {
            close(channel[0]);
            status("Could not start xDrive request");
            return true;
        }
        pipe_=channel[0];
        used_=0;
        overflow_=false;
        status(Function==1 ? "Reading transfer case mode..." : "Sending drive mode request...");
        postPoll();
        return true;
    }

public:
    XDriveControlApp(bmw::IDispatcher& d,bmw::BasicString<char> name,unsigned maj,unsigned min,
            bmw::RHMIInterfaceVersion version,const bmw::Bundle& cfg,const bmw::Bundle& res)
        : PluginApp(d,name,maj,min,version,cfg,res),child_(-1),pipe_(-1),
          generation_(0),
          used_(0),overflow_(false)
           {}
    virtual ~XDriveControlApp() { stopWorker(); }
    virtual bool onFinalize() {
#ifdef ID6_COMPANION
        companion_.close();
#endif
        stopWorker();
        return true;
    }
    virtual bool onInit() {
#ifdef ID6_COMPANION
        companion_.bind(*this);
#endif
        stopWorker();
        typedef bmw::Delegate<bool,const bmw::Parcel&> Action;
        Action action;
        action.m_obj=this;
        action.m_exec=&Action::execImpl<XDriveControlApp,&XDriveControlApp::selectMap<0,1> >;
        addHandler(21u,action);
        action.m_exec=&Action::execImpl<XDriveControlApp,&XDriveControlApp::selectMap<0,2> >;
        addHandler(22u,action);
        action.m_exec=&Action::execImpl<XDriveControlApp,&XDriveControlApp::selectMap<1,2> >;
        addHandler(23u,action);
        text(51u,"In Park, parking brake set. Engine off, or running on F-series DSC_25.");
        status("");
        if (child_>0) postPoll();
        return true;
    }
    virtual bool invokeDataUpdate(unsigned key,const bmw::Parcel& data) {
#ifdef ID6_COMPANION
        if (companion_.poll(key)) return true;
#endif
        if (key!=kMapPoll && key!=kMapClear) return PluginApp::invokeDataUpdate(key,data);
        unsigned generation;
        if (!data.readUInt32(generation)) return false;
        if (generation!=generation_) return true;
        if (key==kMapClear) { status(""); return true; }
        if (pipe_>=0) {
            char chunk[512];
            ssize_t n=read(pipe_,chunk,sizeof chunk);
            if (n>0) {
                const size_t available=sizeof result_-1-used_;
                const size_t copied=static_cast<size_t>(n)<available ? static_cast<size_t>(n) : available;
                memcpy(result_+used_,chunk,copied);
                used_+=copied;
                if (copied<static_cast<size_t>(n)) overflow_=true;
            }
            else if (n==0 || (errno!=EINTR && errno!=EAGAIN && errno!=EWOULDBLOCK)) {
                const bool failed=n<0;
                close(pipe_);
                pipe_=-1;
                while (used_ && (result_[used_-1]=='\n' || result_[used_-1]=='\r')) --used_;
                result_[used_]=0;
                if (failed) status("Could not read the diagnostic response. Mode unconfirmed; read transfer case mode again.");
                else if (overflow_) status("Diagnostic response exceeded the display limit. Mode unconfirmed; read transfer case mode again.");
                else status(used_ ? result_ : "No result received from the diagnostic worker.");
                if (!failed && !overflow_ && (!strncmp(result_,"Confirmed: ",11) || !strncmp(result_,"Accepted by DME: Map ",21)))
                    postStatusEvent(kMapClear,3500u);
            }
        }
        reap();
        if (pipe_>=0 || child_>0) postPoll();
        return true;
    }
};

extern "C" {
PluginAppInfo pluginAppInfo={1,ID6_MENU_NAME,"owner-development",1,
                            create_app<XDriveControlApp>,destroy_app};
}
