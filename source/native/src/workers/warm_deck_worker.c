#define _POSIX_C_SOURCE 200809L
#include "diag_link.h"
#include "dct_temperature.h"
#include "gauge_coexistence.h"
#include "gauge_core.h"
#include "egs_state.h"
#include "warm_frame.h"
#include <poll.h>
#include <stdlib.h>
#include <string.h>

enum { WAIT_MS=450 };

/* Oil or coolant, as a standard PID of the engine computer. diag_link_request's return values, but 1 for a
 * temperature and 0 for a reply without a usable one. */
static int engine_temperature(struct diag_link *link, unsigned signal, double *out) {
    const unsigned char pid=signal==WARM_OIL ? 0x5c : 0x05;
    const unsigned char request[]={0x01,pid}, prefix[]={0x41,pid};
    unsigned char reply[16];
    unsigned negative;
    const int n=diag_link_request(link,0x12,request,2,prefix,2,reply,sizeof reply,WAIT_MS,&negative);
    if (n<0) return n==-2 ? 0 : n;
    return bd_decode_obd(pid,reply+2,(size_t)n-2,out);
}

/* The same from the gearbox computer. egs_state.h picks the request: 22 F150 until the gearbox is known, then the
 * temperature. engine_replied: the engine computer answered since the previous call. */
static int gearbox_temperature(struct diag_link *link, struct egs_state *egs, int engine_replied, double *out) {
    for (;;) {
        const unsigned did=egs_did(egs);
        const unsigned char request[]={0x22,(unsigned char)(did>>8),(unsigned char)did};
        const unsigned char prefix[]={0x62,(unsigned char)(did>>8),(unsigned char)did};
        const uint64_t asked=bd_mono_ms();
        unsigned char reply[16];
        unsigned negative;
        int result;
        const int n=diag_link_request(link,EGS_ECU,request,3,prefix,3,reply,sizeof reply,WAIT_MS,&negative);
        if (n==-1 || n==-3) {
            const uint64_t now=bd_mono_ms();
            /* A request that failed at once (-3) may never have reached the gearbox. */
            egs_no_reply(egs,engine_replied && (n==-1 || now-asked>=WAIT_MS),now);
            return n;
        }
        result=egs_reply(egs,reply+3,n<3 ? 0 : (size_t)n-3,negative,out);
        if (result!=EGS_ASK_NEXT) return result==EGS_CELSIUS;
    }
}

int main(int argc, char **argv) {
    struct diag_link_cfg cfg={0,6801,DIAG_AUTO,DIAG_LOOP,"warmdeck",1};
    struct diag_link link;
    unsigned cycles=0, count=0, next=0, udp_port=WARM_PORT;
    int dct=dct_temperature_enabled();
    for (int i=1;i<argc;++i) {
        if (!strcmp(argv[i],"--host") && i+1<argc && !cfg.host) cfg.host=argv[++i];
        else if (!strcmp(argv[i],"--dct-temp")) dct=1;
        else if ((!strcmp(argv[i],"--port") || !strcmp(argv[i],"--cycles") ||
                  !strcmp(argv[i],"--udp-port")) && i+1<argc) {
            const char *option=argv[i];
            char *end;
            unsigned long value=strtoul(argv[++i],&end,10);
            if (*end || !value || value>(!strcmp(option,"--cycles") ? 1000u : 65535u)) return 2;
            if (!strcmp(option,"--port")) cfg.port=(unsigned)value;
            else if (!strcmp(option,"--udp-port")) udp_port=(unsigned)value;
            else cycles=(unsigned)value;
        } else return 2;
    }
    const pid_t parent=getppid();
    const int socket_fd=gauge_bind(WARM_ACTIVE_PORT);
    if (socket_fd<0 || parent<=1) return 1;
    const struct sockaddr_in peer=gauge_local_address(udp_port);
    struct warm_frame frame;
    struct egs_state egs;
    int engine_replied=0;
    memset(&frame,0,sizeof frame);
    memset(&egs,0,sizeof egs);
    diag_link_signals();
    diag_link_init(&link,&cfg);
    while (diag_running && getppid()==parent && (!cycles || count<cycles)) {
        if (diag_link_up(&link)) {
            diag_link_tick(&link);
            for (unsigned reads=0;reads<WARM_COUNT && diag_running;++reads) {
                const unsigned signal=next;
                next=(next+1)%WARM_COUNT;
                const uint64_t started=bd_mono_ms();
                double *const value=&frame.celsius[signal];
                int status;
                if (signal!=WARM_TRANS) {
                    status=engine_temperature(&link,signal,value);
                    if (status>=0) engine_replied=1;
                } else if (dct) status=read_dct_temperature(&link,value);
                else {
                    if (!egs_due(&egs,started)) continue;
                    status=gearbox_temperature(&link,&egs,engine_replied,value);
                    engine_replied=0;
                }
                frame.sample[signal]=status==1 ? started :
                    signal==WARM_TRANS && egs_absent(&egs) ? WARM_NOT_FITTED : 0;
                if (status==-1) {
                    diag_link_drop(&link);
                    if (diag_link_lost(&link)) diag_running=0;
                    break;
                }
                if (diag_link_should_yield(&link,bd_mono_ms())) break;
            }
        }
        (void)sendto(socket_fd,&frame,sizeof frame,0,(const struct sockaddr*)&peer,sizeof peer);
        ++count;
        if (diag_running && !diag_link_on_most(&link)) diag_link_drop(&link);
        if (diag_running && (!cycles || count<cycles)) poll(0,0,1000);
    }
    diag_link_close(&link);
    close(socket_fd);
    return 0;
}
