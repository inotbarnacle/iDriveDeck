#ifndef ID6_ENGINE_STATUS_H
#define ID6_ENGINE_STATUS_H

#include <stdio.h>
#include <string.h>

namespace engine_status {
// Keep complete labels together in the existing detail column.
enum { width=34 };

struct Scan {
    unsigned request, available, count;

    bool parse(const char *line, int length) {
        int used=0;
        return sscanf(line,"DTC1 %2x %2x %4u%n",&request,&available,&count,&used)==3 &&
               used==length && (request==0xaf || request==0x0c) && available<=255 &&
               count<=(4094u-3)/4; // worker reply buffer, header and four-byte records
    }

    // The worker counts every match but emits at most 128 individual records.
    unsigned expected_records() const { return count<128 ? count : 128; }

    void title(char *out, size_t size) const {
        const unsigned covered=request & available;
        if (!covered)
            snprintf(out,size,"No scan flags supported (ECU %02X)",available);
        else if (covered==0x0c && !count)
            snprintf(out,size,"Limited: no pending/confirmed codes");
        else if (covered==0x0c)
            snprintf(out,size,"%u | Pending/confirmed only",count);
        else if (covered==0x04 || covered==0x08)
            snprintf(out,size,"%u | %s only",count,covered==4 ? "Pending" : "Confirmed");
        else {
            const char *scope=covered!=request ? "Limited" : "Scan";
            snprintf(out,size,"%u %s | %s %02X | ECU %02X",count,count==1 ? "match" : "matches",
                     scope,request,available);
        }
    }
};

// UDS status flags are independent. Consume only those that fit this row.
// A fixed-size label makes an overlong addition a compile-time error.
static inline void next_flags(char (&out)[width+1], unsigned &flags) {
    static const struct { unsigned bit; char text[width+1]; } labels[]={
        {0x01,"Last test failed"}, {0x04,"Pending"}, {0x08,"Confirmed"},
        {0x80,"Warning indicator requested"}, {0x02,"Failed this cycle"},
        {0x20,"Failed since clear"}, {0x10,"Test incomplete since clear"},
        {0x40,"Test incomplete this cycle"}
    };
    size_t used=0;
    for (unsigned i=0;i<sizeof labels/sizeof labels[0];++i) {
        if (!(flags & labels[i].bit)) continue;
        const size_t length=strlen(labels[i].text);
        if (used+length+(used ? 2 : 0)>width) break;
        if (used) {
            out[used++]=',';
            out[used++]=' ';
        }
        memcpy(out+used,labels[i].text,length);
        used+=length;
        flags &= ~labels[i].bit;
    }
    out[used]=0;
}
}
#endif
