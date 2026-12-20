#include "surface_draw.h"
#include "surface_assets.h"
#include "library_font.h"
#include "mhd_logo.h"
#include "companion_logos.h"
#include "companions.h"
#include "road_jet_frame.h"
#include "warm_units.h"
#include "launch_timer.h"
#include "dme_descriptions.h"
#include "deck_accent.h"
#include "deck_theme.h"
#include "theme_wallpapers.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { logical_width = 640, logical_height = 240 };
struct themed_canvas {
    unsigned char *buffer;
    int width, height, stride;
    enum canvas_channel_order order;
    unsigned accent_rgb;
    unsigned theme, wallpaper;
};
enum { background = 0x101113, panel = 0x1c1e22,
       frame = 0x383b42,
       bright = 0xf4f8ff, muted = 0xa8b8cc, active = 0x67e4a9 };

static unsigned canvas_color(struct themed_canvas c, unsigned rgb)
{
    if (c.order == canvas_bgra)
        return ((rgb & 0xffu) << 16) | (rgb & 0xff00u) | ((rgb >> 16) & 0xffu);
    return rgb;
}

static unsigned blend_rgb(unsigned a, unsigned b, unsigned weight)
{
    unsigned red = (((a >> 16) * (255-weight)) + ((b >> 16) * weight)) / 255;
    unsigned green = ((((a >> 8)&255) * (255-weight)) + (((b >> 8)&255) * weight)) / 255;
    unsigned blue = (((a&255) * (255-weight)) + ((b&255) * weight)) / 255;
    return (red << 16) | (green << 8) | blue;
}

static unsigned gauge_color(struct themed_canvas c)
{
    return c.theme == theme_hud ? 0xd2e1e5 : c.accent_rgb;
}

static unsigned gauge_track(struct themed_canvas c)
{
    return c.theme==theme_hud ? 0x26343b : frame;
}

static void fill(struct themed_canvas c, int x, int y, int w, int h, unsigned rgb)
{
    if (rgb==frame && c.theme==theme_hud) rgb=blend_rgb(0x111719,c.accent_rgb,130);
    else if (rgb==frame && c.theme==theme_carplay) rgb=0x738393;
    else if (rgb==frame && c.theme==theme_frutiger) rgb=0x55aabc;
    int left = x * c.width / logical_width, right = (x + w) * c.width / logical_width;
    int top = y * c.height / logical_height, bottom = (y + h) * c.height / logical_height;
    if (left < 0) left = 0;
    if (top < 0) top = 0;
    if (right > c.width) right = c.width;
    if (bottom > c.height) bottom = c.height;
    if (left >= right || top >= bottom) return;
    rgb = canvas_color(c, rgb);
    const unsigned char channels[4] = {rgb >> 16, rgb >> 8, rgb, 255};
    unsigned char *row = c.buffer + top * c.stride + left * 4;
    const int columns = right-left;
    if ((uintptr_t)row % sizeof(uint32_t) == 0) {
        uint32_t rgba;
        memcpy(&rgba, channels, sizeof rgba);
        uint32_t *pixels = (uint32_t *)row;
        for (int i = 0; i < columns; ++i) pixels[i] = rgba;
    } else {
        for (int i = 0; i < columns; ++i) memcpy(row+i*4, channels, sizeof channels);
    }
    for (int line = top + 1; line < bottom; ++line)
        memcpy(c.buffer+line*c.stride+left*4,row,columns*4);
}

struct wallpaper_cache {
    const struct theme_texture *image;
    int width, height;
    enum canvas_channel_order order;
    uint32_t *pixels;
};

static uint32_t mix_pixel(uint32_t a,uint32_t b,unsigned fraction)
{
    const uint32_t rb=(((a&0xff00ffu)*(256-fraction)+(b&0xff00ffu)*fraction)>>8)&0xff00ffu;
    const uint32_t g=(((a&0xff00u)*(256-fraction)+(b&0xff00u)*fraction)>>8)&0xff00u;
    return 0xff000000u|rb|g;
}

/* The renderer has one display thread. Cache the scaled base and frosted
 * wallpaper so subsequent gauge frames only need row copies. */
static const uint32_t *scaled_wallpaper(struct themed_canvas c,const struct theme_texture *image)
{
    static struct wallpaper_cache cache[2];
    struct wallpaper_cache *entry=&cache[image->width<320];
    if (entry->pixels && entry->image==image && entry->width==c.width && entry->height==c.height && entry->order==c.order)
        return entry->pixels;
    uint32_t *pixels=realloc(entry->pixels,(size_t)c.width*c.height*sizeof *pixels);
    if (!pixels) return NULL;
    entry->pixels=pixels;
    uint32_t palette[256];
    for (unsigned i=0;i<256;++i) {
        unsigned rgb=canvas_color(c,image->palette[i]);
        const unsigned char channels[]={rgb>>16,rgb>>8,rgb,255};
        memcpy(&palette[i],channels,4);
    }
    for (int y=0;y<c.height;++y) {
        const unsigned fy=(unsigned)y*(image->height-1)*256u/(c.height>1 ? c.height-1 : 1);
        const unsigned y0=fy>>8,y1=y0+(y0+1<(unsigned)image->height);
        const unsigned char *upper=image->pixels+y0*image->width,*lower=image->pixels+y1*image->width;
        for (int x=0;x<c.width;++x) {
            const unsigned fx=(unsigned)x*(image->width-1)*256u/(c.width>1 ? c.width-1 : 1);
            const unsigned x0=fx>>8,x1=x0+(x0+1<(unsigned)image->width);
            const uint32_t top=mix_pixel(palette[upper[x0]],palette[upper[x1]],fx&255u);
            const uint32_t bottom=mix_pixel(palette[lower[x0]],palette[lower[x1]],fx&255u);
            pixels[(size_t)y*c.width+x]=mix_pixel(top,bottom,fy&255u);
        }
    }
    entry->image=image;entry->width=c.width;entry->height=c.height;entry->order=c.order;
    return pixels;
}

/* With screen coordinates, every card shows the same wallpaper region.
 * The thumbnail mode scales the whole image to the supplied rectangle. */
static void texture(struct themed_canvas c, const struct theme_texture *image,
                    int x, int y, int w, int h, bool screen_coordinates)
{
    int left=x*c.width/logical_width, right=(x+w)*c.width/logical_width;
    int top=y*c.height/logical_height, bottom=(y+h)*c.height/logical_height;
    int origin_x=screen_coordinates ? 0 : left, origin_y=screen_coordinates ? 0 : top;
    int span_x=screen_coordinates ? c.width : right-left, span_y=screen_coordinates ? c.height : bottom-top;
    if (left<0) left=0;
    if (top<0) top=0;
    if (right>c.width) right=c.width;
    if (bottom>c.height) bottom=c.height;
    if (left>=right || top>=bottom || span_x<=0 || span_y<=0) return;
    if (screen_coordinates) {
        const uint32_t *scaled=scaled_wallpaper(c,image);
        if (scaled) {
            for (int row=top;row<bottom;++row)
                memcpy(c.buffer+row*c.stride+left*4,scaled+(size_t)row*c.width+left,(right-left)*4);
            return;
        }
    }
    uint32_t palette[256];
    for (unsigned i=0;i<256;++i) {
        unsigned rgb=canvas_color(c,image->palette[i]);
        const unsigned char channels[]={rgb>>16,rgb>>8,rgb,255};
        memcpy(&palette[i],channels,4);
    }
    int previous_y=-1;
    for (int row=top;row<bottom;++row) {
        unsigned char *dest=c.buffer+row*c.stride+left*4;
        const int source_y=(row-origin_y)*image->height/span_y;
        if (row>top && source_y==previous_y) {
            memcpy(dest,dest-c.stride,(right-left)*4);
            continue;
        }
        previous_y=source_y;
        const unsigned char *source=image->pixels+source_y*image->width;
        const int initial=(left-origin_x)*image->width;
        int source_x=initial/span_x, fraction=initial%span_x;
        const int step=image->width/span_x, remainder=image->width%span_x;
        for (int col=left;col<right;++col,dest+=4) {
            uint32_t pixel=palette[source[source_x]];
            memcpy(dest,&pixel,4);
            source_x+=step;
            fraction+=remainder;
            if (fraction>=span_x) { fraction-=span_x; ++source_x; }
        }
    }
}

static const int glass_inset[] = {5,3,2,1,1,0};
static void glass_outline(struct themed_canvas c,int x,int y,int w,int h,unsigned color)
{
    if (h<12 || w<12) { fill(c,x,y,w,h,color); return; }
    for (int row=0;row<6;++row) {
        int inset=glass_inset[row];
        fill(c,x+inset,y+row,w-2*inset,1,color);
        fill(c,x+inset,y+h-1-row,w-2*inset,1,color);
    }
    fill(c,x,y+6,w,h-12,color);
}
static void rounded_texture(struct themed_canvas c,const struct theme_texture *image,int x,int y,int w,int h)
{
    if (h<12 || w<12) { texture(c,image,x,y,w,h,true); return; }
    for (int row=0;row<6;++row) {
        int inset=glass_inset[row];
        texture(c,image,x+inset,y+row,w-2*inset,1,true);
        texture(c,image,x+inset,y+h-1-row,w-2*inset,1,true);
    }
    texture(c,image,x,y+6,w,h-12,true);
}

static void theme_background(struct themed_canvas c)
{
    if (c.theme==theme_carplay) {
        texture(c,&theme_wallpapers[c.wallpaper],0,0,logical_width,logical_height,true);
    } else if (c.theme==theme_frutiger) {
        texture(c,&frutiger_texture,0,0,logical_width,logical_height,true);
    } else if (c.theme==theme_hud) {
        fill(c,0,0,logical_width,logical_height,0x080e11);
        for (int x=20;x<logical_width;x+=20) fill(c,x,35,1,205,0x0d171d);
        for (int y=40;y<logical_height;y+=20) fill(c,0,y,logical_width,1,0x0d171d);
    } else fill(c,0,0,logical_width,logical_height,background);
}

static const struct library_glyph *glyph_for(int size, unsigned char ch)
{
    if (ch == 176) ch = 127;
    else if (ch < 32 || ch > 126) ch = '?';
    return (size >= 21 ? glyph_64 : glyph_24) + ch - 32;
}

static int artwork_height(struct themed_canvas c)
{
    const int proportional_height = c.width * logical_height / logical_width;
    return proportional_height < c.height ? proportional_height : c.height;
}

static int word_width(const char *label, int size)
{
    int basis = size >= 21 ? 64 : 24;
    int width = 0;
    for (; *label; ++label) width += glyph_for(size,*label)->advance;
    return width*size/basis;
}

static unsigned sample_ink(const unsigned char *top, const unsigned char *bottom,
                           int glyph_width, int at, unsigned fraction_y)
{
    const int left = at >> 8;
    const int right = left + (left + 1 < glyph_width);
    const unsigned fraction_x = at & 255;
    const unsigned a = top[left]*(256-fraction_x) + top[right]*fraction_x;
    const unsigned b = bottom[left]*(256-fraction_x) + bottom[right]*fraction_x;
    return (a*(256-fraction_y) + b*fraction_y + 32768) >> 16;
}

static void text(struct themed_canvas c, int x, int y, const char *label, unsigned color, int size)
{
    const int basis = size >= 21 ? 64 : 24;
    const int rows = size >= 21 ? 72 : 29;
    const unsigned char *ink = size >= 21 ? ink_64 : ink_24;
    if (c.theme==theme_frutiger && color==muted) color=0xe7faff;
    if (c.theme==theme_hud && (color==bright || color==muted))
        color=color==bright ? c.accent_rgb : blend_rgb(c.accent_rgb,0x889398,100);
    color = canvas_color(c, color);
    const unsigned channels[] = {color >> 16, (color >> 8) & 255, color & 255};
    int offset = x*basis;
    const int line_height = rows*size/basis;
    int top = y*c.height/logical_height;
    int bottom = (y+line_height)*c.height/logical_height;
    const int art_height = artwork_height(c);
    if (art_height < c.height) {
        const int height = line_height*art_height/logical_height;
        top += (bottom-top-height)/2;
        bottom = top+height;
    }
    for (; *label; ++label) {
        const struct library_glyph *g = glyph_for(size,*label);
        int left = offset*c.width/(basis*logical_width);
        int span = g->width*size*c.width/(basis*logical_width);
        offset += g->advance*size;
        if (left+span > c.width) break;
        if (left < 0 || top < 0 || bottom > c.height || !span || top == bottom) continue;
        const int sx = ((int)g->width-1)*256/(span > 1 ? span-1 : 1);
        const int sy = (rows-1)*256/(bottom-top > 1 ? bottom-top-1 : 1);
        for (int row=top; row<bottom; ++row) {
            const int mask_y = (row-top)*sy;
            const unsigned char *upper = ink+g->offset+(mask_y>>8)*g->width;
            const unsigned char *lower = upper+((mask_y>>8) < rows-1 ? g->width : 0);
            unsigned char *pixel = c.buffer+row*c.stride+left*4;
            for (int col=0; col<span; ++col, pixel+=4) {
                unsigned a = sample_ink(upper,lower,g->width,col*sx,mask_y&255);
                if (!a) continue;
                for (unsigned k=0; k<3; ++k)
                    pixel[k] = (channels[k]*a+pixel[k]*(255-a)+127)/255;
            }
        }
    }
}

static void center(struct themed_canvas c, int x, int y, const char *label, unsigned color, int size)
{
    text(c,x-word_width(label,size)/2,y,label,color,size);
}

static void rounded(struct themed_canvas c, int x, int y, int w, int h, unsigned color)
{
    fill(c,x+3,y,w-6,1,color);
    fill(c,x+1,y+1,w-2,2,color);
    fill(c,x,y+3,w,h-6,color);
    fill(c,x+1,y+h-3,w-2,2,color);
    fill(c,x+3,y+h-1,w-6,1,color);
}

static unsigned focus_background(unsigned rgb)
{
    const unsigned r = ((panel >> 16) * 4 + (rgb >> 16)) / 5;
    const unsigned g = (((panel >> 8) & 255u) * 4 + ((rgb >> 8) & 255u)) / 5;
    const unsigned b = ((panel & 255u) * 4 + (rgb & 255u)) / 5;
    return (r << 16) | (g << 8) | b;
}

static void card(struct themed_canvas c, int x, int y, int w, int h, bool selected)
{
    const int edge=selected ? 2 : 1;
    if (c.theme==theme_carplay) {
        glass_outline(c,x,y,w,h,selected ? c.accent_rgb : 0x97a5b4);
        rounded_texture(c,&theme_wallpapers_glass[c.wallpaper],x+edge,y+edge,w-2*edge,h-2*edge);
        fill(c,x+7,y+2,w-14,1,0xcbd4df);
        return;
    }
    if (c.theme==theme_frutiger) {
        rounded(c,x,y,w,h,selected ? c.accent_rgb : 0x8ad7df);
        rounded(c,x+edge,y+edge,w-2*edge,h-2*edge,0x145f76);
        for (int row=4;row<h-4;++row) {
            unsigned tint=blend_rgb(row<h/2 ? 0x398cb0 : 0x126279,
                                    row<h/2 ? 0x66bdce : 0x084455,
                                    (unsigned)(row<h/2 ? h/2-row : row-h/2)*255/(h/2));
            fill(c,x+3,y+row,w-6,1,tint);
        }
        fill(c,x+6,y+2,w-12,1,0xd4faff);
        return;
    }
    if (c.theme==theme_hud) {
        const unsigned outline=selected ? c.accent_rgb : blend_rgb(0x132128,c.accent_rgb,150);
        fill(c,x,y,w,h,selected ? 0x122027 : 0x0a1419);
        fill(c,x,y,w,1,outline); fill(c,x,y+h-1,w,1,outline);
        fill(c,x,y,1,h,outline); fill(c,x+w-1,y,1,h,outline);
        const int corner=w<60 ? 5 : 10;
        fill(c,x,y,corner,2,c.accent_rgb); fill(c,x+w-corner,y+h-2,corner,2,c.accent_rgb);
        fill(c,x,y,2,corner,c.accent_rgb); fill(c,x+w-2,y+h-corner,2,corner,c.accent_rgb);
        return;
    }
    rounded(c,x,y,w,h,selected ? c.accent_rgb : frame);
    rounded(c,x+edge,y+edge,w-2*edge,h-2*edge,selected ? focus_background(c.accent_rgb) : panel);
}

static const char *value(const struct surface_state *s, unsigned i)
{
    return s->values[i][0] ? s->values[i] : "--";
}

static void metric(struct themed_canvas c, int x, int y, int w, const char *label, const char *reading, int size)
{
    card(c,x,y,w,53,false);
    text(c,x+10,y+5,label,muted,13);
    text(c,x+10,y+22,reading,bright,size);
}

static void button(struct themed_canvas c, int x, int y, int w, int h, const char *label, bool selected)
{
    card(c,x,y,w,h,selected);
    if (selected) fill(c,x+5,y+6,2,h-12,c.accent_rgb);
    text(c,x+12,y+(h-16)/2,label,bright,15);
}

#define COUNT(array) (sizeof(array)/sizeof(*(array)))
static void buttons(struct themed_canvas c, const struct feature_button *items, unsigned count, unsigned selection)
{
    for (unsigned i=0; i<count; ++i) {
        const struct feature_button *b = &items[i];
        button(c,b->x,b->y,b->width,b->height,b->title,(unsigned)b->action == selection);
    }
}

static void titlebar(struct themed_canvas c, const char *title)
{
    if (c.theme==theme_carplay)
        texture(c,&theme_wallpapers_glass[c.wallpaper],0,0,logical_width,34,true);
    else if (c.theme==theme_frutiger)
        for (int y=0;y<34;++y) fill(c,0,y,logical_width,1,blend_rgb(0x195d8b,0x073d52,y*255/34));
    fill(c,0,34,logical_width,1,frame);
    fill(c,14,9,3,17,c.accent_rgb);
    text(c,24,3,title,bright,25);
}

static void draw_wordmark(struct themed_canvas c, const unsigned char *rgba, int source_width, int source_height)
{
    const int logo_width=source_width/2, logo_height=source_height/2;
    const int left=(616-logo_width)*c.width/logical_width;
    const int width=logo_width*c.width/logical_width;
    const int height=logo_height*artwork_height(c)/logical_height;
    const int top=(34-logo_height)*c.height/(2*logical_height)+
                  (logo_height*c.height/logical_height-height)/2;
    const unsigned red=c.order==canvas_bgra ? 2u : 0u, blue=2u-red;
    for (int y=0;y<height;++y) {
        const unsigned char *source=rgba+(y*source_height/height)*source_width*4;
        unsigned char *pixel=c.buffer+(top+y)*c.stride+left*4;
        for (int x=0;x<width;++x,pixel+=4) {
            const unsigned char *src=source+(x*source_width/width)*4;
            const unsigned alpha=src[3];
            if (!alpha) continue;
            pixel[red]=(src[0]*alpha+pixel[red]*(255-alpha)+127)/255;
            pixel[1]=(src[1]*alpha+pixel[1]*(255-alpha)+127)/255;
            pixel[blue]=(src[2]*alpha+pixel[blue]*(255-alpha)+127)/255;
        }
    }
}

static void map_card(struct themed_canvas c, int x, int y, int width, int height, unsigned label,
                     const char *tag, bool focused)
{
    card(c,x,y,width,height,focused);
    if (focused) fill(c,x+6,y+8,2,height-16,c.accent_rgb);
    char number[8];
    snprintf(number,sizeof number,"%u",label);
    center(c,x+width/2,y+4,number,bright,33);
    center(c,x+width/2,y+46,tag,focused ? bright : muted,15);
}

static void draw_xdrive(struct themed_canvas c, const struct surface_state *s, const struct companion_page *p)
{
    card(c,24,42,272,70,false);
    text(c,36,44,"Transfer case",muted,12);
    const char *mode = s->xdrive.mode[0] ? s->xdrive.mode : "--";
    text(c,36,58,mode,bright,27);
    if (s->xdrive.controller[0])
        text(c,36,92,s->xdrive.controller,muted,word_width(s->xdrive.controller,15)<238 ? 15 : 13);
    button(c,24,118,272,32,"Full status",s->selection==xdrive_status_select+p->id);

    for (unsigned i=0;i<p->count;++i) {
        const struct companion_button *control = &companion_buttons[p->first+i];
        button(c,316,42+38*i,300,32,control->label,s->selection==control->select);
    }
    if (p->hint[0]) text(c,24,154,p->hint,muted,14);
    const char *rows[]={s->status,s->xdrive.more[0],s->xdrive.more[1]};
    for (unsigned i=0;i<COUNT(rows);++i)
        text(c,24,174+20*i,rows[i],bright,xdrive_status_font);
}

static void radar_ring(struct themed_canvas c, int cx, int cy, int radius)
{
    for (int y=0,x=radius,error=1-radius; y<=x; ++y) {
        const int offsets[8][2]={{x,y},{y,x},{-y,x},{-x,y},{-x,-y},{-y,-x},{y,-x},{x,-y}};
        for (unsigned i=0;i<8;++i) fill(c,cx+offsets[i][0],cy+offsets[i][1],1,1,0x4b5964);
        error += 2*y+3;
        if (error>0) { --x; error-=2*x+2; }
    }
}

static void draw_sport_companion(struct themed_canvas c, const struct surface_state *s, const struct companion_page *p)
{
    static const char *const labels[]={"Power","Torque","Engine","Oil temp","Boost","Oil pressure","Coolant"};
    static const unsigned readings[]={0,1,4,5,6,7,8};
    for (unsigned i=0;i<3;++i)
        metric(c,24+134*i,48,126,labels[i],value(s,readings[i]),22);
    for (unsigned i=3;i<7;++i)
        metric(c,24+101*(i-3),111,95,labels[i],value(s,readings[i]),15);
    card(c,435,48,181,119,false);
    text(c,448,54,"G-force",muted,15);
    const int cx=525, cy=106, radius=30;
    fill(c,cx-radius,cy,2*radius,1,0x4b5964);
    fill(c,cx,cy-radius,1,2*radius,0x4b5964);
    for (int r=10;r<=radius;r+=10) radar_ring(c,cx,cy,r);
    if (s->road_has_scene) {
        int x=(int)s->road_lane-1000, y=(int)s->road_altitude-1000;
        int limit=abs(x)>abs(y)?abs(x):abs(y);
        if (limit<150) limit=150;
        rounded(c,cx+x*radius/limit-3,cy-y*radius/limit-3,7,7,gauge_color(c));
    }
    center(c,cx,144,(s->reserved & surface_sport_extended) ? value(s,2) : s->status,muted,13);
    if ((s->reserved & surface_sport_extended) && s->status[0])
        text(c,170,17,s->status,muted,word_width(s->status,12)<448 ? 12 : 10);
    for (unsigned i=0;i<p->count;++i) {
        const struct companion_button *control=&companion_buttons[p->first+i];
        if (!sport_control_visible(control->action,s->reserved)) continue;
        button(c,24+150*(i%4),182+28*(i/4),143,25,control->label,s->selection==control->select);
    }
}

static void draw_dpf_companion(struct themed_canvas c, const struct surface_state *s, const struct companion_page *p)
{
    static const char *const labels[]={"Differential press.","Inlet pressure","Outlet pressure",
                                      "Inlet temperature","Outlet temperature","Coolant"};
    for (unsigned i=0;i<COUNT(labels);++i)
        metric(c,24+199*(i%3),48+61*(i/3),190,labels[i],value(s,i),22);
    text(c,24,178,value(s,7),muted,15);
    text(c,24,210,s->status,muted,word_width(s->status,14)<590 ? 14 : 11);
    if (p->count) {
        const struct companion_button *control=&companion_buttons[p->first];
        button(c,468,183,148,28,control->label,s->selection==control->select);
    }
}

static void draw_appearance_palette(struct themed_canvas c, const struct surface_state *s,
                                    const struct companion_page *page)
{
    for (unsigned i=0;i<page->count && i<COUNT(id6_accent_presets);++i) {
        const int x=32+116*(i%5), y=43+39*(i/5);
        const bool focused = s->selection==companion_buttons[page->first+i].select;
        rounded(c,x,y,105,32,focused ? bright : frame);
        const int inset = focused ? 3 : 1;
        rounded(c,x+inset,y+inset,105-2*inset,32-2*inset,id6_hex_accent(id6_accent_presets[i]));
    }
    if (s->status[0]) text(c,32,208,s->status,muted,15);
}

static void draw_theme_options(struct themed_canvas c,const struct surface_state *s,
                               const struct companion_page *page)
{
    for (unsigned i=0;i<page->count && i<theme_count;++i) {
        const int x=24+296*(i%2), y=45+78*(i/2);
        const bool focused=s->selection==companion_buttons[page->first+i].select;
        card(c,x,y,286,72,focused);
        const int ax=x+8, ay=y+7;
        if (i==theme_carplay) texture(c,&theme_wallpapers[c.wallpaper],ax,ay,100,58,false);
        else if (i==theme_frutiger) texture(c,&frutiger_texture,ax,ay,100,58,false);
        else fill(c,ax,ay,100,58,i==theme_hud ? 0x071218 : background);
        for (int n=0;n<2;++n) {
            const int px=ax+7+n*45, py=ay+12;
            const unsigned face=i==theme_carplay ? 0x536473 : i==theme_frutiger ? 0x287eaa : i==theme_hud ? 0x142327 : panel;
            const unsigned edge=i==theme_hud ? c.accent_rgb : i==theme_frutiger ? 0x97e2e9 : 0x87939e;
            if (i==theme_hud) {
                fill(c,px,py,41,34,edge); fill(c,px+1,py+1,39,32,face);
            } else {
                rounded(c,px,py,41,34,edge); rounded(c,px+1,py+1,39,32,face);
            }
            fill(c,px+5,py+24,31,2,i==theme_hud ? 0xd2e1e5 : c.accent_rgb);
            center(c,px+20,py+6,n ? "92" : "12",i==theme_hud ? c.accent_rgb : bright,12);
        }
        text(c,x+119,y+12,id6_theme_names[i],bright,19);
        if (c.theme==i) text(c,x+119,y+37,"Selected",active,13);
        else if (i==theme_carplay) text(c,x+119,y+37,"Choose background",muted,13);
    }
    if (s->status[0]) text(c,24,211,s->status,bright,14);
}

static void draw_wallpaper_options(struct themed_canvas c,const struct surface_state *s,
                                   const struct companion_page *page)
{
    for (unsigned i=0;i<page->count && i<theme_wallpaper_count;++i) {
        const int x=20+100*(i%6), y=39+54*(i/6);
        const bool focused=s->selection==companion_buttons[page->first+i].select;
        const bool selected=c.theme==theme_carplay && c.wallpaper==i;
        rounded(c,x,y,94,50,focused ? c.accent_rgb : selected ? bright : 0x60717f);
        texture(c,&theme_wallpapers[i],x+2,y+2,90,32,false);
        fill(c,x+2,y+34,90,14,0x151e29);
        center(c,x+47,y+34,id6_wallpaper_names[i],bright,word_width(id6_wallpaper_names[i],11)>88 ? 9 : 11);
        if (selected) fill(c,x+3,y+3,5,5,active);
    }
    if (s->status[0]) text(c,20,209,s->status,bright,14);
}

static void draw_companion(struct themed_canvas c, const struct surface_state *state)
{
    const struct companion_page *page=companion_lookup(state->page,state->launch_mode);
    if (!page) return;
    titlebar(c,page->title);
    if (state->page==surface_appearance) {
        if (page->id==101 || page->id==102) { draw_appearance_palette(c,state,page); return; }
        if (page->id==103) { draw_theme_options(c,state,page); return; }
        if (page->id==104) { draw_wallpaper_options(c,state,page); return; }
    }
    if (state->page==surface_xdrive) { draw_xdrive(c,state,page); return; }
    if (page->id==100 && state->page==surface_sport) { draw_sport_companion(c,state,page); return; }
    if (page->id==100 && state->page==surface_dpf) { draw_dpf_companion(c,state,page); return; }
    if (state->page==surface_mg)
        draw_wordmark(c,mg_flasher_rgba,mg_flasher_width,mg_flasher_height);
    if (state->page==surface_bm3)
        draw_wordmark(c,bootmod3_rgba,bootmod3_width,bootmod3_height);
    if (state->page==surface_hybrid) {
        static const char *const labels[]={"Battery charge","Pack voltage","Pack current","Pack temp",
                                          "Engine coolant","Module voltage","Battery health","Pack power"};
        for (unsigned i=0;i<COUNT(labels);++i)
            metric(c,24+150*(i%4),48+61*(i/4),142,labels[i],value(state,i),22);
        if (page->count) button(c,468,177,148,28,companion_buttons[page->first].label,
                                state->selection==companion_buttons[page->first].select);
    } else if (page->maps) {
        const int width=(590-10*((int)page->maps-1))/(int)page->maps;
        const bool mg=state->page==surface_mg;
        for (unsigned i=0;i<page->maps;++i) {
            const struct companion_button *control=&companion_buttons[page->first+i];
            map_card(c,26+i*(width+10),45,width,69,mg ? i : i+1,mg ? "SLOT" : "MAP",
                     state->selection==control->select);
        }
        const int columns=mg ? 4 : 3;
        const int control_width=mg ? 140 : 188;
        const int control_gap=mg ? 10 : 8;
        const int control_height=mg ? 22 : 26;
        for (unsigned i=page->maps;i<page->count;++i) {
            const struct companion_button *control=&companion_buttons[page->first+i];
            const int index=(int)(i-page->maps);
            const int x=26+(index%columns)*(control_width+control_gap);
            const int width=(index%columns)==columns-1 ? 616-x : control_width;
            button(c,x,123+25*(index/columns),width,control_height,control->label,
                   state->selection==control->select);
        }
    } else if (state->page==surface_hud) {
        for (unsigned i=0;i<page->count;++i) {
            const struct companion_button *control=&companion_buttons[page->first+i];
            const bool focused=control->select==state->selection;
            const int x=24,y=47+25*i;
            card(c,x,y,592,22,focused);
            if (focused) fill(c,x+5,y+5,2,12,c.accent_rgb);
            text(c,x+12,y+3,control->label,bright,15);
            if (control->model>=50 && control->model<=65) {
                const bool enabled=(state->lamps & (1u << (control->model-50)))!=0;
                text(c,x+540,y+4,enabled ? "ON" : "OFF",enabled ? c.accent_rgb : muted,12);
            }
        }
    } else {
        enum { per_screen=12 };
        unsigned first=0;
        for (unsigned i=0;i<page->count;++i)
            if (companion_buttons[page->first+i].select==state->selection) {
                first=i/per_screen*per_screen;
                break;
            }
        for (unsigned i=0;i<per_screen && first+i<page->count;++i) {
            const struct companion_button *control=&companion_buttons[page->first+first+i];
            const bool focused=control->select==state->selection;
            const int x=24+301*(i%2), y=47+25*(i/2);
            card(c,x,y,291,22,focused);
            if (focused) fill(c,x+5,y+5,2,12,c.accent_rgb);
            text(c,x+12,y+3,control->label,bright,word_width(control->label,15)>269 ? 12 : 15);
        }
        if (page->count>per_screen) {
            char counter[20];
            snprintf(counter,sizeof counter,"%u / %u",1+first/per_screen,(page->count+per_screen-1)/per_screen);
            text(c,575,207,counter,muted,12);
        }
    }
    if (state->page==surface_hud && state->values[0][0])
        text(c,24,201,state->values[0],muted,13);
    else if (page->hint[0])
        text(c,24,201,page->hint,muted,word_width(page->hint,13)>540 ? 11 : 13);
    if (state->status[0])
        text(c,24,218,state->status,bright,word_width(state->status,14)>590 ? 11 : 14);
}

static void hub(struct themed_canvas c, const struct surface_state *s)
{
    const bool system = s->page == surface_system;
    titlebar(c,"ID6 App Updates");
    fill(c,98,43,1,177,frame);
    button(c,12,53,72,37,"Updates",s->selection == surface_updates);
    button(c,12,103,72,37,"System",s->selection == surface_system);
    fill(c,12,system ? 104 : 54,3,35,c.accent_rgb);
    if (s->page >= surface_update_confirm) {
        bool install = s->page == surface_install_confirm;
        text(c,121,47,install ? "Install new apps" : "Update installed apps",bright,24);
        text(c,121,87,install ? "Add full-screen apps from the USB package." :
                                "Refresh matching apps already on this iDrive.",muted,17);
        button(c,121,124,225,34,"Confirm",true);
        text(c,121,180,s->status[0] ? s->status : "Press Back to return to Updates.",bright,16);
        return;
    }
    if (s->page == surface_updates) {
        text(c,121,45,"USB packages",bright,23);
        buttons(c,usb_controls,COUNT(usb_controls),s->selection);
        text(c,131,113,"Refresh apps already installed.",muted,13);
        text(c,380,113,"Add full-screen apps.",muted,13);
        fill(c,121,151,495,1,frame);
        text(c,121,158,s->status[0] ? s->status : "Use ID6Apps.update at the root of the USB drive.",bright,16);
        return;
    }
    text(c,121,47,"About ID6 Apps",bright,24);
    metric(c,121,88,495,"Vehicle data","An app uses diagnostics while its page is open.",19);
    metric(c,121,152,495,"USB installation","Installed apps appear in My Vehicle after iDrive restarts.",17);
}

unsigned surface_tach(const struct surface_state *s)
{
    if (s->page != surface_shift) return 0;
    char *end;
    long rpm = strtol(s->values[1],&end,10);
    return end != s->values[1] && rpm >= 0 && rpm <= 20000 ? (unsigned)rpm+1 : 0;
}

static void tachometer(struct themed_canvas c, unsigned rpm, int y, int height, bool diesel)
{
    for (int i=0; i<40; ++i) {
        int x=25+i*14, h=height-8+i/4;
        unsigned color = i>33 ? 0xff4b50 : i>27 ? 0xf4a941 : i>16 ? 0x647bff : 0x22adfa;
        unsigned step = (unsigned)(i+1)*(diesel ? 150u : 200u);
        if (rpm < step) color = i>33 ? 0x432124 : 0x1b222d;
        for (int row=0; row<h; ++row)
            fill(c,x+(h-row)/6,y+height-row,10,1,color);
    }
    {
        const int last=diesel ? 6 : 8;
        for (int i=0; i<=last; ++i) {
            char number[] = {(char)('0'+i),0};
            text(c,25+i*552/last,y+height+5,number,muted,11);
        }
        text(c,584,y+height+5,"x1000",muted,11);
    }
}

static void draw_shift(struct themed_canvas c, const struct surface_state *s)
{
    unsigned sample = surface_tach(s);
    unsigned visual = sample && s->tach_visual ? s->tach_visual : sample;
    unsigned rpm = visual ? visual-1 : 0;
    const unsigned warning=s->reserved*100u;
    const bool diesel=warning>=3000 && warning<=5000 && s->shift_target>warning &&
                      s->shift_target<=5500 && s->shift_target%100==0;
    const unsigned target = diesel ? s->shift_target : s->shift_target >= 6000 && s->shift_target <= 8000 ? s->shift_target : 6500;
    for (int i=0; i<12; ++i) {
        unsigned trigger = target - (11u-i)*200u;
        unsigned color = i>8 ? 0xff4b50 : i>5 ? 0xffb34a : active;
        if (diesel) {
            trigger=warning;
            color=sample && sample-1>=target ? 0xff4b50 : 0xffb34a;
        }
        fill(c,138+31*i,51,24,6,sample && sample-1 >= trigger ? color : gauge_track(c));
    }
    tachometer(c,rpm,140,39,diesel);
    char digits[16] = "--";
    if (sample) snprintf(digits,sizeof digits,"%u",diesel ? sample-1 : (sample-1+5u)/10u*10u);
    center(c,320,61,digits,bright,53);
    center(c,320,120,"ENGINE RPM",muted,13);
    char target_text[24];
    if (diesel) snprintf(target_text,sizeof target_text,"%u / %u RPM",warning,target);
    else snprintf(target_text,sizeof target_text,"Target %u RPM",target);
    button(c,479,4,138,24,target_text,s->selection==216);
    metric(c,24,77,134,"ROAD SPEED",value(s,0),24);
    metric(c,483,77,133,"GEAR",value(s,2),24);
}

static const char *const boost_names[][2] = {
#define SIGNAL(id, name, lo, hi, unit, wide, narrow) {wide,narrow},
#include "boost_signals.def"
#undef SIGNAL
};

static void dial(struct themed_canvas c, int cx, int cy, unsigned level, unsigned color)
{
    /* Use device pixels so the sweep stays round on both wide and compact displays. */
    int radius = 24 * artwork_height(c) / logical_height;
    int stroke = radius / 8 + 1;
    int ox = cx*c.width/logical_width, oy = cy*c.height/logical_height;
    int inner = radius-stroke, outer2 = radius*radius, inner2 = inner*inner;
    unsigned lit = canvas_color(c,color), track = canvas_color(c,frame);
    if (radius < 2 || ox-radius < 0 || oy-radius < 0 ||
        ox+radius >= c.width || oy+radius >= c.height) return;
    for (int y=-radius; y<=radius; ++y) {
        for (int x=-radius; x<=radius; ++x) {
            int d=x*x+y*y;
            if (d<inner2 || d>outer2) continue;
            int ax=abs(x), ay=abs(y);
            int angle=ax>=ay ? 45*ay/ax : 90-45*ax/ay;
            if (x<0) angle=180-angle;
            if (y<0) angle=360-angle;
            int sweep=(angle+225)%360;
            if (sweep>270) continue;
            unsigned rgb=level && sweep*1000u<=level*270u ? lit : track;
            int alpha=(outer2-d)*255/(2*radius);
            int inside=(d-inner2)*255/(2*inner);
            if (inside<alpha) alpha=inside;
            if (alpha>255) alpha=255;
            unsigned char *p=c.buffer+(oy+y)*c.stride+(ox+x)*4;
            for (unsigned k=0;k<3;++k)
                p[k]=(((rgb>>(16-8*k))&255u)*alpha+p[k]*(255-alpha)+127)/255;
        }
    }
}

static void draw_boost(struct themed_canvas c, const struct surface_state *s)
{
    const unsigned color=gauge_color(c);
    button(c,442,5,83,24,"Settings",s->selection==214);
    for (unsigned i=0;i<9;++i) {
        bool column=i==8;
        int x=column ? 537 : 24+(i/2)*128;
        int y=column ? 44 : 44+(i%2)*81;
        int w=column ? 79 : 120, h=column ? 156 : 75;
        const unsigned signal=s->boost_signal[i];
        const char *label=signal<COUNT(boost_names) ? boost_names[signal][column] : "--";
        unsigned level=s->boost_level[i]<=1000 ? s->boost_level[i] : 0;
        card(c,x,y,w,h,false);
        if (s->boost_style) {
            int center_x=x+w/2, center_y=y+(column ? 79 : 48);
            center(c,center_x,y+4,label,muted,word_width(label,14)>w-8 ? 11 : 14);
            dial(c,center_x,center_y,level,color);
            const char *reading=value(s,i);
            center(c,center_x,center_y-8,reading,bright,word_width(reading,16)>40 ? 11 : 16);
        } else {
            text(c,x+9,y+5,label,muted,17);
            if (column) {
                rounded(c,x+28,y+29,22,95,gauge_track(c));
                int height=(int)(95*level/1000);
                if (height>=6) rounded(c,x+28,y+124-height,22,height,color);
                else if (height) fill(c,x+28,y+124-height,22,height,color);
                center(c,x+w/2,y+126,value(s,i),bright,22);
            } else {
                text(c,x+9,y+25,value(s,i),bright,24);
                rounded(c,x+9,y+58,w-18,6,gauge_track(c));
                int width=(int)((w-18)*level/1000);
                if (width>=6) rounded(c,x+9,y+58,width,6,color);
                else if (width) fill(c,x+9,y+58,width,6,color);
            }
        }
    }
}

static void draw_warm(struct themed_canvas c, const struct surface_state *s)
{
    static const char *const names[] = {"Engine oil","Coolant","Transmission"};
    bool complete=true, valid=true;
    for (unsigned i=0;i<COUNT(names);++i) {
        int x=24+i*199;
        card(c,x,46,192,115,false);
        text(c,x+14,55,names[i],muted,20);
        text(c,x+14,82,value(s,i),bright,30);
        char *end;
        const double shown=strtod(value(s,i),&end);
        const double temp=s->warm_fahrenheit ? (shown-32.0)/1.8 : shown;
        const double target=kWarmTarget[i];
        const bool known=end!=value(s,i) && temp>=-48 && temp<=180;
        const bool reached=known && shown>=warm_display_temperature(target,s->warm_fahrenheit);
        valid=valid && known;
        complete=complete && reached;
        rounded(c,x+14,122,163,6,gauge_track(c));
        int width=known && temp>0 ? reached ? 163 : (int)(163*temp/target) : 0;
        if (width>=6) rounded(c,x+14,122,width,6,reached ? active : gauge_color(c));
        char label[24];
        snprintf(label,sizeof label,"Target %.0f %c",warm_display_temperature(target,s->warm_fahrenheit),
                 s->warm_fahrenheit ? 'F' : 'C');
        text(c,x+14,133,label,muted,15);
    }
    card(c,24,169,590,33,false);
    text(c,38,174,complete ? "Temperature targets reached" :
                   valid ? "Warming up" : "Waiting for all three temperatures",
         complete ? active : bright,19);
}

static void segment(struct themed_canvas c, int x1, int y1, int x2, int y2, unsigned tint)
{
    int dx=abs(x2-x1), dy=abs(y2-y1), steps=dx>dy ? dx : dy;
    if (!steps) return;
    for (int i=0;i<=steps;++i)
        fill(c,x1+(x2-x1)*i/steps,y1+(y2-y1)*i/steps,2,2,tint);
}

static void draw_beamer(struct themed_canvas c, const struct surface_state *s)
{
    static const int body[][2]={{0,50},{7,36},{23,29},{44,10},{130,10},{151,29},{166,36},{172,50},{166,64},{7,64},{0,50}};
    for (unsigned i=0;i<2;++i) {
        int x=24+i*300;
        card(c,x,44,290,101,false);
        for (unsigned j=1;j<COUNT(body);++j)
            segment(c,x+57+body[j-1][0],48+body[j-1][1],x+57+body[j][0],48+body[j][1],0x536275);
        segment(c,x+82,79,x+202,79,0x536275);
        bool lamp=(s->lamps & (i ? 12u : 3u))!=0;
        unsigned tint=lamp ? 0xffedc7 : 0x536275;
        segment(c,x+72,91,x+104,96,tint);
        segment(c,x+181,96,x+215,91,tint);
        if (i) {
            fill(c,x+124,91,40,2,frame);
            fill(c,x+124,101,40,2,frame);
        } else {
            fill(c,x+129,91,12,12,frame);
            fill(c,x+146,91,12,12,frame);
        }
        center(c,x+145,121,i ? "Rear" : "Front",muted,16);
    }
    buttons(c,beamer_controls,COUNT(beamer_controls),s->selection);
}

static void draw_road(struct themed_canvas c, const struct surface_state *state)
{
    const bool playing=road_jet_has_input(state->road_mode);
    if (!playing && !state->road_has_scene) {
        center(c,320,91,"Waiting for pedal data",bright,31);
        return;
    }

    const int horizon = 58, road_end = 197;
    const unsigned distance = state->road_distance % 3600000u;
    const unsigned scroll = distance % 72000u;
    const unsigned char obstacles[] = {1,3,2,0,4,3};
    const unsigned section = distance/600000u;
    const unsigned obstacle_step = distance%600000u/16000u;
    fill(c,26,39,590,165,0x171c34);
    fill(c,26,horizon,590,147,0x302342);
    for (int y=horizon; y<road_end; ++y) {
        int depth = y-horizon;
        int half = 24 + depth*2;
        fill(c,320-half,y,half*2,1,0x262638);
        fill(c,320-half,y,2,1,c.accent_rgb);
        fill(c,320+half-2,y,2,1,c.accent_rgb);
        if ((depth*1000u+scroll)%14000u < 6800u) {
            for (int lane=1; lane<5; ++lane)
                fill(c,320-half+lane*half*2/5,y,1+depth/64,1,frame);
        }
    }
    if (obstacle_step < 26) {
        int depth = 8+(int)obstacle_step*5;
        int half = 24+depth*2;
        int x = 320-half+(int)(2u*obstacles[section]+1u)*half/5;
        int radius = 2+depth/14;
        fill(c,x-radius,horizon+depth-radius,2*radius,2*radius,0xff946b);
    }
    int lane = state->road_lane < 5 ? (int)state->road_lane : 2;
    int altitude = state->road_altitude <= 1000 ? (int)state->road_altitude : 1000;
    int x = 320 + (lane-2)*103, y = 183 - altitude*73/1000;
    fill(c,x-13,192,26,4,0x171422);
    fill(c,x-20,y+5,40,5,gauge_color(c));
    fill(c,x-9,y-5,18,15,0xb8dbff);
    fill(c,x-5,y-9,10,7,bright);
    fill(c,x-5,y+10,10,4,0xff946b);
    if (!playing) {
        card(c,196,82,248,48,false);
        center(c,320,91,"Paused",bright,24);
    }
}

static void draw_surface(struct themed_canvas c, const struct surface_state *s)
{
    theme_background(c);
    if (companion_surface_page(s->page)) { draw_companion(c,s); return; }
    if (s->page >= surface_hidden) return;
    if (s->page >= surface_home) { hub(c,s); return; }
    titlebar(c,surface_titles[s->page]);
    switch (s->page) {
    case surface_shift: draw_shift(c,s); break;
    case surface_boost: draw_boost(c,s); break;
    case surface_warm: draw_warm(c,s); break;
    case surface_beamer: draw_beamer(c,s); break;
    case surface_road: draw_road(c,s); break;
    case surface_mhd:
        draw_wordmark(c,mhd_logo_rgba,mhd_logo_width,mhd_logo_height);
        for (unsigned i=0;i<4;++i) {
            const struct feature_button *b=&mhd_controls[i];
            const bool focused=s->selection==(unsigned)b->action;
            map_card(c,b->x,b->y,b->width,b->height,i+1,"MAP",focused);
        }
        buttons(c,mhd_controls+4,COUNT(mhd_controls)-4,s->selection);
        text(c,26,187,value(s,0),muted,15);
        break;
    case surface_codes:
        if (s->selection==234 || s->selection==236) {
            card(c,24,48,592,147,false);
            text(c,42,58,"Clear engine codes?",bright,24);
            text(c,42,92,"Erases stored codes and freeze-frame data.",muted,17);
            text(c,42,115,"Park with ignition on and engine off.",muted,17);
            button(c,72,146,170,35,"Cancel",s->selection==236);
            button(c,325,146,220,35,"Confirm clear",s->selection==234);
            break;
        }
        for (unsigned i=0; i<4; ++i) {
            if (!s->values[i][0]) continue;
            int y=41+i*37;
            card(c,24,y,592,34,false);
            unsigned code, flag;
            if (sscanf(s->values[i],"%6x  status %2x",&code,&flag)==2) {
                char label[32];
                snprintf(label,sizeof label,"%06X  %s",code,flag&1u ? "Active" : flag&4u ? "Pending" : "Stored");
                text(c,36,y,label,bright,16);
                const char *description=dme_code_description(code);
                text(c,36,y+16,description,muted,word_width(description,15)>558 ? 12 : 15);
            } else text(c,36,y,s->values[i],bright,16);
        }
        button(c,331,194,130,29,"Next codes  >",s->selection==230);
        button(c,490,194,128,29,"Clear codes",s->selection==232);
        break;
    case surface_launch: {
        static const char *const modes[] = {"0-60 mph","60-130 mph","0-100 km/h","100-200 km/h"};
        card(c,24,43,592,153,false);
        center(c,320,46,s->launch_run_state==LT_ARMED ? "READY" :
                        s->launch_run_state==LT_RUNNING ? "TIMING" :
                        s->launch_run_state==LT_DONE ? "RUN COMPLETE" : "WAITING",
               s->launch_run_state==LT_ARMED ? active : muted,17);
        text(c,59,78,modes[s->launch_mode<4 ? s->launch_mode : 2],c.accent_rgb,19);
        center(c,320,65,!strcmp(value(s,1),"Ready") ? "0.00" : value(s,1),bright,62);
        fill(c,39,141,562,1,frame);
        static const char *const labels[]={"Live speed","Previous 1","Previous 2","Previous 3"};
        for (unsigned i=0;i<4;++i) {
            int x=39+i*142;
            if (c.theme==theme_default) rounded(c,x,148,134,43,0x1a222d);
            else card(c,x,148,134,43,false);
            center(c,x+67,150,labels[i],muted,13);
            center(c,x+67,166,value(s,i ? i+1 : 0),bright,20);
        }
        button(c,458,199,160,29,"Change mode  >",s->selection==231);
        break;
    }
    default: break;
    }
    if (s->status[0]) text(c,26,211,s->status,muted,13);
}

void surface_draw_themed(struct canvas canvas, const struct surface_state *state, unsigned theme, unsigned wallpaper)
{
    struct themed_canvas c = {canvas.buffer,canvas.width,canvas.height,canvas.stride,canvas.order,canvas.accent_rgb,
                              theme < theme_count ? theme : theme_default,
                              wallpaper < theme_wallpaper_count ? wallpaper : 0};
    draw_surface(c,state);
}

void surface_draw(struct canvas canvas, const struct surface_state *state)
{
    surface_draw_themed(canvas,state,theme_default,0);
}
