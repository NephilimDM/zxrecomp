"""The launcher's game controller, read through SDL3 (the games' SDL3.dll, the launcher's own copy): backend.py polls
it and hands its presses to Main.qml as the keys'. SDL's audio is started here too, on the main thread as SDL asks:
zxvideo.dll plays the videos' sound through it."""
import ctypes

PAD_BUTTONS = {0: 'a', 1: 'b', 2: 'x', 3: 'y', 4: 'select', 6: 'start', 9: 'lb', 10: 'rb',   # SDL's buttons (by place: 0 the
               11: 'up', 12: 'down', 13: 'left', 14: 'right'}                    # bottom one) -> the window's names
SDL_INIT_AUDIO, SDL_INIT_GAMEPAD = 0x10, 0x2000
STICK_DEAD = 16000   # half the stick's travel, as the games' (spectrum.c); the triggers' too
TRIGGERS = {4: 'lt', 5: 'rt'}   # SDL's axes


class Pad:
    """The first controller connected, any SDL knows (Xbox, PlayStation, Switch, 8BitDo...; its buttons by place: a is
    the bottom one, as the games'): the names of what is held (d-pad and left stick as up/down/left/right, the triggers). No
    controller without SDL3.dll."""
    def __init__(self, core):
        self.dll, self.pad = None, None
        try:
            d = ctypes.CDLL(core.find(core.SDL_LIB, 'third_party/SDL3/' + core.SDL_LIB))
        except (OSError, FileNotFoundError):
            return
        d.SDL_GetGamepads.restype = ctypes.POINTER(ctypes.c_uint32)
        d.SDL_OpenGamepad.restype = ctypes.c_void_p
        d.SDL_GamepadConnected.argtypes = d.SDL_CloseGamepad.argtypes = [ctypes.c_void_p]
        d.SDL_GamepadConnected.restype = d.SDL_GetGamepadButton.restype = d.SDL_Init.restype = ctypes.c_bool
        d.SDL_InitSubSystem.restype = ctypes.c_bool
        d.SDL_GetGamepadButton.argtypes = d.SDL_GetGamepadAxis.argtypes = [ctypes.c_void_p, ctypes.c_int]
        d.SDL_GetGamepadAxis.restype = ctypes.c_int16
        # the launcher's window is Qt's, not SDL's: read always, its presses taken only while it is in front (backend.poll)
        d.SDL_SetHint(b'SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS', b'1')
        # SIGTERM and SIGINT left alone: SDL's own made them a quit event nobody reads, and the launcher stayed on
        # Linux when asked to close (a logout, kill; 2026-12-13, in the VM); main.py's handler quits it instead
        d.SDL_SetHint(b'SDL_NO_SIGNAL_HANDLERS', b'1')
        if d.SDL_Init(SDL_INIT_GAMEPAD):
            d.SDL_SetJoystickEventsEnabled(False)   # nobody reads SDL's events here: held() updates them itself
            d.SDL_SetGamepadEventsEnabled(False)
            self.dll = d
        d.SDL_InitSubSystem(SDL_INIT_AUDIO)   # the videos' sound (zxvideo.dll); none without a sound device: silent

    def held(self):
        d = self.dll
        if not d:
            return set()
        d.SDL_UpdateGamepads()
        if self.pad and not d.SDL_GamepadConnected(self.pad):
            d.SDL_CloseGamepad(self.pad)
            self.pad = None
        if not self.pad:   # the first one connected (unplugged: the next)
            n = ctypes.c_int()
            ids = d.SDL_GetGamepads(ctypes.byref(n))
            if ids and n.value:
                self.pad = d.SDL_OpenGamepad(ids[0])
            d.SDL_free(ids)
            if not self.pad:
                return set()
        out = {name for b, name in PAD_BUTTONS.items() if d.SDL_GetGamepadButton(self.pad, b)}
        out |= {name for axis, name in TRIGGERS.items() if d.SDL_GetGamepadAxis(self.pad, axis) > STICK_DEAD}
        x, y = d.SDL_GetGamepadAxis(self.pad, 0), -d.SDL_GetGamepadAxis(self.pad, 1)   # SDL's y goes down
        if x * x + y * y > STICK_DEAD * STICK_DEAD:
            out.add(('right' if x > 0 else 'left') if abs(x) > abs(y) else ('up' if y > 0 else 'down'))
        return out
