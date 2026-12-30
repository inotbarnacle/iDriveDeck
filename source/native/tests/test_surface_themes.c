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

/* WarmDeck's status line on a car without a gearbox computer: it must not wait for a third temperature. */
static void check_warm_status(void) {
    enum { width=1280, height=480, stride=width*4, top=169*2, bottom=203*2 };
    static const struct { const char *oil, *coolant, *transmission; unsigned no_gearbox; } cases[]={
        {"90.0 C","80.0 C","45.0 C",0}, {"90.0 C","80.0 C","--",1},  /* targets reached */
        {"50.0 C","60.0 C","20.0 C",0}, {"50.0 C","60.0 C","--",1},  /* warming up */
        {"90.0 C","80.0 C","--",0}, {"90.0 C","--","--",1}};         /* waiting: for three, for two */
    enum { count=sizeof cases/sizeof cases[0] };
    unsigned char *drawn[count];
    for (unsigned i=0;i<count;++i) {
        struct surface_state state={0};
        state.page=surface_warm;
        state.warm_no_gearbox=cases[i].no_gearbox;
        strcpy(state.values[0],cases[i].oil);
        strcpy(state.values[1],cases[i].coolant);
        strcpy(state.values[2],cases[i].transmission);
        drawn[i]=malloc(stride*height);
        assert(drawn[i]);
        surface_draw((struct canvas){drawn[i],width,height,stride,canvas_rgba,0x84d5d0},&state);
    }
    const size_t from=top*stride, bytes=(bottom-top)*stride;
    for (unsigned i=0;i<count;++i)
        for (unsigned j=i+1;j<count;++j)
            assert(!memcmp(drawn[i]+from,drawn[j]+from,bytes)==(i<4 && i/2==j/2));
    for (unsigned i=0;i<count;++i) free(drawn[i]);
}

/* A MINI's round frame covers the sides of its screen, so 40 of the 1280 pixels on each side stay free of everything
 * but backgrounds, the title bar and the updates page (docs/MINI-F56.md). */
static void check_round_frame(void) {
    enum { width=1280, height=480, stride=width*4, hidden=40, title=35*2 };
    unsigned char *page=malloc(stride*height), *empty=malloc(stride*height);
    assert(page && empty);
    for (unsigned theme=theme_default;theme<theme_count;++theme) {
        struct surface_state state={0};
        struct canvas canvas={empty,width,height,stride,canvas_rgba,0x84d5d0};
        state.page=surface_hidden; /* the background alone */
        surface_draw_themed(canvas,&state,theme,1);
        canvas.buffer=page;
        for (unsigned i=0;i<=surface_warm+sizeof companion_pages/sizeof companion_pages[0];++i) {
            state.page=i;
            state.launch_mode=0;
            if (i>surface_warm) {
                state.page=companion_pages[i-surface_warm-1].kind;
                state.launch_mode=companion_pages[i-surface_warm-1].id;
            }
            for (unsigned j=0;j<9;++j) strcpy(state.values[j],i==surface_codes ? "000123  status 01" : "100.5 bar");
            strcpy(state.status,"Reading");
            state.road_mode=1;
            state.road_has_scene=1;
            surface_draw_themed(canvas,&state,theme,1);
            for (int y=title;y<height;++y) {
                assert(!memcmp(page+y*stride,empty+y*stride,hidden*4));
                assert(!memcmp(page+(y+1)*stride-hidden*4,empty+(y+1)*stride-hidden*4,hidden*4));
            }
        }
    }
    free(page);
    free(empty);
}

int main(void) {
    check_warm_status();
    check_round_frame();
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
