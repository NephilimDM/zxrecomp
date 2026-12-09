"""A gamelist's video played by zxvideo.dll (Linux: libzxvideo.so; zxvideo/: FFmpeg's own decoders built small, an MP4 file with H.264 and
AAC or MP3, its sound through SDL 3, which the launcher starts: launcher_qml/pad.py), again and again, its pictures
kept in memory for the launcher's window to draw.

    f = Frames(path)    # raises OSError when the file cannot be played (or the DLL is missing)
    f.frame()           # (number, width, height, RGBA bytes) of the last picture; number 0: none yet
    f.position()        # seconds into the file
    f.sound()           # True once its sound plays
    f.close()
"""
import ctypes
import os
import sys

_dll = None


def _lib():
    global _dll
    if _dll is None:
        base = getattr(sys, '_MEIPASS', os.path.dirname(os.path.abspath(__file__)))   # the release exe unpacks it there
        _dll = ctypes.CDLL(os.path.join(base, 'zxvideo.dll' if os.name == 'nt' else 'libzxvideo.so'))
        _dll.zxv_open_frames.argtypes = [ctypes.c_char_p, ctypes.c_float]
        _dll.zxv_open_frames.restype = ctypes.c_void_p
        _dll.zxv_frame.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int, ctypes.POINTER(ctypes.c_int),
                                   ctypes.POINTER(ctypes.c_int)]
        _dll.zxv_position.argtypes = _dll.zxv_sound.argtypes = _dll.zxv_close.argtypes = [ctypes.c_void_p]
        _dll.zxv_position.restype = ctypes.c_double
    return _dll


class Frames:
    def __init__(self, path, volume=0.5):
        self.p = _lib().zxv_open_frames(os.fsencode(path) if os.name != 'nt' else path.encode('utf-8'), volume)
        if not self.p:
            raise OSError(f'{path} cannot be played')
        self.buf, self.serial = None, 0

    def frame(self):
        """(number, width, height, RGBA bytes) of the last picture, copied once each: number 0 until the first."""
        w, h = ctypes.c_int(), ctypes.c_int()
        serial = _lib().zxv_frame(self.p, None, 0, ctypes.byref(w), ctypes.byref(h))
        if serial and serial != self.serial:
            if self.buf is None or len(self.buf) != w.value * h.value * 4:
                self.buf = ctypes.create_string_buffer(w.value * h.value * 4)
            serial = _lib().zxv_frame(self.p, self.buf, len(self.buf), ctypes.byref(w), ctypes.byref(h))
            self.serial = serial
        return self.serial, w.value, h.value, self.buf.raw if self.buf is not None else b''

    def position(self):
        return _lib().zxv_position(self.p) if self.p else None

    def sound(self):
        return bool(self.p and _lib().zxv_sound(self.p))

    def close(self):
        if self.p:
            _lib().zxv_close(self.p)
            self.p = None
