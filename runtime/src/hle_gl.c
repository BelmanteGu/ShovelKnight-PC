/* libEGL.dll and libGLESv2.dll (ANGLE, which the game ships to reach Direct3D) answered with the platform's own
 * OpenGL ES 2: Mesa on Linux, the phone's driver on Android.
 *
 * What it does: EGL is answered with SDL3's GL functions on the window SDL made (sdl_video.c creates it with an ES 2
 * context profile): one display, one config, the window as the surface, SDL_GL_CreateContext / MakeCurrent /
 * SwapWindow. Each of the 55 GLES functions the game imports calls the real one with its guest pointers turned into
 * host pointers. Vertex and index pointers are offsets when a buffer is bound and client memory otherwise; guest
 * memory is one linear window, so client arrays are used in place.
 * ANGLE's entry points are __stdcall: the callee pops (nargs dwords; a float argument is one dword).
 * What it does not do: ANGLE extensions (eglGetProcAddress answers only the GLES functions below).
 */
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengles2.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <string.h>

#include "hle.h"

extern SDL_Window *sk_window;                                   /* sdl_video.c */
static SDL_GLContext ctx;
static uint32_t array_buffer, element_buffer;                   /* GL_ARRAY_BUFFER / GL_ELEMENT_ARRAY_BUFFER bindings */

#define G(name) static uint32_t name(CPU *c, uint32_t a)
#define P(i) ((void *)(ARG(i) ? HOST(ARG(i)) : NULL))           /* guest pointer argument (NULL stays NULL) */
#define FL(i) (*(float *)HOST(a + 4u * (i)))                    /* float argument */

/* ---- EGL ---- */
G(egl_get_display) { (void)c; (void)a; return 1; }
G(egl_initialize) { (void)c; if (ARG(1)) W32(ARG(1), 1); if (ARG(2)) W32(ARG(2), 4); return 1; }
G(egl_true) { (void)c; (void)a; return 1; }
G(egl_get_configs) { (void)c; if (ARG(1) && ARG(2)) W32(ARG(1), 1); if (ARG(3)) W32(ARG(3), 1); return 1; }   /* (dpy, cfgs, size, num) */
G(egl_choose_config) { (void)c; if (ARG(2) && ARG(3)) W32(ARG(2), 1); if (ARG(4)) W32(ARG(4), 1); return 1; } /* (dpy, attrs, cfgs, size, num) */
G(egl_create_surface) { (void)c; (void)a; return sk_window ? 1 : 0; }
G(egl_swap_interval) {
    (void)c;
    if (!SDL_GL_SetSwapInterval((int)ARG(1))) usf_log("eglSwapInterval(%d): %s\n", (int)ARG(1), SDL_GetError());
    return 1;
}
G(egl_create_context) {
    (void)c; (void)a;
    if (!sk_window) { usf_log("eglCreateContext: no window yet\n"); return 0; }
    ctx = SDL_GL_CreateContext(sk_window);
    void touch_gl_lost(void);
    touch_gl_lost();                                            /* the touch controls' textures were in the old one */
    if (!ctx) { fprintf(stderr, "usf: GLES context: %s\n", SDL_GetError()); return 0; }
    fprintf(stderr, "usf: GLES %s, %s\n", (const char *)glGetString(GL_VERSION), (const char *)glGetString(GL_RENDERER));
    return 1;
}
G(egl_destroy_context) { (void)c; (void)a; if (ctx) SDL_GL_DestroyContext(ctx); ctx = NULL; return 1; }
G(egl_make_current) { (void)c; return SDL_GL_MakeCurrent(sk_window, ARG(3) ? ctx : NULL) ? 1 : 0; }   /* (dpy, draw, read, ctx) */
/* Ultrawide: the game draws a virtual screen of the size in its render device ([0xCF50D4] + 0x80 / + 0x84, set
 * to 400x240 by 0x4067A0, which then recomputes its scaling at 0x407560), and its HUD and menus follow that width.
 * The width is made the screen's own shape at 240 lines (533 on a 20:9 phone, 400 on a 5:3 tablet), checked every
 * frame since the game may set it again. Off by default (the game keeps 400, with its own side bars): SK_WIDE=1 turns
 * it on; SK_VW=<n> forces a width. */
static void wide_screen(CPU *c) {
    const char *on = getenv("SK_WIDE");                         /* off by default (the user's choice): SK_WIDE=1 */
    uint32_t dev = R32(0x00CF50D4u);
    if (!on || on[0] != '1' || !dev || R32(dev + 0x84) != 240) return;
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(sk_window, &w, &h);
    if (h <= 0) return;
    uint32_t vw = getenv("SK_VW") ? (uint32_t)atoi(getenv("SK_VW")) : (uint32_t)(240.0 * w / h + 0.5) & ~1u;
    if (vw < 400) vw = 400;                                    /* narrower than 5:3: the game's own bars */
    if (R32(dev + 0x80) == vw) return;
    usf_log("virtual screen %ux240 -> %ux240\n", R32(dev + 0x80), vw);
    W32(dev + 0x80, vw);
    guest_thiscall(c, dev, 0x00407560u, 0);
}

/* The launcher shows the game's own logo, taken from the player's copy: the first time the title screen
 * (GAMESTATE_MENU_TITLE, state 289) has been up for 90 frames, the bright part of the upper screen is cut out at the
 * game's own pixel size (the screen height / 240) and kept as <data>/launcher/logo.rgba ("SKLG", w, h, RGBA). */
static void capture_logo(void) {
    static uint32_t frames;
    static int done;
    if (done) return;
    if (R32(0x00D3407Cu) != 289u) { frames = 0; return; }
    if (++frames < 90) return;
    done = 1;
    char path[1200];
    snprintf(path, sizeof path, "%s/launcher/logo.rgba", g_data_dir);
    FILE *t = fopen(path, "rb");
    if (t) { fclose(t); return; }
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(sk_window, &w, &h);
    uint8_t *px = malloc((size_t)w * h * 4);
    if (!px) return;
    GLint fbo;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)fbo);
    int x0 = w, y0 = h, x1 = -1, y1 = -1;                      /* rows from the top: GL's row h-1-y */
    for (int y = 0; y < h * 55 / 100; y++)
        for (int x = 0; x < w; x++) {
            const uint8_t *p = px + 4 * ((size_t)(h - 1 - y) * w + x);
            if (p[0] + p[1] + p[2] > 120) { if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
        }
    if (x1 > x0 && y1 > y0) {
        float s = (float)h / 240.0f;
        int lw = (int)((x1 - x0 + 1) / s), lh = (int)((y1 - y0 + 1) / s);
        uint8_t *out = malloc((size_t)lw * lh * 4);
        for (int y = 0; y < lh; y++)
            for (int x = 0; x < lw; x++) {
                int sx = x0 + (int)((x + 0.5f) * s), sy = y0 + (int)((y + 0.5f) * s);
                const uint8_t *p = px + 4 * ((size_t)(h - 1 - sy) * w + sx);
                uint8_t *q = out + 4 * ((size_t)y * lw + x);
                q[0] = p[0]; q[1] = p[1]; q[2] = p[2];
                q[3] = p[0] + p[1] + p[2] > 24 ? 255 : 0;       /* the black around it: transparent */
            }
        char dir[1200];
        snprintf(dir, sizeof dir, "%s/launcher", g_data_dir);
        mkdir(dir, 0755);
        FILE *o = fopen(path, "wb");
        if (o) {
            uint32_t head[3] = {0x474C4B53u, (uint32_t)lw, (uint32_t)lh};
            fwrite(head, 4, 3, o);
            fwrite(out, 4, (size_t)lw * lh, o);
            fclose(o);
            fprintf(stderr, "usf: launcher logo %dx%d -> %s\n", lw, lh, path);
        }
        free(out);
    }
    free(px);
}

/* SK_SHOT=<frame>:<file.ppm>[,<frame>:<file.ppm>...]: the back buffer of those frames, for docs and tests */
static void shot(uint32_t frame) {
    const char *spec = getenv("SK_SHOT");
    if (!spec) return;
    for (const char *p = spec; p && *p; p = strchr(p, ',') ? strchr(p, ',') + 1 : NULL) {
        char path[512];
        unsigned f = 0;
        if (sscanf(p, "%u:%511[^,]", &f, path) != 2 || f != frame) continue;
        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(sk_window, &w, &h);
        uint8_t *px = malloc((size_t)w * h * 4);
        glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
        FILE *o = fopen(path, "wb");
        if (o) {
            fprintf(o, "P6\n%d %d\n255\n", w, h);
            for (int y = h - 1; y >= 0; y--)
                for (int x = 0; x < w; x++) fwrite(px + ((size_t)y * w + x) * 4, 1, 3, o);
            fclose(o);
            fprintf(stderr, "usf: frame %u -> %s (%dx%d)\n", frame, path, w, h);
        }
        free(px);
    }
}
G(egl_swap_buffers) {
    (void)a;
    static uint32_t frame;
    extern uint32_t sk_frame;
    sk_frame = ++frame;
    wide_screen(c);
    {   /* SK_FINDSEL=<f0>,<f1>,<f2>: research. The heap is copied at f0, compared at f1 (dwords 0 -> 1) and f2
         * (-> 2): what is left is a menu's selection index; the watch is armed on the first one (a Down key between
         * each, from SK_KEYS, and one more after f2 to trip it). */
        static uint32_t *snap, *cand, ncand, top0;
        unsigned f0, f1, f2;
        const char *fs = getenv("SK_FINDSEL");
        if (fs && sscanf(fs, "%u,%u,%u", &f0, &f1, &f2) == 3) {
            uint32_t heap_top(void);
            if (frame == f0) {
                top0 = heap_top();
                snap = malloc(top0 - 0x11100000u);
                memcpy(snap, HOST(0x11100000u), top0 - 0x11100000u);
            } else if (frame == f1 && snap) {
                cand = malloc(4 * 4096);
                for (uint32_t i = 0; i < (top0 - 0x11100000u) / 4 && ncand < 4096; i++)
                    if (snap[i] == 0 && R32(0x11100000u + 4 * i) == 1) cand[ncand++] = 0x11100000u + 4 * i;
                fprintf(stderr, "usf: findsel %u candidates 0->1\n", ncand);
            } else if (frame == f2 && cand) {
                uint32_t k = 0;
                for (uint32_t i = 0; i < ncand; i++)
                    if (R32(cand[i]) == 2) { fprintf(stderr, "usf: findsel index at %08x\n", cand[i]); if (!k++) {
                        extern uint32_t usf_watch_page, usf_watch_addr;
                        usf_watch_addr = cand[i];
                        usf_watch_page = cand[i] & ~0xFFFu;
                        mprotect(HOST(usf_watch_page), 4096, PROT_READ);
                    } }
            }
        }
    }
    {   /* a watch tripped by a neighbour on its page is armed again each frame (process.c) */
        extern uint32_t usf_watch_page, usf_watch_rearm;
        if (usf_watch_rearm && usf_watch_page) { usf_watch_rearm = 0; mprotect(HOST(usf_watch_page), 4096, PROT_READ); }
    }
    {   /* SK_WATCH=<frame>:<guest address>: the first write to that page after that frame is reported (process.c) */
        const char *w = getenv("SK_WATCH");
        unsigned f = 0, addr = 0;
        if (w && sscanf(w, "%u:%x", &f, &addr) == 2 && f == frame) {
            extern uint32_t usf_watch_page, usf_watch_addr;
            usf_watch_page = addr & ~0xFFFu;
            usf_watch_addr = addr;                              /* only that address (its neighbours write on) */
            fprintf(stderr, "usf: watch %08x armed (value %u)\n", addr, R32(addr));
            mprotect(HOST(usf_watch_page), 4096, PROT_READ);
        }
    }
    {   /* SK_SNAP=<frame>:<file>,...: the game's data and heap (0xC8A000.., 0x11100000..top) written raw, for research */
        const char *sp = getenv("SK_SNAP");
        for (const char *p = sp; p && *p; p = strchr(p, ',') ? strchr(p, ',') + 1 : NULL) {
            unsigned f = 0;
            char path[512];
            if (sscanf(p, "%u:%511[^,]", &f, path) != 2 || f != frame) continue;
            uint32_t heap_top(void), t = heap_top();
            FILE *o = fopen(path, "wb");
            if (!o) continue;
            uint32_t hd[4] = {0x00C8A000u, 0x00D3A000u, 0x11100000u, t};
            fwrite(hd, 4, 4, o);
            fwrite(HOST(0x00C8A000u), 1, 0x00D3A000u - 0x00C8A000u, o);
            fwrite(HOST(0x11100000u), 1, t - 0x11100000u, o);
            fclose(o);
            fprintf(stderr, "usf: snapshot frame %u -> %s (heap to %08x)\n", frame, path, t);
        }
    }
    if (getenv("SK_SCAN") && (frame == 500 || frame % 1000 == 0)) {    /* discovery: who points at the state table */
        for (uint32_t a = 0x00C8A000u; a < 0x00D3A000u; a += 4) {
            uint32_t v = R32(a);
            if (v >= 0x00CAF000u && v <= 0x00CB3ADCu) fprintf(stderr, "scan %u: [%08x] = %08x\n", frame, a, v);
        }
        for (uint32_t a = 0x11100000u; a < 0x20000000u; a += 4) {
            uint32_t v = R32(a);
            if (v >= 0x00CAF000u && v <= 0x00CB3ADCu && ((v - 0x00CB0A68u) % 0x1Cu) == 0) fprintf(stderr, "scan %u: heap [%08x] = %08x\n", frame, a, v);
        }
    }
    capture_logo();
    void feats_frame(CPU *c, uint32_t frame);
    feats_frame(c, frame);                                      /* feats -> conquistas.json (feats.c) */
    void devtools_frame(CPU *c, uint32_t frame);
    devtools_frame(c, frame);                                   /* test tools, off unless asked (devtools.c) */
    void touch_draw(void);
    touch_draw();                                               /* the on-screen gamepad over the game (touch.c) */
    shot(frame);
    if (frame % 300 == 0 && getenv("SK_FPS")) {                /* SK_FPS=1: frames per second every 300 frames */
        static uint64_t t0;
        uint64_t t = SDL_GetTicks();
        fprintf(stderr, "usf: frame %u, %.1f fps\n", frame, t0 ? 300000.0 / (double)(t - t0) : 0.0);
        t0 = t;
    }
    SDL_GL_SwapWindow(sk_window);
    /* the new back buffer is undefined outside what the game draws (it clears only its own viewport): cleared whole,
     * or the borders keep old frames (the touch buttons smeared on a tablet) */
    GLint fbo, vp[4];
    GLboolean sc = glIsEnabled(GL_SCISSOR_TEST);
    GLfloat cc[4];
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fbo);
    glGetIntegerv(GL_VIEWPORT, vp);
    glGetFloatv(GL_COLOR_CLEAR_VALUE, cc);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glClearColor(cc[0], cc[1], cc[2], cc[3]);
    if (sc) glEnable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)fbo);
    return 1;
}
G(egl_get_proc_address);

/* ---- GLES 2 ---- */
G(gl_active_texture) { (void)c; glActiveTexture(ARG(0)); return 0; }
G(gl_attach_shader) { (void)c; glAttachShader(ARG(0), ARG(1)); return 0; }
G(gl_bind_buffer) {
    (void)c;
    if (ARG(0) == GL_ARRAY_BUFFER) array_buffer = ARG(1);
    else if (ARG(0) == GL_ELEMENT_ARRAY_BUFFER) element_buffer = ARG(1);
    glBindBuffer(ARG(0), ARG(1));
    return 0;
}
G(gl_bind_framebuffer) { (void)c; glBindFramebuffer(ARG(0), ARG(1)); return 0; }
G(gl_bind_renderbuffer) { (void)c; glBindRenderbuffer(ARG(0), ARG(1)); return 0; }
G(gl_bind_texture) { (void)c; glBindTexture(ARG(0), ARG(1)); return 0; }
G(gl_blend_func_separate) { (void)c; glBlendFuncSeparate(ARG(0), ARG(1), ARG(2), ARG(3)); return 0; }
G(gl_buffer_data) { (void)c; glBufferData(ARG(0), (GLsizeiptr)(int32_t)ARG(1), P(2), ARG(3)); return 0; }
G(gl_buffer_sub_data) { (void)c; glBufferSubData(ARG(0), (GLintptr)(int32_t)ARG(1), (GLsizeiptr)(int32_t)ARG(2), P(3)); return 0; }
G(gl_clear) { (void)c; glClear(ARG(0)); return 0; }
G(gl_clear_color) { (void)c; glClearColor(FL(0), FL(1), FL(2), FL(3)); return 0; }
G(gl_clear_depthf) { (void)c; glClearDepthf(FL(0)); return 0; }
G(gl_clear_stencil) { (void)c; glClearStencil((GLint)ARG(0)); return 0; }
G(gl_color_mask) { (void)c; glColorMask(ARG(0) & 0xFF, ARG(1) & 0xFF, ARG(2) & 0xFF, ARG(3) & 0xFF); return 0; }
G(gl_compile_shader) {
    (void)c;
    glCompileShader(ARG(0));
    GLint ok = 0;
    glGetShaderiv(ARG(0), GL_COMPILE_STATUS, &ok);
    if (!ok) { char log[2048] = ""; glGetShaderInfoLog(ARG(0), sizeof log, NULL, log); fprintf(stderr, "usf: shader %u: %s\n", ARG(0), log); }
    return 0;
}
G(gl_create_program) { (void)c; (void)a; return glCreateProgram(); }
G(gl_create_shader) { (void)c; return glCreateShader(ARG(0)); }
G(gl_cull_face) { (void)c; glCullFace(ARG(0)); return 0; }
G(gl_delete_buffers) { (void)c; glDeleteBuffers((GLsizei)ARG(0), P(1)); return 0; }
G(gl_delete_framebuffers) { (void)c; glDeleteFramebuffers((GLsizei)ARG(0), P(1)); return 0; }
G(gl_delete_textures) { (void)c; glDeleteTextures((GLsizei)ARG(0), P(1)); return 0; }
G(gl_delete_program) { (void)c; glDeleteProgram(ARG(0)); return 0; }
G(gl_delete_renderbuffers) { (void)c; glDeleteRenderbuffers((GLsizei)ARG(0), P(1)); return 0; }
G(gl_delete_shader) { (void)c; glDeleteShader(ARG(0)); return 0; }
G(gl_detach_shader) { (void)c; glDetachShader(ARG(0), ARG(1)); return 0; }
G(gl_depth_func) { (void)c; glDepthFunc(ARG(0)); return 0; }
G(gl_depth_mask) { (void)c; glDepthMask(ARG(0) & 0xFF); return 0; }
G(gl_depth_rangef) { (void)c; glDepthRangef(FL(0), FL(1)); return 0; }
G(gl_disable) { (void)c; glDisable(ARG(0)); return 0; }
G(gl_disable_vaa) { (void)c; glDisableVertexAttribArray(ARG(0)); return 0; }
G(gl_draw_arrays) { (void)c; glDrawArrays(ARG(0), (GLint)ARG(1), (GLsizei)ARG(2)); return 0; }
G(gl_draw_elements) {                                               /* indices: an offset with a bound buffer */
    (void)c;
    const void *ix = element_buffer ? (const void *)(uintptr_t)ARG(3) : P(3);
    glDrawElements(ARG(0), (GLsizei)ARG(1), ARG(2), ix);
    return 0;
}
G(gl_enable) { (void)c; glEnable(ARG(0)); return 0; }
G(gl_enable_vaa) { (void)c; glEnableVertexAttribArray(ARG(0)); return 0; }
G(gl_framebuffer_renderbuffer) { (void)c; glFramebufferRenderbuffer(ARG(0), ARG(1), ARG(2), ARG(3)); return 0; }
G(gl_framebuffer_texture2d) { (void)c; glFramebufferTexture2D(ARG(0), ARG(1), ARG(2), ARG(3), (GLint)ARG(4)); return 0; }
G(gl_gen_buffers) { (void)c; glGenBuffers((GLsizei)ARG(0), P(1)); return 0; }
G(gl_gen_framebuffers) { (void)c; glGenFramebuffers((GLsizei)ARG(0), P(1)); return 0; }
G(gl_gen_renderbuffers) { (void)c; glGenRenderbuffers((GLsizei)ARG(0), P(1)); return 0; }
G(gl_gen_textures) { (void)c; glGenTextures((GLsizei)ARG(0), P(1)); return 0; }
G(gl_get_active_uniform) {                     /* (program, index, bufSize, length*, size*, type*, name*) */
    (void)c;
    glGetActiveUniform(ARG(0), ARG(1), (GLsizei)ARG(2), P(3), P(4), P(5), P(6));
    return 0;
}
G(gl_get_integerv) { (void)c; glGetIntegerv(ARG(0), P(1)); return 0; }
G(gl_get_programiv) {
    (void)c;
    glGetProgramiv(ARG(0), ARG(1), P(2));
    if (ARG(1) == GL_LINK_STATUS && ARG(2) && !R32(ARG(2))) {
        char log[2048] = "";
        glGetProgramInfoLog(ARG(0), sizeof log, NULL, log);
        fprintf(stderr, "usf: program %u link: %s\n", ARG(0), log);
    }
    return 0;
}
G(gl_get_uniform_location) { (void)c; return (uint32_t)glGetUniformLocation(ARG(0), STR(ARG(1))); }
G(gl_link_program) { (void)c; glLinkProgram(ARG(0)); return 0; }
G(gl_read_pixels) { (void)c; glReadPixels((GLint)ARG(0), (GLint)ARG(1), (GLsizei)ARG(2), (GLsizei)ARG(3), ARG(4), ARG(5), P(6)); return 0; }
G(gl_renderbuffer_storage) { (void)c; glRenderbufferStorage(ARG(0), ARG(1), (GLsizei)ARG(2), (GLsizei)ARG(3)); return 0; }
G(gl_scissor) { (void)c; glScissor((GLint)ARG(0), (GLint)ARG(1), (GLsizei)ARG(2), (GLsizei)ARG(3)); return 0; }
G(gl_shader_source) {                          /* (shader, count, const char **strings, const GLint *lengths) */
    (void)c;
    GLsizei n = (GLsizei)ARG(1);
    const char *s[64];
    if (n > 64) n = 64;
    for (GLsizei i = 0; i < n; i++) s[i] = STR(R32(ARG(2) + 4u * (uint32_t)i));
    glShaderSource(ARG(0), n, s, P(3));
    return 0;
}
G(gl_stencil_func) { (void)c; glStencilFunc(ARG(0), (GLint)ARG(1), ARG(2)); return 0; }
G(gl_stencil_mask) { (void)c; glStencilMask(ARG(0)); return 0; }
G(gl_stencil_op) { (void)c; glStencilOp(ARG(0), ARG(1), ARG(2)); return 0; }
G(gl_tex_image2d) {                            /* (target, level, internalformat, w, h, border, format, type, pixels) */
    (void)c;
    glTexImage2D(ARG(0), (GLint)ARG(1), (GLint)ARG(2), (GLsizei)ARG(3), (GLsizei)ARG(4), (GLint)ARG(5), ARG(6), ARG(7), P(8));
    return 0;
}
G(gl_tex_parameteri) { (void)c; glTexParameteri(ARG(0), ARG(1), (GLint)ARG(2)); return 0; }
G(gl_tex_sub_image2d) {
    (void)c;
    glTexSubImage2D(ARG(0), (GLint)ARG(1), (GLint)ARG(2), (GLint)ARG(3), (GLsizei)ARG(4), (GLsizei)ARG(5), ARG(6), ARG(7), P(8));
    return 0;
}
G(gl_uniform1i) { (void)c; glUniform1i((GLint)ARG(0), (GLint)ARG(1)); return 0; }
G(gl_uniform4fv) { (void)c; glUniform4fv((GLint)ARG(0), (GLsizei)ARG(1), P(2)); return 0; }
G(gl_uniform_matrix4fv) { (void)c; glUniformMatrix4fv((GLint)ARG(0), (GLsizei)ARG(1), ARG(2) & 0xFF, P(3)); return 0; }
G(gl_use_program) { (void)c; glUseProgram(ARG(0)); return 0; }
G(gl_vertex_attrib_pointer) {                  /* (index, size, type, normalized, stride, pointer) */
    (void)c;
    const void *p = array_buffer ? (const void *)(uintptr_t)ARG(5) : P(5);
    glVertexAttribPointer(ARG(0), (GLint)ARG(1), ARG(2), ARG(3) & 0xFF, (GLsizei)ARG(4), p);
    return 0;
}
G(gl_viewport) { (void)c; glViewport((GLint)ARG(0), (GLint)ARG(1), (GLsizei)ARG(2), (GLsizei)ARG(3)); return 0; }

#define E "libegl.dll"
#define L "libglesv2.dll"
const HleImport hle_gl_table[] = {
    {E, "eglGetDisplay", 1, CONV_STDCALL, egl_get_display}, {E, "eglInitialize", 3, CONV_STDCALL, egl_initialize},
    {E, "eglTerminate", 1, CONV_STDCALL, egl_true}, {E, "eglGetConfigs", 4, CONV_STDCALL, egl_get_configs},
    {E, "eglChooseConfig", 5, CONV_STDCALL, egl_choose_config},
    {E, "eglCreateWindowSurface", 4, CONV_STDCALL, egl_create_surface},
    {E, "eglDestroySurface", 2, CONV_STDCALL, egl_true}, {E, "eglSwapInterval", 2, CONV_STDCALL, egl_swap_interval},
    {E, "eglCreateContext", 4, CONV_STDCALL, egl_create_context},
    {E, "eglDestroyContext", 2, CONV_STDCALL, egl_destroy_context},
    {E, "eglMakeCurrent", 4, CONV_STDCALL, egl_make_current}, {E, "eglSwapBuffers", 2, CONV_STDCALL, egl_swap_buffers},
    {E, "eglGetProcAddress", 1, CONV_STDCALL, egl_get_proc_address},
    {L, "glActiveTexture", 1, CONV_STDCALL, gl_active_texture}, {L, "glAttachShader", 2, CONV_STDCALL, gl_attach_shader},
    {L, "glBindBuffer", 2, CONV_STDCALL, gl_bind_buffer}, {L, "glBindFramebuffer", 2, CONV_STDCALL, gl_bind_framebuffer},
    {L, "glBindRenderbuffer", 2, CONV_STDCALL, gl_bind_renderbuffer}, {L, "glBindTexture", 2, CONV_STDCALL, gl_bind_texture},
    {L, "glBlendFuncSeparate", 4, CONV_STDCALL, gl_blend_func_separate},
    {L, "glBufferData", 4, CONV_STDCALL, gl_buffer_data}, {L, "glBufferSubData", 4, CONV_STDCALL, gl_buffer_sub_data},
    {L, "glClear", 1, CONV_STDCALL, gl_clear}, {L, "glClearColor", 4, CONV_STDCALL, gl_clear_color},
    {L, "glClearDepthf", 1, CONV_STDCALL, gl_clear_depthf}, {L, "glClearStencil", 1, CONV_STDCALL, gl_clear_stencil},
    {L, "glColorMask", 4, CONV_STDCALL, gl_color_mask}, {L, "glCompileShader", 1, CONV_STDCALL, gl_compile_shader},
    {L, "glCreateProgram", 0, CONV_STDCALL, gl_create_program}, {L, "glCreateShader", 1, CONV_STDCALL, gl_create_shader},
    {L, "glCullFace", 1, CONV_STDCALL, gl_cull_face}, {L, "glDeleteBuffers", 2, CONV_STDCALL, gl_delete_buffers},
    {L, "glDeleteFramebuffers", 2, CONV_STDCALL, gl_delete_framebuffers},
    {L, "glDeleteTextures", 2, CONV_STDCALL, gl_delete_textures}, {L, "glDeleteProgram", 1, CONV_STDCALL, gl_delete_program},
    {L, "glDeleteRenderbuffers", 2, CONV_STDCALL, gl_delete_renderbuffers},
    {L, "glDeleteShader", 1, CONV_STDCALL, gl_delete_shader}, {L, "glDetachShader", 2, CONV_STDCALL, gl_detach_shader},
    {L, "glDepthFunc", 1, CONV_STDCALL, gl_depth_func}, {L, "glDepthMask", 1, CONV_STDCALL, gl_depth_mask},
    {L, "glDepthRangef", 2, CONV_STDCALL, gl_depth_rangef}, {L, "glDisable", 1, CONV_STDCALL, gl_disable},
    {L, "glDisableVertexAttribArray", 1, CONV_STDCALL, gl_disable_vaa}, {L, "glDrawArrays", 3, CONV_STDCALL, gl_draw_arrays},
    {L, "glDrawElements", 4, CONV_STDCALL, gl_draw_elements}, {L, "glEnable", 1, CONV_STDCALL, gl_enable},
    {L, "glEnableVertexAttribArray", 1, CONV_STDCALL, gl_enable_vaa},
    {L, "glFramebufferRenderbuffer", 4, CONV_STDCALL, gl_framebuffer_renderbuffer},
    {L, "glFramebufferTexture2D", 5, CONV_STDCALL, gl_framebuffer_texture2d},
    {L, "glGenBuffers", 2, CONV_STDCALL, gl_gen_buffers}, {L, "glGenFramebuffers", 2, CONV_STDCALL, gl_gen_framebuffers},
    {L, "glGenRenderbuffers", 2, CONV_STDCALL, gl_gen_renderbuffers}, {L, "glGenTextures", 2, CONV_STDCALL, gl_gen_textures},
    {L, "glGetActiveUniform", 7, CONV_STDCALL, gl_get_active_uniform},
    {L, "glGetIntegerv", 2, CONV_STDCALL, gl_get_integerv}, {L, "glGetProgramiv", 3, CONV_STDCALL, gl_get_programiv},
    {L, "glGetUniformLocation", 2, CONV_STDCALL, gl_get_uniform_location},
    {L, "glLinkProgram", 1, CONV_STDCALL, gl_link_program}, {L, "glReadPixels", 7, CONV_STDCALL, gl_read_pixels},
    {L, "glRenderbufferStorage", 4, CONV_STDCALL, gl_renderbuffer_storage}, {L, "glScissor", 4, CONV_STDCALL, gl_scissor},
    {L, "glShaderSource", 4, CONV_STDCALL, gl_shader_source}, {L, "glStencilFunc", 3, CONV_STDCALL, gl_stencil_func},
    {L, "glStencilMask", 1, CONV_STDCALL, gl_stencil_mask}, {L, "glStencilOp", 3, CONV_STDCALL, gl_stencil_op},
    {L, "glTexImage2D", 9, CONV_STDCALL, gl_tex_image2d}, {L, "glTexParameteri", 3, CONV_STDCALL, gl_tex_parameteri},
    {L, "glTexSubImage2D", 9, CONV_STDCALL, gl_tex_sub_image2d}, {L, "glUniform1i", 2, CONV_STDCALL, gl_uniform1i},
    {L, "glUniform4fv", 3, CONV_STDCALL, gl_uniform4fv}, {L, "glUniformMatrix4fv", 4, CONV_STDCALL, gl_uniform_matrix4fv},
    {L, "glUseProgram", 1, CONV_STDCALL, gl_use_program},
    {L, "glVertexAttribPointer", 6, CONV_STDCALL, gl_vertex_attrib_pointer},
    {L, "glViewport", 4, CONV_STDCALL, gl_viewport},
    {NULL, NULL, 0, 0, NULL},
};

/* the GLES functions above by name; anything else (ANGLE's EGL extensions) is not there */
G(egl_get_proc_address) {
    (void)c;
    const char *n = STR(ARG(0));
    for (const HleImport *t = hle_gl_table; t->dll; t++)
        if (!strcmp(t->name, n)) return usf_thunk(t->dll, t->name);
    usf_log("eglGetProcAddress(%s): not available\n", n);
    return 0;
}
