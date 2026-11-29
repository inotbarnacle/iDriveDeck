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
#include "../src/plugins/xdrive_control.cpp"
#undef pipe
#undef launch
#undef waitpid
#undef kill
#undef read

static const std::string& text(const XDriveControlApp& app) {
    assert(app.tables.count(50u)==1);
    const std::map<std::pair<unsigned,unsigned>,std::string>& table=app.tables.find(50u)->second;
    assert(table.size()==1 && table.begin()->first==std::make_pair(0u,0u));
    assert(app.texts.find(50u)->second==table.begin()->second);
    return table.begin()->second;
}
static void tick(XDriveControlApp& app) { app.testDeliver(app.testLastMessage(kMapPoll)); }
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
    assert(args.size()==5);
    assert(args[0]=="/var/opt/hmi/data/ID5/Plugins/XDriveControl/xdrive-control-qnx");
    assert(args[1]=="--host" && !args[2].empty() && args[3]==option && args[4]==value);
}

int main() {
    bmw::IDispatcher dispatcher;bmw::Bundle bundle;bmw::RHMIInterfaceVersion version={1};
    XDriveControlApp app(dispatcher,bmw::BasicString<char>("XDriveControl"),1,0,version,bundle,bundle);
    assert(app.onInit() && text(app).empty());

    app.testAction(21u);checkArguments("--status","0");
    assert(launches==1);
    const std::string waiting=text(app);
    app.testAction(22u);app.testAction(23u);assert(launches==1 && text(app)==waiting);
    /* A result larger than the former 128-byte buffer must survive chunk boundaries,
     * internal CRLFs, blank lines and an unbroken word. It remains one native cell. */
    const std::string report="Transfer case reports AWD.\r\n\r\n"+
        std::string(230,'W')+"\r\nSafety checks retained.\n"+
        std::string(1050,'x')+"\nFinal diagnostic line.\r\n";
    send(report.substr(0,173));tick(app);
    send(report.substr(173,417));tick(app);
    send(report.substr(590));finish();
    /* EOF is separate from a child exit: pending output must drain before a new request. */
    app.testAction(22u);assert(launches==1);tick(app);
    pump(app);
    std::string expected=report;
    while(!expected.empty() && (expected[expected.size()-1]=='\r' || expected[expected.size()-1]=='\n'))expected.erase(expected.size()-1);
    assert(text(app)==expected && text(app).size()>128);
    assert(fcntl(input,F_GETFD)<0 && errno==EBADF && child_reaped);

    /* An already queued dismissal/poll cannot clear or consume a later request. */
    app.testAction(22u);checkArguments("--drive-mode","0");
    send("Confirmed: RWD\n");finish();pump(app);
    assert(text(app)=="Confirmed: RWD");
    const unsigned old_clear=app.testLastMessage(kMapClear);
    const unsigned old_poll=app.testLastMessage(kMapPoll);
    assert(old_clear<app.messages.size());
    app.testAction(23u);checkArguments("--drive-mode","1");
    const std::string next_waiting=text(app);
    app.testDeliver(old_clear);app.testDeliver(old_poll);assert(text(app)==next_waiting);
    send("Confirmed: AWD\r\n");finish();pump(app);
    assert(text(app)=="Confirmed: AWD");
    app.testDeliver(app.testLastMessage(kMapClear));assert(text(app).empty());

    fail_pipe=true;const unsigned attempts=arguments.size();app.testAction(21u);
    assert(arguments.size()==attempts && text(app)=="Could not start xDrive request");
    fail_launch=true;app.testAction(22u);checkArguments("--drive-mode","0");
    assert(text(app)=="Could not start xDrive request");
    assert(fcntl(input,F_GETFD)<0 && errno==EBADF);

    app.testAction(21u);finish();pump(app);
    assert(text(app)=="No result received from the diagnostic worker.");

    app.testAction(21u);send("Confirmed: partial response");tick(app);
    fail_read=true;tick(app);
    assert(text(app)=="Could not read the diagnostic response. Mode unconfirmed; read transfer case mode again.");
    const unsigned busy=launches;
    app.testAction(23u);assert(launches==busy); // A read error does not release a live child PID.
    finish();pump(app);app.testAction(21u);assert(launches==busy+1);

    const std::string exact_capacity(4095,'B');
    send(exact_capacity);finish();pump(app);
    assert(text(app)==exact_capacity);
    assert(fcntl(input,F_GETFD)<0 && errno==EBADF && child_reaped);

    /* Overflow must be reported, and the pipe must still drain through the real EOF. */
    app.testAction(21u);
    const std::string oversized="Large diagnostic result\n"+std::string(6000,'Z');
    send(oversized);finish();pump(app);
    assert(text(app)=="Diagnostic response exceeded the display limit. Mode unconfirmed; read transfer case mode again.");
    assert(fcntl(input,F_GETFD)<0 && errno==EBADF && child_reaped);

    app.testAction(21u);const unsigned finalized_poll=app.testLastMessage(kMapPoll);
    const unsigned before_finalize=launches;
    assert(app.onFinalize() && signals==1);
    app.testDeliver(finalized_poll);assert(launches==before_finalize);
    assert(fcntl(input,F_GETFD)<0 && errno==EBADF);
    assert(app.onInit());app.testAction(21u);assert(launches==before_finalize);
    finish();tick(app);app.testAction(21u);assert(launches==before_finalize+1);
    send("Transfer case reports AWD.\n");finish();pump(app);
    assert(text(app)=="Transfer case reports AWD.");
    app.onFinalize();
    puts("xDrive actual class: native text table, chunked/long/CRLF status, EOF drain, failures, overflow, stale callbacks, PID lifecycle and command arguments OK");
}
