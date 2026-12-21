/* zxrecomp video: OpenGL presentation through libretro-style GLSL shaders. */
#pragma once
#include "plat.h"   /* Windows or Linux */
#include <stdint.h>

struct SDL_Window;   /* declared here: a struct named only in the prototype would be another type */

int video_open(struct SDL_Window *wnd, int w, int h);   /* 0: no OpenGL 2 (caller falls back to GDI) */
void video_present(const uint32_t *pix, unsigned frame);  /* pixels with alpha 0 show the background */
/* Background behind those pixels, at the image's own resolution: the window u0,v0-u1,v1 of img
 * (texture coordinates, v0 = top; wrap_x repeats it sideways) fills the frame rectangle x,y,w,h.
 * NULL: none. img must stay valid. Each patch, a row of w frame pixels from x, y, shows the part
 * of the image dx, dy frame pixels away instead ([[backgrounds.hole]] from). */
#define VIDEO_PATCHES 4096   /* Alien 8: four doors, ~330 runs of hole a frame; Ant Attack's faces, ~1500 */
typedef struct { short x, y, w, dx, dy; } VideoPatch;
#define VIDEO_DISCS 2
typedef struct { const uint32_t *img; int size; unsigned stamp; float uv[8]; } VideoDisc;   /* a square picture over the
    background (premultiplied, nothing at its edges), uv as turned's; img and stamp tell its pixels from another's */
#define VIDEO_SPARKS 512
#define VIDEO_TINTS 5
#define VIDEO_DARK 4      /* this tint covers what is behind instead of adding light: a bird against the sky */
typedef struct { float x, y, r, light; int tint; } VideoSpark;   /* a soft point of light added to the background: its middle in
    frame pixels, its radius, 0-1 how bright, its colour: 0 white, 1 a lamp's yellow, 2 red, 3 green, or
    VIDEO_DARK ([backgrounds.sky]) */
extern const unsigned char video_tint[VIDEO_TINTS][3];
typedef struct { const uint32_t *img; int img_w, img_h, wrap_x; float u0, v0, u1, v1; int x, y, w, h;
                 int patches; VideoPatch patch[VIDEO_PATCHES];
                 int wrap_y, turned; float uv[8];
                 int discs; VideoDisc disc[VIDEO_DISCS];
                 int sparks; VideoSpark spark[VIDEO_SPARKS]; unsigned stamp; } VideoBackground;   /* turned: uv, the window's corners (bottom left,
                                                                          bottom right, top left, top right), instead of u0-v1 */
void video_background(const VideoBackground *bg);
int video_background_hires(void);   /* 1: the current shader draws it; 0: put it in the frame yourself */
void video_select(int step);                         /* +1 next shader, -1 previous, 0 rescan folder */
const char *video_shader(void);                      /* name of the current shader, without extension */
const char *video_name(int i);                       /* name of shader i (no extension), NULL past the last */
int video_index(void);                               /* index of the current shader */
void video_set(int i);                               /* make shader i current (saved in zxrecomp.ini) */
int video_check(void);                               /* compile every shader, print results; 0 = all ok */
void video_frame(int w, int h);                      /* the frame's new size (the border changed) */
/* A bezel round the picture (a Bezel Project frame, the launcher's Bezel option): img 0xAARRGGBB, top row first, its
 * window the transparent box round its middle (the picture fills it, the border's colour round a picture of another
 * shape); copied into a texture, NULL: none. Drawn while video_bezel_show(1) (spectrum.c: at full screen). */
int video_bezel(const uint32_t *img, int w, int h);   /* 1: taken (it has a window) */
void video_bezel_show(int on);
/* where the last frame's picture went, as fractions of the window (left, top, width, height): 1, 0 before the first */
int video_picture(float *x, float *y, float *w, float *h);
/* name (a file or a folder) next to the exe, else in the folder above it: the launcher's games folder keeps one
 * copy of SDL3.dll, librashader.dll and shaders\ for all its games; 0: in neither (path: next to the exe) */
int video_beside(const char *name, char path[MAX_PATH]);
/* a file of the game's own next to its exe, named after it ("Alien 8.exe": ext ".zxbg" -> "Alien 8.zxbg"), so every
   game sits in the one Games folder; its old name (old, next to the exe) when only that one is there */
void video_own_file(const char *ext, const char *old, char path[MAX_PATH]);
/* zxrecomp.ini next to the exe (works without OpenGL too): key=value lines */
int video_ini_get(const char *key, char *out, int size);   /* 1: found */
void video_ini_set(const char *key, const char *value);    /* keeps the other keys */
