/* zxrecomp: the little the runtime asks of the system itself, on Windows and on Linux (the rest is SDL 3 and OpenGL).
 * Windows: its own headers (winx.h for TinyCC). Linux: the same names over POSIX, so spectrum.c and video.c keep one
 * text: the exe's path (/proc/self/exe), whether a file is there, a rename over a file, a library loaded at run time
 * (dlopen), the controller's XInput layout (types only: SDL reads it), the shot's BMP headers. PATH_SEP / PATH_SEPS
 * separate a path's parts; SDL_LIB and RASHADER_LIB are the libraries' file names. */
#pragma once
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include "winx.h"
#define PATH_SEP '\\'
#define PATH_SEPS "\\"
#define SDL_LIB "SDL3.dll"
#define RASHADER_LIB "librashader.dll"
#else
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include "gl11.h"   /* not GL/gl.h: it declares the newer functions video.c loads itself */
#define PATH_SEP '/'
#define PATH_SEPS "/"
#define SDL_LIB "libSDL3.so.0"
#define RASHADER_LIB "librashader.so"
#define MAX_PATH 4096
typedef uint8_t BYTE;
typedef uint16_t WORD;
typedef int16_t SHORT;
typedef uint32_t DWORD;
#define _stricmp strcasecmp
#define _strdup strdup

static inline DWORD GetModuleFileNameA(void *module, char *path, DWORD size) {   /* this program's own path */
    ssize_t n = readlink("/proc/self/exe", path, size - 1);
    (void)module;
    path[n > 0 ? n : 0] = 0;
    return n > 0 ? (DWORD)n : 0;
}
#define INVALID_FILE_ATTRIBUTES ((DWORD)-1)
static inline DWORD GetFileAttributesA(const char *path) { return access(path, F_OK) == 0 ? 0 : INVALID_FILE_ATTRIBUTES; }
#define MOVEFILE_REPLACE_EXISTING 1
static inline int MoveFileExA(const char *from, const char *to, int flags) { (void)flags; return rename(from, to) == 0; }
typedef void *HMODULE;
typedef void (*FARPROC)(void);
#define LoadLibraryA(path) dlopen(path, RTLD_NOW | RTLD_LOCAL)
#define GetProcAddress(m, name) ((FARPROC)dlsym(m, name))

/* the controller in XInput's layout (types only: SDL reads it; spectrum.c keeps its pad code in it) */
typedef struct { WORD wButtons; BYTE bLeftTrigger, bRightTrigger; SHORT sThumbLX, sThumbLY, sThumbRX, sThumbRY; } XINPUT_GAMEPAD;
#define XINPUT_GAMEPAD_DPAD_UP 0x0001
#define XINPUT_GAMEPAD_DPAD_DOWN 0x0002
#define XINPUT_GAMEPAD_DPAD_LEFT 0x0004
#define XINPUT_GAMEPAD_DPAD_RIGHT 0x0008
#define XINPUT_GAMEPAD_START 0x0010
#define XINPUT_GAMEPAD_BACK 0x0020
#define XINPUT_GAMEPAD_LEFT_THUMB 0x0040
#define XINPUT_GAMEPAD_RIGHT_THUMB 0x0080
#define XINPUT_GAMEPAD_LEFT_SHOULDER 0x0100
#define XINPUT_GAMEPAD_RIGHT_SHOULDER 0x0200
#define XINPUT_GAMEPAD_A 0x1000
#define XINPUT_GAMEPAD_B 0x2000
#define XINPUT_GAMEPAD_X 0x4000
#define XINPUT_GAMEPAD_Y 0x8000
#define XINPUT_GAMEPAD_TRIGGER_THRESHOLD 30

/* the shot's (--shot) BMP headers, as Windows lays them out */
#pragma pack(push, 2)
typedef struct { WORD bfType; DWORD bfSize; WORD bfReserved1, bfReserved2; DWORD bfOffBits; } BITMAPFILEHEADER;
typedef struct { DWORD biSize; int32_t biWidth, biHeight; WORD biPlanes, biBitCount; DWORD biCompression, biSizeImage;
                 int32_t biXPelsPerMeter, biYPelsPerMeter; DWORD biClrUsed, biClrImportant; } BITMAPINFOHEADER;
#pragma pack(pop)
#define BI_RGB 0
#endif
