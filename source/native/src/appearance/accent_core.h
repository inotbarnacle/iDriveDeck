/* accent_core.h: the MTools accent colour, recoloured from BMW's own factory files (design
 * MTOOLS_ACCENT_COLOUR_DESIGN_2026-12-07.md sections 0.10-0.12, owner approved 2026-12-07 "Approve, build it").
 * Kept free of QNX calls so the exact same code is tested on the PC (tests/test_accent_core.c), where it must
 * reproduce the owner's emulator test G files (#0066FF) byte for byte (scenes, shaders) and pixel for pixel (arrows).
 *
 * The iDrive accent orange lives in 14 files under ro/bmw/id6l/widgetasset (emulator tests D, E, F, G):
 *   8 scene.pbx  - named colours CO_* as 3 little-endian float32 (R, G, B)
 *   2 shaders    - the thin outline: mat_frame.vert.shd / mat_frame4.vert.shd (SGX USSE code + stored floats)
 *   4 PNGs       - the side arrows, orange drawn in
 * The rule is test G's (make_accent_all.py, owner's emulator session): every orange-family colour (hue 0-60 or
 * 340-360 degrees, saturation >= 0.3) moves to the chosen hue, keeping its own saturation and brightness scaled by
 * the chosen colour's. Greys and everything else stay as they are. The maths below is Python's colorsys, step for
 * step, in double precision, so the float32 results are identical. */
#ifndef MTOOLS_ACCENT_CORE_H
#define MTOOLS_ACCENT_CORE_H

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

/* ---------- the 14 files: where they live and BMW's factory sha256 (identical in all four BMW versions
 * 007_001_016, 007_030_001, 007_039_008, 007_047_001; checked 2026-12-07) ---------- */
enum { ACC_SCENE, ACC_SHADER, ACC_PNG };
typedef struct {
    const char* rel;      /* below .../ro/bmw/id6l/widgetasset/ */
    const char* flat;     /* backup file name */
    int kind;
    const char* sha;      /* BMW factory sha256, hex */
} acc_file;

#define ACC_NFILES 14
static const acc_file kAccFiles[ACC_NFILES] = {
    {"controller/scene.pbx", "controller__scene.pbx", ACC_SCENE,
     "1c024823f93eb42b750059080341aef4615eb66887047318b60ff8e143d0c9d8"},
    {"cursor/Cursor/scene.pbx", "cursor_Cursor__scene.pbx", ACC_SCENE,
     "fa7014cafac54d9b59505d752624053211f701c66395450916da037de9c16afe"},
    {"cursor/CursorBG/scene.pbx", "cursor_CursorBG__scene.pbx", ACC_SCENE,
     "69f9015bc2d9b8f81cfceb77194e979ebe912d8a6149ff02f44ea33c770a4085"},
    {"pad/scene.pbx", "pad__scene.pbx", ACC_SCENE,
     "afd1792f0e91c8321086ef6ae29a3bb5de49c8636070dd5eaafd70d5f81f9cb3"},
    {"progressbar_pad_asset/scene.pbx", "progressbar_pad_asset__scene.pbx", ACC_SCENE,
     "65271f5a8d4112b503cebe32282862fde94ee48cadcc7df79bd613b9e6d90004"},
    {"progressbar_player_asset/scene.pbx", "progressbar_player_asset__scene.pbx", ACC_SCENE,
     "a928e05691b4e4eb0515dca4ee1c55e8258939077e685323d02a37aff90e7fdb"},
    {"progressbar_timeshift_bar/scene.pbx", "progressbar_timeshift_bar__scene.pbx", ACC_SCENE,
     "aec2590beee5f0a1dc9dc3ba73cc35ee48a14419edfc8c8579a8d8397c4723ad"},
    {"progressbar_volume_asset/scene.pbx", "progressbar_volume_asset__scene.pbx", ACC_SCENE,
     "482c23628d026a5048ad0688751c0430bf9dd2a94a2c4fe6b9f4ff1d1d5f3590"},
    {"cursor/Cursor/shaders/mat_frame.vert.shd", "cursor_Cursor_shaders__mat_frame.vert.shd", ACC_SHADER,
     "6e02005a078d63336a621f4b95fe0b59c65ee17dcd0ec25851635e0231537525"},
    {"cursor/Cursor/shaders/mat_frame4.vert.shd", "cursor_Cursor_shaders__mat_frame4.vert.shd", ACC_SHADER,
     "37a553bc52c3d989fb65694998ddfc39a058b67e7f31c245968894f0770809f1"},
    {"controller_arrow/bitmaps/49ad320bdddb5156tex_arrow_bitmap.png",
     "controller_arrow_bitmaps__49ad320bdddb5156tex_arrow_bitmap.png", ACC_PNG,
     "dd7fbb32a71aca3366855516d9455505aa2af900edd6837e1e20c6a79c8cd665"},
    {"controller_arrow/bitmaps/a9092c249d29cbc5tex_arrow_pressed_bitmap.png",
     "controller_arrow_bitmaps__a9092c249d29cbc5tex_arrow_pressed_bitmap.png", ACC_PNG,
     "661408295a68d3a7cd003062137bc7afa28279621f00519c162cc0c68c912f13"},
    {"controller_arrow/bitmaps/b95f00181d8a861ctex_arrow_speller_bitmap.png",
     "controller_arrow_bitmaps__b95f00181d8a861ctex_arrow_speller_bitmap.png", ACC_PNG,
     "1aa4e68a8eb268053806df56a4ab5d9e02b9109cf56c9a93460095627baceecd"},
    {"controller_arrow/bitmaps/30e145c5717b81a9tex_arrow_speller1_bitmap.png",
     "controller_arrow_bitmaps__30e145c5717b81a9tex_arrow_speller1_bitmap.png", ACC_PNG,
     "6e25a0b7afe5656d856615f2a8dc1b51157e2c92eeb8f3a0206ee2f88378da61"},
};

enum { ACC_MAX_FILE = 64 * 1024 };   /* the biggest of the 14 is 34321 bytes */

/* ---------- sha256 (FIPS 180-4) ---------- */
typedef struct { uint32_t h[8]; uint64_t len; unsigned char buf[64]; unsigned n; } acc_sha;
static const uint32_t kShaK[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98,
    0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
    0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8,
    0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
    0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819,
    0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
    0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7,
    0xc67178f2};
#define ACC_ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
static void acc_sha_block(acc_sha* s, const unsigned char* p) {
    uint32_t w[64], a, b, c, d, e, f, g, h, t1, t2;
    int i;
    for (i = 0; i < 16; ++i) w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (i = 16; i < 64; ++i)
        w[i] = (ACC_ROR(w[i - 2], 17) ^ ACC_ROR(w[i - 2], 19) ^ (w[i - 2] >> 10)) + w[i - 7] +
               (ACC_ROR(w[i - 15], 7) ^ ACC_ROR(w[i - 15], 18) ^ (w[i - 15] >> 3)) + w[i - 16];
    a = s->h[0]; b = s->h[1]; c = s->h[2]; d = s->h[3]; e = s->h[4]; f = s->h[5]; g = s->h[6]; h = s->h[7];
    for (i = 0; i < 64; ++i) {
        t1 = h + (ACC_ROR(e, 6) ^ ACC_ROR(e, 11) ^ ACC_ROR(e, 25)) + ((e & f) ^ (~e & g)) + kShaK[i] + w[i];
        t2 = (ACC_ROR(a, 2) ^ ACC_ROR(a, 13) ^ ACC_ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}
/* hex out: 65 bytes */
static void acc_sha256_hex(const unsigned char* data, long n, char* hex) {
    static const uint32_t init[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                     0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    acc_sha s;
    unsigned char pad[128];
    long i;
    unsigned k, padn;
    memcpy(s.h, init, sizeof init);
    for (i = 0; i + 64 <= n; i += 64) acc_sha_block(&s, data + i);
    padn = (unsigned)(n - i);
    memset(pad, 0, sizeof pad);
    memcpy(pad, data + i, padn);
    pad[padn] = 0x80;
    k = padn + 1 + 8 <= 64 ? 64 : 128;
    for (s.len = (uint64_t)n * 8, i = 0; i < 8; ++i) pad[k - 1 - i] = (unsigned char)(s.len >> (8 * i));
    acc_sha_block(&s, pad);
    if (k == 128) acc_sha_block(&s, pad + 64);
    for (i = 0; i < 32; ++i) {
        static const char d[] = "0123456789abcdef";
        unsigned char byte = (unsigned char)(s.h[i / 4] >> (24 - 8 * (i % 4)));
        hex[2 * i] = d[byte >> 4];
        hex[2 * i + 1] = d[byte & 15];
    }
    hex[64] = 0;
}
static int acc_is_factory(int index, const unsigned char* data, long n) {
    char hex[65];
    acc_sha256_hex(data, n, hex);
    return strcmp(hex, kAccFiles[index].sha) == 0;
}

/* ---------- colour maths: Python colorsys, step for step ---------- */
static double acc_pymod1(double x) {   /* Python's x % 1.0 */
    double m = fmod(x, 1.0);
    if (m != 0.0 && m < 0.0) m += 1.0;
    return m;
}
static void acc_rgb_to_hsv(double r, double g, double b, double* h, double* s, double* v) {
    double maxc = r, minc = r, rangec, rc, gc, bc, hh;
    if (g > maxc) maxc = g;   /* Python max(): first of equal values; the value is what counts */
    if (b > maxc) maxc = b;
    if (g < minc) minc = g;
    if (b < minc) minc = b;
    *v = maxc;
    if (minc == maxc) { *h = 0.0; *s = 0.0; return; }
    rangec = maxc - minc;
    *s = rangec / maxc;
    rc = (maxc - r) / rangec;
    gc = (maxc - g) / rangec;
    bc = (maxc - b) / rangec;
    if (r == maxc) hh = bc - gc;
    else if (g == maxc) hh = 2.0 + rc - bc;
    else hh = 4.0 + gc - rc;
    *h = acc_pymod1(hh / 6.0);
}
static void acc_hsv_to_rgb(double h, double s, double v, double* r, double* g, double* b) {
    int i;
    double f, p, q, t;
    if (s == 0.0) { *r = *g = *b = v; return; }
    i = (int)(h * 6.0);
    f = (h * 6.0) - i;
    p = v * (1.0 - s);
    q = v * (1.0 - s * f);
    t = v * (1.0 - s * (1.0 - f));
    i = ((i % 6) + 6) % 6;
    switch (i) {
    case 0: *r = v; *g = t; *b = p; break;
    case 1: *r = q; *g = v; *b = p; break;
    case 2: *r = p; *g = v; *b = t; break;
    case 3: *r = p; *g = q; *b = v; break;
    case 4: *r = t; *g = p; *b = v; break;
    default: *r = v; *g = p; *b = q; break;
    }
}

/* The chosen colour. */
typedef struct {
    double r, g, b;      /* 0..1 */
    double h, s, v;      /* its HSV */
    /* the outline plan (test G outline_plan) */
    int free_is_g;       /* 1: G is the stored value, R the constant; 0: the other way round */
    double val;          /* the stored value */
    double other;        /* the other of R/G: 0 or 1 */
    double blue;         /* 0 or 1 */
    double out_r, out_g, out_b, err;   /* the outline it gives, and the largest difference from the colour */
} acc_target;

static double acc_rnd01(double x) { return x >= 0.5 ? 1.0 : 0.0; }

/* "0066FF" (no #). 0 if not six hex digits. */
static int acc_parse_target(const char* hex, acc_target* t) {
    unsigned v[3];
    int i, k;
    double mx, r, g, bl;
    if (!hex || strlen(hex) != 6) return 0;
    for (i = 0; i < 3; ++i) {
        v[i] = 0;
        for (k = 0; k < 2; ++k) {
            char c = hex[2 * i + k];
            unsigned d = c >= '0' && c <= '9' ? (unsigned)(c - '0') : c >= 'a' && c <= 'f' ? (unsigned)(c - 'a' + 10)
                       : c >= 'A' && c <= 'F' ? (unsigned)(c - 'A' + 10) : 99u;
            if (d > 15) return 0;
            v[i] = v[i] * 16 + d;
        }
    }
    t->r = v[0] / 255.0; t->g = v[1] / 255.0; t->b = v[2] / 255.0;
    acc_rgb_to_hsv(t->r, t->g, t->b, &t->h, &t->s, &t->v);
    mx = t->r;
    if (t->g > mx) mx = t->g;
    if (t->b > mx) mx = t->b;
    if (mx == 0.0) mx = 1.0;   /* Python: max(t) or 1.0 */
    r = t->r / mx; g = t->g / mx; bl = t->b / mx;
    t->free_is_g = fabs(g - acc_rnd01(g)) >= fabs(r - acc_rnd01(r));
    t->val = t->free_is_g ? g : r;
    t->other = t->free_is_g ? acc_rnd01(r) : acc_rnd01(g);
    t->blue = acc_rnd01(bl);
    t->out_r = t->free_is_g ? t->other : t->val;
    t->out_g = t->free_is_g ? t->val : t->other;
    t->out_b = t->blue;
    t->err = fabs(t->out_r - r);
    if (fabs(t->out_g - g) > t->err) t->err = fabs(t->out_g - g);
    if (fabs(t->out_b - bl) > t->err) t->err = fabs(t->out_b - bl);
    return 1;
}
/* The outline matches the colour (test G prints "exact" when the error is at most 0.06). */
static int acc_outline_exact(const acc_target* t) { return t->err <= 0.06; }

/* An orange-family colour moved onto the target. 0 = leave it (not orange family). */
static int acc_remap(double r, double g, double b, const acc_target* t, double* nr, double* ng, double* nb) {
    double h, s, v, ns, nv;
    acc_rgb_to_hsv(r, g, b, &h, &s, &v);
    if (!(s >= 0.3 && (h <= 60 / 360.0 || h >= 340 / 360.0))) return 0;
    ns = s * t->s; if (ns > 1.0) ns = 1.0;   /* Python min(1.0, x) */
    nv = v * t->v; if (nv > 1.0) nv = 1.0;
    acc_hsv_to_rgb(t->h, ns, nv, nr, ng, nb);
    return 1;
}

/* ---------- little/big-endian float32 ---------- */
static float acc_get_le_f32(const unsigned char* p) {
    uint32_t u = (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
    float f;
    memcpy(&f, &u, 4);
    return f;
}
static void acc_put_le_f32(unsigned char* p, float f) {
    uint32_t u;
    memcpy(&u, &f, 4);
    p[0] = (unsigned char)u; p[1] = (unsigned char)(u >> 8); p[2] = (unsigned char)(u >> 16); p[3] = (unsigned char)(u >> 24);
}
static float acc_get_be_f32(const unsigned char* p) {
    uint32_t u = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | (uint32_t)p[3];
    float f;
    memcpy(&f, &u, 4);
    return f;
}
static void acc_put_be_f32(unsigned char* p, float f) {
    uint32_t u;
    memcpy(&u, &f, 4);
    p[0] = (unsigned char)(u >> 24); p[1] = (unsigned char)(u >> 16); p[2] = (unsigned char)(u >> 8); p[3] = (unsigned char)u;
}

/* ---------- scene.pbx: 0A <len> "CO_NAME" 12 11 2A 0F 0D <R> 15 <G> 1D <B> (test D) ---------- */
/* The next colour at or after *i: returns p (the 0x12 tag; floats at p+5, p+10, p+15), or -1. *i moves past it. */
static long acc_scene_next(const unsigned char* buf, long n, long* i) {
    for (; *i + 2 < n; ++*i) {
        long len = buf[*i + 1], j, p;
        if (buf[*i] != 0x0a || len < 3 || len > 0x30 || *i + 2 + len + 19 > n) continue;
        if (memcmp(buf + *i + 2, "CO_", 3) != 0) continue;
        for (j = 3; j < len; ++j) {
            unsigned char ch = buf[*i + 2 + j];
            if (!((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_')) break;
        }
        if (j != len) continue;
        p = *i + 2 + len;
        if (buf[p] != 0x12 || buf[p + 1] != 0x11 || buf[p + 2] != 0x2a || buf[p + 3] != 0x0f || buf[p + 4] != 0x0d ||
            buf[p + 9] != 0x15 || buf[p + 14] != 0x1d) continue;
        *i = p + 19;
        return p;
    }
    return -1;
}
/* Recolours buf in place (n bytes). Returns the number of colours changed, or -1 if it has no colours at all. */
static int acc_scene(unsigned char* buf, long n, const acc_target* t) {
    long i = 0, p;
    int changed = 0, found = 0;
    while ((p = acc_scene_next(buf, n, &i)) >= 0) {
        double c[3], o[3];
        int k;
        ++found;
        for (k = 0; k < 3; ++k) {
            c[k] = acc_get_le_f32(buf + p + 5 + 5 * k);
            if (c[k] < 0.0) c[k] = 0.0;
            if (c[k] > 1.0) c[k] = 1.0;
        }
        if (acc_remap(c[0], c[1], c[2], t, &o[0], &o[1], &o[2])) {
            for (k = 0; k < 3; ++k) acc_put_le_f32(buf + p + 5 + 5 * k, (float)o[k]);
            ++changed;
        }
    }
    return found ? changed : -1;
}

/* ---------- the outline shaders (tests E, F1, F2b) ----------
 * USSE instruction = lo word, hi word (little-endian); 12-bit source-1 swizzle, 3 bits per slot:
 *   sw = lo[15:21] | hi[2:3]<<7 | hi[18]<<9 | hi[21:22]<<10   (slot values: 0-3 = x y z w, 4 = {c4} 0.0, 5 = {c5} 1.0)
 * Red/green: vmul pa.xy, pa.{c5}x{c4}z (slot 0 red = {c5}, slot 1 green = the stored value).
 * Blue: the next instruction, vmul pa46.x, -#0.{c4}wxx (slot 0 = {c4}).
 * Stored values: big-endian float32 (0.29/0.30, mat_frame4 0.322). Offsets are in BMW's factory files. */
typedef struct { unsigned rg[3], blue[3], floats[4]; } acc_shader_map;
static const acc_shader_map kAccShaderMap[2] = {
    {{0x1ec, 0x1fc, 0x224}, {0x1f4, 0x204, 0x22c}, {0x37a, 0x38a, 0x39a, 0x3aa}},   /* mat_frame.vert.shd */
    {{0x204, 0x214, 0x25c}, {0x20c, 0x21c, 0x264}, {0x3bc, 0x3cc, 0x3dc, 0x3ec}},   /* mat_frame4.vert.shd */
};
static uint32_t acc_get_le32(const unsigned char* p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static void acc_put_le32(unsigned char* p, uint32_t u) {
    p[0] = (unsigned char)u; p[1] = (unsigned char)(u >> 8); p[2] = (unsigned char)(u >> 16); p[3] = (unsigned char)(u >> 24);
}
static unsigned acc_gsw(uint32_t lo, uint32_t hi) {
    return ((lo >> 15) & 0x7f) | ((hi >> 2) & 3) << 7 | ((hi >> 18) & 1) << 9 | ((hi >> 21) & 3) << 10;
}
static void acc_ssw(uint32_t* lo, uint32_t* hi, unsigned sw) {
    *lo = (*lo & ~(0x7fu << 15)) | (sw & 0x7f) << 15;
    *hi = (*hi & ~(3u << 2)) | ((sw >> 7) & 3) << 2;
    *hi = (*hi & ~(1u << 18)) | ((sw >> 9) & 1) << 18;
    *hi = (*hi & ~(3u << 21)) | ((sw >> 10) & 3) << 21;
}
static unsigned acc_sel(unsigned sw, int slot) { return (sw >> (3 * slot)) & 7; }
static unsigned acc_set_sel(unsigned sw, int slot, unsigned v) {
    return (sw & ~(7u << (3 * slot))) | (v & 7) << (3 * slot);
}
/* which: 0 = mat_frame, 1 = mat_frame4. buf must be BMW's factory file (n bytes). 0 ok, -1 not as expected. */
static int acc_shader(unsigned char* buf, long n, int which, const acc_target* t) {
    const acc_shader_map* m = &kAccShaderMap[which];
    const unsigned other_sel = t->other >= 0.5 ? 5u : 4u, blue_sel = t->blue >= 0.5 ? 5u : 4u;
    int i;
    for (i = 0; i < 3; ++i) {
        uint32_t lo, hi;
        unsigned sw, reg;
        if ((long)m->rg[i] + 8 > n || (long)m->blue[i] + 8 > n) return -1;
        lo = acc_get_le32(buf + m->rg[i]); hi = acc_get_le32(buf + m->rg[i] + 4);
        sw = acc_gsw(lo, hi);
        reg = acc_sel(sw, 1);
        if (acc_sel(sw, 0) != 5 || reg > 3) return -1;
        if (t->free_is_g) { sw = acc_set_sel(sw, 0, other_sel); sw = acc_set_sel(sw, 1, reg); }
        else { sw = acc_set_sel(sw, 0, reg); sw = acc_set_sel(sw, 1, other_sel); }
        acc_ssw(&lo, &hi, sw);
        acc_put_le32(buf + m->rg[i], lo); acc_put_le32(buf + m->rg[i] + 4, hi);
        lo = acc_get_le32(buf + m->blue[i]); hi = acc_get_le32(buf + m->blue[i] + 4);
        sw = acc_gsw(lo, hi);
        if (acc_sel(sw, 0) != 4) return -1;
        acc_ssw(&lo, &hi, acc_set_sel(sw, 0, blue_sel));
        acc_put_le32(buf + m->blue[i], lo); acc_put_le32(buf + m->blue[i] + 4, hi);
    }
    for (i = 0; i < 4; ++i) {
        double f, x;
        if ((long)m->floats[i] + 4 > n) return -1;
        f = acc_get_be_f32(buf + m->floats[i]);
        if (!(f > 0.28 && f < 0.33)) return -1;
        x = t->val * f / 0.29;
        if (x > 1.0) x = 1.0;
        acc_put_be_f32(buf + m->floats[i], (float)x);
    }
    return 0;
}

/* ---------- 8-bit RGBA PNG: decode, recolour, encode ---------- */
static unsigned acc_be32(const unsigned char* p) {
    return ((unsigned)p[0] << 24) | ((unsigned)p[1] << 16) | ((unsigned)p[2] << 8) | p[3];
}
static void acc_put_be32(unsigned char* p, unsigned v) {
    p[0] = (unsigned char)(v >> 24); p[1] = (unsigned char)(v >> 16); p[2] = (unsigned char)(v >> 8); p[3] = (unsigned char)v;
}
/* Decodes a non-interlaced 8-bit RGBA PNG with every chunk's CRC checked. *px = malloc'd w*h*4 (caller frees).
 * 1 ok, 0 not a picture we handle. */
static int acc_png_decode(const unsigned char* b, long n, unsigned* w, unsigned* h, unsigned char** px) {
    static const unsigned char sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    long off = 8;
    unsigned char* raw = 0;
    unsigned long rawn = 0, row, x;
    z_stream z;
    int rc = Z_OK, ended = 0;
    *px = 0;
    if (n < 8 + 25 || memcmp(b, sig, 8) != 0 || acc_be32(b + 8) != 13 || memcmp(b + 12, "IHDR", 4) != 0) return 0;
    *w = acc_be32(b + 16); *h = acc_be32(b + 20);
    if (*w == 0 || *h == 0 || *w > 4096 || *h > 4096) return 0;
    if (b[24] != 8 || b[25] != 6 || b[26] != 0 || b[27] != 0 || b[28] != 0) return 0;
    rawn = (unsigned long)(*w * 4 + 1) * *h;
    raw = (unsigned char*)malloc(rawn + 1);
    if (!raw) return 0;
    memset(&z, 0, sizeof z);
    if (inflateInit(&z) != Z_OK) { free(raw); return 0; }
    z.next_out = raw;
    z.avail_out = (uInt)(rawn + 1);
    while (off + 12 <= n) {
        unsigned len = acc_be32(b + off);
        const unsigned char* type = b + off + 4;
        if (len > (unsigned)(n - off - 12)) break;
        if (acc_be32(b + off + 8 + len) != (unsigned)crc32(crc32(0L, Z_NULL, 0), type, len + 4)) break;
        if (memcmp(type, "IEND", 4) == 0) { ended = 1; break; }
        if (memcmp(type, "IDAT", 4) == 0 && len > 0 && rc != Z_STREAM_END) {
            z.next_in = (unsigned char*)(type + 4);
            z.avail_in = len;
            rc = inflate(&z, Z_NO_FLUSH);
            if (rc != Z_OK && rc != Z_STREAM_END) break;
        } else if (memcmp(type, "IDAT", 4) != 0 && !(type[0] & 0x20) && memcmp(type, "IHDR", 4) != 0) {
            break;   /* unknown critical chunk */
        }
        off += 12 + (long)len;
    }
    inflateEnd(&z);
    if (!ended || rc != Z_STREAM_END || z.total_out != rawn) { free(raw); return 0; }
    *px = (unsigned char*)malloc((unsigned long)*w * *h * 4);
    if (!*px) { free(raw); return 0; }
    for (row = 0; row < *h; ++row) {   /* undo the row filters (bpp 4) */
        unsigned char* line = raw + row * (*w * 4 + 1);
        unsigned char* cur = line + 1;
        const unsigned char* prev = row ? *px + (row - 1) * *w * 4 : 0;
        unsigned char* out = *px + row * *w * 4;
        unsigned ft = line[0];
        if (ft > 4) { free(raw); free(*px); *px = 0; return 0; }
        for (x = 0; x < *w * 4; ++x) {
            int a = x >= 4 ? out[x - 4] : 0, up = prev ? prev[x] : 0, c = (x >= 4 && prev) ? prev[x - 4] : 0;
            int v = cur[x];
            switch (ft) {
            case 1: v += a; break;
            case 2: v += up; break;
            case 3: v += (a + up) / 2; break;
            case 4: {
                int p = a + up - c, pa = abs(p - a), pb = abs(p - up), pc = abs(p - c);
                v += (pa <= pb && pa <= pc) ? a : (pb <= pc) ? up : c;
                break;
            }
            default: break;
            }
            out[x] = (unsigned char)v;
        }
    }
    free(raw);
    return 1;
}
static long acc_put_chunk(unsigned char* out, long n, const char* type, const unsigned char* data, unsigned len) {
    acc_put_be32(out + n, len);
    memcpy(out + n + 4, type, 4);
    if (len) memcpy(out + n + 8, data, len);
    acc_put_be32(out + n + 8 + len, (unsigned)crc32(crc32(0L, Z_NULL, 0), out + n + 4, len + 4));
    return n + 12 + (long)len;
}
/* The same layout as BMW's arrows: signature, IHDR (8-bit RGBA), one IDAT (zlib level 9, filter 0 rows), IEND.
 * Returns the size written into out (cap bytes), or 0. */
static long acc_png_encode(const unsigned char* px, unsigned w, unsigned h, unsigned char* out, long cap) {
    static const unsigned char sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    unsigned char ihdr[13];
    unsigned long rawn = (unsigned long)(w * 4 + 1) * h, row;
    uLongf zlen;
    unsigned char *raw, *z;
    long n;
    raw = (unsigned char*)malloc(rawn);
    zlen = compressBound(rawn);
    z = (unsigned char*)malloc(zlen);
    if (!raw || !z) { free(raw); free(z); return 0; }
    for (row = 0; row < h; ++row) {
        raw[row * (w * 4 + 1)] = 0;
        memcpy(raw + row * (w * 4 + 1) + 1, px + row * w * 4, w * 4);
    }
    if (compress2(z, &zlen, raw, rawn, Z_BEST_COMPRESSION) != Z_OK || (long)(8 + 25 + 12 + zlen + 12) > cap) {
        free(raw); free(z); return 0;
    }
    acc_put_be32(ihdr, w); acc_put_be32(ihdr + 4, h);
    ihdr[8] = 8; ihdr[9] = 6; ihdr[10] = ihdr[11] = ihdr[12] = 0;
    memcpy(out, sig, 8);
    n = acc_put_chunk(out, 8, "IHDR", ihdr, 13);
    n = acc_put_chunk(out, n, "IDAT", z, (unsigned)zlen);
    n = acc_put_chunk(out, n, "IEND", 0, 0);
    free(raw); free(z);
    return n;
}
/* Python round(): half to even (rint in the default rounding mode). */
static unsigned char acc_to_byte(double x) {
    double r = rint(x * 255);
    if (r < 0) r = 0;
    if (r > 255) r = 255;
    return (unsigned char)r;
}
/* Recolours RGBA pixels in place (test G do_png: only pixels with alpha, alpha kept). Returns pixels changed. */
static long acc_pixels(unsigned char* px, unsigned long count, const acc_target* t) {
    unsigned long i;
    long changed = 0;
    for (i = 0; i < count; ++i) {
        unsigned char* p = px + 4 * i;
        double r, g, b;
        if (!p[3]) continue;
        if (!acc_remap(p[0] / 255.0, p[1] / 255.0, p[2] / 255.0, t, &r, &g, &b)) continue;
        p[0] = acc_to_byte(r); p[1] = acc_to_byte(g); p[2] = acc_to_byte(b);
        ++changed;
    }
    return changed;
}

/* ---------- one file: factory bytes in, recoloured bytes out, with every check ----------
 * in: BMW's factory file (must match its sha256). out: cap bytes. Returns the new size, or a negative code:
 *   -1 not the factory file   -2 not as expected inside   -3 the result failed its own check */
static long acc_make(int index, const unsigned char* in, long n, const acc_target* t, unsigned char* out, long cap) {
    const acc_file* f = &kAccFiles[index];
    long i;
    if (n <= 0 || n > ACC_MAX_FILE || !acc_is_factory(index, in, n)) return -1;
    if (f->kind == ACC_SCENE || f->kind == ACC_SHADER) {
        if (n > cap) return -2;
        memcpy(out, in, (size_t)n);
        if (f->kind == ACC_SCENE) {
            if (acc_scene(out, n, t) < 0) return -2;
            /* every changed byte must be one of a colour's 12 float bytes, found by walking the factory file */
            {
                unsigned char* ok = (unsigned char*)calloc((size_t)n, 1);
                long j = 0, p;
                int bad = 0;
                if (!ok) return -2;
                while ((p = acc_scene_next(in, n, &j)) >= 0) {
                    memset(ok + p + 5, 1, 4); memset(ok + p + 10, 1, 4); memset(ok + p + 15, 1, 4);
                }
                for (i = 0; i < n; ++i) if (out[i] != in[i] && !ok[i]) bad = 1;
                free(ok);
                if (bad) return -3;
            }
        } else {
            const int which = strstr(f->rel, "mat_frame4") ? 1 : 0;
            const acc_shader_map* m = &kAccShaderMap[which];
            if (acc_shader(out, n, which, t) != 0) return -2;
            for (i = 0; i < n; ++i) {
                int k, ok = 0;
                if (out[i] == in[i]) continue;
                for (k = 0; k < 3; ++k)
                    if ((i >= (long)m->rg[k] && i < (long)m->rg[k] + 8) || (i >= (long)m->blue[k] && i < (long)m->blue[k] + 8)) ok = 1;
                for (k = 0; k < 4; ++k) if (i >= (long)m->floats[k] && i < (long)m->floats[k] + 4) ok = 1;
                if (!ok) return -3;
            }
        }
        return n;
    } else {
        unsigned w, h, w2, h2;
        unsigned char *px = 0, *orig = 0, *back = 0;
        long size;
        unsigned long k;
        if (!acc_png_decode(in, n, &w, &h, &px)) return -2;
        orig = (unsigned char*)malloc((unsigned long)w * h * 4);
        if (!orig) { free(px); return -2; }
        memcpy(orig, px, (unsigned long)w * h * 4);
        acc_pixels(px, (unsigned long)w * h, t);
        size = acc_png_encode(px, w, h, out, cap);
        /* the written picture must decode to exactly these pixels, same size, alpha untouched */
        if (size <= 0 || !acc_png_decode(out, size, &w2, &h2, &back) || w2 != w || h2 != h ||
            memcmp(back, px, (unsigned long)w * h * 4) != 0) size = -3;
        for (k = 0; size > 0 && k < (unsigned long)w * h; ++k) if (orig[4 * k + 3] != px[4 * k + 3]) size = -3;
        free(px); free(orig); free(back);
        return size;
    }
}

#endif
