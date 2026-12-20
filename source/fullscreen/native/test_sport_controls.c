#include "src/surface_draw.h"
#include "generated/companions.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { width=640, height=240 };
static unsigned char pictures[3][width*height*4];

static void render(unsigned index, const struct surface_state *state) {
    const struct canvas canvas={pictures[index],width,height,width*4,canvas_rgba,0xef8956};
    surface_draw(canvas,state);
}

static unsigned ink(unsigned index, unsigned x, unsigned y, unsigned w, unsigned h) {
    unsigned count=0;
    for (unsigned row=y;row<y+h;++row) for (unsigned column=x;column<x+w;++column) {
        const unsigned char *pixel=pictures[index]+(row*width+column)*4;
        if (pixel[0]!=0x10 || pixel[1]!=0x11 || pixel[2]!=0x13) ++count;
    }
    return count;
}

int main(void) {
    const struct companion_page *page=companion_lookup(surface_sport,100);
    unsigned compact=0,wide=0,saved=0,recording=0,legacy=0;
    assert(page);
    // HUD toggles still need their model ID alongside the SportDeck action field.
    const struct companion_page *hud=companion_lookup(surface_hud,100);
    assert(hud && hud->count);
    assert(companion_buttons[hud->first].action==21 && companion_buttons[hud->first].model==51);
    for (unsigned i=0;i<page->count;++i) {
        const struct companion_button *button=&companion_buttons[page->first+i];
        assert(button->model==0);
        if (sport_control_visible(button->action,surface_sport_wide | surface_sport_extended)) ++wide;
        if (sport_control_visible(button->action,surface_sport_extended)) {
            ++compact;
            assert(button->action!=160 && button->action!=161);
            if (button->action==163) ++saved;
        }
        if (sport_control_visible(button->action,0)) {
            ++legacy;
            assert(button->action!=160 && button->action!=161 && button->action!=163);
        }
        if (button->action==160 || button->action==161) ++recording;
    }
    assert(wide==8 && compact==6 && recording==2 && saved==1 && legacy==5);
    struct surface_state state;
    memset(&state,0,sizeof state);
    state.magic=surface_magic;
    state.page=surface_sport;
    state.launch_mode=100;
    strcpy(state.status,"Peak 0.7 G");
    strcpy(state.values[2],"999 HP"); /* A legacy producer sends alternate power here. */
    render(0,&state);
    state.reserved=surface_sport_wide | surface_sport_extended;
    strcpy(state.values[2],state.status);
    state.status[0]=0;
    render(1,&state);
    state.reserved=surface_sport_extended;
    render(2,&state);
    for (unsigned row=48;row<167;++row)
        assert(!memcmp(pictures[0]+(row*width+435)*4,pictures[1]+(row*width+435)*4,181*4));
    for (unsigned column=1;column<4;++column) {
        const unsigned x=24+150*column;
        assert(ink(0,x,210,143,25)==0); /* No new controls for the legacy producer. */
        assert(ink(1,x,210,143,25)>1000);
        assert((ink(2,x,210,143,25)>1000)==(column==3)); /* Compact retains Saved only. */
    }
    puts("SportDeck compact controls: no REC/Stop, Saved remains; wide keeps recording OK");
    return 0;
}
