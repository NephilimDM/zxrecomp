/* zxrecomp: SDL 3 (window, OpenGL context, sound, keyboard, game controllers), loaded at run time from
 * SDL3.dll next to the exe or in the folder above it (the launcher's games folder keeps one copy for all
 * its games; Windows looks for a linked DLL next to the exe only). The headers give the types; each
 * function used is a pointer of its own type, sdl_<name>, that SDL_<name> stands for: sdl_load() fills
 * them (spectrum.c). Test runs (--test) need none of it. Add a function: to SDL_FUNCS and a #define. */
#pragma once
#include <SDL3/SDL.h>

#define SDL_FUNCS \
    X(SDL_Init) X(SDL_Quit) X(SDL_GetError) \
    X(SDL_CreateWindow) X(SDL_SetWindowTitle) X(SDL_SetWindowFullscreen) X(SDL_GetWindowFlags) \
    X(SDL_GetWindowSize) X(SDL_GetWindowSizeInPixels) X(SDL_SetWindowSize) X(SDL_GetWindowProperties) \
    X(SDL_CreateSurfaceFrom) X(SDL_SetWindowIcon) X(SDL_DestroySurface) \
    X(SDL_GetPointerProperty) X(SDL_GetPrimaryDisplay) X(SDL_GetDisplayContentScale) \
    X(SDL_PollEvent) X(SDL_AddEventWatch) X(SDL_GetKeyboardState) X(SDL_GetKeyboardFocus) X(SDL_GetScancodeFromKey) \
    X(SDL_GL_CreateContext) X(SDL_GL_GetProcAddress) X(SDL_GL_SetSwapInterval) X(SDL_GL_SwapWindow) \
    X(SDL_OpenAudioDeviceStream) X(SDL_ResumeAudioStreamDevice) X(SDL_PutAudioStreamData) \
    X(SDL_GetAudioStreamQueued) X(SDL_GetAudioStreamDevice) X(SDL_GetAudioDeviceFormat) \
    X(SDL_GetGamepads) X(SDL_OpenGamepad) X(SDL_CloseGamepad) X(SDL_GetGamepadID) \
    X(SDL_GetGamepadButton) X(SDL_GetGamepadAxis) X(SDL_RumbleGamepad) \
    X(SDL_free) X(SDL_Delay) X(SDL_GetPerformanceCounter) X(SDL_GetPerformanceFrequency)

#define X(f) extern __typeof__(f) *sdl_##f;
SDL_FUNCS
#undef X

/* & 1: a function that returns a bool sets only al, and TinyCC 0.9.27 tests the whole of eax: whatever SDL left above it made a
   false true, and the loop on SDL_PollEvent never ended (issue 3, on SteamOS). So for each bool that is read, a new one too. */
#define SDL_Init(...) (sdl_SDL_Init(__VA_ARGS__) & 1)
#define SDL_Quit sdl_SDL_Quit
#define SDL_GetError sdl_SDL_GetError
#define SDL_CreateWindow sdl_SDL_CreateWindow
#define SDL_SetWindowTitle sdl_SDL_SetWindowTitle
#define SDL_SetWindowFullscreen sdl_SDL_SetWindowFullscreen
#define SDL_GetWindowFlags sdl_SDL_GetWindowFlags
#define SDL_GetWindowSize(...) (sdl_SDL_GetWindowSize(__VA_ARGS__) & 1)
#define SDL_GetWindowSizeInPixels(...) (sdl_SDL_GetWindowSizeInPixels(__VA_ARGS__) & 1)
#define SDL_SetWindowSize sdl_SDL_SetWindowSize
#define SDL_GetWindowProperties sdl_SDL_GetWindowProperties
#define SDL_CreateSurfaceFrom sdl_SDL_CreateSurfaceFrom
#define SDL_SetWindowIcon sdl_SDL_SetWindowIcon
#define SDL_DestroySurface sdl_SDL_DestroySurface
#define SDL_GetPointerProperty sdl_SDL_GetPointerProperty
#define SDL_GetPrimaryDisplay sdl_SDL_GetPrimaryDisplay
#define SDL_GetDisplayContentScale sdl_SDL_GetDisplayContentScale
#define SDL_PollEvent(...) (sdl_SDL_PollEvent(__VA_ARGS__) & 1)
#define SDL_AddEventWatch sdl_SDL_AddEventWatch
#define SDL_GetKeyboardState sdl_SDL_GetKeyboardState
#define SDL_GetKeyboardFocus sdl_SDL_GetKeyboardFocus
#define SDL_GetScancodeFromKey sdl_SDL_GetScancodeFromKey
#define SDL_GL_CreateContext sdl_SDL_GL_CreateContext
#define SDL_GL_GetProcAddress sdl_SDL_GL_GetProcAddress
#define SDL_GL_SetSwapInterval sdl_SDL_GL_SetSwapInterval
#define SDL_GL_SwapWindow sdl_SDL_GL_SwapWindow
#define SDL_OpenAudioDeviceStream sdl_SDL_OpenAudioDeviceStream
#define SDL_ResumeAudioStreamDevice sdl_SDL_ResumeAudioStreamDevice
#define SDL_PutAudioStreamData sdl_SDL_PutAudioStreamData
#define SDL_GetAudioStreamQueued sdl_SDL_GetAudioStreamQueued
#define SDL_GetAudioStreamDevice sdl_SDL_GetAudioStreamDevice
#define SDL_GetAudioDeviceFormat(...) (sdl_SDL_GetAudioDeviceFormat(__VA_ARGS__) & 1)
#define SDL_GetGamepads sdl_SDL_GetGamepads
#define SDL_OpenGamepad sdl_SDL_OpenGamepad
#define SDL_CloseGamepad sdl_SDL_CloseGamepad
#define SDL_GetGamepadID sdl_SDL_GetGamepadID
#define SDL_GetGamepadButton(...) (sdl_SDL_GetGamepadButton(__VA_ARGS__) & 1)
#define SDL_GetGamepadAxis sdl_SDL_GetGamepadAxis
#define SDL_RumbleGamepad sdl_SDL_RumbleGamepad
#define SDL_free sdl_SDL_free
#define SDL_Delay sdl_SDL_Delay
#define SDL_GetPerformanceCounter sdl_SDL_GetPerformanceCounter
#define SDL_GetPerformanceFrequency sdl_SDL_GetPerformanceFrequency

int sdl_load(void);   /* 0: no SDL3.dll, or one without a function above */
