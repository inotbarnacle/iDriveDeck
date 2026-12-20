/* Exercise the production HMI class with real pipes; no diagnostic process runs. */
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include <string>
#include <vector>
#include "gauge_core.h"

static uint64_t fixture_clock() { return 100000; }

static unsigned launches, signals;
static pid_t fixture_child;
static bool child_alive, child_reaped=true;
static bool fail_pipe, fail_launch, fail_read;
static int output=-1, input=-1;
static std::vector<std::vector<std::string> > arguments;

static int fixture_pipe(int channel[2]) {
    if (fail_pipe) { fail_pipe=false;errno=EMFILE;return -1; }
    int result=::pipe(channel);
    if (!result) input=channel[0];
    return result;
}
static pid_t fixture_launch(const char*const* args,int descriptor) {
    assert(child_reaped && output<0);
    std::vector<std::string> invocation;
    for (unsigned i=0;args[i];++i) invocation.push_back(args[i]);
    arguments.push_back(invocation);
    if (fail_launch) { fail_launch=false;errno=EAGAIN;return -1; }
    output=dup(descriptor);assert(output>=0);
    child_alive=true;child_reaped=false;
    return fixture_child=1000+ ++launches;
}
static pid_t fixture_waitpid(pid_t child,int*,int flags) {
    assert(child==fixture_child && flags==WNOHANG && !child_reaped);
    if (child_alive) return 0;
    child_reaped=true;return child;
}
static int fixture_kill(pid_t child,int signal) {
    assert(child==fixture_child);
    if (!signal) { if (child_alive) return 0;errno=ESRCH;return -1; }
    assert(signal==SIGTERM && child_alive);
    ++signals;return 0; // Shutdown may complete after another HMI event arrives.
}
static ssize_t fixture_read(int descriptor,void* bytes,size_t size) {
    assert(descriptor==input);
    if (fail_read) { fail_read=false;errno=EIO;return -1; }
    return ::read(descriptor,bytes,size);
}

#define DIAGNOSTIC_WORKER_H
#define pipe fixture_pipe
#define launch fixture_launch
#define waitpid fixture_waitpid
#define kill fixture_kill
#define read fixture_read
#define bd_mono_ms fixture_clock
#include "../src/plugins/xdrive_control.cpp"
#undef pipe
#undef launch
#undef waitpid
#undef kill
#undef read
#undef bd_mono_ms

static const std::string& text(const XDriveControlApp& app) {
    assert(app.tables.count(50u)==1);
    const std::map<std::pair<unsigned,unsigned>,std::string>& table=app.tables.find(50u)->second;
    assert(table.size()==1 && table.begin()->first==std::make_pair(0u,0u));
    assert(app.texts.find(50u)->second==table.begin()->second);
    return table.begin()->second;
}
static void tick(XDriveControlApp& app) { app.testDeliver(app.testLastMessage(0x58445250u)); }
static void pump(XDriveControlApp& app,unsigned count=24) { for(unsigned i=0;i<count;++i)tick(app); }
static void send(const std::string& bytes) {
    assert(output>=0);
    assert(write(output,bytes.data(),bytes.size())==static_cast<ssize_t>(bytes.size()));
}
static void finish() {
    assert(output>=0 && child_alive);
    close(output);output=-1;child_alive=false;
}
static void checkArguments(const char* option,const char* value) {
    const std::vector<std::string>& args=arguments.back();
    assert(args.size()==6 && args[5]=="--rhmi");
    assert(args[0]=="/var/opt/hmi/data/ID5/Plugins/XDriveControl/xdrive-control-qnx");
    assert(args[1]=="--host" && !args[2].empty() && args[3]==option && args[4]==value);
}

static std::string reportBytes(const std::string& message,unsigned mode=XDRIVE_AWD) {
    xdrive_report report;
    memset(&report,0,sizeof report);
    assert(message.size()<sizeof report.message);
    report.magic=XDRIVE_REPORT_MAGIC;
    report.mode=mode;
    strcpy(report.controller,"DSC_25 0F1860 / LMV 0F1480");
    memcpy(report.message,message.data(),message.size());
    return std::string(reinterpret_cast<const char*>(&report),sizeof report);
}

int main() {
    bmw::IDispatcher dispatcher;bmw::Bundle bundle;bmw::RHMIInterfaceVersion version={1};
    XDriveControlApp app(dispatcher,bmw::BasicString<char>("XDriveControl"),1,0,version,bundle,bundle);
    assert(app.onInit() && text(app).empty());

    app.testAction(21u);checkArguments("--status","0");
    assert(launches==1);
    app.testAction(22u);app.testAction(23u);assert(launches==1);
    const std::string waiting=text(app);
    /* Real pipes exercise arbitrary binary-record boundaries and the original
     * long native Richtext cell, including CRLFs and an unbroken word. */
    const std::string message="Transfer case reports AWD.\r\n\r\n"+
        std::string(230,'W')+"\r\nSafety checks retained.\n"+
        std::string(1050,'x')+"\nFinal diagnostic line.\r\n";
    const std::string report=reportBytes(message);
    send(report.substr(0,173));tick(app);
    send(report.substr(173,417));tick(app);
    send(report.substr(590));
    pump(app);
    assert(text(app)==waiting); // A complete record is provisional until EOF.
    finish();
    app.testAction(22u);assert(launches==1);
    pump(app);
    assert(text(app)==message && text(app).size()>128);
    assert(app.texts[51u]=="All-wheel drive");
    assert(app.texts[52u]=="DSC_25 0F1860 / LMV 0F1480");
    assert(fcntl(input,F_GETFD)<0 && errno==EBADF && child_reaped);

    const unsigned old_poll=app.testLastMessage(0x58445250u);
    app.testAction(22u);checkArguments("--drive-mode","0");
    const std::string next_waiting=text(app);
    app.testDeliver(old_poll);assert(text(app)==next_waiting);
    send(reportBytes("Transfer case confirms RWD.",XDRIVE_RWD));finish();pump(app);
    assert(text(app)=="Transfer case confirms RWD." && app.texts[51u]=="Rear-wheel drive");
    app.testAction(23u);checkArguments("--drive-mode","1");
    send(reportBytes("Transfer case confirms AWD."));finish();pump(app);
    assert(text(app)=="Transfer case confirms AWD.");

    fail_pipe=true;const unsigned attempts=arguments.size();app.testAction(21u);
    assert(arguments.size()==attempts && text(app)=="Could not open the diagnostic channel.");
    fail_launch=true;app.testAction(22u);checkArguments("--drive-mode","0");
    assert(text(app)=="Could not start xDrive diagnostics.");
    assert(fcntl(input,F_GETFD)<0 && errno==EBADF);

    app.testAction(21u);finish();pump(app);
    assert(text(app)=="The xDrive worker ended before reporting a result. Mode unconfirmed.");

    app.testAction(21u);send(report.substr(0,200));tick(app);
    fail_read=true;tick(app);
    assert(text(app)=="Could not read the diagnostic response. Mode unconfirmed; read transfer case mode again.");
    const unsigned busy=launches;
    app.testAction(23u);assert(launches==busy); // Read errors do not release a live PID.
    finish();pump(app);app.testAction(21u);assert(launches==busy+1);

    const std::string exact_capacity(4095,'B');
    send(reportBytes(exact_capacity));finish();pump(app);
    assert(text(app)==exact_capacity);
    assert(fcntl(input,F_GETFD)<0 && errno==EBADF && child_reaped);

    /* A structurally valid record followed by extra data is not a confirmed result. */
    app.testAction(21u);send(reportBytes("Transfer case confirms RWD.")+std::string(1200,'Z'));
    finish();pump(app);
    assert(text(app)=="Diagnostic response exceeded the display limit. Mode unconfirmed; read transfer case mode again.");
    assert(fcntl(input,F_GETFD)<0 && errno==EBADF && child_reaped);

    for(unsigned bad=0;bad<4;++bad) {
        std::string malformed=reportBytes("Must not be displayed");
        xdrive_report record;memcpy(&record,malformed.data(),sizeof record);
        if(bad==0)record.magic=0;
        if(bad==1)record.mode=XDRIVE_AWD+1;
        if(bad==2)memset(record.message,'M',sizeof record.message);
        if(bad==3)memset(record.controller,'C',sizeof record.controller);
        malformed.assign(reinterpret_cast<const char*>(&record),sizeof record);
        app.testAction(21u);send(malformed);finish();pump(app);
        assert(text(app)=="The xDrive worker returned an unsupported response. Mode unconfirmed.");
    }
    app.testAction(21u);send(report.substr(0,report.size()-1));finish();pump(app);
    assert(text(app)=="The xDrive worker ended before reporting a result. Mode unconfirmed.");

    app.testAction(21u);const unsigned finalized_poll=app.testLastMessage(0x58445250u);
    const unsigned before_finalize=launches, before_signals=signals;
    assert(app.onFinalize() && signals==before_signals+1);
    app.testDeliver(finalized_poll);assert(launches==before_finalize);
    assert(fcntl(input,F_GETFD)<0 && errno==EBADF);
    assert(app.onInit());app.testAction(21u);assert(launches==before_finalize);
    finish();tick(app);app.testAction(21u);assert(launches==before_finalize+1);
    send(reportBytes("Transfer case reports AWD."));finish();pump(app);
    assert(text(app)=="Transfer case reports AWD.");
    app.onFinalize();
    puts("xDrive actual class: multiline binary reports, chunking, EOF drain, read errors, overflow, malformed/partial records, stale callbacks and PID lifecycle OK");
}
