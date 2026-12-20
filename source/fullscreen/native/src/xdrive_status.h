#ifndef ID6_XDRIVE_STATUS_H
#define ID6_XDRIVE_STATUS_H

#include "library_font.h"
#include "surface_protocol.h"
#include <string.h>

/* Model 50 always holds the complete report. The overlay is a preview
 * when the full text needs native scrolling or non-ASCII glyphs. */
struct XDriveStatus {
    char rows[3][surface_status_size];
    bool overflow;

    XDriveStatus() : overflow(false) { memset(rows,0,sizeof rows); }

    void update(const char *text) {
        memset(rows,0,sizeof rows);
        overflow=true;
        for (unsigned row=0; row<3 && *text; ++row) {
            const char *end=text, *space=0, *sentence=0;
            unsigned width=0;
            while (*end && *end!='\r' && *end!='\n') {
                const unsigned char ch=*end;
                if (ch<32 || ch>126) return;
                width+=glyph_24[ch-32].advance;
                if (width*xdrive_status_font>590*24 || end-text==surface_status_size-1) {
                    if (sentence) end=sentence;
                    else if (space && ch!=' ') end=space;
                    break;
                }
                if (ch==' ') {
                    space=end;
                    if (end>text && end[-1]=='.' && width*xdrive_status_font>=295*24)
                        sentence=end;
                }
                ++end;
            }
            memcpy(rows[row],text,end-text);
            text=end;
            while (*text==' ') ++text;
            if (*text=='\r') {
                ++text;
                if (*text=='\n') ++text;
            } else if (*text=='\n') ++text;
        }
        overflow=*text!=0;
    }

    void copyTo(surface_state& state) const {
        memcpy(state.status,rows[0],sizeof state.status);
        memcpy(state.xdrive.more,rows+1,sizeof state.xdrive.more);
        if (overflow)
            strcpy(state.xdrive.more[1],"Open Full status for the complete report.");
    }
};

#endif
