/* weather.h: what the MTools screen effects look like and how they move (2026-11-27, owner-approved previews in
 * D:/BMW APP DEV/Previews/Rain_preview_2026-11-27). Plain C with no graphics calls, so the PC tests run the very
 * code the car runs (tests/test_weather.c renders frames from it).
 *
 *   WX_SNOW  soft flakes (point sprites) + snow mounds that build up in a few spots along the bottom and melt.
 *   WX_RAIN  falling rain in three depths (far: fine and faint; near: long, soft, fast), slanted 12 degrees, each
 *            streak fading from its head to its tail + puddles that fill in a few spots and dry up again, with faint
 *            ripples where drops land in them.
 *   WX_METEOR meteor shower (2026-11-27, approved preview meteor_preview.gif): up to 7 at a time from the top right
 *            towards the lower left (32 degrees), each flaring up and burning out within about a second, a glowing
 *            head and a thin tail that fades towards the back, now and then a bigger, brighter one. Nothing collects
 *            at the bottom (owner: no puddles or anything like that for the meteors).
 *
 * Every spot (mound / puddle) has its own clock: clear for a while, builds (2-3 min), stays (about 1 min), goes
 * (15-20 s), then starts again somewhere else along the bottom. Colours are written premultiplied (rgb * a). */
#ifndef WEATHER_H
#define WEATHER_H

#include <math.h>
#include <string.h>

enum { WX_SNOW = 0, WX_RAIN = 1, WX_METEOR = 2 };
enum { WX_MAX_METEORS = 7, WX_MAX_FLAKES = 300, WX_MAX_DROPS = 400, WX_MAX_SPLASH = 64, WX_SPOTS = 4, WX_SPOT_SEGS = 40,
       WX_MAX_VERTS = 24000 };

typedef struct { float x, y, r, g, b, a; } wx_vtx;            /* one triangle corner */
typedef struct { float x, y, size, alpha; } wx_point;         /* one flake */

typedef struct { float x, y, size, alpha, speed, phase, sway; } wx_flake;
typedef struct { float x, y, len, speed, alpha; int layer; } wx_drop;
typedef struct { float x, y, age; } wx_splash;
typedef struct { float x, y, speed, tail, life, age, w, r, g, b; int big; } wx_meteor;
typedef struct { float cx, hw, mh; int phase; float t, build, hold, go, gap; } wx_spot;   /* phase 0 clear 1 build 2 stay 3 go */

typedef struct {
    int mode;
    float w, h, time;
    unsigned seed;
    int nflakes, ndrops, nsplash;
    wx_flake flakes[WX_MAX_FLAKES];
    wx_drop drops[WX_MAX_DROPS];
    wx_splash splash[WX_MAX_SPLASH];
    wx_spot spots[WX_SPOTS];
    wx_meteor meteors[WX_MAX_METEORS];
    int nmeteors;
    wx_vtx tris[WX_MAX_VERTS];
    int ntris;                                                /* vertices in tris (3 per triangle) */
    wx_point points[WX_MAX_FLAKES];
    int npoints;
} wx_scene;

/* Rain depths: count, length range, width, speed range (px/s), alpha, softness (px). */
static const struct { int count; float len0, len1, width, speed0, speed1, alpha, soft; } wx_layers[3] = {
    {240, 10.0f, 18.0f, 0.7f, 700.0f, 900.0f, 0.18f, 0.0f},
    {100, 22.0f, 38.0f, 1.1f, 1000.0f, 1250.0f, 0.32f, 0.3f},
    {26, 48.0f, 80.0f, 2.2f, 1450.0f, 1750.0f, 0.42f, 1.2f},
};
#define WX_RAIN_ANGLE 0.2094f   /* 12 degrees */

static float wx_rnd(wx_scene* s) {
    s->seed = s->seed * 1103515245u + 12345u;
    return (float)((s->seed >> 8) & 0xFFFFu) / 65535.0f;
}
static float wx_range(wx_scene* s, float a, float b) { return a + (b - a) * wx_rnd(s); }

/* ---- spots ---- */
static float wx_amount(const wx_spot* p) {
    switch (p->phase) {
    case 1: return powf(p->t / p->build, 0.8f);
    case 2: return 1.0f;
    case 3: return 1.0f - p->t / p->go;
    default: return 0.0f;
    }
}
static int wx_spot_fits(const wx_scene* s, int k, float cx, float hw) {
    int i;
    if (cx - hw < 0.0f || cx + hw > s->w) return 0;
    for (i = 0; i < WX_SPOTS; ++i)
        if (i != k && s->spots[i].phase != 0 && fabsf(s->spots[i].cx - cx) < s->spots[i].hw + hw + 30.0f) return 0;
    return 1;
}
static void wx_spot_place(wx_scene* s, int k) {
    wx_spot* p = &s->spots[k];
    int tries;
    for (tries = 0; tries < 20; ++tries) {
        float hw = wx_range(s, 90.0f, 140.0f), cx = wx_range(s, hw, s->w - hw);
        if (wx_spot_fits(s, k, cx, hw)) { p->cx = cx; p->hw = hw; p->mh = wx_range(s, 22.0f, 36.0f); return; }
    }
    p->hw = 0.0f;   /* no room this time: stays clear */
}
static void wx_spot_step(wx_scene* s, int k, float dt) {
    wx_spot* p = &s->spots[k];
    p->t += dt;
    switch (p->phase) {
    case 0:
        if (p->t < p->gap) return;
        wx_spot_place(s, k);
        p->t = 0.0f;
        if (p->hw <= 0.0f) { p->gap = wx_range(s, 10.0f, 30.0f); return; }
        p->build = wx_range(s, 120.0f, 180.0f); p->hold = wx_range(s, 50.0f, 70.0f); p->go = wx_range(s, 15.0f, 20.0f);
        p->phase = 1;
        return;
    case 1: if (p->t >= p->build) { p->t = 0.0f; p->phase = 2; } return;
    case 2: if (p->t >= p->hold) { p->t = 0.0f; p->phase = 3; } return;
    default:
        if (p->t >= p->go) { p->t = 0.0f; p->phase = 0; p->gap = wx_range(s, 30.0f, 90.0f); }
        return;
    }
}
/* Snow: the mound's height at x; rain: the puddle's depth at x (0 = no spot there). */
static float wx_mound(const wx_spot* p, float x) {
    float u, a = wx_amount(p);
    if (p->phase == 0 || p->hw <= 0.0f) return 0.0f;
    u = (x - p->cx) / p->hw;
    return fabsf(u) >= 1.0f ? 0.0f : p->mh * a * powf(1.0f - u * u, 1.6f);
}
static float wx_puddle_hw(const wx_spot* p) { return p->hw * (0.55f + 0.45f * wx_amount(p)); }
static float wx_puddle(const wx_spot* p, float x) {
    float u, hw;
    if (p->phase == 0 || p->hw <= 0.0f) return 0.0f;
    hw = wx_puddle_hw(p);
    u = (x - p->cx) / hw;
    return fabsf(u) >= 1.0f ? 0.0f : p->mh * 0.5f * wx_amount(p) * powf(1.0f - u * u, 0.45f);
}
static float wx_ground(const wx_scene* s, float x) {   /* how far above the bottom edge things land */
    float best = 0.0f, v;
    int i;
    for (i = 0; i < WX_SPOTS; ++i) {
        v = s->mode == WX_SNOW ? wx_mound(&s->spots[i], x) : wx_puddle(&s->spots[i], x);
        if (v > best) best = v;
    }
    return best;
}

/* ---- particles ---- */
static void wx_new_flake(wx_scene* s, wx_flake* f, int anywhere) {
    const float depth = wx_rnd(s);                  /* 0 = far, 1 = near (as the original snow) */
    f->x = wx_rnd(s) * s->w;
    f->y = anywhere ? wx_rnd(s) * s->h : -10.0f - wx_rnd(s) * 40.0f;
    f->size = 3.0f + depth * 7.0f;
    f->alpha = 0.45f + depth * 0.45f;
    f->speed = 25.0f + depth * 55.0f;
    f->phase = wx_rnd(s) * 6.2832f;
    f->sway = 6.0f + wx_rnd(s) * 14.0f;
}
static void wx_new_drop(wx_scene* s, wx_drop* d, int layer, int anywhere) {
    d->layer = layer;
    d->len = wx_range(s, wx_layers[layer].len0, wx_layers[layer].len1);
    d->speed = wx_range(s, wx_layers[layer].speed0, wx_layers[layer].speed1);
    d->alpha = wx_layers[layer].alpha * wx_range(s, 0.7f, 1.15f);
    d->x = wx_range(s, -150.0f, s->w + 50.0f);
    d->y = anywhere ? wx_range(s, -d->len, s->h) : wx_range(s, -200.0f, -d->len);
}

#define WX_METEOR_ANGLE 0.5585f   /* 32 degrees below the horizontal, travelling right to left */
static void wx_new_meteor(wx_scene* s, wx_meteor* m, int first) {
    static const float cols[4][3] = {{1.0f, 1.0f, 1.0f}, {200 / 255.0f, 225 / 255.0f, 1.0f},
                                     {1.0f, 236 / 255.0f, 200 / 255.0f}, {190 / 255.0f, 1.0f, 230 / 255.0f}};
    int c = (int)(wx_rnd(s) * 3.999f);
    m->x = wx_range(s, 250.0f, s->w + 250.0f);
    m->y = wx_range(s, -60.0f, s->h * 0.35f);
    m->big = wx_rnd(s) < 0.12f;
    m->speed = wx_range(s, 900.0f, 1500.0f) * (m->big ? 1.2f : 1.0f);
    m->tail = wx_range(s, 120.0f, 220.0f) * (m->big ? 1.6f : 1.0f);
    m->life = wx_range(s, 0.5f, 1.1f);
    m->age = -wx_range(s, 0.0f, first ? 1.5f : 2.5f);   /* a pause before it appears */
    m->w = m->big ? 3.2f : wx_range(s, 1.4f, 2.2f);
    m->r = cols[c][0]; m->g = cols[c][1]; m->b = cols[c][2];
}

static void wx_init(wx_scene* s, int mode, float w, float h, int flakes, unsigned seed) {
    int i, l, n = 0;
    memset(s, 0, sizeof *s);
    s->mode = mode; s->w = w; s->h = h; s->seed = seed ? seed : 12345u;
    if (mode == WX_METEOR) {
        s->nmeteors = WX_MAX_METEORS;
        for (i = 0; i < s->nmeteors; ++i) wx_new_meteor(s, &s->meteors[i], 1);
    } else if (mode == WX_SNOW) {
        s->nflakes = flakes < 1 ? 1 : flakes > WX_MAX_FLAKES ? WX_MAX_FLAKES : flakes;
        for (i = 0; i < s->nflakes; ++i) wx_new_flake(s, &s->flakes[i], 1);
    } else {
        for (l = 0; l < 3; ++l)
            for (i = 0; i < wx_layers[l].count && n < WX_MAX_DROPS; ++i) wx_new_drop(s, &s->drops[n++], l, 1);
        s->ndrops = n;
    }
    for (i = 0; i < WX_SPOTS; ++i) {   /* staggered: the first spots start within about a minute and a half */
        s->spots[i].phase = 0;
        s->spots[i].gap = wx_range(s, 5.0f, 90.0f);
    }
}

static void wx_step(wx_scene* s, float dt) {
    const float sx = sinf(WX_RAIN_ANGLE), sy = cosf(WX_RAIN_ANGLE);
    int i;
    s->time += dt;
    if (s->mode != WX_METEOR)   /* meteors leave nothing at the bottom */
        for (i = 0; i < WX_SPOTS; ++i) wx_spot_step(s, i, dt);
    for (i = 0; i < s->nmeteors; ++i) {
        wx_meteor* m = &s->meteors[i];
        m->age += dt;
        if (m->age > m->life) wx_new_meteor(s, m, 0);
    }
    for (i = 0; i < s->nflakes; ++i) {
        wx_flake* f = &s->flakes[i];
        float x = f->x + f->sway * sinf(s->time * 0.9f + f->phase);
        f->y += f->speed * dt;
        if (f->y > s->h + 12.0f || (f->y > s->h - wx_ground(s, x) + f->size * 0.3f && x >= 0.0f && x < s->w))
            wx_new_flake(s, f, 0);   /* fell off the bottom, or landed on a mound */
    }
    for (i = 0; i < s->ndrops; ++i) {
        wx_drop* d = &s->drops[i];
        float hx, hy, g;
        d->x += d->speed * dt * sx;
        d->y += d->speed * dt * sy;
        hx = d->x + sx * d->len;
        hy = d->y + sy * d->len;
        g = (hx >= 0.0f && hx < s->w) ? wx_ground(s, hx) : 0.0f;
        if (hy > s->h - g) {
            if (g > 3.0f && wx_rnd(s) < 0.6f && s->nsplash < WX_MAX_SPLASH) {
                wx_splash* p = &s->splash[s->nsplash++];
                p->x = hx; p->y = s->h - g; p->age = 0.0f;
            }
            wx_new_drop(s, d, d->layer, 0);
        }
    }
    for (i = 0; i < s->nsplash;) {
        s->splash[i].age += dt;
        if (s->splash[i].age >= 0.2f) s->splash[i] = s->splash[--s->nsplash];
        else ++i;
    }
}

/* ---- geometry ---- */
static void wx_v(wx_scene* s, float x, float y, float r, float g, float b, float a) {
    wx_vtx* v;
    if (s->ntris >= WX_MAX_VERTS) return;
    v = &s->tris[s->ntris++];
    v->x = x; v->y = y; v->r = r * a; v->g = g * a; v->b = b * a; v->a = a;
}
/* A quad p0 p1 (one edge) - p2 p3 (the other), as two triangles; colour per corner. */
static void wx_quad(wx_scene* s, const float* p0, const float* p1, const float* p2, const float* p3) {
    if (s->ntris + 6 > WX_MAX_VERTS) return;
    wx_v(s, p0[0], p0[1], p0[2], p0[3], p0[4], p0[5]); wx_v(s, p1[0], p1[1], p1[2], p1[3], p1[4], p1[5]);
    wx_v(s, p2[0], p2[1], p2[2], p2[3], p2[4], p2[5]);
    wx_v(s, p1[0], p1[1], p1[2], p1[3], p1[4], p1[5]); wx_v(s, p3[0], p3[1], p3[2], p3[3], p3[4], p3[5]);
    wx_v(s, p2[0], p2[1], p2[2], p2[3], p2[4], p2[5]);
}
/* A soft line from a to b: full colour on the line, fading to nothing `hw` px either side. */
static void wx_soft_line(wx_scene* s, float ax, float ay, float bx, float by, float hw, const float* col,
                         float alpha_a, float alpha_b) {
    float dx = bx - ax, dy = by - ay, l = sqrtf(dx * dx + dy * dy), nx, ny;
    float a0[6], a1[6], b0[6], b1[6], c0[6], c1[6];
    if (l < 0.01f) return;
    nx = -dy / l * hw; ny = dx / l * hw;
#define WX_P(p, X, Y, A) (p[0] = (X), p[1] = (Y), p[2] = col[0], p[3] = col[1], p[4] = col[2], p[5] = (A))
    WX_P(a0, ax, ay, alpha_a); WX_P(b0, bx, by, alpha_b);
    WX_P(a1, ax + nx, ay + ny, 0.0f); WX_P(b1, bx + nx, by + ny, 0.0f);
    WX_P(c0, ax - nx, ay - ny, 0.0f); WX_P(c1, bx - nx, by - ny, 0.0f);
    wx_quad(s, a0, b0, a1, b1);
    wx_quad(s, a0, b0, c0, c1);
#undef WX_P
}

static void wx_build_mound(wx_scene* s, const wx_spot* p) {
    static const float crest[3] = {1.0f, 1.0f, 1.0f};
    float a = wx_amount(p), fade = p->phase == 3 ? 0.4f + 0.6f * a : 1.0f, prev[2] = {0, 0};
    int i;
    if (p->phase == 0 || p->hw <= 0.0f || a <= 0.01f) return;
    for (i = 0; i <= WX_SPOT_SEGS; ++i) {
        float x = p->cx - p->hw + 2.0f * p->hw * (float)i / WX_SPOT_SEGS, hgt = wx_mound(p, x);
        float y = s->h - hgt - 1.5f * sinf(x / 9.0f + p->cx) * fminf(1.0f, hgt / 4.0f);
        if (i > 0) {
            /* body: bright on top, cool blue-grey lower down (the shade starts 40 px above the bottom) */
            float t0 = fmaxf(0.0f, fminf(1.0f, (prev[1] - (s->h - 40.0f)) / 40.0f));
            float t1 = fmaxf(0.0f, fminf(1.0f, (y - (s->h - 40.0f)) / 40.0f));
            float q0[6] = {prev[0], prev[1], (248 - 32 * t0) / 255.0f, (250 - 26 * t0) / 255.0f, (255 - 14 * t0) / 255.0f, 0.94f * fade};
            float q1[6] = {x, y, (248 - 32 * t1) / 255.0f, (250 - 26 * t1) / 255.0f, (255 - 14 * t1) / 255.0f, 0.94f * fade};
            float q2[6] = {prev[0], s->h, 216 / 255.0f, 224 / 255.0f, 241 / 255.0f, 0.94f * fade};
            float q3[6] = {x, s->h, 216 / 255.0f, 224 / 255.0f, 241 / 255.0f, 0.94f * fade};
            wx_quad(s, q0, q1, q2, q3);
            wx_soft_line(s, prev[0], prev[1], x, y, 1.6f, crest, fade, fade);   /* the bright crest */
        }
        prev[0] = x; prev[1] = y;
    }
}

static void wx_build_puddle(wx_scene* s, const wx_spot* p) {
    static const float water[3] = {55 / 255.0f, 80 / 255.0f, 105 / 255.0f}, shine[3] = {210 / 255.0f, 228 / 255.0f, 245 / 255.0f};
    float a = wx_amount(p), on = fminf(1.0f, a * 1.5f), hw, prev[3] = {0, 0, 0};
    int i;
    if (p->phase == 0 || p->hw <= 0.0f || a <= 0.01f) return;
    hw = wx_puddle_hw(p);
    for (i = 0; i <= WX_SPOT_SEGS; ++i) {
        float x = p->cx - hw + 2.0f * hw * (float)i / WX_SPOT_SEGS, dep = wx_puddle(p, x), u = (x - p->cx) / hw;
        float y = s->h - dep + 0.9f * sinf(x / 13.0f + s->time * 16.0f) * fminf(1.0f, dep / 4.0f);
        float g = 0.5f + 0.5f * sinf(x / 23.0f + s->time * 13.0f);
        float sh = (60.0f + 150.0f * g) / 255.0f * on * fmaxf(0.0f, 1.0f - u * u * u * u);
        if (i > 0) {
            float q0[6] = {prev[0], prev[1], water[0], water[1], water[2], 0.55f * on};
            float q1[6] = {x, y, water[0], water[1], water[2], 0.55f * on};
            float q2[6] = {prev[0], s->h, water[0], water[1], water[2], 0.55f * on};
            float q3[6] = {x, s->h, water[0], water[1], water[2], 0.55f * on};
            wx_quad(s, q0, q1, q2, q3);
            wx_soft_line(s, prev[0], prev[1], x, y, 1.5f, shine, prev[2], sh);   /* the shimmering surface */
        }
        prev[0] = x; prev[1] = y; prev[2] = sh;
    }
}

static void wx_build_splash(wx_scene* s, const wx_splash* p) {
    static const float col[3] = {215 / 255.0f, 232 / 255.0f, 250 / 255.0f};
    float r = 1.5f + p->age / 0.05f * 2.2f, al = 0.47f * (1.0f - p->age / 0.2f), px = 0, py = 0;
    int i;
    for (i = 0; i <= 16; ++i) {   /* a flat ellipse ring */
        float t = 6.2832f * (float)i / 16.0f, x = p->x + cosf(t) * r * 1.8f, y = p->y + sinf(t) * r * 0.45f;
        if (i > 0) wx_soft_line(s, px, py, x, y, 0.9f, col, al, al);
        px = x; py = y;
    }
}

static void wx_build_drop(wx_scene* s, const wx_drop* d) {
    static const float col[3] = {200 / 255.0f, 218 / 255.0f, 238 / 255.0f};
    const float sx = sinf(WX_RAIN_ANGLE), sy = cosf(WX_RAIN_ANGLE);
    float hw = fmaxf(0.9f, wx_layers[d->layer].width * 0.5f + wx_layers[d->layer].soft);
    float hx = d->x + sx * d->len, hy = d->y + sy * d->len;
    if (hy < 0.0f || d->y > s->h || hx < -20.0f || d->x > s->w + 20.0f) return;
    wx_soft_line(s, d->x, d->y, hx, hy, hw, col, d->alpha * 0.15f, d->alpha);   /* tail faint, head strong */
}

/* A round soft glow: `a` in the middle fading to nothing at radius r (a triangle fan). */
static void wx_glow(wx_scene* s, float x, float y, float r, const float* col, float a) {
    float px = x + r, py = y;
    int i;
    if (s->ntris + 16 * 3 > WX_MAX_VERTS) return;   /* whole fans only */
    for (i = 1; i <= 16; ++i) {
        float t = 6.2832f * (float)i / 16.0f, qx = x + cosf(t) * r, qy = y + sinf(t) * r;
        wx_v(s, x, y, col[0], col[1], col[2], a);
        wx_v(s, px, py, col[0], col[1], col[2], 0.0f);
        wx_v(s, qx, qy, col[0], col[1], col[2], 0.0f);
        px = qx; py = qy;
    }
}

static void wx_build_meteor(wx_scene* s, const wx_meteor* m) {
    static const float white[3] = {1.0f, 1.0f, 1.0f};
    const float ux = -cosf(WX_METEOR_ANGLE), uy = sinf(WX_METEOR_ANGLE);
    float col[3], t, bright, hx, hy, len;
    int i;
    if (m->age < 0.0f) return;
    col[0] = m->r; col[1] = m->g; col[2] = m->b;
    t = m->age / m->life;
    bright = sinf(3.14159f * fminf(1.0f, t * 1.1f));   /* flares up, then burns out */
    if (bright <= 0.0f) return;
    hx = m->x + ux * m->speed * m->age;
    hy = m->y + uy * m->speed * m->age;
    len = m->tail * (0.4f + 0.6f * fminf(1.0f, t * 2.5f));
    if (hy - uy * len > s->h + 20.0f || hx - ux * len < -20.0f) return;   /* all of it is off the screen */
    for (i = 0; i < 10; ++i) {   /* the tail: thinner and fainter towards the back, with a soft glow around it */
        float a0 = (float)i / 10.0f, a1 = (float)(i + 1) / 10.0f;
        float x0 = hx - ux * len * a0, y0 = hy - uy * len * a0, x1 = hx - ux * len * a1, y1 = hy - uy * len * a1;
        float al0 = bright * powf(1.0f - a0, 1.6f), al1 = bright * powf(1.0f - a1, 1.6f);
        float hw = m->w * 0.5f * (1.0f - a0 * 0.8f) + 0.6f;
        wx_soft_line(s, x0, y0, x1, y1, hw + 3.0f, col, al0 * 0.3f, al1 * 0.3f);
        wx_soft_line(s, x0, y0, x1, y1, hw, col, al0, al1);
    }
    wx_glow(s, hx, hy, (m->big ? 16.0f : 9.0f) * bright + 2.0f, col, 0.6f * bright);   /* the glow round the head */
    wx_glow(s, hx, hy, m->w * 1.3f + 0.8f, white, bright);                              /* the white-hot head */
}

/* Builds this frame's triangles (and the snow's points). */
static void wx_build(wx_scene* s) {
    int i;
    s->ntris = 0;
    s->npoints = 0;
    for (i = 0; s->mode != WX_METEOR && i < WX_SPOTS; ++i) {
        if (s->mode == WX_SNOW) wx_build_mound(s, &s->spots[i]);
        else wx_build_puddle(s, &s->spots[i]);
    }
    for (i = 0; i < s->nmeteors; ++i) wx_build_meteor(s, &s->meteors[i]);
    for (i = 0; i < s->ndrops; ++i) wx_build_drop(s, &s->drops[i]);
    for (i = 0; i < s->nsplash; ++i) wx_build_splash(s, &s->splash[i]);
    for (i = 0; i < s->nflakes; ++i) {
        const wx_flake* f = &s->flakes[i];
        wx_point* p = &s->points[s->npoints++];
        p->x = f->x + f->sway * sinf(s->time * 0.9f + f->phase);
        p->y = f->y;
        p->size = f->size;
        p->alpha = f->alpha;
    }
}

#endif
