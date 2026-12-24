#include "crt_gl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Minimal GL 1.1 / GL 2.0 constants (zero static link dependency on opengl32) */
typedef unsigned int   GLenum;
typedef unsigned int   GLbitfield;
typedef unsigned int   GLuint;
typedef int            GLint;
typedef int            GLsizei;
typedef float          GLfloat;
typedef unsigned char  GLubyte;
typedef char           GLchar;

#define GL_COLOR_BUFFER_BIT   0x00004000u
#define GL_QUADS              0x0007u
#define GL_TEXTURE_2D         0x0DE1u
#define GL_TEXTURE_MAG_FILTER 0x2800u
#define GL_TEXTURE_MIN_FILTER 0x2801u
#define GL_TEXTURE_WRAP_S     0x2802u
#define GL_TEXTURE_WRAP_T     0x2803u
#define GL_NEAREST            0x2600
#define GL_CLAMP_TO_EDGE      0x812F
#define GL_UNPACK_ALIGNMENT   0x0CF5u
#define GL_PACK_ALIGNMENT     0x0D05u
#define GL_RGBA8              0x8058
#define GL_BGRA               0x80E1u
#define GL_RGB                0x1907u
#define GL_UNSIGNED_BYTE      0x1401u
#define GL_VENDOR             0x1F00u
#define GL_RENDERER           0x1F01u
#define GL_VERSION            0x1F02u
#define GL_FRAGMENT_SHADER    0x8B30u
#define GL_VERTEX_SHADER      0x8B31u
#define GL_COMPILE_STATUS     0x8B81u
#define GL_LINK_STATUS        0x8B82u

/* WGL function pointer types */
typedef HGLRC (WINAPI *FnWglCreateContext)(HDC);
typedef BOOL  (WINAPI *FnWglDeleteContext)(HGLRC);
typedef BOOL  (WINAPI *FnWglMakeCurrent)(HDC, HGLRC);
typedef PROC  (WINAPI *FnWglGetProcAddress)(LPCSTR);
typedef BOOL  (WINAPI *FnWglSwapIntervalEXT)(int);

/* GL 1.1 function pointer types */
typedef void  (WINAPI *FnGlViewport)(GLint, GLint, GLsizei, GLsizei);
typedef void  (WINAPI *FnGlClearColor)(GLfloat, GLfloat, GLfloat, GLfloat);
typedef void  (WINAPI *FnGlClear)(GLbitfield);
typedef void  (WINAPI *FnGlGenTextures)(GLsizei, GLuint *);
typedef void  (WINAPI *FnGlDeleteTextures)(GLsizei, const GLuint *);
typedef void  (WINAPI *FnGlBindTexture)(GLenum, GLuint);
typedef void  (WINAPI *FnGlTexParameteri)(GLenum, GLenum, GLint);
typedef void  (WINAPI *FnGlTexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *);
typedef void  (WINAPI *FnGlTexSubImage2D)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *);
typedef void  (WINAPI *FnGlBegin)(GLenum);
typedef void  (WINAPI *FnGlEnd)(void);
typedef void  (WINAPI *FnGlTexCoord2f)(GLfloat, GLfloat);
typedef void  (WINAPI *FnGlVertex2f)(GLfloat, GLfloat);
typedef void  (WINAPI *FnGlPixelStorei)(GLenum, GLint);
typedef const GLubyte *(WINAPI *FnGlGetString)(GLenum);
typedef void  (WINAPI *FnGlReadPixels)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *);
typedef void  (WINAPI *FnGlFinish)(void);

/* GL 2.0 shader function pointer types */
typedef GLuint (WINAPI *FnGlCreateShader)(GLenum);
typedef void   (WINAPI *FnGlShaderSource)(GLuint, GLsizei, const GLchar *const *, const GLint *);
typedef void   (WINAPI *FnGlCompileShader)(GLuint);
typedef void   (WINAPI *FnGlGetShaderiv)(GLuint, GLenum, GLint *);
typedef void   (WINAPI *FnGlGetShaderInfoLog)(GLuint, GLsizei, GLsizei *, GLchar *);
typedef void   (WINAPI *FnGlDeleteShader)(GLuint);
typedef GLuint (WINAPI *FnGlCreateProgram)(void);
typedef void   (WINAPI *FnGlAttachShader)(GLuint, GLuint);
typedef void   (WINAPI *FnGlLinkProgram)(GLuint);
typedef void   (WINAPI *FnGlGetProgramiv)(GLuint, GLenum, GLint *);
typedef void   (WINAPI *FnGlGetProgramInfoLog)(GLuint, GLsizei, GLsizei *, GLchar *);
typedef void   (WINAPI *FnGlDeleteProgram)(GLuint);
typedef void   (WINAPI *FnGlUseProgram)(GLuint);
typedef GLint  (WINAPI *FnGlGetUniformLocation)(GLuint, const GLchar *);
typedef void   (WINAPI *FnGlUniform1i)(GLint, GLint);
typedef void   (WINAPI *FnGlUniform1f)(GLint, GLfloat);
typedef void   (WINAPI *FnGlUniform2f)(GLint, GLfloat, GLfloat);

typedef struct {
    FnWglCreateContext      wglCreateContext;
    FnWglDeleteContext      wglDeleteContext;
    FnWglMakeCurrent        wglMakeCurrent;
    FnWglGetProcAddress     wglGetProcAddress;
    FnWglSwapIntervalEXT    wglSwapIntervalEXT;

    FnGlViewport            glViewport;
    FnGlClearColor          glClearColor;
    FnGlClear               glClear;
    FnGlGenTextures         glGenTextures;
    FnGlDeleteTextures      glDeleteTextures;
    FnGlBindTexture         glBindTexture;
    FnGlTexParameteri       glTexParameteri;
    FnGlTexImage2D          glTexImage2D;
    FnGlTexSubImage2D       glTexSubImage2D;
    FnGlBegin               glBegin;
    FnGlEnd                 glEnd;
    FnGlTexCoord2f          glTexCoord2f;
    FnGlVertex2f            glVertex2f;
    FnGlPixelStorei         glPixelStorei;
    FnGlGetString           glGetString;
    FnGlReadPixels          glReadPixels;
    FnGlFinish              glFinish;

    FnGlCreateShader        glCreateShader;
    FnGlShaderSource        glShaderSource;
    FnGlCompileShader       glCompileShader;
    FnGlGetShaderiv         glGetShaderiv;
    FnGlGetShaderInfoLog    glGetShaderInfoLog;
    FnGlDeleteShader        glDeleteShader;
    FnGlCreateProgram       glCreateProgram;
    FnGlAttachShader        glAttachShader;
    FnGlLinkProgram         glLinkProgram;
    FnGlGetProgramiv        glGetProgramiv;
    FnGlGetProgramInfoLog   glGetProgramInfoLog;
    FnGlDeleteProgram       glDeleteProgram;
    FnGlUseProgram          glUseProgram;
    FnGlGetUniformLocation  glGetUniformLocation;
    FnGlUniform1i           glUniform1i;
    FnGlUniform1f           glUniform1f;
    FnGlUniform2f           glUniform2f;
} GlProcs;

static int is_valid_gl_proc(PROC p) {
    uintptr_t v = (uintptr_t)p;
    return (p != NULL && v != 1u && v != 2u && v != 3u && v != (uintptr_t)-1);
}

static PROC load_gl_ext(FnWglGetProcAddress wgl_get, const char *name) {
    PROC p = wgl_get(name);
    return is_valid_gl_proc(p) ? p : NULL;
}

static const char *const k_vert_src =
    "#version 120\n"
    "varying vec2 v_uv;\n"
    "void main() {\n"
    "    v_uv = gl_MultiTexCoord0.xy;\n"
    "    gl_Position = gl_Vertex;\n"
    "}\n";

static const char *const k_frag_src =
    "#version 120\n"
    "uniform sampler2D u_tex;\n"
    "uniform vec2 u_tex_size;\n"
    "uniform vec2 u_out_size;\n"
    "uniform int u_mode;\n"
    "varying vec2 v_uv;\n"
    "\n"
    "#define PI 3.14159265358979323846\n"
    "#define CRT_GAMMA 2.4\n"
    "\n"
    "vec3 sample_linear(vec2 c) {\n"
    "    vec2 ok = step(vec2(0.0), c) * step(c, vec2(1.0));\n"
    "    vec3 col = texture2D(u_tex, clamp(c, vec2(0.0), vec2(1.0))).rgb;\n"
    "    return col * (ok.x * ok.y);\n"
    "}\n"
    "\n"
    "vec4 lanczos2_coeffs(vec4 x) {\n"
    "    vec4 px = max(abs(PI * x), vec4(1e-5));\n"
    "    vec4 w = 2.0 * sin(px) * sin(px * 0.5) / (px * px);\n"
    "    float s = w.x + w.y + w.z + w.w;\n"
    "    return (abs(s) > 1e-5) ? (w / s) : vec4(0.0, 1.0, 0.0, 0.0);\n"
    "}\n"
    "\n"
    "vec3 sample_scanline(vec2 base_uv, vec4 coeffs, float onex) {\n"
    "    vec3 c0 = sample_linear(base_uv + vec2(-onex, 0.0));\n"
    "    vec3 c1 = sample_linear(base_uv);\n"
    "    vec3 c2 = sample_linear(base_uv + vec2(onex, 0.0));\n"
    "    vec3 c3 = sample_linear(base_uv + vec2(2.0 * onex, 0.0));\n"
    "    return clamp(c0 * coeffs.x + c1 * coeffs.y + c2 * coeffs.z + c3 * coeffs.w, 0.0, 1.0);\n"
    "}\n"
    "\n"
    "vec3 scanline_weights(float dist, vec3 col) {\n"
    "    vec3 wid = 0.30 + 0.14 * pow(max(col, vec3(0.0)), vec3(2.0));\n"
    "    vec3 w = vec3(dist) / wid;\n"
    "    float maxwid = 0.44;\n"
    "    float norm = maxwid / (1.0 + exp(-1.0 / (maxwid * maxwid)));\n"
    "    return norm * exp(-w * w) / wid;\n"
    "}\n"
    "\n"
    "float corner_mask(vec2 uv) {\n"
    "    vec2 asp = vec2(u_tex_size.x / u_tex_size.y, 1.0);\n"
    "    vec2 c = min(uv, vec2(1.0) - uv) * asp;\n"
    "    float csize = 0.018;\n"
    "    vec2 d = max(vec2(csize) - c, vec2(0.0));\n"
    "    float dist = length(d);\n"
    "    float aa = max(fwidth(uv.y) * 1.5, 0.001);\n"
    "    return clamp((csize - dist) / aa, 0.0, 1.0);\n"
    "}\n"
    "\n"
    "vec3 linear_to_srgb(vec3 col) {\n"
    "    col = max(col, vec3(0.0));\n"
    "    vec3 lo = col * 12.92;\n"
    "    vec3 hi = 1.055 * pow(col, vec3(1.0 / 2.4)) - 0.055;\n"
    "    return mix(hi, lo, step(col, vec3(0.0031308)));\n"
    "}\n"
    "\n"
    "void main() {\n"
    "    if (u_mode == 0) {\n"
    "        gl_FragColor = vec4(texture2D(u_tex, v_uv).rgb, 1.0);\n"
    "        return;\n"
    "    }\n"
    "\n"
    "    vec2 uv = v_uv;\n"
    "    float cval = 1.0;\n"
    "    if (u_mode == 1) {\n"
    "        vec2 cc = v_uv - vec2(0.5);\n"
    "        vec2 asp = vec2(u_tex_size.x / u_tex_size.y, 1.0);\n"
    "        vec2 ac = cc * asp;\n"
    "        float r2 = dot(ac, ac);\n"
    "        uv = cc * (1.0 + r2 * 0.14) + vec2(0.5);\n"
    "        if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) {\n"
    "            gl_FragColor = vec4(0.0, 0.0, 0.0, 1.0);\n"
    "            return;\n"
    "        }\n"
    "        cval = corner_mask(uv);\n"
    "    }\n"
    "\n"
    "    vec2 one = vec2(1.0) / u_tex_size;\n"
    "    vec2 pos = uv * u_tex_size - vec2(0.5);\n"
    "    float filt = fwidth(pos.y);\n"
    "    vec2 uv_ratio = fract(pos);\n"
    "    vec2 base_uv = (floor(pos) + vec2(0.5)) * one;\n"
    "\n"
    "    vec4 coeffs = lanczos2_coeffs(vec4(1.0 + uv_ratio.x, uv_ratio.x, 1.0 - uv_ratio.x, 2.0 - uv_ratio.x));\n"
    "    vec3 col1 = sample_scanline(base_uv, coeffs, one.x);\n"
    "    vec3 col2 = sample_scanline(base_uv + vec2(0.0, one.y), coeffs, one.x);\n"
    "\n"
    "    /* Convert to linear CRT light before beam weighting and halation */\n"
    "    vec3 lin1 = pow(max(col1, vec3(0.0)), vec3(CRT_GAMMA));\n"
    "    vec3 lin2 = pow(max(col2, vec3(0.0)), vec3(CRT_GAMMA));\n"
    "\n"
    "    /* 3x vertical oversampling eliminates scanline moire at any window height */\n"
    "    float y0 = uv_ratio.y;\n"
    "    float y1 = uv_ratio.y + filt / 3.0;\n"
    "    float y2 = uv_ratio.y - filt / 3.0;\n"
    "    vec3 w1 = (scanline_weights(abs(y0), lin1) +\n"
    "               scanline_weights(abs(y1), lin1) +\n"
    "               scanline_weights(abs(y2), lin1)) / 3.0;\n"
    "    vec3 w2 = (scanline_weights(abs(1.0 - y0), lin2) +\n"
    "               scanline_weights(abs(1.0 - y1), lin2) +\n"
    "               scanline_weights(abs(1.0 - y2), lin2)) / 3.0;\n"
    "\n"
    "    vec3 crt_col = lin1 * w1 + lin2 * w2;\n"
    "\n"
    "    /* Subtle phosphor halation/bloom in linear space */\n"
    "    vec3 h_up = pow(max(sample_linear(base_uv - vec2(0.0, one.y)), vec3(0.0)), vec3(CRT_GAMMA));\n"
    "    vec3 h_dn = pow(max(sample_linear(base_uv + vec2(0.0, 2.0 * one.y)), vec3(0.0)), vec3(CRT_GAMMA));\n"
    "    vec3 h_l  = pow(max(sample_linear(base_uv - vec2(one.x, 0.0)), vec3(0.0)), vec3(CRT_GAMMA));\n"
    "    vec3 h_r  = pow(max(sample_linear(base_uv + vec2(one.x, 0.0)), vec3(0.0)), vec3(CRT_GAMMA));\n"
    "    vec3 bloom = (lin1 + lin2) * 0.25 + (h_up + h_dn + h_l + h_r) * 0.125;\n"
    "    crt_col = mix(crt_col, crt_col + bloom * 0.35, 0.28);\n"
    "\n"
    "    /* Subtle 2-pixel alternating aperture grille mask with brightness compensation */\n"
    "    float mask_phase = mod(floor(gl_FragCoord.x), 2.0);\n"
    "    float strength = 0.22;\n"
    "    float mask_gain = mix(1.0 - strength, 1.0 + strength, mask_phase);\n"
    "    crt_col *= mask_gain;\n"
    "\n"
    "    /* Gentle CRT edge vignette and bezel corner antialiasing */\n"
    "    vec2 vc = (uv - vec2(0.5)) * 2.0;\n"
    "    float vig = 1.0 - 0.07 * clamp(dot(vc, vc) * 0.5, 0.0, 1.0);\n"
    "    crt_col *= vig * cval;\n"
    "\n"
    "    gl_FragColor = vec4(clamp(linear_to_srgb(crt_col), 0.0, 1.0), 1.0);\n"
    "}\n";

static GLuint compile_shader(GlProcs *p, GLenum type, const char *src, const char *label) {
    GLuint sh = p->glCreateShader(type);
    if (!sh) return 0;
    const GLchar *arr[1] = { src };
    p->glShaderSource(sh, 1, arr, NULL);
    p->glCompileShader(sh);
    GLint ok = 0;
    p->glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        GLsizei len = 0;
        memset(log, 0, sizeof(log));
        p->glGetShaderInfoLog(sh, (GLsizei)sizeof(log) - 1, &len, log);
        fprintf(stderr, "[VIDEO] Failed to compile %s shader: %s\n", label, log);
        p->glDeleteShader(sh);
        return 0;
    }
    return sh;
}

int dkong_crt_init(DkongCrt *crt, HWND hwnd) {
    memset(crt, 0, sizeof(*crt));
    if (!hwnd) return 0;

    HMODULE hgl = LoadLibraryA("opengl32.dll");
    if (!hgl) {
        fprintf(stderr, "[VIDEO] Could not load opengl32.dll; falling back to GDI.\n");
        return 0;
    }

    GlProcs *p = (GlProcs *)calloc(1, sizeof(*p));
    if (!p) {
        FreeLibrary(hgl);
        return 0;
    }

    crt->hgl = hgl;
    crt->procs = p;

#define LOAD_CORE(name) \
    do { \
        p->name = (typeof(p->name))GetProcAddress(hgl, #name); \
        if (!p->name) { \
            fprintf(stderr, "[VIDEO] Missing core OpenGL function '%s'; falling back to GDI.\n", #name); \
            goto fail; \
        } \
    } while (0)

    p->wglCreateContext  = (FnWglCreateContext)(void *)GetProcAddress(hgl, "wglCreateContext");
    p->wglDeleteContext  = (FnWglDeleteContext)(void *)GetProcAddress(hgl, "wglDeleteContext");
    p->wglMakeCurrent    = (FnWglMakeCurrent)(void *)GetProcAddress(hgl, "wglMakeCurrent");
    p->wglGetProcAddress = (FnWglGetProcAddress)(void *)GetProcAddress(hgl, "wglGetProcAddress");
    p->glViewport        = (FnGlViewport)(void *)GetProcAddress(hgl, "glViewport");
    p->glClearColor      = (FnGlClearColor)(void *)GetProcAddress(hgl, "glClearColor");
    p->glClear           = (FnGlClear)(void *)GetProcAddress(hgl, "glClear");
    p->glGenTextures     = (FnGlGenTextures)(void *)GetProcAddress(hgl, "glGenTextures");
    p->glDeleteTextures  = (FnGlDeleteTextures)(void *)GetProcAddress(hgl, "glDeleteTextures");
    p->glBindTexture     = (FnGlBindTexture)(void *)GetProcAddress(hgl, "glBindTexture");
    p->glTexParameteri   = (FnGlTexParameteri)(void *)GetProcAddress(hgl, "glTexParameteri");
    p->glTexImage2D      = (FnGlTexImage2D)(void *)GetProcAddress(hgl, "glTexImage2D");
    p->glTexSubImage2D   = (FnGlTexSubImage2D)(void *)GetProcAddress(hgl, "glTexSubImage2D");
    p->glBegin           = (FnGlBegin)(void *)GetProcAddress(hgl, "glBegin");
    p->glEnd             = (FnGlEnd)(void *)GetProcAddress(hgl, "glEnd");
    p->glTexCoord2f      = (FnGlTexCoord2f)(void *)GetProcAddress(hgl, "glTexCoord2f");
    p->glVertex2f        = (FnGlVertex2f)(void *)GetProcAddress(hgl, "glVertex2f");
    p->glPixelStorei     = (FnGlPixelStorei)(void *)GetProcAddress(hgl, "glPixelStorei");
    p->glGetString       = (FnGlGetString)(void *)GetProcAddress(hgl, "glGetString");
    p->glReadPixels      = (FnGlReadPixels)(void *)GetProcAddress(hgl, "glReadPixels");
    p->glFinish          = (FnGlFinish)(void *)GetProcAddress(hgl, "glFinish");

#undef LOAD_CORE

    if (!p->wglCreateContext || !p->wglDeleteContext || !p->wglMakeCurrent ||
        !p->wglGetProcAddress || !p->glViewport || !p->glClearColor || !p->glClear ||
        !p->glGenTextures || !p->glDeleteTextures || !p->glBindTexture ||
        !p->glTexParameteri || !p->glTexImage2D || !p->glTexSubImage2D ||
        !p->glBegin || !p->glEnd || !p->glTexCoord2f || !p->glVertex2f ||
        !p->glPixelStorei || !p->glGetString || !p->glReadPixels) {
        fprintf(stderr, "[VIDEO] Missing core opengl32.dll functions; falling back to GDI.\n");
        goto fail;
    }

    HDC hdc = GetDC(hwnd);
    if (!hdc) {
        fprintf(stderr, "[VIDEO] GetDC failed while initializing OpenGL.\n");
        goto fail;
    }
    crt->hdc = hdc;

    PIXELFORMATDESCRIPTOR pfd;
    memset(&pfd, 0, sizeof(pfd));
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cAlphaBits = 8;
    pfd.iLayerType = PFD_MAIN_PLANE;

    int pf = ChoosePixelFormat(hdc, &pfd);
    if (pf == 0 || !SetPixelFormat(hdc, pf, &pfd)) {
        fprintf(stderr, "[VIDEO] ChoosePixelFormat/SetPixelFormat failed (%lu); falling back to GDI.\n",
                (unsigned long)GetLastError());
        goto fail;
    }

    HGLRC hrc = p->wglCreateContext(hdc);
    if (!hrc || !p->wglMakeCurrent(hdc, hrc)) {
        fprintf(stderr, "[VIDEO] wglCreateContext/wglMakeCurrent failed; falling back to GDI.\n");
        if (hrc) p->wglDeleteContext(hrc);
        goto fail;
    }
    crt->hrc = hrc;

    const char *ren = (const char *)p->glGetString(GL_RENDERER);
    const char *ver = (const char *)p->glGetString(GL_VERSION);
    if (ren) snprintf(crt->renderer, sizeof(crt->renderer), "%s", ren);
    if (ver) snprintf(crt->version, sizeof(crt->version), "%s", ver);

    /* Load GL 2.0 shader functions */
    p->glCreateShader       = (FnGlCreateShader)(void *)load_gl_ext(p->wglGetProcAddress, "glCreateShader");
    p->glShaderSource       = (FnGlShaderSource)(void *)load_gl_ext(p->wglGetProcAddress, "glShaderSource");
    p->glCompileShader      = (FnGlCompileShader)(void *)load_gl_ext(p->wglGetProcAddress, "glCompileShader");
    p->glGetShaderiv        = (FnGlGetShaderiv)(void *)load_gl_ext(p->wglGetProcAddress, "glGetShaderiv");
    p->glGetShaderInfoLog   = (FnGlGetShaderInfoLog)(void *)load_gl_ext(p->wglGetProcAddress, "glGetShaderInfoLog");
    p->glDeleteShader       = (FnGlDeleteShader)(void *)load_gl_ext(p->wglGetProcAddress, "glDeleteShader");
    p->glCreateProgram      = (FnGlCreateProgram)(void *)load_gl_ext(p->wglGetProcAddress, "glCreateProgram");
    p->glAttachShader       = (FnGlAttachShader)(void *)load_gl_ext(p->wglGetProcAddress, "glAttachShader");
    p->glLinkProgram        = (FnGlLinkProgram)(void *)load_gl_ext(p->wglGetProcAddress, "glLinkProgram");
    p->glGetProgramiv       = (FnGlGetProgramiv)(void *)load_gl_ext(p->wglGetProcAddress, "glGetProgramiv");
    p->glGetProgramInfoLog  = (FnGlGetProgramInfoLog)(void *)load_gl_ext(p->wglGetProcAddress, "glGetProgramInfoLog");
    p->glDeleteProgram      = (FnGlDeleteProgram)(void *)load_gl_ext(p->wglGetProcAddress, "glDeleteProgram");
    p->glUseProgram         = (FnGlUseProgram)(void *)load_gl_ext(p->wglGetProcAddress, "glUseProgram");
    p->glGetUniformLocation = (FnGlGetUniformLocation)(void *)load_gl_ext(p->wglGetProcAddress, "glGetUniformLocation");
    p->glUniform1i          = (FnGlUniform1i)(void *)load_gl_ext(p->wglGetProcAddress, "glUniform1i");
    p->glUniform1f          = (FnGlUniform1f)(void *)load_gl_ext(p->wglGetProcAddress, "glUniform1f");
    p->glUniform2f          = (FnGlUniform2f)(void *)load_gl_ext(p->wglGetProcAddress, "glUniform2f");
    p->wglSwapIntervalEXT   = (FnWglSwapIntervalEXT)(void *)load_gl_ext(p->wglGetProcAddress, "wglSwapIntervalEXT");

    if (!p->glCreateShader || !p->glShaderSource || !p->glCompileShader ||
        !p->glGetShaderiv || !p->glGetShaderInfoLog || !p->glDeleteShader ||
        !p->glCreateProgram || !p->glAttachShader || !p->glLinkProgram ||
        !p->glGetProgramiv || !p->glGetProgramInfoLog || !p->glDeleteProgram ||
        !p->glUseProgram || !p->glGetUniformLocation || !p->glUniform1i || !p->glUniform2f) {
        fprintf(stderr, "[VIDEO] OpenGL 2.0 not supported (%s); falling back to GDI.\n",
                crt->version[0] ? crt->version : "unknown");
        goto fail;
    }

    GLuint vs = compile_shader(p, GL_VERTEX_SHADER, k_vert_src, "vertex");
    GLuint fs = compile_shader(p, GL_FRAGMENT_SHADER, k_frag_src, "fragment");
    if (!vs || !fs) {
        if (vs) p->glDeleteShader(vs);
        if (fs) p->glDeleteShader(fs);
        goto fail;
    }

    GLuint prog = p->glCreateProgram();
    p->glAttachShader(prog, vs);
    p->glAttachShader(prog, fs);
    p->glLinkProgram(prog);
    p->glDeleteShader(vs);
    p->glDeleteShader(fs);

    GLint linked = 0;
    p->glGetProgramiv(prog, GL_LINK_STATUS, &linked);
    if (!linked) {
        char log[1024];
        GLsizei len = 0;
        memset(log, 0, sizeof(log));
        p->glGetProgramInfoLog(prog, (GLsizei)sizeof(log) - 1, &len, log);
        fprintf(stderr, "[VIDEO] Failed to link CRT shader program: %s\n", log);
        p->glDeleteProgram(prog);
        goto fail;
    }

    crt->prog = prog;
    crt->loc_tex      = p->glGetUniformLocation(prog, "u_tex");
    crt->loc_tex_size = p->glGetUniformLocation(prog, "u_tex_size");
    crt->loc_out_size = p->glGetUniformLocation(prog, "u_out_size");
    crt->loc_mode     = p->glGetUniformLocation(prog, "u_mode");

    GLuint tex = 0;
    p->glGenTextures(1, &tex);
    p->glBindTexture(GL_TEXTURE_2D, tex);
    p->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    p->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    p->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    p->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    crt->tex = tex;

    /* Disable VSync so win_throttle() keeps exact 60.606 Hz arcade timing */
    if (p->wglSwapIntervalEXT) {
        p->wglSwapIntervalEXT(0);
    }

    crt->ready = 1;
    return 1;

fail:
    dkong_crt_shutdown(crt, hwnd);
    return 0;
}

int dkong_crt_set_vsync(DkongCrt *crt, int interval) {
    if (!crt || !crt->ready || !crt->procs) {
        return 0;
    }
    GlProcs *p = (GlProcs *)crt->procs;
    if (!p->wglSwapIntervalEXT) {
        return 0;
    }
    if (interval < 0) {
        interval = 0;
    }
    return p->wglSwapIntervalEXT(interval) ? 1 : 0;
}

void dkong_crt_set_hard_sync(DkongCrt *crt, int enable) {
    if (!crt) {
        return;
    }
    crt->hard_sync = enable ? 1 : 0;
}

void dkong_crt_shutdown(DkongCrt *crt, HWND hwnd) {
    if (!crt) return;
    GlProcs *p = (GlProcs *)crt->procs;

    if (p && crt->hrc) {
        if (p->wglMakeCurrent && crt->hdc) {
            p->wglMakeCurrent(crt->hdc, crt->hrc);
        }
        if (crt->tex && p->glDeleteTextures) {
            GLuint t = crt->tex;
            p->glDeleteTextures(1, &t);
            crt->tex = 0;
        }
        if (crt->prog && p->glDeleteProgram) {
            p->glDeleteProgram(crt->prog);
            crt->prog = 0;
        }
        if (p->wglMakeCurrent) {
            p->wglMakeCurrent(NULL, NULL);
        }
        if (p->wglDeleteContext) {
            p->wglDeleteContext(crt->hrc);
        }
        crt->hrc = NULL;
    }

    if (crt->hdc && hwnd) {
        ReleaseDC(hwnd, crt->hdc);
        crt->hdc = NULL;
    }
    if (crt->procs) {
        free(crt->procs);
        crt->procs = NULL;
    }
    if (crt->hgl) {
        FreeLibrary(crt->hgl);
        crt->hgl = NULL;
    }
    crt->ready = 0;
}

void dkong_crt_render(DkongCrt *crt, HWND hwnd, const uint32_t *fb, int fb_w, int fb_h, int mode) {
    if (!crt || !crt->ready || !hwnd || !fb || fb_w <= 0 || fb_h <= 0) return;
    GlProcs *p = (GlProcs *)crt->procs;

    RECT rc;
    GetClientRect(hwnd, &rc);
    int cw = rc.right - rc.left;
    int ch = rc.bottom - rc.top;
    if (cw <= 0 || ch <= 0) return;

    p->wglMakeCurrent(crt->hdc, crt->hrc);

    /* Clear full window to black (letterbox bars) */
    p->glViewport(0, 0, cw, ch);
    p->glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    p->glClear(GL_COLOR_BUFFER_BIT);

    /* Compute aspect-preserving 224:256 viewport */
    int dw, dh;
    if (cw * fb_h > ch * fb_w) {
        dh = ch;
        dw = (ch * fb_w) / fb_h;
    } else {
        dw = cw;
        dh = (cw * fb_h) / fb_w;
    }
    int dx = (cw - dw) / 2;
    int dy = (ch - dh) / 2;
    p->glViewport(dx, dy, dw, dh);

    /* Upload framebuffer texture (0xFFRRGGBB little-endian = BGRA bytes) */
    p->glBindTexture(GL_TEXTURE_2D, crt->tex);
    p->glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    if (crt->tex_w != fb_w || crt->tex_h != fb_h) {
        p->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, fb_w, fb_h, 0,
                        GL_BGRA, GL_UNSIGNED_BYTE, fb);
        crt->tex_w = fb_w;
        crt->tex_h = fb_h;
    } else {
        p->glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, fb_w, fb_h,
                           GL_BGRA, GL_UNSIGNED_BYTE, fb);
    }

    p->glUseProgram(crt->prog);
    if (crt->loc_tex >= 0)      p->glUniform1i(crt->loc_tex, 0);
    if (crt->loc_tex_size >= 0) p->glUniform2f(crt->loc_tex_size, (GLfloat)fb_w, (GLfloat)fb_h);
    if (crt->loc_out_size >= 0) p->glUniform2f(crt->loc_out_size, (GLfloat)dw, (GLfloat)dh);
    if (crt->loc_mode >= 0)     p->glUniform1i(crt->loc_mode, mode);

    /* Quad: row 0 of fb is top of screen -> maps to texture v=0.0 at NDC y=+1.0 */
    p->glBegin(GL_QUADS);
    p->glTexCoord2f(0.0f, 0.0f); p->glVertex2f(-1.0f,  1.0f);
    p->glTexCoord2f(1.0f, 0.0f); p->glVertex2f( 1.0f,  1.0f);
    p->glTexCoord2f(1.0f, 1.0f); p->glVertex2f( 1.0f, -1.0f);
    p->glTexCoord2f(0.0f, 1.0f); p->glVertex2f(-1.0f, -1.0f);
    p->glEnd();

    SwapBuffers(crt->hdc);
    if (crt->hard_sync && p->glFinish) {
        p->glFinish();
    }
}

int dkong_crt_save_ppm(DkongCrt *crt, HWND hwnd, const char *path) {
    if (!crt || !crt->ready || !hwnd || !path) return 0;
    GlProcs *p = (GlProcs *)crt->procs;

    RECT rc;
    GetClientRect(hwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return 0;

    size_t row_bytes = (size_t)w * 3u;
    uint8_t *buf = (uint8_t *)malloc(row_bytes * (size_t)h);
    if (!buf) return 0;

    p->wglMakeCurrent(crt->hdc, crt->hrc);
    p->glPixelStorei(GL_PACK_ALIGNMENT, 1);
    p->glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, buf);

    FILE *fp = fopen(path, "wb");
    if (!fp) {
        free(buf);
        return 0;
    }
    fprintf(fp, "P6\n%d %d\n255\n", w, h);
    /* glReadPixels starts at bottom-left, flip rows to upright PPM */
    for (int y = h - 1; y >= 0; y--) {
        fwrite(buf + (size_t)y * row_bytes, 1, row_bytes, fp);
    }
    fclose(fp);
    free(buf);
    return 1;
}

static uint32_t lerp_rgb(uint32_t a, uint32_t b, int num, int den) {
    int ar = (int)((a >> 16) & 0xFFu), ag = (int)((a >> 8) & 0xFFu), ab = (int)(a & 0xFFu);
    int br = (int)((b >> 16) & 0xFFu), bg = (int)((b >> 8) & 0xFFu), bb = (int)(b & 0xFFu);
    int r = (ar * (den - num) + br * num) / den;
    int g = (ag * (den - num) + bg * num) / den;
    int bl = (ab * (den - num) + bb * num) / den;
    return 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
}

static uint32_t scale_rgb(uint32_t c, int pct) {
    int r = ((int)((c >> 16) & 0xFFu) * pct) / 100;
    int g = ((int)((c >> 8) & 0xFFu) * pct) / 100;
    int b = ((int)(c & 0xFFu) * pct) / 100;
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

void dkong_crt_sw_present(HDC hdc, int dx, int dy, int dw, int dh,
                          const uint32_t *fb, int fb_w, int fb_h, int mode) {
    if (!hdc || !fb || fb_w <= 0 || fb_h <= 0 || dw <= 0 || dh <= 0) return;

    BITMAPINFO bmi;
    memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    if (mode == DKONG_CRT_OFF) {
        bmi.bmiHeader.biWidth = fb_w;
        bmi.bmiHeader.biHeight = -fb_h;
        SetStretchBltMode(hdc, COLORONCOLOR);
        StretchDIBits(hdc, dx, dy, dw, dh, 0, 0, fb_w, fb_h,
                      fb, &bmi, DIB_RGB_COLORS, SRCCOPY);
        return;
    }

    /* Software fallback: 2x horizontal-smoothed + subtle scanlines */
    int sw = fb_w * 2;
    int sh = fb_h * 2;
    static uint32_t *s_buf = NULL;
    static int s_cap = 0;
    if (s_cap < sw * sh) {
        free(s_buf);
        s_buf = (uint32_t *)malloc((size_t)sw * (size_t)sh * sizeof(uint32_t));
        s_cap = s_buf ? (sw * sh) : 0;
    }
    if (!s_buf) {
        bmi.bmiHeader.biWidth = fb_w;
        bmi.bmiHeader.biHeight = -fb_h;
        SetStretchBltMode(hdc, HALFTONE);
        StretchDIBits(hdc, dx, dy, dw, dh, 0, 0, fb_w, fb_h,
                      fb, &bmi, DIB_RGB_COLORS, SRCCOPY);
        return;
    }

    for (int y = 0; y < fb_h; y++) {
        const uint32_t *src = fb + y * fb_w;
        uint32_t *dst0 = s_buf + (y * 2) * sw;
        uint32_t *dst1 = dst0 + sw;
        for (int x = 0; x < fb_w; x++) {
            uint32_t c = src[x];
            uint32_t cn = (x + 1 < fb_w) ? src[x + 1] : c;
            uint32_t c_mid = lerp_rgb(c, cn, 1, 2);
            dst0[x * 2]     = scale_rgb(c, 108);
            dst0[x * 2 + 1] = scale_rgb(c_mid, 108);
            dst1[x * 2]     = scale_rgb(c, 72);
            dst1[x * 2 + 1] = scale_rgb(c_mid, 72);
        }
    }

    bmi.bmiHeader.biWidth = sw;
    bmi.bmiHeader.biHeight = -sh;
    SetStretchBltMode(hdc, HALFTONE);
    SetBrushOrgEx(hdc, 0, 0, NULL);
    StretchDIBits(hdc, dx, dy, dw, dh, 0, 0, sw, sh,
                  s_buf, &bmi, DIB_RGB_COLORS, SRCCOPY);
}
