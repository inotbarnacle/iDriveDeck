#define _POSIX_C_SOURCE 200809L
#include "surface_draw.h"
#include "deck_theme.h"
#include "companions.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void check_guards(const unsigned char *data,size_t total) {
    for (unsigned i=0;i<32;++i) assert(data[i]==0x5b && data[total-32+i]==0x5b);
}

int main(void) {
    const int width=800,height=480,stride=width*4+16;
    const size_t bytes=(size_t)height*stride,total=bytes+64;
    unsigned char *storage=malloc(total),*original=malloc(bytes);
    assert(storage && original);
    memset(storage,0x5b,total);
    struct canvas canvas={storage+32,width,height,stride,canvas_rgba,0x84d5d0};
    struct surface_state state={0};
    state.page=surface_boost;
    surface_draw(canvas,&state);
    memcpy(original,canvas.buffer,bytes);
    surface_draw_themed(canvas,&state,theme_default,0);
    assert(!memcmp(original,canvas.buffer,bytes));
    surface_draw_themed(canvas,&state,100,100);
    assert(!memcmp(original,canvas.buffer,bytes));
    for (unsigned theme=theme_carplay;theme<theme_count;++theme) {
        surface_draw_themed(canvas,&state,theme,0);
        assert(memcmp(original,canvas.buffer,bytes));
        check_guards(storage,total);
    }
    surface_draw_themed(canvas,&state,theme_carplay,0);
    memcpy(original,canvas.buffer,bytes);
    for (unsigned i=1;i<theme_wallpaper_count;++i) {
        surface_draw_themed(canvas,&state,theme_carplay,i);
        assert(memcmp(original,canvas.buffer,bytes));
        check_guards(storage,total);
    }
    for (unsigned theme=theme_default;theme<theme_count;++theme) {
        for (unsigned i=0;i<sizeof companion_pages/sizeof companion_pages[0];++i) {
            state.page=companion_pages[i].kind;
            state.launch_mode=companion_pages[i].id;
            surface_draw_themed(canvas,&state,theme,1);
            check_guards(storage,total);
        }
    }
    for (unsigned page=100;page<=102;++page) {
        memset(&state,0,sizeof state);
        state.page=surface_xdrive;
        state.launch_mode=page;
        surface_draw(canvas,&state);
        memcpy(original,canvas.buffer,bytes);
        strcpy(state.status,"Mode unavailable.");
        strcpy(state.xdrive.more[0],"Transfer case 0F1480.");
        strcpy(state.xdrive.more[1],"VIP unknown.");
        surface_draw(canvas,&state);
        // Only the status area changes. The warning and action buttons are untouched.
        assert(!memcmp(original,canvas.buffer,174*height/240*stride));
        for (unsigned row=0;row<3;++row) {
            const size_t offset=(174+row*20)*height/240*stride;
            assert(memcmp(original+offset,canvas.buffer+offset,19*height/240*stride));
        }
        memset(state.xdrive.more,0,sizeof state.xdrive.more);
        surface_draw(canvas,&state);
        const size_t tail=194*height/240*stride;
        assert(!memcmp(original+tail,canvas.buffer+tail,bytes-tail));
        check_guards(storage,total);
    }
    // A missing or old producer uses the gasoline scale. The diesel window
    // must change the lamps on actual RPM even while the bar is smoothing.
    memset(&state,0,sizeof state);
    state.page=surface_shift;
    state.shift_target=4800;
    state.tach_visual=4001;
    strcpy(state.values[1],"4599 rpm");
    surface_draw(canvas,&state);
    memcpy(original,canvas.buffer,bytes);
    state.reserved=46;
    surface_draw(canvas,&state);
    assert(memcmp(original,canvas.buffer,bytes));
    // y=51..56 of the 640x240 logical surface is the shift lamp strip.
    const size_t strip=height*53/240*stride;
    memcpy(original,canvas.buffer,bytes);
    strcpy(state.values[1],"4600 rpm");
    surface_draw(canvas,&state);
    assert(memcmp(original+strip,canvas.buffer+strip,stride));
    memcpy(original,canvas.buffer,bytes);
    strcpy(state.values[1],"4800 rpm");
    surface_draw(canvas,&state);
    assert(memcmp(original+strip,canvas.buffer+strip,stride));
    check_guards(storage,total);
    const struct deck_theme_settings missing=id6_read_theme("/nonexistent/id6-theme");
    assert(missing.theme==theme_default && missing.wallpaper==0);
    char path[]="/tmp/id6-theme-XXXXXX";
    int fd=mkstemp(path);
    assert(fd>=0);
    const unsigned char saved[]={ 'T',1,theme_carplay,17 };
    assert(write(fd,saved,sizeof saved)==sizeof saved);
    assert(close(fd)==0);
    const struct deck_theme_settings loaded=id6_read_theme(path);
    assert(loaded.theme==theme_carplay && loaded.wallpaper==17);
    assert(unlink(path)==0);
    free(original);free(storage);
    return 0;
}
