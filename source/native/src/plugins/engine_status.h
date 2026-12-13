#ifndef ID6_ENGINE_STATUS_H
#define ID6_ENGINE_STATUS_H
#include <stdio.h>
#include <string.h>

namespace engine_status {
/* Sizes in characters, allowing the page counter in the header. Never split a flag. */
enum { width=34 };
struct Scan {
    unsigned request, available, count;
    bool parse(const char *line, int length) {
        int used=0;
        return sscanf(line,"DTC1 %2x %2x %4u%n",&request,&available,&count,&used)==3 &&
               used==length && (request==0xaf || request==0x0c) && available<=255 && count<=1022;
    }
    void title(char *out, size_t size) const {
        const unsigned covered=request & available;
        if (!covered) snprintf(out,size,"No scan flags supported (ECU %02X)",available);
        else if (covered==0x0c && !count)
            snprintf(out,size,"Limited: no pending/confirmed codes");
        else if (covered==0x0c)
            snprintf(out,size,"%u | Pending/confirmed only",count);
        else if (covered==0x04 || covered==0x08)
            snprintf(out,size,"%u | %s only",count,covered==4 ? "Pending" : "Confirmed");
        else {
            const char *scope=request==0x0c || covered!=request ? "Limited" : "Scan";
            snprintf(out,size,"%u %s | %s %02X | ECU %02X",count,count==1 ? "match" : "matches",
                     scope,request,available);
        }
    }
};

/* Use the full availability byte for interpretation. The request only selects records. */
static inline void next_flags(char (&out)[width+1], unsigned &flags) {
    static const struct { unsigned bit; const char *text; } labels[]={
        {0x01,"Last test failed"}, {0x04,"Pending"}, {0x08,"Confirmed"},
        {0x80,"Warning indicator requested"}, {0x02,"Failed this cycle"},
        {0x20,"Failed since clear"}, {0x10,"Test incomplete since clear"},
        {0x40,"Test incomplete this cycle"}
    };
    out[0]=0;
    for (unsigned i=0;i<sizeof labels/sizeof labels[0];++i) {
        if (!(flags & labels[i].bit)) continue;
        if (strlen(out)+(*out ? 2 : 0)+strlen(labels[i].text)>width) break;
        if (*out) strcat(out,", ");
        strcat(out,labels[i].text);
        flags &= ~labels[i].bit;
    }
}
}
#endif
