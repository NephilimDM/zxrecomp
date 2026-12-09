/* zxrecomp: the Windows declarations TinyCC's headers lack (XInput's types: spectrum.c keeps the game
 * controller in its layout; OpenGL 1.1). MSVC uses the SDK headers instead. TinyCC links opengl32 and
 * user32 through .def files made with `tcc -impdef` (build.ps1 -Tcc, the launcher); SDL3.dll is loaded
 * at run time with either compiler (sdlx.h). */
#pragma once
#ifndef __TINYC__
#include <xinput.h>
#include <GL/gl.h>
#else

/* ---- XInput (types only: SDL reads the controller) ---- */
typedef struct { WORD wButtons; BYTE bLeftTrigger, bRightTrigger; SHORT sThumbLX, sThumbLY, sThumbRX, sThumbRY; } XINPUT_GAMEPAD;
typedef struct { DWORD dwPacketNumber; XINPUT_GAMEPAD Gamepad; } XINPUT_STATE;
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
#define XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE 7849
#define XINPUT_GAMEPAD_TRIGGER_THRESHOLD 30

/* ---- OpenGL 1.1 (newer functions come from wglGetProcAddress in video.c) ---- */
#include "gl11.h"

#endif
