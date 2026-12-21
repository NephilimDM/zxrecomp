/* zxrecomp video: OpenGL presentation through libretro-style shaders, in SDL's window and context.
 *
 * shaders\ next to the exe (or in the folder above it: video_beside) holds, in the folder itself
 * (subfolders hold the files they use):
 *   *.glsl   RetroArch GLSL (VERTEX/FRAGMENT sections, #pragma parameter)
 *   *.glslp  single-pass RetroArch GLSL presets
 *   *.slangp RetroArch slang presets (multi-pass, LUTs...); these run through librashader.dll
 *            (github.com/SnowflakePowered/librashader) when it sits next to the exe (or above
 *            it) and OpenGL is 3.3 or newer
 * Shown by file name without extension. "Pixel" (sharp scaling) is built in. The last choice
 * is kept in zxrecomp.ini next to the exe. */
#include "video.h"   /* plat.h: Windows or Linux */
#include "sdlx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <dirent.h>
#include <sys/stat.h>
#endif
#define LIBRA_RUNTIME_OPENGL
#include "third_party/librashader/librashader.h"

#ifndef GL_BGRA
#define GL_BGRA 0x80E1
#endif
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_TEXTURE0 0x84C0
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_VERTEX_SHADER 0x8B31
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_READ_FRAMEBUFFER 0x8CA8
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_FRAMEBUFFER 0x8D40
#define GL_FRAMEBUFFER_SRGB 0x8DB9
#define GLFUNCS \
    X(GLuint, glCreateShader, (GLenum)) \
    X(void, glShaderSource, (GLuint, GLsizei, const char *const *, const GLint *)) \
    X(void, glCompileShader, (GLuint)) \
    X(void, glGetShaderiv, (GLuint, GLenum, GLint *)) \
    X(void, glGetShaderInfoLog, (GLuint, GLsizei, GLsizei *, char *)) \
    X(void, glDeleteShader, (GLuint)) \
    X(GLuint, glCreateProgram, (void)) \
    X(void, glAttachShader, (GLuint, GLuint)) \
    X(void, glBindAttribLocation, (GLuint, GLuint, const char *)) \
    X(void, glLinkProgram, (GLuint)) \
    X(void, glGetProgramiv, (GLuint, GLenum, GLint *)) \
    X(void, glGetProgramInfoLog, (GLuint, GLsizei, GLsizei *, char *)) \
    X(void, glDeleteProgram, (GLuint)) \
    X(void, glUseProgram, (GLuint)) \
    X(GLint, glGetUniformLocation, (GLuint, const char *)) \
    X(GLint, glGetAttribLocation, (GLuint, const char *)) \
    X(void, glUniform1i, (GLint, GLint)) \
    X(void, glUniform1f, (GLint, GLfloat)) \
    X(void, glUniform2f, (GLint, GLfloat, GLfloat)) \
    X(void, glUniformMatrix4fv, (GLint, GLsizei, GLboolean, const GLfloat *)) \
    X(void, glEnableVertexAttribArray, (GLuint)) \
    X(void, glDisableVertexAttribArray, (GLuint)) \
    X(void, glVertexAttribPointer, (GLuint, GLint, GLenum, GLboolean, GLsizei, const void *)) \
    X(void, glActiveTexture, (GLenum))
#define GL3FUNCS   /* only needed for librashader; may be missing */ \
    X(void, glGenFramebuffers, (GLsizei, GLuint *)) \
    X(void, glBindFramebuffer, (GLenum, GLuint)) \
    X(void, glFramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint)) \
    X(void, glBlitFramebuffer, (GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum)) \
    X(void, glBindVertexArray, (GLuint)) \
    X(void, glBindSampler, (GLuint, GLuint))
#define X(ret, name, args) static ret (APIENTRY *name) args;
GLFUNCS
GL3FUNCS
#undef X

static struct {             /* librashader.dll, loaded at run time */
    PFN_libra_preset_create preset_create;
    PFN_libra_gl_filter_chain_create chain_create;
    PFN_libra_gl_filter_chain_frame chain_frame;
    PFN_libra_gl_filter_chain_free chain_free;
    PFN_libra_error_write error_write;
    PFN_libra_error_free_string error_free_string;
    PFN_libra_error_free error_free;
} ra;

#define MAXPARAM 64
typedef struct {
    char name[MAX_PATH];    /* "Pixel", or the path below shaders\ */
    int failed, linear, slang;
    GLuint prog;            /* .glsl / .glslp */
    libra_gl_filter_chain_t chain;   /* .slangp */
} Shader;

static const char pixel_src[] =   /* sharp bilinear: crisp pixels, one antialiased screen pixel at edges */
    "#if defined(VERTEX)\n"
    "attribute vec4 VertexCoord;\n"
    "attribute vec4 TexCoord;\n"
    "varying vec2 uv;\n"
    "uniform mat4 MVPMatrix;\n"
    "void main() { gl_Position = MVPMatrix * VertexCoord; uv = TexCoord.xy; }\n"
    "#elif defined(FRAGMENT)\n"
    "uniform sampler2D Texture;\n"
    "uniform vec2 TextureSize, InputSize, OutputSize;\n"
    "varying vec2 uv;\n"
    "void main() {\n"
    "  vec2 pos = uv * TextureSize - 0.5;\n"
    "  vec2 f = clamp((fract(pos) - 0.5) * (OutputSize / InputSize) + 0.5, 0.0, 1.0);\n"
    "  gl_FragColor = texture2D(Texture, (floor(pos) + 0.5 + f) / TextureSize);\n"
    "}\n"
    "#endif\n";

static SDL_Window *wnd;
static GLuint tex, out_tex, out_fbo, bg_tex, bz_tex;
static int bz_w, bz_h, bz_x0, bz_y0, bz_x1, bz_y1, bz_show;   /* the bezel: its size, its window, shown now */
static int tex_w, tex_h, out_w, out_h, count, cur, gl_version, ra_ok;
static const uint32_t *bg_loaded;   /* image in bg_tex */
static unsigned bg_loaded_stamp;   /* and its decoding (spectrum.c frees and decodes pictures as wanted) */
static GLuint disc_tex[VIDEO_DISCS], spark_tex;
#define SPARK 16        /* spark_tex: a soft point of so many pixels a side, SPARK_LEVELS of them from dim to bright in a row, a row a tint */
#define SPARK_LEVELS 64
const unsigned char video_tint[VIDEO_TINTS][3] = { {232, 242, 255}, {255, 214, 138}, {255, 64, 44}, {96, 255, 120}, {44, 32, 50} };
static VideoDisc disc_loaded[VIDEO_DISCS];   /* the picture in each */
static VideoBackground bg;          /* bg.img NULL: none */
static Shader *list;
static char dir[MAX_PATH], ini[MAX_PATH], errlog[4096];

/* ---- files ---- */
static char *read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    char *s;
    long n;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    s = malloc(n + 1);
    s[fread(s, 1, n, f)] = 0;
    fclose(f);
    return s;
}
static char *trim(char *s) {
    char *e;
    while (*s == ' ' || *s == '\t' || *s == '"') s++;
    e = s + strlen(s);
    while (e > s && strchr(" \t\r\n\"", e[-1])) *--e = 0;
    return s;
}

/* A single-pass .glslp: shader0 (relative to the preset), filter_linear0, NAME = value.
 * Returns 1 if usable; fills glsl, linear and the parameter overrides. */
static int read_preset(const char *path, char *glsl, int *linear, char pn[][64], float *pv, int *np) {
    char *text = read_file(path), *line, *next;
    int passes = 0, ok = 1;
    if (!text) return 0;
    *np = 0;
    *linear = 0;
    glsl[0] = 0;
    for (line = text; line && *line; line = next) {
        char *eq, *k, *v, *end;
        next = strchr(line, '\n');
        if (next) *next++ = 0;
        if (*trim(line) == '#' || !(eq = strchr(line, '='))) continue;
        *eq = 0;
        k = trim(line);
        v = trim(eq + 1);
        if (!strcmp(k, "shaders")) passes = atoi(v);
        else if (!strcmp(k, "textures")) ok = 0;                     /* LUTs: use the slang version */
        else if (!strcmp(k, "filter_linear0")) *linear = !strcmp(v, "true") || !strcmp(v, "1");
        else if (!strcmp(k, "shader0")) {
            char *slash;
            strcpy(glsl, path);
            slash = strrchr(glsl, PATH_SEP);
            strcpy(slash ? slash + 1 : glsl, v);
        } else if (*np < MAXPARAM && strlen(k) < 64) {
            float f = (float)strtod(v, &end);   /* strtod: TinyCC's msvcrt.dll has no strtof */
            if (end != v && !*end) { strcpy(pn[*np], k); pv[(*np)++] = f; }
        }
    }
    free(text);
    return ok && passes == 1 && glsl[0];
}

static void add(const char *name, int linear, int slang) {
    list = realloc(list, (count + 1) * sizeof *list);
    memset(&list[count], 0, sizeof *list);
    strcpy(list[count].name, name);
    list[count].slang = slang;
    list[count++].linear = linear;
}
static void scan_one(const char *file) {   /* a file of shaders\ itself: a shader or preset the list takes */
    char full[MAX_PATH], glsl[MAX_PATH], pn[MAXPARAM][64];
    float pv[MAXPARAM];
    int np, linear;
    const char *ext = strrchr(file, '.');
    if (!ext) return;
    if (!_stricmp(ext, ".glsl")) {
        add(file, 0, 0);
    } else if (!_stricmp(ext, ".glslp")) {
        sprintf(full, "%s" PATH_SEPS "%s", dir, file);
        if (read_preset(full, glsl, &linear, pn, pv, &np)) add(file, linear, 0);
    } else if (!_stricmp(ext, ".slangp") && ra_ok) {
        add(file, 0, 1);
    }
}
static void scan(void) {    /* the shaders and presets in shaders\ itself; subfolders hold their files */
#ifdef _WIN32
    char pattern[MAX_PATH];
    WIN32_FIND_DATAA fd;
    HANDLE h;
    sprintf(pattern, "%s\\*", dir);
    if ((h = FindFirstFileA(pattern, &fd)) == INVALID_HANDLE_VALUE) return;
    do
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) scan_one(fd.cFileName);
    while (FindNextFileA(h, &fd));
    FindClose(h);
#else
    char full[MAX_PATH];
    struct dirent *e;
    struct stat st;
    DIR *d = opendir(dir);
    if (!d) return;
    while ((e = readdir(d)) != NULL) {
        snprintf(full, MAX_PATH, "%s/%s", dir, e->d_name);
        if (stat(full, &st) == 0 && S_ISREG(st.st_mode)) scan_one(e->d_name);
    }
    closedir(d);
#endif
}
static int by_name(const void *a, const void *b) { return _stricmp(((const Shader *)a)->name, ((const Shader *)b)->name); }

/* ---- GLSL shaders ---- */
/* RetroArch's convention: keep the shader's #version line first, then #define VERTEX or
 * FRAGMENT and PARAMETER_UNIFORM, then the rest of the file. */
static GLuint stage(GLenum type, const char *src) {
    const char *def = type == GL_VERTEX_SHADER ? "#define VERTEX\n#define PARAMETER_UNIFORM\n"
                                               : "#define FRAGMENT\n#define PARAMETER_UNIFORM\n";
    char version[64] = "", *body = _strdup(src), *v = strstr(body, "#version");
    const char *parts[3];
    GLuint sh = glCreateShader(type);
    GLint ok;
    if (v) {
        size_t n = strcspn(v, "\r\n");
        if (n < sizeof version - 1) { memcpy(version, v, n); version[n] = '\n'; version[n + 1] = 0; memset(v, ' ', n); }
    }
    parts[0] = version; parts[1] = def; parts[2] = body;
    glShaderSource(sh, 3, parts, NULL);
    glCompileShader(sh);
    free(body);
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        size_t n = strlen(errlog);
        glGetShaderInfoLog(sh, (GLsizei)(sizeof errlog - n), NULL, errlog + n);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}
static GLuint build(Shader *s) {
    char path[MAX_PATH], glsl[MAX_PATH], pn[MAXPARAM][64], *src, *line;
    float pv[MAXPARAM];
    int np = 0, linear;
    GLuint vs, fs, prog = 0;
    GLint ok;
    if (!strcmp(s->name, "Pixel")) {
        src = _strdup(pixel_src);
    } else {
        sprintf(path, "%s" PATH_SEPS "%s", dir, s->name);
        if (strstr(s->name, ".glslp")) {
            if (!read_preset(path, glsl, &linear, pn, pv, &np)) { strcpy(errlog, "unsupported preset"); return 0; }
            strcpy(path, glsl);
        }
        if (!(src = read_file(path))) { sprintf(errlog, "cannot read %s", path); return 0; }
    }
    vs = stage(GL_VERTEX_SHADER, src);
    fs = vs ? stage(GL_FRAGMENT_SHADER, src) : 0;
    if (fs) {
        prog = glCreateProgram();
        glAttachShader(prog, vs);
        glAttachShader(prog, fs);
        glBindAttribLocation(prog, 0, "VertexCoord");   /* compatibility GL draws from attribute 0 */
        glLinkProgram(prog);
        glGetProgramiv(prog, GL_LINK_STATUS, &ok);
        if (!ok) { glGetProgramInfoLog(prog, sizeof errlog, NULL, errlog); glDeleteProgram(prog); prog = 0; }
    }
    if (vs) glDeleteShader(vs);
    if (fs) glDeleteShader(fs);
    if (prog) {   /* parameters: #pragma parameter NAME "label" default min max step, preset overrides win */
        glUseProgram(prog);
        for (line = src; (line = strstr(line, "#pragma parameter")) != NULL; line++) {
            char name[64];
            float value;
            if (sscanf(line, "#pragma parameter %63s \"%*[^\"]\" %f", name, &value) == 2
                || sscanf(line, "#pragma parameter %63s \"\" %f", name, &value) == 2) {
                for (int i = 0; i < np; i++)
                    if (!strcmp(pn[i], name)) value = pv[i];
                glUniform1f(glGetUniformLocation(prog, name), value);
            }
        }
    }
    free(src);
    return prog;
}
/* the bound texture (tex_w x tex_h), window u0,v0-u1,v1 of it (v0 = top row), over the viewport */
static void draw_glsl_uv(const Shader *s, unsigned frame, int vw, int vh, int tex_w, int tex_h, const float uv[8]);
static void draw_glsl(const Shader *s, unsigned frame, int vw, int vh, int tex_w, int tex_h,
                      float u0, float v0, float u1, float v1) {
    const float uv[8] = { u0, v1, u1, v1, u0, v0, u1, v0 };
    draw_glsl_uv(s, frame, vw, vh, tex_w, tex_h, uv);
}
/* the same with each corner's texture coordinates (bottom left, bottom right, top left, top right): a turned window */
static void draw_glsl_n(const Shader *s, unsigned frame, int vw, int vh, int tex_w, int tex_h, GLenum mode, int n, const GLfloat *vtx, const GLfloat *tcd);
static void draw_glsl_uv(const Shader *s, unsigned frame, int vw, int vh, int tex_w, int tex_h, const float uv[8]) {
    static const GLfloat vtx[16] = { 0, 0, 0, 1, 1, 0, 0, 1, 0, 1, 0, 1, 1, 1, 0, 1 };
    const GLfloat tcd[16] = { uv[0], uv[1], 0, 0, uv[2], uv[3], 0, 0, uv[4], uv[5], 0, 0, uv[6], uv[7], 0, 0 };
    draw_glsl_n(s, frame, vw, vh, tex_w, tex_h, GL_TRIANGLE_STRIP, 4, vtx, tcd);
}
static void draw_glsl_n(const Shader *s, unsigned frame, int vw, int vh, int tex_w, int tex_h, GLenum mode, int n, const GLfloat *vtx, const GLfloat *tcd) {
    static const GLfloat mvp[16] = { 2, 0, 0, 0, 0, 2, 0, 0, 0, 0, -1, 0, -1, -1, 0, 1 };   /* ortho 0..1 */
    static GLfloat col[6 * (VIDEO_SPARKS > VIDEO_PATCHES ? VIDEO_SPARKS : VIDEO_PATCHES) * 4];   /* n at most 6 of either */
    if (!col[0]) for (int i = 0; i < (int)(sizeof col / sizeof *col); i++) col[i] = 1;
    static const char *const attr[3] = { "VertexCoord", "TexCoord", "COLOR" };
    const GLfloat *data[3] = { vtx, tcd, col };
    GLuint p = s->prog;
    GLint loc[3];
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, s->linear ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, s->linear ? GL_LINEAR : GL_NEAREST);
    glUseProgram(p);
    glUniformMatrix4fv(glGetUniformLocation(p, "MVPMatrix"), 1, GL_FALSE, mvp);
    glUniform1i(glGetUniformLocation(p, "FrameDirection"), 1);
    glUniform1i(glGetUniformLocation(p, "FrameCount"), (GLint)frame);
    glUniform2f(glGetUniformLocation(p, "OutputSize"), (GLfloat)vw, (GLfloat)vh);
    glUniform2f(glGetUniformLocation(p, "TextureSize"), (GLfloat)tex_w, (GLfloat)tex_h);
    glUniform2f(glGetUniformLocation(p, "InputSize"), (GLfloat)tex_w, (GLfloat)tex_h);
    glUniform2f(glGetUniformLocation(p, "OrigTextureSize"), (GLfloat)tex_w, (GLfloat)tex_h);
    glUniform2f(glGetUniformLocation(p, "OrigInputSize"), (GLfloat)tex_w, (GLfloat)tex_h);
    glUniform1i(glGetUniformLocation(p, "Texture"), 0);
    glUniform1i(glGetUniformLocation(p, "OrigTexture"), 0);
    for (int i = 0; i < 3; i++)
        if ((loc[i] = glGetAttribLocation(p, attr[i])) >= 0) {
            glEnableVertexAttribArray(loc[i]);
            glVertexAttribPointer(loc[i], 4, GL_FLOAT, GL_FALSE, 0, data[i]);
        }
    glDrawArrays(mode, 0, n);
    for (int i = 0; i < 3; i++)
        if (loc[i] >= 0) glDisableVertexAttribArray(loc[i]);
}

/* ---- slang presets through librashader ---- */
static const void *gl_loader(const char *name) {
    void *p = (void *)SDL_GL_GetProcAddress(name);
#ifdef _WIN32   /* wglGetProcAddress gives nothing for OpenGL 1.1's own: opengl32.dll has those */
    if (!p || p == (void *)1 || p == (void *)2 || p == (void *)3 || p == (void *)-1)
        p = (void *)GetProcAddress(GetModuleHandleA("opengl32.dll"), name);
#endif
    return p;
}
static void ra_error(libra_error_t err) {
    char *msg = NULL;
    if (ra.error_write(err, &msg) == 0 && msg) {
        strncpy(errlog, msg, sizeof errlog - 1);
        errlog[sizeof errlog - 1] = 0;
        ra.error_free_string(&msg);
    }
    ra.error_free(&err);
}
static int load_librashader(void) {
    HMODULE m;
    char path[MAX_PATH];
    video_beside(RASHADER_LIB, path);
    if (gl_version < 33 || !glBlitFramebuffer || !(m = LoadLibraryA(path))) return 0;
#define L(field, name) if (!(*(FARPROC *)&ra.field = GetProcAddress(m, name))) return 0;
    L(preset_create, "libra_preset_create")
    L(chain_create, "libra_gl_filter_chain_create")
    L(chain_frame, "libra_gl_filter_chain_frame")
    L(chain_free, "libra_gl_filter_chain_free")
    L(error_write, "libra_error_write")
    L(error_free_string, "libra_error_free_string")
    L(error_free, "libra_error_free")
#undef L
    return 1;
}
static int build_slang(Shader *s) {
    filter_chain_gl_opt_t opt = { LIBRASHADER_CURRENT_VERSION, (uint16_t)(gl_version >= 46 ? 460 : 330),
                                  gl_version >= 46, false, false };
    libra_shader_preset_t preset = NULL;
    libra_error_t err;
    char path[MAX_PATH];
    sprintf(path, "%s" PATH_SEPS "%s", dir, s->name);
    err = ra.preset_create(path, &preset);
    if (!err) err = ra.chain_create(&preset, gl_loader, &opt, &s->chain);   /* consumes the preset */
    if (err) { ra_error(err); s->chain = NULL; return 0; }
    return 1;
}
static void draw_slang(Shader *s, unsigned frame, int x, int y, int vw, int vh) {
    libra_image_gl_t in = { tex, GL_RGBA8, (uint32_t)tex_w, (uint32_t)tex_h }, out;
    libra_error_t err;
    if (vw != out_w || vh != out_h) {   /* librashader renders into a texture of the window's size */
        if (!out_tex) { glGenTextures(1, &out_tex); glGenFramebuffers(1, &out_fbo); }
        glBindTexture(GL_TEXTURE_2D, out_tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, vw, vh, 0, GL_BGRA, GL_UNSIGNED_BYTE, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glBindFramebuffer(GL_FRAMEBUFFER, out_fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, out_tex, 0);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glBindTexture(GL_TEXTURE_2D, tex);
        out_w = vw;
        out_h = vh;
    }
    out = (libra_image_gl_t){ out_tex, GL_RGBA8, (uint32_t)vw, (uint32_t)vh };
    if ((err = ra.chain_frame(&s->chain, frame, in, out, NULL, NULL, NULL)) != NULL) {
        ra_error(err);
        fprintf(stderr, "%s: %s\n", s->name, errlog);
    }
    glDisable(GL_SCISSOR_TEST);   /* librashader leaves it on, and it clips blits too */
    glBindFramebuffer(GL_READ_FRAMEBUFFER, out_fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    glBlitFramebuffer(0, 0, vw, vh, x, y, x + vw, y + vh, GL_COLOR_BUFFER_BIT, GL_NEAREST);
}

int video_beside(const char *name, char path[MAX_PATH]) {
    char dir[MAX_PATH], *slash;
    GetModuleFileNameA(NULL, dir, MAX_PATH);
    for (int up = 0; up < 2 && (slash = strrchr(dir, PATH_SEP)) != NULL; up++) {   /* next to the exe, then above */
        *slash = 0;
        snprintf(path, MAX_PATH, "%s" PATH_SEPS "%s", dir, name);
        if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES) return 1;
    }
    GetModuleFileNameA(NULL, dir, MAX_PATH);   /* in neither: where it would be next to the exe */
    if ((slash = strrchr(dir, PATH_SEP)) != NULL) *slash = 0;
    snprintf(path, MAX_PATH, "%s" PATH_SEPS "%s", dir, name);
    return 0;
}

void video_own_file(const char *ext, const char *old, char path[MAX_PATH]) {
    char alt[MAX_PATH], *dot, *slash;
    GetModuleFileNameA(NULL, path, MAX_PATH);
    dot = strrchr(path, '.');
    slash = strrchr(path, PATH_SEP);
    if (dot && (!slash || dot > slash)) *dot = 0;
    strncat(path, ext, MAX_PATH - strlen(path) - 1);
    if (!old || GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES) return;
    snprintf(alt, MAX_PATH, "%s", path);   /* an older build's name (the source tree's builds keep it) */
    if ((slash = strrchr(alt, PATH_SEP)) == NULL) return;
    slash[1] = 0;
    strncat(alt, old, MAX_PATH - strlen(alt) - 1);
    if (GetFileAttributesA(alt) != INVALID_FILE_ATTRIBUTES) snprintf(path, MAX_PATH, "%s", alt);
}

/* ---- the game's .ini next to the exe ("Alien 8.ini"; older builds: zxrecomp.ini): key=value lines (shader, border...) */
static const char *ini_path(void) {
    if (!ini[0]) video_own_file(".ini", "zxrecomp.ini", ini);
    return ini;
}
int video_ini_get(const char *key, char *out, int size) {
    char *text = read_file(ini_path()), *line;
    size_t n = strlen(key);
    int found = 0;
    for (line = text; line && *line && !found; line = strchr(line, '\n') ? strchr(line, '\n') + 1 : NULL)
        if (!strncmp(line, key, n) && line[n] == '=') {
            char *v = line + n + 1, *e = v;
            while (*e && *e != '\r' && *e != '\n') e++;
            snprintf(out, size, "%.*s", (int)(e - v), v);
            found = 1;
        }
    free(text);
    return found;
}
void video_ini_set(const char *key, const char *value) {   /* keeps the other keys */
    char *text = read_file(ini_path()), *line, *next;
    size_t n = strlen(key);
    FILE *f = fopen(ini_path(), "w");
    if (!f) { free(text); return; }
    for (line = text; line && *line; line = next) {
        char *e;
        next = strchr(line, '\n');
        next = next ? next + 1 : line + strlen(line);
        for (e = next; e > line && (e[-1] == '\n' || e[-1] == '\r'); e--) {}   /* its own line end, dropped: */
        if (e > line && !(!strncmp(line, key, n) && line[n] == '='))       /* "w" writes \r\n on Windows (a \r */
            fprintf(f, "%.*s\n", (int)(e - line), line);                    /* more each save, 2026-12-10) */
    }
    fprintf(f, "%s=%s\n", key, value);
    fclose(f);
    free(text);
}

/* ---- public ---- */
static void save_choice(void) { video_ini_set("shader", list[cur].name); }
static void load_list(const char *keep) {
    for (int i = 0; i < count; i++) {
        if (list[i].prog) glDeleteProgram(list[i].prog);
        if (list[i].chain) ra.chain_free(&list[i].chain);
    }
    count = 0;
    add("Pixel", 1, 0);
    scan();
    qsort(list + 1, count - 1, sizeof *list, by_name);
    cur = 0;
    for (int i = 0; i < count; i++)
        if (!_stricmp(list[i].name, keep)) cur = i;
}
int video_open(SDL_Window *w, int width, int height) {
    char choice[MAX_PATH] = "Pixel";
    int major = 0, minor = 0;
    wnd = w;
    tex_w = width;
    tex_h = height;
    if (!SDL_GL_CreateContext(wnd))   /* SDL's default: a compatibility context, the GLSL 1.x shaders need it */
        return 0;
#define X(ret, name, args) if (!(*(SDL_FunctionPointer *)&name = SDL_GL_GetProcAddress(#name))) return 0;
    GLFUNCS
#undef X
#define X(ret, name, args) *(SDL_FunctionPointer *)&name = SDL_GL_GetProcAddress(#name);
    GL3FUNCS
#undef X
    sscanf((const char *)glGetString(GL_VERSION), "%d.%d", &major, &minor);
    gl_version = major * 10 + minor;
    ra_ok = load_librashader();
    video_beside("shaders", dir);
    if (video_ini_get("shader", choice, sizeof choice)) { char *t = trim(choice); memmove(choice, t, strlen(t) + 1); }
    load_list(choice);
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);   /* the default wants mipmaps */
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, 0x813D /* GL_TEXTURE_MAX_LEVEL */, 0);   /* complete for any sampler */
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, tex_w, tex_h, 0, GL_BGRA, GL_UNSIGNED_BYTE, NULL);
    SDL_GL_SetSwapInterval(1);
    return 1;
}
void video_select(int step) {
    char keep[MAX_PATH];
    if (!step) {
        strcpy(keep, list[cur].name);
        load_list(keep);
    } else {
        cur = (cur + step + count) % count;
    }
    save_choice();
}
static const char *label(const char *name, char *buf) {   /* "CRT Royale.slangp" -> "CRT Royale" */
    char *dot;
    strcpy(buf, name);
    if ((dot = strrchr(buf, '.')) != NULL) *dot = 0;
    return buf;
}
const char *video_shader(void) {
    static char buf[MAX_PATH];
    return list[cur].failed ? "Pixel (shader failed to compile)" : label(list[cur].name, buf);
}
const char *video_name(int i) {
    static char buf[MAX_PATH];
    return i >= 0 && i < count ? label(list[i].name, buf) : NULL;
}
int video_index(void) { return cur; }
void video_set(int i) { if (i >= 0 && i < count) { cur = i; save_choice(); } }

static int ready(Shader *s) {   /* compile on first use */
    if (s->failed) return 0;
    if (s->slang ? s->chain != NULL : s->prog != 0) return 1;
    errlog[0] = 0;
    if (s->slang ? build_slang(s) : (s->prog = build(s)) != 0) return 1;
    s->failed = 1;
    fprintf(stderr, "%s: %s\n", s->name, errlog);
    return 0;
}
static void spark_texture(void) {   /* premultiplied; alpha 0: added to what is there (GL_ONE, GL_ONE_MINUS_SRC_ALPHA) */
    static uint32_t img[SPARK * VIDEO_TINTS * SPARK * SPARK_LEVELS];
    for (int y = 0; y < SPARK * VIDEO_TINTS; y++)
        for (int x = 0; x < SPARK * SPARK_LEVELS; x++) {
            const unsigned char *t = video_tint[y / SPARK];
            float dx = (x % SPARK + .5f) / SPARK * 2 - 1, dy = (y % SPARK + .5f) / SPARK * 2 - 1, d = dx * dx + dy * dy, v = d < 1 ? (1 - d) * (1 - d) : 0;
            int c = (int)(v * 255 * (x / SPARK + 1) / SPARK_LEVELS + .5f);
            img[y * SPARK * SPARK_LEVELS + x] = (y / SPARK == VIDEO_DARK ? (uint32_t)c << 24 : 0) | (uint32_t)(c * t[0] / 255) << 16 | (uint32_t)(c * t[1] / 255) << 8 | (uint32_t)(c * t[2] / 255);
        }
    glGenTextures(1, &spark_tex);
    glBindTexture(GL_TEXTURE_2D, spark_tex);
    glTexParameteri(GL_TEXTURE_2D, 0x813D /* GL_TEXTURE_MAX_LEVEL */, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, SPARK * SPARK_LEVELS, SPARK * VIDEO_TINTS, 0, GL_BGRA, GL_UNSIGNED_BYTE, img);
}
void video_background(const VideoBackground *b) {
    bg.img = NULL;
    if (!b || !b->img) return;
    bg = *b;
    if (!bg_tex) glGenTextures(1, &bg_tex);
    glBindTexture(GL_TEXTURE_2D, bg_tex);
    if (bg.img != bg_loaded || bg.stamp != bg_loaded_stamp) {
        glTexParameteri(GL_TEXTURE_2D, 0x813D /* GL_TEXTURE_MAX_LEVEL */, 0);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, bg.img_w, bg.img_h, 0, GL_BGRA, GL_UNSIGNED_BYTE, bg.img);
        bg_loaded = bg.img;
        bg_loaded_stamp = bg.stamp;
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, bg.wrap_x ? 0x2901 /* GL_REPEAT */ : GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, bg.wrap_y ? 0x2901 : GL_CLAMP_TO_EDGE);
    for (int i = 0; i < bg.discs; i++) {
        const VideoDisc *d = &bg.disc[i];
        if (!disc_tex[i]) glGenTextures(1, &disc_tex[i]);
        if (d->img == disc_loaded[i].img && d->stamp == disc_loaded[i].stamp) continue;
        glBindTexture(GL_TEXTURE_2D, disc_tex[i]);
        glTexParameteri(GL_TEXTURE_2D, 0x813D /* GL_TEXTURE_MAX_LEVEL */, 0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, d->size, d->size, 0, GL_BGRA, GL_UNSIGNED_BYTE, d->img);
        disc_loaded[i] = *d;
    }
    if (bg.sparks && !spark_tex) spark_texture();
    glBindTexture(GL_TEXTURE_2D, tex);
}
static void draw_sparks(unsigned frame) {   /* all in one go, over the whole frame's viewport */
    static GLfloat vtx[6 * VIDEO_SPARKS * 4], tcd[6 * VIDEO_SPARKS * 4];
    static const unsigned char corner[6][2] = { {0,0}, {1,0}, {0,1}, {0,1}, {1,0}, {1,1} };
    int w = SPARK * SPARK_LEVELS, h = SPARK * VIDEO_TINTS;
    for (int i = 0; i < bg.sparks; i++) {
        const VideoSpark *k = &bg.spark[i];
        int level = (int)(k->light * SPARK_LEVELS);
        if (level >= SPARK_LEVELS) level = SPARK_LEVELS - 1;
        for (int c = 0; c < 6; c++) {
            GLfloat *p = vtx + (i * 6 + c) * 4, *t = tcd + (i * 6 + c) * 4;
            p[0] = (k->x + (corner[c][0] ? k->r : -k->r)) / tex_w;
            p[1] = 1 - (k->y + (corner[c][1] ? k->r : -k->r)) / tex_h;
            t[0] = (float)(level + corner[c][0]) / SPARK_LEVELS;
            t[1] = (float)(k->tint + corner[c][1]) / VIDEO_TINTS;
            p[2] = t[2] = t[3] = 0;
            p[3] = 1;
        }
    }
    glBindTexture(GL_TEXTURE_2D, spark_tex);
    draw_glsl_n(&list[0], frame, w, h, w, h, GL_TRIANGLES, bg.sparks * 6, vtx, tcd);   /* its own size as the window's: smoothed */
}
int video_background_hires(void) { return !list[cur].slang || list[cur].failed; }   /* a failed one falls back to Pixel */
int video_bezel(const uint32_t *img, int w, int h) {
    int cx = w / 2, cy = h / 2;
    bz_w = 0;
    if (!img || w < 16 || h < 16 || img[cy * w + cx] >> 24 >= 128) return 0;   /* no transparent middle: no window */
    for (bz_x0 = cx; bz_x0 > 0 && img[cy * w + bz_x0 - 1] >> 24 < 128; bz_x0--) {}   /* the window: the transparent */
    for (bz_x1 = cx; bz_x1 < w && img[cy * w + bz_x1] >> 24 < 128; bz_x1++) {}       /* run through the middle, */
    for (bz_y0 = cy; bz_y0 > 0 && img[(bz_y0 - 1) * w + cx] >> 24 < 128; bz_y0--) {} /* across and down */
    for (bz_y1 = cy; bz_y1 < h && img[bz_y1 * w + cx] >> 24 < 128; bz_y1++) {}
    if (!bz_tex) glGenTextures(1, &bz_tex);
    glBindTexture(GL_TEXTURE_2D, bz_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, 0x813D /* GL_TEXTURE_MAX_LEVEL */, 0);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_BGRA, GL_UNSIGNED_BYTE, img);
    glBindTexture(GL_TEXTURE_2D, tex);
    bz_w = w;
    bz_h = h;
    return 1;
}
void video_bezel_show(int on) { bz_show = on; }
static float pic_x, pic_y, pic_w, pic_h;   /* the last picture's place, fractions of the window (video_picture) */
static int pic_ok;
int video_picture(float *x, float *y, float *w, float *h) {
    if (!pic_ok) return 0;
    *x = pic_x; *y = pic_y; *w = pic_w; *h = pic_h;
    return 1;
}
void video_frame(int w, int h) {
    tex_w = w;
    tex_h = h;
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, tex_w, tex_h, 0, GL_BGRA, GL_UNSIGNED_BYTE, NULL);
}
void video_present(const uint32_t *pix, unsigned frame) {
    Shader *s = &list[cur];
    int w = 0, h = 0, vw, vh, x0, y0, hx = 0, hy = 0, hw, hh, bezel;
    float bs = 0, bx = 0, by = 0;   /* the bezel's scale and place */
    SDL_GetWindowSizeInPixels(wnd, &w, &h);
    if (w <= 0 || h <= 0) return;
    hw = w;
    hh = h;
    if (!ready(s)) s = &list[0];
    /* librashader leaves its own GL state behind: start from a known one */
    if (glBindFramebuffer) glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (glBindVertexArray) glBindVertexArray(0);
    if (glBindSampler) glBindSampler(0, 0);   /* its samplers would override our texture filtering */
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    if (gl_version >= 30) glDisable(GL_FRAMEBUFFER_SRGB);
    bezel = bz_show && bz_w && ready(&list[0]);
    if (bezel) {   /* the bezel as large as the window takes it, centred; the picture's area: its window (GL: y up) */
        bs = (float)w / bz_w < (float)h / bz_h ? (float)w / bz_w : (float)h / bz_h;
        bx = (w - bz_w * bs) / 2;
        by = (h - bz_h * bs) / 2;
        hx = (int)(bx + bz_x0 * bs);
        hw = (int)((bz_x1 - bz_x0) * bs);
        hh = (int)((bz_y1 - bz_y0) * bs);
        hy = (int)(h - by - bz_y1 * bs);
    }
    vw = hw; vh = hw * tex_h / tex_w;    /* largest picture with the right proportions, centred in its area */
    if (vh > hh) { vh = hh; vw = hh * tex_w / tex_h; }
    x0 = hx + (hw - vw) / 2;
    y0 = hy + (hh - vh) / 2;
    pic_x = (float)x0 / w;   /* for the mouse (spectrum.c frame_point): top-left origin */
    pic_y = (float)(h - y0 - vh) / h;
    pic_w = (float)vw / w;
    pic_h = (float)vh / h;
    pic_ok = 1;
    glViewport(0, 0, w, h);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    if (bezel && (hw - vw > 4 || hh - vh > 4)) {   /* a picture not 4:3 (a border on): the border's colour fills */
        uint32_t c = pix[(tex_h / 2) * tex_w];       /* the rest of the window, as on a television */
        glEnable(GL_SCISSOR_TEST);
        glScissor(hx, hy, hw, hh);
        glClearColor((c >> 16 & 255) / 255.f, (c >> 8 & 255) / 255.f, (c & 255) / 255.f, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glDisable(GL_SCISSOR_TEST);
    }
    if (s->slang) {   /* librashader wants OpenGL's orientation: bottom row first */
        static uint32_t flipped[1024 * 1024];
        for (int y = 0; y < tex_h; y++)
            memcpy(flipped + y * tex_w, pix + (tex_h - 1 - y) * tex_w, tex_w * sizeof *pix);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, tex_w, tex_h, GL_BGRA, GL_UNSIGNED_BYTE, flipped);
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, tex_w, tex_h, GL_BGRA, GL_UNSIGNED_BYTE, pix);
    }
    if (s->slang) {
        draw_slang(s, frame, x0, y0, vw, vh);
    } else {
        if (bg.img && ready(&list[0])) {   /* full-resolution background in its rectangle, then the frame over it */
            int bw = bg.w * vw / tex_w, bh = bg.h * vh / tex_h;
            glViewport(x0 + bg.x * vw / tex_w, y0 + (tex_h - bg.y - bg.h) * vh / tex_h, bw, bh);
            glBindTexture(GL_TEXTURE_2D, bg_tex);
            if (bg.turned) draw_glsl_uv(&list[0], frame, bw, bh, bg.img_w, bg.img_h, bg.uv);
            else draw_glsl(&list[0], frame, bw, bh, bg.img_w, bg.img_h, bg.u0, bg.v0, bg.u1, bg.v1);
            if (bg.patches) {   /* all in one go over the frame's viewport; a frame pixel is (u1 - u0) / w of the image */
                static GLfloat pv[6 * VIDEO_PATCHES * 4], pt[6 * VIDEO_PATCHES * 4];
                static const unsigned char corner[6][2] = { {0,0}, {1,0}, {0,1}, {0,1}, {1,0}, {1,1} };
                float du = (bg.u1 - bg.u0) / bg.w, dv = (bg.v1 - bg.v0) / bg.h;
                for (int i = 0; i < bg.patches; i++) {
                    const VideoPatch *p = &bg.patch[i];
                    float u = bg.u0 + (p->x - bg.x + p->dx) * du, v = bg.v0 + (p->y - bg.y + p->dy) * dv;
                    int px0 = p->x * vw / tex_w, px1 = (p->x + p->w) * vw / tex_w;
                    int py0 = (tex_h - p->y - 1) * vh / tex_h, py1 = (tex_h - p->y) * vh / tex_h;
                    for (int c = 0; c < 6; c++) {
                        GLfloat *q = pv + (i * 6 + c) * 4, *t = pt + (i * 6 + c) * 4;
                        q[0] = (GLfloat)(corner[c][0] ? px1 : px0) / vw;
                        q[1] = (GLfloat)(corner[c][1] ? py1 : py0) / vh;
                        q[2] = 0; q[3] = 1;
                        t[0] = corner[c][0] ? u + p->w * du : u;
                        t[1] = corner[c][1] ? v : v + dv;
                        t[2] = t[3] = 0;
                    }
                }
                glViewport(x0, y0, vw, vh);
                draw_glsl_n(&list[0], frame, bw, bh, bg.img_w, bg.img_h, GL_TRIANGLES, bg.patches * 6, pv, pt);
            }
            glEnable(GL_BLEND);
            glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);   /* transparent pixels are 0: premultiplied */
            glViewport(x0 + bg.x * vw / tex_w, y0 + (tex_h - bg.y - bg.h) * vh / tex_h, bw, bh);
            for (int i = 0; i < bg.discs; i++) {   /* its own size as the window's: the Pixel shader smooths it */
                glBindTexture(GL_TEXTURE_2D, disc_tex[i]);
                draw_glsl_uv(&list[0], frame, bg.disc[i].size, bg.disc[i].size, bg.disc[i].size, bg.disc[i].size, bg.disc[i].uv);
            }
            if (bg.sparks) {
                glViewport(x0, y0, vw, vh);
                draw_sparks(frame);
            }
            glBindTexture(GL_TEXTURE_2D, tex);
        }
        glViewport(x0, y0, vw, vh);
        draw_glsl(s, frame, vw, vh, tex_w, tex_h, 0, 0, 1, 1);
        glDisable(GL_BLEND);
    }
    if (bezel) {   /* the bezel over it all (straight alpha), after librashader's state again */
        int bw = (int)(bz_w * bs), bh = (int)(bz_h * bs);
        if (glBindFramebuffer) glBindFramebuffer(GL_FRAMEBUFFER, 0);
        if (glBindVertexArray) glBindVertexArray(0);
        if (glBindSampler) glBindSampler(0, 0);
        glDisable(GL_SCISSOR_TEST);
        glViewport((int)bx, (int)by, bw, bh);   /* centred: as far from the bottom as from the top */
        glBindTexture(GL_TEXTURE_2D, bz_tex);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        draw_glsl(&list[0], frame, bw, bh, bz_w, bz_h, 0, 0, 1, 1);
        glDisable(GL_BLEND);
        glBindTexture(GL_TEXTURE_2D, tex);
    }
    SDL_GL_SwapWindow(wnd);
}

int video_check(void) {
    int bad = 0;
    printf("OpenGL %s, GLSL %s, %s\n", (const char *)glGetString(GL_VERSION),
           (const char *)glGetString(0x8B8C /* GL_SHADING_LANGUAGE_VERSION */),
           ra_ok ? "librashader loaded (.slangp enabled)" : "librashader not loaded (.slangp skipped)");
    printf("shaders in %s\n", dir);
    for (int i = 0; i < count; i++) {
        Shader *s = &list[i];
        int ok;
        errlog[0] = 0;
        if (s->slang) {
            ok = build_slang(s);
            if (ok) ra.chain_free(&s->chain);
        } else {
            GLuint p = build(s);
            if ((ok = p != 0) != 0) glDeleteProgram(p);
        }
        printf("%-4s %s\n", ok ? "ok" : "FAIL", s->name);
        if (!ok) { printf("     %s\n", errlog); bad++; }
        fflush(stdout);
    }
    printf("%d shaders, %d failed\n", count, bad);
    return bad != 0;
}
