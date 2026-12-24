#ifndef DKONG_CRT_GL_H
#define DKONG_CRT_GL_H

#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif

#include <windows.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DKONG_CRT_OFF    0
#define DKONG_CRT_CURVED 1
#define DKONG_CRT_FLAT   2

typedef struct DkongCrt {
    int     ready;
    HMODULE hgl;
    HDC     hdc;
    HGLRC   hrc;
    unsigned int tex;
    unsigned int prog;
    int     tex_w;
    int     tex_h;
    int     loc_tex;
    int     loc_tex_size;
    int     loc_out_size;
    int     loc_mode;
    int     hard_sync;
    char    renderer[128];
    char    version[128];
    /* Dynamically loaded function pointers stored privately inside crt_gl.c */
    void   *procs;
} DkongCrt;

/* Initialize OpenGL 2.0 CRT shader renderer by dynamically loading opengl32.dll.
 * Returns 1 on success, 0 if OpenGL/shaders are unavailable (use GDI fallback). */
int  dkong_crt_init(DkongCrt *crt, HWND hwnd);

/* Release OpenGL context, shader program, texture, and opengl32.dll handle. */
void dkong_crt_shutdown(DkongCrt *crt, HWND hwnd);

/* Upload fb (0xFFRRGGBB, top-down) and present with selected CRT mode. */
void dkong_crt_render(DkongCrt *crt, HWND hwnd, const uint32_t *fb, int fb_w, int fb_h, int mode);

/* Set OpenGL swap interval via wglSwapIntervalEXT (0 = off, 1 = 1:1, 2 = half-rate).
 * Returns 1 on success, 0 if unsupported. */
int  dkong_crt_set_vsync(DkongCrt *crt, int interval);

/* Enable or disable Hard GPU Sync (glFinish after SwapBuffers) to drain swapchain queue. */
void dkong_crt_set_hard_sync(DkongCrt *crt, int enable);

/* Capture current OpenGL client area to a binary PPM file (upright). */
int  dkong_crt_save_ppm(DkongCrt *crt, HWND hwnd, const char *path);

/* Lightweight pure-CPU GDI fallback renderer (supports mode 0 sharp and mode >= 1 soft+scanlines). */
void dkong_crt_sw_present(HDC hdc, int dx, int dy, int dw, int dh,
                          const uint32_t *fb, int fb_w, int fb_h, int mode);

#ifdef __cplusplus
}
#endif

#endif /* DKONG_CRT_GL_H */
