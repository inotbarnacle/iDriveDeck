#include "plugin_factory.h"
#include "diagnostic_worker.h"
#include "diagnostic_gateway.h"
#include "dme_descriptions.h"
#include "engine_status.h"
#include <stdint.h>
#include <stdio.h>
#include <sys/wait.h>

namespace {
const unsigned kCodesPollKey = 0x4543504cu;
const unsigned kCodePageSize = 4;
const char kEngineWorker[] = "/var/opt/hmi/data/ID5/Plugins/EngineCodes/engine-codes-qnx";

// Count all display rows but keep only the requested page. Repeat the raw
// code and status on continuation rows, including across a page boundary.
struct CodePage {
    unsigned start, rows, records;
    char left[kCodePageSize][48], right[kCodePageSize][160];
    void add(const char *label,const char *detail) {
        const unsigned row=rows++;
        if (row<start || row>=start+kCodePageSize) return;
        const unsigned slot=row-start;
        snprintf(left[slot],sizeof left[slot],"%s",label);
        snprintf(right[slot],sizeof right[slot],"%s",detail);
    }
    void record(const char *line,int length,unsigned available) {
        unsigned code,status;
        int used=0;
        if (length!=static_cast<int>(sizeof("XXXXXX  status SS")-1) ||
            sscanf(line,"%6x  status %2x%n",&code,&status,&used)!=2 || used!=length) {
            char message[160];
            snprintf(message,sizeof message,"%.*s",length,line);
            add("",message);
            return;
        }
        ++records;
        char label[32], detail[engine_status::width+1];
        snprintf(label,sizeof label,"%06X  [0x%02X]",code,status);
        // The request selects matching records. Other supported bits on
        // those records still describe the test, including incomplete tests.
        unsigned flags=status & available;
        const char *description=dme_code_description(code);
        const bool show_description=!flags || strcmp(description,"Description unavailable");
        while (flags) {
            engine_status::next_flags(detail,flags);
            add(label,detail);
        }
        if (show_description) add(label,description);
    }
};
}

#if defined(__arm__)
typedef char codes_message_size[(sizeof(bmw::Message)==80 && __alignof__(bmw::Message)==8) ? 1 : -1];
#endif

class EngineCodes : public bmw::PluginApp {
    const char* worker_;
    pid_t codes_pid_;
    int codes_fd_;
    char code_result_[4096];
    size_t code_size_;
    unsigned code_page_;
    unsigned poll_generation_;

    void startCodes(bool clear);
    void pollCodes();
    void renderCodes();
    void reapWorker() {
        if (codes_pid_<=0) return;
        pid_t ended=waitpid(codes_pid_,0,WNOHANG);
        if (ended==codes_pid_ || (ended<0 && errno==ECHILD && kill(codes_pid_,0)!=0 && errno==ESRCH)) codes_pid_=-1;
    }
    void stopWorker() {
        ++poll_generation_;
        if (codes_fd_>=0) { close(codes_fd_); codes_fd_=-1; }
        reapWorker();
        if (codes_pid_>0) kill(codes_pid_,SIGTERM);
    }
    void postPoll() {
        bmw::Parcel data;
        data.writeUInt32(kCodesPollKey);
        data.writeUInt32(poll_generation_);
        post(bmw::Message(0x40000003u,data),100u);
    }

public:
    EngineCodes(bmw::IDispatcher& dispatcher, bmw::BasicString<char> name,
                unsigned major, unsigned minor, bmw::RHMIInterfaceVersion version,
                const bmw::Bundle& config, const bmw::Bundle& resources,
                const char* worker=kEngineWorker)
        : PluginApp(dispatcher,name,major,minor,version,config,resources),
          worker_(worker), codes_pid_(-1), codes_fd_(-1), code_size_(0),
          code_page_(0), poll_generation_(0) {}

    virtual ~EngineCodes() { stopWorker(); }
    virtual bool onInit() {
        stopWorker();
        typedef bmw::Delegate<bool,const bmw::Parcel&> Action;
        Action action;
        action.m_obj=this;
        action.m_exec=&Action::execImpl<EngineCodes,&EngineCodes::readEngine>;
        addHandler(23u,action);
        action.m_exec=&Action::execImpl<EngineCodes,&EngineCodes::clearEngine>;
        addHandler(27u,action);
        action.m_exec=&Action::execImpl<EngineCodes,&EngineCodes::nextCodes>;
        addHandler(29u,action);
        code_size_=0;
        code_page_=0;
        clearRows();
        updateModel(80u,bmw::BasicString<char>("Select Read engine codes"));
        updateModel(89u,bmw::BasicString<char>("Engine fault memory"));
        updateModel(90u,bmw::BasicString<char>("Clears stored codes and freeze-frame data"));
        if (codes_pid_>0) postPoll();
        return true;
    }
    virtual bool onFinalize() { stopWorker(); return true; }
    virtual bool invokeDataUpdate(unsigned key, const bmw::Parcel& data) {
        if (key!=kCodesPollKey) return PluginApp::invokeDataUpdate(key,data);
        unsigned generation;
        if (!data.readUInt32(generation)) return false;
        if (generation!=poll_generation_) return true;
        pollCodes();
        if (codes_fd_>=0 || codes_pid_>0) postPoll();
        return true;
    }

    bool readEngine(const bmw::Parcel&) { startCodes(false); return true; }
    bool clearEngine(const bmw::Parcel&) { startCodes(true); return true; }
    bool nextCodes(const bmw::Parcel&) {
        if (codes_fd_<0 && code_size_) { ++code_page_; renderCodes(); }
        return true;
    }
    void clearRows() {
        for (unsigned i=0;i<kCodePageSize;++i) {
            updateModel(81u+i,bmw::BasicString<char>(""));
            updateModel(91u+i,bmw::BasicString<char>(""));
        }
    }
};

void EngineCodes::startCodes(bool clear) {
    reapWorker();
    if (codes_fd_>=0) return;
    if (codes_pid_>0) {
        updateModel(80u,bmw::BasicString<char>("Finishing previous diagnostics. Try again in a moment."));
        return;
    }
    int channel[2];
    if (pipe(channel)<0) {
        updateModel(80u,bmw::BasicString<char>("Could not start diagnostics"));
        return;
    }
    const DiagnosticGateway gateway("/var/opt/hmi/data/ID5/Plugins/" "EngineCodes" "/gateway-ip.txt");
    const char *args[]={worker_,"--host",gateway.host(),clear ? "--clear" : "--codes",0};
    if (fcntl(channel[0],F_SETFL,O_NONBLOCK)>=0 &&
        fcntl(channel[0],F_SETFD,FD_CLOEXEC)>=0 && fcntl(channel[1],F_SETFD,FD_CLOEXEC)>=0) {
        // An older worker ignores this hint. A new argument would prevent it starting.
        char status_env[]="ID6_DTC_STATUS=1";
        codes_pid_=launch(args,channel[1],clear ? 0 : status_env);
    }
    close(channel[1]);
    if (codes_pid_<0) {
        close(channel[0]);
        updateModel(80u,bmw::BasicString<char>("Could not start diagnostics"));
        return;
    }
    codes_fd_=channel[0];
    code_size_=0;
    code_page_=0;
    code_result_[0]=0;
    clearRows();
    updateModel(80u,bmw::BasicString<char>(clear ? "Clearing engine codes..." : "Reading codes..."));
    postPoll();
}

void EngineCodes::pollCodes() {
    if (codes_fd_>=0) {
        ssize_t n=read(codes_fd_,code_result_+code_size_,sizeof code_result_-1-code_size_);
        if (n>0) {
            code_size_+=static_cast<size_t>(n);
            code_result_[code_size_]=0;
            return;
        }
        if (n<0 && (errno==EAGAIN || errno==EWOULDBLOCK || errno==EINTR)) return;
        close(codes_fd_);
        codes_fd_=-1;
        if (code_size_) renderCodes();
        else updateModel(80u,bmw::BasicString<char>("No diagnostic result returned"));
    }
    reapWorker();
}

void EngineCodes::renderCodes() {
    if (!code_size_) return;
    const char *first=strchr(code_result_,'\n');
    const int length=first ? static_cast<int>(first-code_result_) : static_cast<int>(code_size_);
    engine_status::Scan scan;
    const bool enriched=!strncmp(code_result_,"DTC1 ",5);
    if (enriched && (code_result_[code_size_-1]!='\n' || !scan.parse(code_result_,length))) {
        clearRows();
        updateModel(80u,bmw::BasicString<char>("Invalid diagnostic result"));
        return;
    }
    char header[112], text[160];
    if (enriched) scan.title(header,sizeof header);
    else snprintf(header,sizeof header,"%.*s",length,code_result_);
    CodePage page;
    for (;;) {
        page.start=code_page_*kCodePageSize;
        page.rows=page.records=0;
        for (const char *line=first ? first+1 : "";*line;) {
            const char *end=strchr(line,'\n');
            page.record(line,end ? static_cast<int>(end-line) : static_cast<int>(strlen(line)),
                        enriched ? scan.available : 0);
            if (!end) break;
            line=end+1;
        }
        if (!code_page_ || page.start<page.rows) break;
        code_page_=0;
    }
    // A pipe can close between records. Never present a partial report as complete.
    if (enriched && page.records!=scan.expected_records()) {
        clearRows();
        updateModel(80u,bmw::BasicString<char>("Incomplete diagnostic result"));
        return;
    }
    const unsigned pages=(page.rows+kCodePageSize-1)/kCodePageSize;
    if (pages>1) snprintf(text,sizeof text,"%s  (%u/%u)",header,code_page_+1,pages);
    else snprintf(text,sizeof text,"%s",header);
    updateModel(80u,bmw::BasicString<char>(text));
    for (unsigned i=0;i<kCodePageSize;++i) {
        const bool show=page.start+i<page.rows;
        updateModel(81u+i,bmw::BasicString<char>(show ? page.left[i] : ""));
        updateModel(91u+i,bmw::BasicString<char>(show ? page.right[i] : ""));
    }
}

extern "C" {
PluginAppInfo pluginAppInfo = {1, "EngineCodes", "owner-development", 1,
                              create_app<EngineCodes>, destroy_app};
}
