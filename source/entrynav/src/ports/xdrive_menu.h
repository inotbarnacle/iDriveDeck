#ifndef ID6_XDRIVE_MENU_H
#define ID6_XDRIVE_MENU_H

#include "xdrive_report.h"
#include "gauge_core.h"
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>

class XDriveControlApp : public bmw::PluginApp {
    enum { pollKey = 0x58445250u };
#ifdef ID6_COMPANION
    CompanionSurface companion_;
#endif
    pid_t child_;
    int reply_;
    unsigned generation_;
    unsigned used_;
    bool focused_, overflow_;
    uint64_t lastReport_;
    xdrive_report report_;

    void publish(unsigned model, const char *text) {
#ifdef ID6_N57_CONTROL
        if (model==50u) {
            bmw::DataTable<1> rows;
            rows.at(0,0).m_impl=new bmw::Variant::ObjectContainer<bmw::BasicString<char> >(bmw::BasicString<char>(text));
            updateModel(model,rows);
        } else
#endif
        updateModel(model,bmw::BasicString<char>(text));
#ifdef ID6_COMPANION
        companion_.update(model,text);
#endif
    }

    void reap() {
        if (child_ <= 0) return;
        const pid_t result = waitpid(child_,0,WNOHANG);
        if (result == child_ || (result < 0 && errno == ECHILD && kill(child_,0) < 0 && errno == ESRCH))
            child_ = -1;
    }

    void closeReply() {
        if (reply_ >= 0) { close(reply_); reply_ = -1; }
    }

    void stopWorker() {
        ++generation_;
        closeReply();
        reap();
        if (child_ > 0) kill(child_,SIGTERM);
    }

    void schedule() {
        bmw::Parcel event;
        event.writeUInt32(pollKey);
        event.writeUInt32(generation_);
        post(bmw::Message(0x40000003u,event),50u);
    }

    bool request(bool status, bool awd) {
        reap();
        if (reply_ >= 0 || child_ > 0) return false;
        int channel[2];
        if (pipe(channel) != 0) {
            publish(50u,"Could not open the diagnostic channel.");
            return false;
        }
        const DiagnosticGateway gateway(ID6_XDRIVE_PATH "/gateway-ip.txt");
        const char *args[] = {ID6_XDRIVE_PATH "/" ID6_XDRIVE_WORKER, "--host", gateway.host(),
                              status ? "--status" : "--drive-mode", awd ? "1" : "0", "--rhmi", 0};
        if (fcntl(channel[0],F_SETFL,O_NONBLOCK) == 0 &&
            fcntl(channel[0],F_SETFD,FD_CLOEXEC) == 0 &&
            fcntl(channel[1],F_SETFD,FD_CLOEXEC) == 0)
            child_ = launch(args,channel[1]);
        close(channel[1]);
        if (child_ <= 0) {
            close(channel[0]);
            publish(50u,"Could not start xDrive diagnostics.");
            return false;
        }
        reply_ = channel[0];
        used_ = 0;
        overflow_ = false;
        memset(&report_,0,sizeof report_);
        ++generation_;
        publish(50u,status ? "Reading transfer case..." : awd ? "Requesting AWD..." : "Requesting RWD...");
        schedule();
        return true;
    }

    bool refresh(const bmw::Parcel&) { request(true,false); return true; }
    bool changeDrive(bool awd) {
        reap();
        if (reply_ >= 0 || child_ > 0)
            publish(50u,"Diagnostics are still running. Confirm again when they finish.");
        else request(false,awd);
        return true;
    }
    bool rearDrive(const bmw::Parcel&) { return changeDrive(false); }
    bool allWheelDrive(const bmw::Parcel&) { return changeDrive(true); }

    bool focus(const bmw::Parcel& event) {
        bool focused;
        if (!event.readBool(focused) || focused_ == focused) return true;
        focused_ = focused;
#ifdef ID6_COMPANION
        companion_.focus(100u,focused);
#endif
        if (focused && (!lastReport_ || bd_mono_ms() - lastReport_ >= 1500)) request(true,false);
        return true;
    }

    void showReport() {
        lastReport_ = bd_mono_ms();
        report_.controller[sizeof report_.controller-1] = 0;
        report_.message[sizeof report_.message-1] = 0;
        publish(51u,report_.mode == XDRIVE_AWD ? "All-wheel drive" :
                    report_.mode == XDRIVE_RWD ? "Rear-wheel drive" : "Mode unavailable");
        publish(52u,report_.controller);
        publish(50u,report_.message);
    }

public:
    XDriveControlApp(bmw::IDispatcher& d, bmw::BasicString<char> name, unsigned major, unsigned minor,
                    bmw::RHMIInterfaceVersion version, const bmw::Bundle& cfg, const bmw::Bundle& res)
        : PluginApp(d,name,major,minor,version,cfg,res), child_(-1), reply_(-1),
          generation_(0), used_(0), focused_(false), overflow_(false), lastReport_(0) {}

    virtual ~XDriveControlApp() { stopWorker(); }

    virtual bool onInit() {
#ifdef ID6_COMPANION
        companion_.bind(*this,100u);
#endif
        stopWorker();
        focused_ = false;
        lastReport_ = 0;
        typedef bmw::Delegate<bool,const bmw::Parcel&> Action;
        Action action;
        action.m_obj = this;
        action.m_exec = &Action::execImpl<XDriveControlApp,&XDriveControlApp::refresh>;
        addHandler(21u,action);
        action.m_exec = &Action::execImpl<XDriveControlApp,&XDriveControlApp::rearDrive>;
        addHandler(22u,action);
        action.m_exec = &Action::execImpl<XDriveControlApp,&XDriveControlApp::allWheelDrive>;
        addHandler(23u,action);
        action.m_exec = &Action::execImpl<XDriveControlApp,&XDriveControlApp::focus>;
        addHandler(100u,1u,action);
        publish(50u,"");
        publish(51u,"Awaiting mode");
        publish(52u,"");
        if (child_ > 0) schedule();
        return true;
    }

    virtual bool onFinalize() {
#ifdef ID6_COMPANION
        companion_.close();
#endif
        stopWorker();
        return true;
    }

    virtual bool invokeDataUpdate(unsigned key, const bmw::Parcel& event) {
#ifdef ID6_COMPANION
        if (companion_.poll(key)) return true;
#endif
        if (key != pollKey) return PluginApp::invokeDataUpdate(key,event);
        unsigned generation;
        if (!event.readUInt32(generation)) return false;
        if (generation != generation_) return true;
        if (reply_ >= 0) {
            unsigned char chunk[512];
            const ssize_t count = read(reply_,chunk,sizeof chunk);
            if (count>0) {
                const size_t room=sizeof report_-used_;
                const size_t copied=static_cast<size_t>(count)<room ? static_cast<size_t>(count) : room;
                memcpy(reinterpret_cast<unsigned char*>(&report_)+used_,chunk,copied);
                used_+=static_cast<unsigned>(copied);
                if (copied<static_cast<size_t>(count)) overflow_=true;
            } else if (count==0 || (errno!=EINTR && errno!=EAGAIN && errno!=EWOULDBLOCK)) {
                closeReply();
                if (count<0) publish(50u,"Could not read the diagnostic response. Mode unconfirmed; read transfer case mode again.");
                else if (overflow_) publish(50u,"Diagnostic response exceeded the display limit. Mode unconfirmed; read transfer case mode again.");
                else if (used_!=sizeof report_) publish(50u,"The xDrive worker ended before reporting a result. Mode unconfirmed.");
                else if (report_.magic!=XDRIVE_REPORT_MAGIC || report_.mode>XDRIVE_AWD ||
                         !memchr(report_.controller,0,sizeof report_.controller) ||
                         !memchr(report_.message,0,sizeof report_.message))
                    publish(50u,"The xDrive worker returned an unsupported response. Mode unconfirmed.");
                else showReport();
            }
        }
        reap();
        if (reply_ >= 0 || child_ > 0) schedule();
        return true;
    }
};

extern "C" {
PluginAppInfo pluginAppInfo={1,ID6_MENU_NAME,"owner-development",1,
                            create_app<XDriveControlApp>,destroy_app};
}
#endif
