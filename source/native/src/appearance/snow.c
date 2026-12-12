/* deck-snow-qnx: falling snow drawn over the iDrive screen.
 *
 * A transparent full-screen QNX Screen window (premultiplied alpha, cleared to alpha 0) on its own
 * LayerManager surface, raised above the HMI by surface z-order. Snowflakes are GLES2 point sprites; the rain,
 * snow mounds, puddles and ripples are coloured triangles. What they look like and how they move is weather.h
 * (owner-approved previews 2026-11-27), PC-tested by tests/test_weather.c.
 *
 *   --mode snow (default) | rain | meteor   rain / meteor shower (2026-11-27): 30 fps by default
 *
 * Safety:
 *  - iDrive Appearance keeps the worker active across menus until toggled off or finalized;
 *  - SIGTERM/SIGINT/SIGHUP and every exit path hide the surface and close the window, so iDrive is
 *    always left as it was;
 *  - one copy only (a loopback UDP port is the lock);
 *  - the car's graphics libraries are loaded at run time, never linked or shipped.
 *
 * It shows while the flag file exists (the plugin's checkbox), or always with --force.
 *   --surface N (default 1444)  --fps N (5..30, default 20)  --flakes N (20..300, default 140)
 *   --flag PATH  --force  --seconds N (stop after N s; 0 = run until stopped)
 * Log lines go to stderr (the plugin points stderr at /dev/shmem/mtools-snow.log). */
#define _QNX_SOURCE
#include <arpa/inet.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>

#include "weather.h"

enum { LOCK_PORT = 39531, MAX_FLAKES = 300, Z_ORDER = 8998 };
static const char kDefaultFlag[] = "/var/opt/hmi/data/ID5/DeckAppearance-snow.on";

/* QNX Screen property numbers on this head unit. */
enum { SP_ALPHA_MODE = 1, SP_BUFFER_SIZE = 5, SP_FORMAT = 14, SP_ID_STRING = 20, SP_POSITION = 35,
       SP_SIZE = 40, SP_TRANSPARENCY = 46, SP_USAGE = 48, SP_SWAP_INTERVAL = 51 };
enum { FMT_RGBA8888 = 8, USAGE_OPENGL_ES2 = 32, TRANSPARENCY_SOURCE_OVER = 3, ALPHA_PREMULTIPLIED = 1 };

typedef void* screen_ctx;
typedef void* screen_win;

static struct {
    int (*create_context)(screen_ctx*, int);
    int (*create_window)(screen_win*, screen_ctx);
    int (*set_iv)(screen_win, int, const int*);
    int (*set_cv)(screen_win, int, int, const char*);
    int (*create_buffers)(screen_win, int);
    int (*flush)(screen_ctx, int);
    int (*destroy_window)(screen_win);
    int (*destroy_context)(screen_ctx);
} scr;

static struct {
    int (*init)(void);
    int (*destroy)(void);
    int (*commit)(void);
    int (*screen_ids)(unsigned*, unsigned**);
    int (*resolution)(unsigned, unsigned*, unsigned*);
    int (*layer_visibility)(unsigned, unsigned char*);
    int (*surface_props)(unsigned, void*);
    int (*set_dest)(unsigned, unsigned, unsigned, unsigned, unsigned);
    int (*set_source)(unsigned, unsigned, unsigned, unsigned, unsigned);
    int (*set_visible)(unsigned, unsigned char);
    int (*set_z)(unsigned, unsigned);
} ilm;

static struct {
    EGLDisplay (*GetDisplay)(EGLNativeDisplayType);
    EGLBoolean (*Initialize)(EGLDisplay, EGLint*, EGLint*);
    EGLBoolean (*ChooseConfig)(EGLDisplay, const EGLint*, EGLConfig*, EGLint, EGLint*);
    EGLContext (*CreateContext)(EGLDisplay, EGLConfig, EGLContext, const EGLint*);
    EGLSurface (*CreateWindowSurface)(EGLDisplay, EGLConfig, EGLNativeWindowType, const EGLint*);
    EGLBoolean (*MakeCurrent)(EGLDisplay, EGLSurface, EGLSurface, EGLContext);
    EGLBoolean (*SwapInterval)(EGLDisplay, EGLint);
    EGLBoolean (*SwapBuffers)(EGLDisplay, EGLSurface);
    EGLBoolean (*DestroySurface)(EGLDisplay, EGLSurface);
    EGLBoolean (*DestroyContext)(EGLDisplay, EGLContext);
    EGLBoolean (*Terminate)(EGLDisplay);
    EGLint (*GetError)(void);
} egl;

static struct {
    GLuint (*CreateShader)(GLenum);
    void (*ShaderSource)(GLuint, GLsizei, const char* const*, const GLint*);
    void (*CompileShader)(GLuint);
    void (*GetShaderiv)(GLuint, GLenum, GLint*);
    GLuint (*CreateProgram)(void);
    void (*AttachShader)(GLuint, GLuint);
    void (*LinkProgram)(GLuint);
    void (*GetProgramiv)(GLuint, GLenum, GLint*);
    void (*UseProgram)(GLuint);
    GLint (*GetAttribLocation)(GLuint, const char*);
    GLint (*GetUniformLocation)(GLuint, const char*);
    void (*Uniform2f)(GLint, GLfloat, GLfloat);
    void (*EnableVertexAttribArray)(GLuint);
    void (*DisableVertexAttribArray)(GLuint);
    void (*VertexAttribPointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*);
    void (*DrawArrays)(GLenum, GLint, GLsizei);
    void (*Viewport)(GLint, GLint, GLsizei, GLsizei);
    void (*ClearColor)(GLfloat, GLfloat, GLfloat, GLfloat);
    void (*Clear)(GLbitfield);
    void (*Enable)(GLenum);
    void (*Disable)(GLenum);
    void (*BlendFunc)(GLenum, GLenum);
} gl;

static volatile sig_atomic_t g_stop;
static void on_stop(int sig) { (void)sig; g_stop = 1; }

static void logf_(const char* fmt, ...) {
    va_list ap;
    time_t now = time(0);
    struct tm tmv;
    char stamp[16];
    localtime_r(&now, &tmv);
    strftime(stamp, sizeof stamp, "%H:%M:%S", &tmv);
    fprintf(stderr, "%s deck-snow: ", stamp);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    fflush(stderr);
}

static uint64_t now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}

static void sleep_ms(unsigned ms) {
    struct timespec t, left;
    t.tv_sec = ms / 1000u;
    t.tv_nsec = (long)(ms % 1000u) * 1000000L;
    while (!g_stop && nanosleep(&t, &left) != 0 && errno == EINTR) t = left;
}

static void* open_lib(const char* name, const char* fallback_dir) {
    char path[256];
    void* h = dlopen(name, RTLD_NOW | RTLD_GLOBAL);
    if (!h && fallback_dir) {
        snprintf(path, sizeof path, "%s/%s", fallback_dir, name);
        h = dlopen(path, RTLD_NOW | RTLD_GLOBAL);
    }
    if (!h) logf_("cannot load %s: %s", name, dlerror());
    return h;
}

/* Bind each named symbol into consecutive function-pointer slots of a table. */
static int bind_all(void* lib, void* table, const char* const* names, unsigned count) {
    unsigned i;
    for (i = 0; i < count; ++i) {
        void* f = dlsym(lib, names[i]);
        if (!f) { logf_("missing symbol %s", names[i]); return -1; }
        memcpy((char*)table + i * sizeof f, &f, sizeof f);
    }
    return 0;
}

static int load_libraries(void) {
    static const char* const scr_names[] = {"screen_create_context", "screen_create_window",
        "screen_set_window_property_iv", "screen_set_window_property_cv", "screen_create_window_buffers",
        "screen_flush_context", "screen_destroy_window", "screen_destroy_context"};
    static const char* const ilm_names[] = {"ilm_init", "ilm_destroy", "ilm_commitChanges", "ilm_getScreenIDs",
        "ilm_getScreenResolution", "ilm_layerGetVisibility", "ilm_getPropertiesOfSurface",
        "ilm_surfaceSetDestinationRectangle", "ilm_surfaceSetSourceRectangle", "ilm_surfaceSetVisibility",
        "ilm_surfaceSetZOrder"};
    static const char* const egl_names[] = {"eglGetDisplay", "eglInitialize", "eglChooseConfig",
        "eglCreateContext", "eglCreateWindowSurface", "eglMakeCurrent", "eglSwapInterval", "eglSwapBuffers",
        "eglDestroySurface", "eglDestroyContext", "eglTerminate", "eglGetError"};
    static const char* const gl_names[] = {"glCreateShader", "glShaderSource", "glCompileShader",
        "glGetShaderiv", "glCreateProgram", "glAttachShader", "glLinkProgram", "glGetProgramiv", "glUseProgram",
        "glGetAttribLocation", "glGetUniformLocation", "glUniform2f", "glEnableVertexAttribArray",
        "glDisableVertexAttribArray",
        "glVertexAttribPointer", "glDrawArrays", "glViewport", "glClearColor", "glClear", "glEnable",
        "glDisable", "glBlendFunc"};
    void* lscr = open_lib("libscreen.so.1", "/fs/sda0/lib");
    void* lilm = open_lib("libilmClient.cpp-ne.so.1", "/opt/sys/lib");
    void* legl = open_lib("libEGL.so.1", "/fs/sda0/lib");
    void* lgl = open_lib("libGLESv2.so.1", "/fs/sda0/lib");
    typedef char scr_ok[sizeof scr == sizeof scr_names / sizeof scr_names[0] * sizeof(void*) ? 1 : -1];
    typedef char ilm_ok[sizeof ilm == sizeof ilm_names / sizeof ilm_names[0] * sizeof(void*) ? 1 : -1];
    typedef char egl_ok[sizeof egl == sizeof egl_names / sizeof egl_names[0] * sizeof(void*) ? 1 : -1];
    typedef char gl_ok[sizeof gl == sizeof gl_names / sizeof gl_names[0] * sizeof(void*) ? 1 : -1];
    (void)sizeof(scr_ok); (void)sizeof(ilm_ok); (void)sizeof(egl_ok); (void)sizeof(gl_ok);
    if (!lscr || !lilm || !legl || !lgl) return -1;
    if (bind_all(lscr, &scr, scr_names, sizeof scr_names / sizeof scr_names[0]) ||
        bind_all(lilm, &ilm, ilm_names, sizeof ilm_names / sizeof ilm_names[0]) ||
        bind_all(legl, &egl, egl_names, sizeof egl_names / sizeof egl_names[0]) ||
        bind_all(lgl, &gl, gl_names, sizeof gl_names / sizeof gl_names[0])) return -1;
    return 0;
}

static int take_lock(void) {
    struct sockaddr_in a;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(LOCK_PORT);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(fd, (struct sockaddr*)&a, sizeof a) != 0) { close(fd); return -1; }
    return fd;
}

/* ---- drawing ---------------------------------------------------------------------------------- */

static wx_scene g_scene;   /* weather.h: the flakes / drops / mounds / puddles and this frame's geometry */
static unsigned g_seed = 12345u;

static const char kVertexShader[] =
    "attribute vec4 a_flake;\n"
    "uniform vec2 u_scale;\n"
    "varying float v_alpha;\n"
    "void main() {\n"
    "  gl_Position = vec4(a_flake.x * u_scale.x - 1.0, 1.0 - a_flake.y * u_scale.y, 0.0, 1.0);\n"
    "  gl_PointSize = a_flake.z;\n"
    "  v_alpha = a_flake.w;\n"
    "}\n";

/* A soft round flake, written premultiplied (colour already multiplied by alpha). */
static const char kFragmentShader[] =
    "precision mediump float;\n"
    "varying float v_alpha;\n"
    "void main() {\n"
    "  vec2 d = gl_PointCoord * 2.0 - 1.0;\n"
    "  float a = v_alpha * clamp((1.0 - dot(d, d)) * 2.0, 0.0, 1.0);\n"
    "  gl_FragColor = vec4(vec3(0.97, 0.98, 1.0) * a, a);\n"
    "}\n";

/* The rain, mounds, puddles and ripples: coloured triangles, colour already premultiplied (weather.h). */
static const char kTriVertexShader[] =
    "attribute vec2 a_pos;\n"
    "attribute vec4 a_col;\n"
    "uniform vec2 u_scale;\n"
    "varying vec4 v_col;\n"
    "void main() {\n"
    "  gl_Position = vec4(a_pos.x * u_scale.x - 1.0, 1.0 - a_pos.y * u_scale.y, 0.0, 1.0);\n"
    "  v_col = a_col;\n"
    "}\n";
static const char kTriFragmentShader[] =
    "precision mediump float;\n"
    "varying vec4 v_col;\n"
    "void main() { gl_FragColor = v_col; }\n";

static GLuint compile(GLenum type, const char* src) {
    GLuint s = gl.CreateShader(type);
    GLint ok = 0;
    gl.ShaderSource(s, 1, &src, 0);
    gl.CompileShader(s);
    gl.GetShaderiv(s, GL_COMPILE_STATUS, &ok);
    return ok ? s : 0;
}

/* ---- display ---------------------------------------------------------------------------------- */

typedef struct {
    screen_ctx ctx;
    screen_win win;
    EGLDisplay dpy;
    EGLSurface surf;
    EGLContext glctx;
    GLuint program, tri_program;
    GLint attr, scale, tri_pos, tri_col, tri_scale;
    const char* what;   /* "snow" / "rain" / "meteors", for the log */
    unsigned width, height, surface_id;
    int ilm_up, visible;
} Overlay;

/* Car 2026-11-27 16:02: the snow stuttered at a steady point. LayerManager's log showed one of our layer-visibility
 * questions waiting 201 ms - the camera check asked it 3 times every frame (60 a second), stalling the drawing.
 * The owner wants the snow over the camera / PDC picture too, so that check is gone: no LayerManager call per frame. */

static void set_visible(Overlay* o, int on) {
    if (!o->ilm_up || o->visible == on) return;
    ilm.set_visible(o->surface_id, (unsigned char)(on ? 1 : 0));
    ilm.commit();
    o->visible = on;
    logf_("%s %s", o->what, on ? "shown" : "hidden");
}

static void close_overlay(Overlay* o) {
    if (o->ilm_up) {
        if (o->visible) { ilm.set_visible(o->surface_id, 0); ilm.commit(); o->visible = 0; }
        ilm.destroy();
        o->ilm_up = 0;
    }
    if (o->dpy != EGL_NO_DISPLAY) {
        egl.MakeCurrent(o->dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (o->surf != EGL_NO_SURFACE) egl.DestroySurface(o->dpy, o->surf);
        if (o->glctx != EGL_NO_CONTEXT) egl.DestroyContext(o->dpy, o->glctx);
        egl.Terminate(o->dpy);
        o->dpy = EGL_NO_DISPLAY;
    }
    if (o->win) { scr.destroy_window(o->win); o->win = 0; }
    if (o->ctx) { scr.destroy_context(o->ctx); o->ctx = 0; }
}

static int open_overlay(Overlay* o) {
    static const EGLint config_attrs[] = {EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
    static const EGLint context_attrs[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    unsigned n_screens = 0, *screens = 0;
    unsigned char props[256];
    EGLConfig config;
    EGLint n_configs = 0;
    GLuint vs, fs;
    GLint linked = 0;
    char id[16];
    int v, pair[2], i;

    if (ilm.init() != 0) { logf_("LayerManager not available"); return -1; }
    o->ilm_up = 1;
    /* Car 2026-11-27: with the first screen's size the snow covered only the left part of the display. Every
     * screen is logged and the widest one is used (the 1280x480 panel); 1280x480 if none answers. */
    o->width = 0; o->height = 0;
    if (ilm.screen_ids(&n_screens, &screens) == 0) {
        unsigned s, w, h;
        for (s = 0; s < n_screens; ++s) {
            w = h = 0;
            if (ilm.resolution(screens[s], &w, &h) == 0) logf_("screen id %u: %ux%u", screens[s], w, h);
            if (w > o->width && h) { o->width = w; o->height = h; }
        }
    }
    /* Car 2026-11-27 15:32: the only screen LayerManager reports is "800x480" (the other answers 0x0), yet the iDrive
     * layer it draws on is 1280x480 ("original size: x=1280, y=480" in LayerManagerControl get layer 0x80000000).
     * The snow covers the iDrive layer, so its size wins when it is known. */
    {
        FILE* p = popen("LD_LIBRARY_PATH=/opt/sys/lib:/fs/sda0/opt/sys/lib:/lib:/fs/sda0/lib:/usr/lib "
                        "/opt/sys/bin/LayerManagerControl get layer 0x80000000 2>&1", "r");
        char line[200];
        unsigned lw = 0, lh = 0;
        while (p && fgets(line, sizeof line, p)) {
            const char* k = strstr(line, "original size:");
            if (k && sscanf(k, "original size: x=%u, y=%u", &lw, &lh) == 2) break;
        }
        if (p) pclose(p);
        logf_("iDrive layer 0x80000000: %ux%u", lw, lh);
        if (lw >= 640 && lh >= 240 && lw <= 4096 && lh <= 4096) { o->width = lw; o->height = lh; }
    }
    if (!o->width || !o->height) { o->width = 1280; o->height = 480; }
    logf_("screen %ux%u, surface %u", o->width, o->height, o->surface_id);

    if (scr.create_context(&o->ctx, 0) != 0 || scr.create_window(&o->win, o->ctx) != 0) {
        logf_("cannot create Screen window");
        return -1;
    }
    v = FMT_RGBA8888;              scr.set_iv(o->win, SP_FORMAT, &v);
    v = TRANSPARENCY_SOURCE_OVER;  scr.set_iv(o->win, SP_TRANSPARENCY, &v);
    v = ALPHA_PREMULTIPLIED;       scr.set_iv(o->win, SP_ALPHA_MODE, &v);
    v = USAGE_OPENGL_ES2;          scr.set_iv(o->win, SP_USAGE, &v);
    snprintf(id, sizeof id, "%u", o->surface_id);
    scr.set_cv(o->win, SP_ID_STRING, (int)strlen(id), id);
    v = 1;                         scr.set_iv(o->win, SP_SWAP_INTERVAL, &v);
    pair[0] = (int)o->width; pair[1] = (int)o->height;
    scr.set_iv(o->win, SP_BUFFER_SIZE, pair);
    scr.set_iv(o->win, SP_SIZE, pair);
    pair[0] = 0; pair[1] = 0;
    scr.set_iv(o->win, SP_POSITION, pair);
    if (scr.create_buffers(o->win, 2) != 0) { logf_("cannot create window buffers"); return -1; }
    scr.flush(o->ctx, 0);

    o->dpy = egl.GetDisplay(EGL_DEFAULT_DISPLAY);
    if (o->dpy == EGL_NO_DISPLAY || !egl.Initialize(o->dpy, 0, 0) ||
        !egl.ChooseConfig(o->dpy, config_attrs, &config, 1, &n_configs) || n_configs < 1) {
        logf_("EGL setup failed (0x%x)", egl.GetError());
        return -1;
    }
    o->glctx = egl.CreateContext(o->dpy, config, EGL_NO_CONTEXT, context_attrs);
    o->surf = egl.CreateWindowSurface(o->dpy, config, (EGLNativeWindowType)o->win, 0);
    if (o->glctx == EGL_NO_CONTEXT || o->surf == EGL_NO_SURFACE ||
        !egl.MakeCurrent(o->dpy, o->surf, o->surf, o->glctx)) {
        logf_("EGL surface failed (0x%x)", egl.GetError());
        return -1;
    }
    egl.SwapInterval(o->dpy, 0);

    vs = compile(GL_VERTEX_SHADER, kVertexShader);
    fs = compile(GL_FRAGMENT_SHADER, kFragmentShader);
    if (!vs || !fs) { logf_("shader compile failed"); return -1; }
    o->program = gl.CreateProgram();
    gl.AttachShader(o->program, vs);
    gl.AttachShader(o->program, fs);
    gl.LinkProgram(o->program);
    gl.GetProgramiv(o->program, GL_LINK_STATUS, &linked);
    if (!linked) { logf_("shader link failed"); return -1; }
    gl.UseProgram(o->program);
    o->attr = gl.GetAttribLocation(o->program, "a_flake");
    o->scale = gl.GetUniformLocation(o->program, "u_scale");
    gl.Uniform2f(o->scale, 2.0f / (float)o->width, 2.0f / (float)o->height);
    vs = compile(GL_VERTEX_SHADER, kTriVertexShader);
    fs = compile(GL_FRAGMENT_SHADER, kTriFragmentShader);
    if (!vs || !fs) { logf_("triangle shader compile failed"); return -1; }
    o->tri_program = gl.CreateProgram();
    gl.AttachShader(o->tri_program, vs);
    gl.AttachShader(o->tri_program, fs);
    gl.LinkProgram(o->tri_program);
    gl.GetProgramiv(o->tri_program, GL_LINK_STATUS, &linked);
    if (!linked) { logf_("triangle shader link failed"); return -1; }
    gl.UseProgram(o->tri_program);
    o->tri_pos = gl.GetAttribLocation(o->tri_program, "a_pos");
    o->tri_col = gl.GetAttribLocation(o->tri_program, "a_col");
    o->tri_scale = gl.GetUniformLocation(o->tri_program, "u_scale");
    gl.Uniform2f(o->tri_scale, 2.0f / (float)o->width, 2.0f / (float)o->height);
    gl.Viewport(0, 0, (GLsizei)o->width, (GLsizei)o->height);
    gl.Disable(GL_DEPTH_TEST);
    gl.Enable(GL_BLEND);
    gl.BlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    gl.ClearColor(0.0f, 0.0f, 0.0f, 0.0f);

    /* One transparent frame makes LayerManager create the surface; wait for it (up to 5 s). */
    gl.Clear(GL_COLOR_BUFFER_BIT);
    egl.SwapBuffers(o->dpy, o->surf);
    for (i = 0; i < 50 && !g_stop && ilm.surface_props(o->surface_id, props) != 0; ++i) sleep_ms(100);
    if (g_stop || i == 50) { logf_("surface %u never appeared", o->surface_id); return -1; }

    /* Raise it above the HMI, full screen, still hidden. */
    ilm.set_z(o->surface_id, Z_ORDER - 1);
    ilm.commit();
    ilm.set_dest(o->surface_id, 0, 0, o->width, o->height);
    ilm.set_source(o->surface_id, 0, 0, o->width, o->height);
    ilm.set_z(o->surface_id, Z_ORDER);
    ilm.set_visible(o->surface_id, 0);
    ilm.commit();
    o->visible = 0;
    return 0;
}

static void draw_frame(Overlay* o, float dt) {
    wx_step(&g_scene, dt);
    wx_build(&g_scene);
    gl.Clear(GL_COLOR_BUFFER_BIT);
    if (g_scene.ntris) {   /* mounds / puddles first, then the rain and ripples (wx_build's order) */
        gl.UseProgram(o->tri_program);
        gl.EnableVertexAttribArray((GLuint)o->tri_pos);
        gl.EnableVertexAttribArray((GLuint)o->tri_col);
        gl.VertexAttribPointer((GLuint)o->tri_pos, 2, GL_FLOAT, GL_FALSE, sizeof(wx_vtx), &g_scene.tris[0].x);
        gl.VertexAttribPointer((GLuint)o->tri_col, 4, GL_FLOAT, GL_FALSE, sizeof(wx_vtx), &g_scene.tris[0].r);
        gl.DrawArrays(GL_TRIANGLES, 0, (GLsizei)g_scene.ntris);
        gl.DisableVertexAttribArray((GLuint)o->tri_pos);
        gl.DisableVertexAttribArray((GLuint)o->tri_col);
    }
    if (g_scene.npoints) {   /* the flakes, over their mounds */
        gl.UseProgram(o->program);
        gl.EnableVertexAttribArray((GLuint)o->attr);
        gl.VertexAttribPointer((GLuint)o->attr, 4, GL_FLOAT, GL_FALSE, sizeof(wx_point), &g_scene.points[0].x);
        gl.DrawArrays(GL_POINTS, 0, (GLsizei)g_scene.npoints);
        gl.DisableVertexAttribArray((GLuint)o->attr);
    }
    egl.SwapBuffers(o->dpy, o->surf);
}

static int arg_int(const char* s, int lo, int hi, int* out) {
    char* end;
    long v = strtol(s, &end, 0);
    if (!*s || *end || v < lo || v > hi) return 0;
    *out = (int)v;
    return 1;
}

int main(int argc, char** argv) {
    Overlay o;
    const char* flag = kDefaultFlag;
    int fps = 0, flakes = 140, seconds = 0, force = 0, surface = 1444, mode = WX_SNOW, i, lock;
    uint64_t start, deadline, last;
    struct sigaction sa;

    for (i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--force")) force = 1;
        else if (i + 1 < argc && !strcmp(argv[i], "--mode") && (!strcmp(argv[i + 1], "snow") ||
                 !strcmp(argv[i + 1], "rain") || !strcmp(argv[i + 1], "meteor"))) {
            ++i;
            mode = !strcmp(argv[i], "rain") ? WX_RAIN : !strcmp(argv[i], "meteor") ? WX_METEOR : WX_SNOW;
        }
        else if (i + 1 < argc && !strcmp(argv[i], "--flag")) flag = argv[++i];
        else if (i + 1 < argc && !strcmp(argv[i], "--surface") && arg_int(argv[i + 1], 0x200, 0xFFFF, &surface)) ++i;
        else if (i + 1 < argc && !strcmp(argv[i], "--fps") && arg_int(argv[i + 1], 5, 30, &fps)) ++i;
        else if (i + 1 < argc && !strcmp(argv[i], "--flakes") && arg_int(argv[i + 1], 20, MAX_FLAKES, &flakes)) ++i;
        else if (i + 1 < argc && !strcmp(argv[i], "--seconds") && arg_int(argv[i + 1], 0, 86400, &seconds)) ++i;
        else { fprintf(stderr, "usage: %s [--mode snow|rain|meteor] [--force] [--flag PATH] [--surface N] [--fps N] [--flakes N] [--seconds N]\n", argv[0]); return 2; }
    }

    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_stop;
    sigaction(SIGTERM, &sa, 0);
    sigaction(SIGINT, &sa, 0);
    sigaction(SIGHUP, &sa, 0);
    signal(SIGPIPE, SIG_IGN);

    lock = take_lock();
    if (lock < 0) { logf_("already running"); return 3; }
    if (!getenv("GRAPHICS_ROOT") || !*getenv("GRAPHICS_ROOT")) setenv("GRAPHICS_ROOT", "/lib/graphics/omap5430", 1);
    if (load_libraries() != 0) return 4;

    g_seed ^= (unsigned)getpid() * 2654435761u ^ (unsigned)time(0);
    memset(&o, 0, sizeof o);
    o.dpy = EGL_NO_DISPLAY;
    o.surf = EGL_NO_SURFACE;
    o.glctx = EGL_NO_CONTEXT;
    o.surface_id = (unsigned)surface;
    o.what = mode == WX_RAIN ? "rain" : mode == WX_METEOR ? "meteors" : "snow";
    if (open_overlay(&o) != 0) { close_overlay(&o); return 5; }
    if (!fps) fps = mode == WX_SNOW ? 20 : 30;   /* rain and meteors move fast: 30 frames a second keeps them smooth */
    wx_init(&g_scene, mode, (float)o.width, (float)o.height, flakes, g_seed);
    logf_("running: %s at %d fps (%d flakes, %d drops)", o.what, fps, g_scene.nflakes, g_scene.ndrops);

    start = last = deadline = now_ms();
    while (!g_stop) {
        struct stat st;
        const uint64_t now = now_ms();
        const int wanted = force || lstat(flag, &st) == 0;
        if (seconds && now - start >= (uint64_t)seconds * 1000u) break;
        if (!wanted) {
            set_visible(&o, 0);
            sleep_ms(1000);
            last = deadline = now_ms();
            continue;
        }
        {
            float dt = (float)(now - last) / 1000.0f;
            if (dt > 0.1f) dt = 0.1f;                     /* no jumps after a late frame */
            draw_frame(&o, dt);
        }
        set_visible(&o, 1);
        last = now;
        deadline += 1000u / (unsigned)fps;
        if (deadline < now) deadline = now;
        sleep_ms((unsigned)(deadline - now));
    }
    logf_("stopping");
    close_overlay(&o);
    close(lock);
    return 0;
}
