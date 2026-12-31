"""The launcher window's Python side: the launcher's logic (launcher.py; engine.py: the games' settings, pictures,
options and starting them) for Main.qml, and its pictures through an image provider.

Pictures (image://zx/...): cover/<name>/<i> (the game's screen i: 0 in-game, 1 its title; the gamelist's picture,
else the archive's), hero/<name> (that screen blurred and dark, the backdrop), stripes/<t>/<h> (the rainbow's four
stripes), glow/<w>/<h> and glowlight/<w>/<h> (the shelf cursor's ring and its light), row/<w>/<h> (the options'
cursor), disc/<d>/<colour> (a button's disc). Drawn once with Pillow (draw.py's shapes), then QML scales them on
the graphics card."""
import atexit
import io
import json
import multiprocessing
import os
import queue
import sys
import threading
import time
import urllib.parse

from PIL import Image, ImageFilter, ImageOps
from PySide6.QtCore import Property, QCoreApplication, QObject, QTimer, Signal, Slot
from PySide6.QtGui import QGuiApplication, QImage
from PySide6.QtQuick import QQuickImageProvider

import draw
import launcher as core
import zxvideo
from engine import Engine
from pad import Pad
from walker import Sprite, Walker

_ZX_FONT = []


def zx_text(text, k, colour, cols):
    """text in the Spectrum's own font (the 48K ROM's at $3D00, as the games' menu writes), k window pixels a
    Spectrum pixel, colour 'rrggbb', wrapped at cols characters (0: one line); lines 10 pixels apart."""
    if not _ZX_FONT:   # the 96 characters, each a 1-bit 8 x 8 picture, made once
        import recomp
        with open(recomp.ROM48, 'rb') as f:
            rom = f.read()
        _ZX_FONT.extend(Image.frombytes('1', (8, 8), rom[0x3D00 + i * 8:0x3D08 + i * 8]) for i in range(96))
    text = text.replace('\u00b7', '-').replace('\u00a3', '`').replace('\u00a9', '\x7f')   # the ROM's pound and copyright
    lines = []
    for para in text.split('\n'):
        line = ''
        for word in para.split(' '):
            if cols and line and len(line) + 1 + len(word) > cols:
                lines.append(line)
                line = word
            else:
                line = f'{line} {word}' if line else word
            while cols and len(line) > cols:   # a word longer than a line
                lines.append(line[:cols])
                line = line[cols:]
        lines.append(line)
    w, h = max(1, max(len(line) for line in lines)) * 8, len(lines) * 10 - 2
    a = Image.new('1', (w, h), 0)
    for row, line in enumerate(lines):
        for col, ch in enumerate(line):
            a.paste(_ZX_FONT[ord(ch) - 32 if 32 <= ord(ch) < 128 else ord('?') - 32], (col * 8, row * 10))
    rgb = tuple(int(colour[i:i + 2], 16) for i in (0, 2, 4))
    im = Image.new('RGBA', (w, h), rgb + (0,))
    im.putalpha(a.convert('L'))
    return im.resize((w * k, h * k), Image.NEAREST)


FILTERS = ('Ready to play', 'Recent', 'Not built yet')   # Not built yet: A chooses the player's copy (the browser)
# the orders of the Tk launcher's games page (its settings' view.sort, shared): then by title; Recent: always by play
SORTS = (('title', 'Title'), ('year', 'Year'), ('publisher', 'Publisher'), ('recent', 'Last played'))   # short: the top bar


def short(path, n=46):   # a path that fits a row: its end, the start cut
    return path if len(path) <= n else '...' + path[-(n - 3):]


def cut(name, n=48):   # a file's name that fits a row: its start and its extension
    return name if len(name) <= n else name[:n - 9] + '...' + name[-6:]


STATUS_COLOURS = {'ok': draw.OK, 'busy': draw.BUSY, 'err': draw.ERR}   # engine.Engine.status's kinds


def qimage(im):
    im = im.convert('RGBA')
    return QImage(im.tobytes('raw', 'RGBA'), im.width, im.height, QImage.Format_RGBA8888).copy()


class Pictures(QQuickImageProvider):
    def __init__(self, backend):
        super().__init__(QQuickImageProvider.Image)
        self.b, self.made = backend, {}

    def requestImage(self, ident, size, requested):   # on a loader thread (Image.asynchronous) or the window's
        if ident.startswith('video/'):   # the video's last picture: a new one at each number, never kept
            im = self.b.video_image
        else:
            im = self.get(ident.split('?')[0])
        if im is None:
            im = QImage(1, 1, QImage.Format_RGBA8888)
            im.fill(0)
        size.setWidth(im.width())
        size.setHeight(im.height())
        return im

    def get(self, ident):
        if ident not in self.made:
            self.made[ident] = self.make(*ident.split('/', 4 if ident.startswith('text/') else -1))
        return self.made[ident]

    def forget(self, name):   # a game's pictures made again at their next look (a screen downloaded)
        for k in [k for k in self.made if f'/{name}/' in k + '/' or k.endswith('/' + name)]:
            del self.made[k]

    def prepare(self, games):
        """Every game's pictures made ahead, in the background: the first look at a game is not a hitch (a backdrop's
        blur took 60 ms in the window's thread)."""
        def work():
            for g in games:
                for ident in (f'cover/{g}/0', f'thumb/{g}/0', f'thumb/{g}/1', f'hero/{g}'):
                    self.get(ident)
        threading.Thread(target=work, daemon=True).start()

    def make(self, kind, *args):
        b = self.b
        if kind == 'text':   # text/<k>/<rrggbb>/<cols>/<the text, URL-encoded>: the Spectrum's font
            return qimage(zx_text(urllib.parse.unquote(args[3]), int(args[0]), args[1], int(args[2])))
        if kind == 'cover':
            c = b.cover(b.by_name[args[0]], int(args[1]))
            return qimage(c) if c is not None else None
        if kind in ('walk', 'props'):   # the strip of the character's frames, or of its props, as the exe holds it
            g = b.by_name[args[0]]
            data = b.app.game_file(g, kind.upper(), kind + '.png')
            return qimage(Image.open(io.BytesIO(data))) if data else None
        if kind == 'thumb':   # the shelf's card: twice its 224 x 168 design pixels, its corners rounded (no effect per card)
            c = b.cover(b.by_name[args[0]], int(args[1]))
            return qimage(draw.with_corners(c.resize((448, 336), Image.LANCZOS), 20)) if c is not None else None
        if kind == 'hero':   # the whole window behind the page, at half its 1920 x 1080 design pixels
            g = b.by_name[args[0]]
            fan = b.fanart(g)
            if fan is not None:   # the gamelist's fanart (the user's choice): lightly blurred, its art still seen
                W, H = 960, 540
                im = ImageOps.fit(fan, (W, H), Image.LANCZOS).filter(ImageFilter.GaussianBlur(4))
                im = Image.composite(im.point(lambda v: int(v * 0.24)), im.point(lambda v: int(v * 0.42)),
                                     Image.linear_gradient('L').rotate(90).resize((W, H)))   # darker right: the text
                im.paste((0, 0, 0), (0, 0, W, H),
                         Image.radial_gradient('L').resize((W, H)).point(lambda v: int(max(0, v - 110) * 0.8)))
                f0 = int(H * 0.56)   # into the background from above the shelf down
                im.paste(Image.new('RGB', (W, H - f0), draw.BG), (0, f0), Image.linear_gradient('L').resize((W, H - f0)))
                return qimage(im)
            c = b.cover(g, 0)
            if c is None:
                return None
            # as Big Picture's: small, blurred, dark, a vignette, its last quarter fading into the background
            w, h = 960, 365   # half of 1920 x 730 design pixels: it is blurred, the card scales it smoothly
            small = c.resize((64, 48), Image.BILINEAR).filter(ImageFilter.GaussianBlur(3)).point(lambda v: int(v * 0.28))
            band = small.crop((0, 48 * 0.14, 64, 48 * 0.14 + 64 * h / w))
            band.paste((0, 0, 0), (0, 0) + band.size,
                       Image.radial_gradient('L').resize(band.size).point(lambda v: int(max(0, v - 90) * 0.9)))
            im = band.resize((w, h), Image.BILINEAR)
            f = h // 4
            im.paste(Image.new('RGB', (w, f), draw.BG), (0, h - f), Image.linear_gradient('L').resize((w, f)))
            whole = Image.new('RGB', (960, 540), draw.BG)   # the window's height: the rest is the background
            whole.paste(im, (0, 0))
            return qimage(whole)
        if kind == 'stripes':
            return qimage(draw.stripes_image(int(args[0]), int(args[1])))
        if kind in ('glow', 'glowlight'):   # the ring dim and at its brightest: QML breathes from one to the other
            w, h, spread = int(args[0]), int(args[1]), int(args[2])
            return qimage(draw.glow_frames(w, h, 10, 4, spread, n=2)[kind == 'glowlight'])
        if kind == 'row':   # the panels' cursor at the window's own pixels (w, h, edge, radius): its edge sharp, not scaled
            return qimage(draw.rainbow_row(int(args[0]), int(args[1]), int(args[3]), int(args[2]), '#2a2a31'))
        if kind == 'disc':
            d = int(args[0])
            return qimage(draw.rounded(d, d, d // 2, '#' + args[1]))
        if kind == 'star':
            return qimage(draw.star(int(args[0]), '#' + args[1]))
        if kind == 'arrow':   # the lit filter's: a solid triangle, 7 x 4 squares of k window pixels; 'up' or 'down'
            k, rgb, up = int(args[0]), tuple(int(args[1][i:i + 2], 16) for i in (0, 2, 4)), args[2] == 'up'
            im = Image.new('RGBA', (7, 4))
            for r in range(4):
                y = r if up else 3 - r
                im.paste(rgb + (255,), (3 - r, y, 4 + r, y + 1))
            return qimage(im.resize((7 * k, 4 * k), Image.NEAREST))
        return None


class Backend(QObject):
    """What Main.qml shows and does: the games on the shelf (the built ones; Recent: those played, the last one first),
    each with what its page shows; play a game (the window waits while it runs); the controller's presses."""
    gamesChanged = Signal()
    playingChanged = Signal()
    pressed = Signal(str)   # a controller's button or direction: as the keys

    def __init__(self):
        super().__init__()
        self.app = Engine()
        self.by_name = {g['name']: g for g in self.app.games}
        self.covers, self.entries = {}, {}   # entries: a game's card for QML, made again only when it changes
        self._filter, self._games = 0, []
        self._start = 0   # --select: the game the shelf opens on
        self.proc, self.playing_title = None, ''
        self.pad, self.held, self.next_repeat, self.wait_release = Pad(core), set(), {}, False
        self.video, self.video_image, self.video_failed, self.video_want = None, None, set(), None
        self.video_lock = threading.Lock()   # the gamelist's video in the large screen
        self.music, self.music_quiet, self.music_ok = None, 0.0, True   # the menu's music (music_ok False: tests)
        self.walker, self.sprites = Walker(1920, 1080), {}   # the chosen game's character; (game, scale) -> Sprite
        self._status, self._progress, self._open, self.pictures, self.pic_version = '', -2, '', None, {}
        self._building = False
        self._wait, self._wait_note, self._note = '', '', ('', 0.0)   # _note: the last search's note, since when
        self._wait_first = ''   # the start's update: how it went, while the search after it goes on under its panel
        self.update_games()
        self.timer = QTimer(self)
        self.timer.timeout.connect(self.poll)
        self.timer.start(16)

    # ---- the games ----
    def cover(self, g, i):   # Big Picture's: the gamelist's picture, else the archive's screen
        key = (g['name'], i)
        if key not in self.covers:
            path = self.app.picture(g, i)
            if not path:
                screens = g['about'].get('screens', [])
                path = self.app.screen_file(screens[i]) if i < len(screens) else None
            try:
                self.covers[key] = Image.open(path).convert('RGB') if path and os.path.exists(path) else None
            except OSError:
                self.covers[key] = None
        return self.covers[key]

    def fanart(self, g):   # the gamelist's fanart as a PIL image, or None (most games have none)
        key = (g['name'], 'fanart')
        if key not in self.covers:
            path = self.app.gamelist(g).get('fanart')
            try:
                self.covers[key] = Image.open(path).convert('RGB') if path else None
            except OSError:
                self.covers[key] = None
        return self.covers[key]

    def shown(self):
        last, games = self.app.last_played, self.app.games
        if self._filter == 1:   # Recent: the games played, the last one first, whatever the order
            return sorted((g for g in games if self.app.ready(g) and last(g)), key=lambda g: -last(g))
        order = {'year': lambda g: str(g['about'].get('year', '')) or '9999',
                 'publisher': lambda g: str(g['about'].get('publisher', '')).lower() or '~',
                 'recent': lambda g: -last(g)}.get(self.sort_key(), lambda g: '')   # never played: at the end
        # the favourites first, in the same order; Not built yet: being built too (its state shows it)
        return sorted((g for g in games if self.app.ready(g) != (self._filter == 2)),
                      key=lambda g: (not self.is_favourite(g), order(g), g['title'].lower()))

    def is_favourite(self, g):
        return bool(self.app.settings['games'].get(g['name'], {}).get('favourite'))

    def sort_key(self):
        key = self.app.view()['sort']
        return key if key in dict(SORTS) else 'title'

    def choose(self, name):
        """--select: the shelf opened on this game (its tile in Recomp Launcher, recomplauncher.json's games): Ready to
        play if it is built, else Not built yet (A: the player's copy). Its index, which the window starts on (startIndex)."""
        g = self.by_name.get(name)
        if not g:   # a game this version has not got: the shelf as always
            return
        self._filter = 0 if self.app.ready(g) else 2
        self.update_games()
        self._start = next((i for i, e in enumerate(self._games) if e['name'] == name), 0)

    @Property(int, constant=True)
    def startIndex(self):
        return self._start

    @Property('QVariantList', notify=gamesChanged)
    def pills(self):
        """The top line's two filters, [text, changeable]: the games shown, their order (Recent: always the last
        played first)."""
        return [[FILTERS[self._filter], True],
                ['by Last played' if self._filter == 1 else 'by ' + dict(SORTS)[self.sort_key()], self._filter != 1]]

    @Slot(int, int, str, result=int)
    def refilter(self, which, step, name):
        """Filter which (0 the games shown, 1 their order) one value on (step 1) or back (-1), round the ends; the
        order kept. The index of the game chosen before in the shelf again, 0 if it is not there now."""
        v = self.app.view()
        if which == 0:
            self._filter = (self._filter + step) % len(FILTERS)
        elif which == 1 and self._filter != 1:
            keys = [k for k, _ in SORTS]
            v['sort'] = keys[(keys.index(self.sort_key()) + step) % len(keys)]
        if which:
            self.app.save_settings()
        self.update_games()
        names = [g['name'] for g in self._games]
        return names.index(name) if name in names else 0

    @Slot(str, result=int)
    def favourite(self, name):
        """SELECT (F2): the game among the favourites, or no longer (the user, 2026-12-29); its index in the shelf now."""
        s = self.app.gs(name)
        if not s.pop('favourite', False):
            s['favourite'] = True
        self.app.save_settings()
        self.update_games([name])
        return next((i for i, e in enumerate(self._games) if e['name'] == name), 0)

    def group(self, g):   # what LT RT jump by, as the shelf is ordered: the favourites, then the title's letter, the year, the publisher; '' by last played
        key = 'recent' if self._filter == 1 else self.sort_key()
        return '' if key == 'recent' else '\u2605' if self.is_favourite(g) else g['title'][:1].upper() if key == 'title' else str(g['about'].get(key, ''))

    @Slot(int, int, result='QVariantList')
    def jump(self, i, step):
        """LT RT from the shelf's game i (the user, 2026-12-28: with 47 games on it, going through them all takes
        long): [the first game of the group before (step -1) or after (1), round the ends, the group's name]; one group
        only (by last played there are none): seven games on, a shelf's width."""
        groups = [self.group(self.by_name[e['name']]) for e in self._games]
        starts = [n for n, t in enumerate(groups) if not n or t.lower() != groups[n - 1].lower()]
        if len(starts) < 2:
            return [max(0, min(len(groups) - 1, i + 7 * step)), '']
        to = starts[(max(k for k, n in enumerate(starts) if n <= i) + step) % len(starts)]
        return [to, groups[to]]

    @Slot(int, str, result=int)
    def letter(self, i, ch):   # a letter typed: the next game after i whose title starts with it, round the end; i if none does
        n = len(self._games)
        return next((k % n for k in range(i + 1, i + n + 1) if self._games[k % n]['title'].upper().startswith(ch)), i)

    def facts(self, g):   # Big Picture's: the settings the game starts with, and its time played
        app, out = self.app, []
        if g.get('clash'):
            out.append(['Colour clash fix', 'on' if app.opt(g, 'clash') else 'off'])
        if g.get('backgrounds'):
            out.append(['Background', 'on' if app.opt(g, 'bg') else 'off'])
        if g.get('audio'):
            out.append(['Music', app.opt(g, 'music')])
        if g.get('stereo'):
            out.append(['Stereo', 'on' if app.opt(g, 'stereo') else 'off'])
        out.append(['Border', app.opt(g, 'border')])
        if app.opt(g, 'bezel'):   # off for most: shown only when on
            out.append(['Bezel', 'on' if os.path.exists(app.bezel_file(g)) else 'on (not downloaded yet)'])
        on = app.cheats_on(g)
        if app.cheat_names(g):
            out.append(['Cheats', ', '.join(on) if on else 'none'])
        if app.played(g):
            out.append(['Played', app.played(g)])
        return out

    def entry(self, g):
        about = g['about']
        text, kind = self.app.status(g)
        v = f'?{self.pic_version.get(g["name"], 0)}'   # a new one when its pictures change (QML keeps them by address)
        title_pic = not about.get('plain_title') and self.cover(g, 1) is not None
        saved = self.app.states(g)   # Continue (X, beside Play): from the slot saved last, its slot and time under it
        slot, when, _ = max(saved, key=lambda s: s[1]) if saved else (0, 0, None)
        return {'name': g['name'], 'title': g['title'], 'favourite': self.is_favourite(g), 'ready': self.app.ready(g), 'busy': g['name'] in self.app.busy,
                'contSlot': slot, 'contWhen': time.strftime('%d %b', time.localtime(when)) if slot else '',   # short: the bar's room
                'who': ', '.join(str(v) for v in (about.get('publisher'), about.get('year')) if v),
                'status': text, 'statusColour': STATUS_COLOURS.get(kind, draw.DIM),
                'blurb': about.get('blurb', ''), 'facts': self.facts(g),
                'cover': f'image://zx/cover/{g["name"]}/0{v}' if self.cover(g, 0) is not None else '',
                'thumb': f'image://zx/thumb/{g["name"]}/{1 if title_pic else 0}{v}' if self.cover(g, 0) is not None else '',
                'hero': f'image://zx/hero/{g["name"]}{v}' if self.cover(g, 0) is not None else ''}

    def update_games(self, changed=()):
        """The shelf's games again; changed: the games whose card is made again (played, options changed): a filter
        only picks among the cards made (a 40 ms hitch when each one read its cheats from its exe again)."""
        for name in changed:
            self.entries.pop(name, None)
        games = self.shown()
        for g in games:
            if g['name'] not in self.entries:
                self.entries[g['name']] = self.entry(g)
        self._games = [self.entries[g['name']] for g in games]
        self.gamesChanged.emit()

    @Property('QVariantList', notify=gamesChanged)
    def games(self):
        return self._games

    @Property(int, notify=gamesChanged)
    def filter(self):
        return self._filter

    @Property(int, notify=gamesChanged)
    def builtCount(self):   # the games ready to play, whatever the filters (none: the window opens on its menu)
        return sum(1 for g in self.app.games if self.app.ready(g))

    # ---- the chosen game's character (walker.py), drawn by Main.qml in the window's pixels ----
    @Slot(int, int)
    def setWindow(self, w, h):
        self.walker.resize(w, h)

    @Slot(str, result='QVariantMap')
    def walkerShow(self, name):
        """The character of the game chosen ('': none): its strip, frame size, k, layer, and its props where they stand."""
        g = self.by_name.get(name)
        sprite = None
        if g and g.get('walk') and self.app.ready(g):
            key = (name, self.walker.s)
            if key not in self.sprites:
                data = self.app.game_file(g, 'WALK', 'walk.png')
                props = self.app.game_file(g, 'PROPS', 'props.png') if g['walk'].get('props') else None
                try:
                    self.sprites[key] = Sprite(g, data, props, self.walker.s) if data else None
                except Exception as e:   # a walk the walker cannot draw: none, not the last game's still walking
                    print(f'walker: {name}: {e!r}', file=sys.stderr)
                    self.sprites[key] = None
            sprite = self.sprites[key]
        self.walker.show(g, sprite)
        if sprite is None:
            return {'src': ''}
        return {'src': f'image://zx/walk/{name}', 'n': sprite.n, 'w': sprite.w, 'h': sprite.h, 'k': sprite.k,
                'smooth': bool(g['walk'].get('smooth')),
                'front': self.walker.line, 'propsSrc': f'image://zx/props/{name}' if sprite.props else '',
                'props': [dict(p, sx=sprite.props[p['prop']][0], sy=sprite.props[p['prop']][1],
                               sw=sprite.props[p['prop']][2], sh=sprite.props[p['prop']][3]) for p in self.walker.placed()]}

    @Slot(float, result='QVariantMap')
    def walkerTick(self, dt):   # at every frame the window draws: where the character is now, and its frame
        return self.walker.tick(dt) or {}

    # ---- the gamelist's video in the large screen's place, once the choice rests (as Big Picture's) ----
    @Slot(str, result=bool)
    def videoStart(self, name):
        """The game's video, opened in the background (a file on a network drive took 40 ms in the window's thread):
        its pictures come once it plays. False: none to play."""
        self.videoStop()
        g = self.by_name.get(name)
        path = self.app.gamelist(g).get('video') if g else None
        if not path or name in self.video_failed or self.proc is not None or self._building:
            return False
        self.video_want = want = object()   # this start, unless another start or a stop comes first

        def work():
            try:
                v = zxvideo.Frames(path, volume=0.5)
            except OSError:   # a damaged file, or another codec: the screen stays
                self.video_failed.add(name)
                return
            with self.video_lock:   # a stop between the check and keeping it would leave it playing unseen
                keep = self.video_want is want
                if keep:
                    self.video = v
            if not keep:   # moved on meanwhile
                v.close()
        threading.Thread(target=work, daemon=True).start()
        return True

    @Slot()
    def videoStop(self):
        with self.video_lock:
            self.video_want, v = None, self.video
            self.video, self.video_image = None, None
        if v:
            v.close()
        self.music_quiet = time.monotonic() + 1.5   # moving on: the next game's video may come (0.8 s), the music after

    # ---- the menu's music (launcher_qml/music.m4a, a loop made by private/scripts/music_loop.py), 2026-12-06 ----
    def update_music(self):
        """Plays while the launcher is only a menu: not while a game runs, nor while a video plays (its sound), nor
        just after one stopped; Menu music off in START's menu: never. zxvideo plays it, again and again.
        shortcut: it starts over each time it comes back (zxvideo has no pause); give zxvideo a pause to resume it"""
        want = (self.music_ok and self.proc is None and self.video is None and self.video_want is None
                and not self._building and time.monotonic() >= self.music_quiet and self.menu_music())
        if want and not self.music:
            try:
                self.music = zxvideo.Frames(core.find('music.m4a', 'launcher_qml/music.m4a'), volume=0.35)
            except (OSError, FileNotFoundError):   # no player, no file: no music, and no asking again
                self.music_ok = False
        elif not want and self.music:
            self.musicStop()

    def menu_music(self):
        """Menu music as chosen in START's menu; not chosen yet: off when the games have Batocera's videos (the user,
        2026-12-06: theirs play in its place), else on. The gamelists are read once (engine.gamelist keeps them)."""
        on = self.app.settings.get('menu_music')
        return on if on is not None else not any(self.app.gamelist(g).get('video') for g in self.app.games)

    @Slot()
    def musicStop(self):   # also as the window closes: its thread stopped before Python goes
        m, self.music = self.music, None
        if m:
            m.close()

    @Slot(result=int)
    def videoFrame(self):   # at every frame drawn: the last picture's number (0 none yet), its QImage made once
        if not self.video:
            return 0
        serial, w, h, data = self.video.frame()
        if serial and (self.video_image is None or self.video_serial != serial):
            self.video_image = QImage(data, w, h, QImage.Format_RGBA8888).copy()
            self.video_serial = serial
        return serial

    # ---- the game's options (Y) and START's menu: engine.Engine.options' rows, and the launcher's own ----
    @Slot(str, result='QVariantList')
    def rows(self, name):
        """name: that game's options (display, sound, cheats); '': START's menu, what every game starts with and the way
        out (not Big Picture at start, nor back to the launcher: this one is both, and there is no other behind it)."""
        g = self.by_name.get(name) if name else None
        app = self.app
        rows = app.options(g)
        if g is not None:   # the game's own: its copy, built again from it, its controls
            f = app.gs(name).get('file')
            rows += [(f'Your copy: {os.path.basename(f) if f else "none yet"}', None, lambda step: self.open(f'browse:file:{name}'))]
            if f and os.path.exists(f) and name not in app.busy:
                rows.append(('Build again from it', None, lambda step: app.start_build(g, f)))
            rows.append(('Controls', None, lambda step: self.open(f'text:controls:{name}')))
        else:   # the launcher's: its music, the games folder, its search, every game again, about, out
            def music(step):
                app.settings['menu_music'] = not self.menu_music()   # chosen: from now on whatever the videos
                app.save_settings()
            rows.append(('Menu music', 'on' if self.menu_music() else 'off', music))
            folder = app.settings.get('folder')
            rows.append((f'Games folder: {short(folder) if folder else "none yet"}', None, lambda step: self.open('browse:folder:')))
            if folder and not (app.scanning or app.rebuilding):
                rows.append(('Search the folder again', None, lambda step: self.wait_for('scan', app.scan)))
            if app.rebuildable() and not (app.scanning or app.rebuilding):
                rows.append(('Build every game again', None, lambda step: self.wait_for('rebuild', app.rebuild_all)))
            rows += [('About ZX Recomp', None, lambda step: self.open('text:about:')),
                     ('Exit to the desktop', None, lambda step: QCoreApplication.quit())]
        self._rows = rows
        return [{'name': r[0], 'value': r[1]} for r in rows]   # value None: an action, A only

    def open(self, what):   # an action that opens another panel in QML: change() hands it on
        self._open = what

    @Slot(str, int, int, result='QVariantMap')
    def change(self, name, i, step):
        """Row i changed (step -1 left, 1 right or A): {rows: the rows again, open: a panel to open ('browse:file:<game>',
        'browse:folder:', 'text:controls:<game>', 'text:about:') or ''}; the games' facts made again."""
        self._open = ''
        self._rows[i][2](step)
        self.update_games([name] if name else list(self.entries))
        return {'rows': self.rows(name), 'open': self._open}

    # ---- the browser: a drive, its folders, the files of a game (its copy) or a folder (the games folder) ----
    @Slot(str, str, result='QVariantMap')
    def browse(self, path, want):
        """The rows of folder path ('': the drives) for want 'file' (folders, then tapes, snapshots, zips) or 'folder'
        (folders, and the folder itself first): {path, rows: [{name, value, kind: up|drive|use|dir|file|none}]}."""
        rows = []
        if not path:
            drives = os.listdrives() if hasattr(os, 'listdrives') else ['/']
            rows = [{'name': d.rstrip('\\'), 'value': None, 'kind': 'drive', 'path': d} for d in drives]
            if os.path.isdir(os.path.expanduser('~')):
                rows.insert(0, {'name': 'Your folder (' + os.path.basename(os.path.expanduser('~')) + ')', 'value': None,
                                'kind': 'dir', 'path': os.path.expanduser('~')})
            return {'path': '', 'rows': rows}
        parent = os.path.dirname(path.rstrip('\\/'))
        rows.append({'name': '.. (up)', 'value': None, 'kind': 'up', 'path': parent if parent != path else ''})
        if want == 'folder':
            rows.append({'name': 'Use this folder', 'value': None, 'kind': 'use', 'path': path})
        try:
            entries = sorted(os.scandir(path), key=lambda e: e.name.lower())
        except OSError as e:
            return {'path': path, 'rows': rows + [{'name': f'Cannot be read: {e.strerror}', 'value': None, 'kind': 'none',
                                                    'path': path}]}
        exts = tuple(core.TAPES) + ('.zip',)
        for e in entries:
            try:
                if e.name.startswith('.') or e.name.startswith('$'):
                    continue
                if e.is_dir():
                    rows.append({'name': cut(e.name + os.sep), 'value': None, 'kind': 'dir', 'path': e.path})
            except OSError:
                continue
        if want == 'file':
            rows += [{'name': cut(e.name), 'value': None, 'kind': 'file', 'path': e.path} for e in entries
                     if e.name.lower().endswith(exts) and e.is_file()]
        return {'path': path, 'rows': rows}

    @Slot(str, str, str)
    def chose(self, want, name, path):   # the browser's choice: a game's copy (it is built), or the games folder (searched)
        app = self.app
        if want == 'file':
            g = self.by_name[name]
            app.gs(name)['file'] = os.path.normpath(path)
            app.gs(name).pop('source', None)
            app.save_settings()
            app.start_build(g, path)
            self.update_games([name])
        else:
            app.settings['folder'] = os.path.normpath(path)
            app.save_settings()
            app.scan_note = ''
            self.wait_for('scan', app.scan)

    @Slot(str, result=str)
    def startDir(self, name):   # where the browser opens: the game's file's folder, else the games folder, else the drives
        f = self.app.gs(name).get('file') if name else None
        for d in (os.path.dirname(f) if f else None, self.app.settings.get('folder')):
            if d and os.path.isdir(d):
                return d
        return ''

    # ---- pages of text: a game's controls, about ZX Recomp ----
    @Slot(str, str, result='QVariantMap')
    def text(self, what, name):
        if what == 'controls':
            g = self.by_name[name]
            lines = list(g['about'].get('controls', [])) + [
                'While playing: Esc, right click or BACK + START on the controller: the menu (shader, colour clash fix, '
                'background, music, rumble, border, full screen, keys, quit). F1: keys and controller. Pause: pause.',
                'Only a controller? BACK opens and closes the Spectrum\'s keyboard on the screen'
                + ('; the left trigger, held, gives the other commands.' if g.get('lt') else '.')]
            return {'title': f'Controls - {g["title"]}', 'lines': lines}
        import PIL
        return {'title': 'About ZX Recomp', 'lines': [
            'ZX Recomp translates the Z80 code of ZX Spectrum games into C and compiles it on your PC: the games run '
            'natively, not in an emulator.',
            f'Version {core.VERSION}. Licence: GNU General Public License version 3.',
            'Included software:',
            'SkoolKit 10.2: loads tapes and snapshots. GPL-3.0-or-later, by Richard Dymond.',
            'TinyCC 0.9.27: compiles the games. LGPL-2.1.',
            'SDL 3.4: the games\' window, sound and controllers, and this one\'s controller and videos\' sound. zlib licence.',
            'librashader 0.12.0: runs RetroArch slang shader presets. MPL-2.0.',
            f'Pillow {PIL.__version__}: the pictures. MIT-CMU licence, by Jeffrey A. Clark and contributors.',
            'Qt 6 and PySide6: this window. LGPL-3.0.',
            'FFmpeg 7.1.1: the gamelist\'s videos (zxvideo.dll: only MP4, H.264, AAC and MP3). LGPL-2.1-or-later.',
            'Python: runs the launcher. PSF licence.',
            'RetroArch shaders: from libretro, their licences in each file.',
            'Loading and in-game screens: downloaded once from the ZX Spectrum archives of ZXInfo (zxinfo.dk) and '
            'World of Spectrum (worldofspectrum.org), and kept on this PC.']}

    # ---- the search, the builds: their state for the line at the bottom ----
    statusChanged = Signal()
    waitChanged = Signal()

    def wait_for(self, kind, start):
        """A search of the games folder or every game built again, started by the player ('scan', 'rebuild'): the
        window waits under a panel until it ends, then shows how it went and OK (the user: nothing to do meanwhile
        but wait). Ended at once (nothing to look for, no folder): its note straight away."""
        start()
        busy = self.app.scanning or self.app.rebuilding
        self._wait, self._wait_note = kind, '' if busy else (self.app.scan_note or 'Nothing to do.')
        self.waitChanged.emit()

    @Slot()
    def start_update(self):
        """At start: the games an update changed built again under the waiting panel (the user, 2026-12-12: the bottom
        line ran over the shelf's names, hard to read), then the search for new games after it under the same panel ("in
        un'unica passata"), then how both went and one OK. Without an update the search at start stays quiet until it
        tries a file (take_messages' check opens the panel then)."""
        self.app.update_games()
        if self.app.updating:
            self._wait, self._wait_note = 'update', ''
            self.waitChanged.emit()

    @Property(str, notify=waitChanged)
    def wait(self):   # '' none, 'scan', 'rebuild', 'update'
        return self._wait

    @Property(str, notify=waitChanged)
    def waitNote(self):   # '' while it works, how it went once it has ended
        return self._wait_note

    @Slot()
    def waitOk(self):   # OK: the panel goes, and its note with it (not again on the bottom line)
        self._wait, self._wait_note, self._wait_first, self.app.scan_note = '', '', '', ''
        self.update_status()
        self.waitChanged.emit()

    @Property(str, notify=statusChanged)
    def status(self):
        return self._status

    @Property(float, notify=statusChanged)
    def progress(self):   # 0-1 of a count, -1 working without one, -2 idle
        return self._progress

    @Property(bool, notify=statusChanged)
    def building(self):   # update_status
        return self._building

    def update_status(self):
        app, title = self.app, {g['name']: g['title'] for g in self.app.games}
        progress = -2
        if app.rebuilding or app.scanning:
            done, total = app.scan_done, app.scan_total
            text = (f'Updating the games to this version: {done} of {total}' if app.updating
                    else f'Building every game again: {done} of {total}' if app.rebuilding
                    else f'Looking for your games: {done} of {total} checked')
            if app.scan_current in app.busy:
                text += f'  -  {title[app.scan_current]}: {app.busy_text(app.scan_current)}'
            progress = done / total if total else -1
        elif app.busy:
            n = next(iter(app.busy))
            text = f'{title[n]}: {app.busy_text(n)}' + (f'  (and {len(app.busy) - 1} more)' if len(app.busy) > 1 else '')
            progress = -1
        else:   # the start-up search's note: 8 s, then the line goes (the characters walk there)
            if app.scan_note != self._note[0]:
                self._note = (app.scan_note, time.time())
            text = app.scan_note if time.time() - self._note[1] < 8 else ''
        # building: a game built, or a search or Build every game again under its panel (between two games too); not the
        # start's quiet search that only reads the files. The menu's music and the video wait (the user, 2026-12-13:
        # "tutto in pausa" while it compiles, the videos too); the characters already go (statusShown)
        building = bool(app.rebuilding or app.busy or (self._wait and not self._wait_note))
        if (text, progress, building) != (self._status, self._progress, self._building):
            self._status, self._progress, self._building = text, progress, building
            self.statusChanged.emit()

    def waited(self, note):   # the search or Build all the panel waits for has ended: how it went, and OK
        if self._wait:
            self._wait_note = note or 'Done.'
            self.waitChanged.emit()

    def take_messages(self):
        """App's workers' messages (App.poll's handling, without its page): the games whose card changed."""
        app, changed = self.app, set()
        while True:
            try:
                kind, name, s = app.msgs.get_nowait()
            except queue.Empty:
                break
            if kind == 'log' and name in app.busy:   # tap2sna's "Writing <a temporary file>": not a path on screen
                line = s.split('\n')[0][:90]
                app.busy[name] = 'Loading the tape...' if line.startswith('Writing ') else line
            elif kind == 'check':
                if app.scanning and app.scan_quiet and not self._wait:   # the search at start builds something: under
                    self._wait, self._wait_note = 'scan', ''              # the panel too, not on the bottom line
                    self.waitChanged.emit()
                app.busy[name] = 'Trying ' + s
                app.scan_current = name
                app.gs(name).pop('error', None)
            elif kind == 'found':
                app.gs(name)['file'], app.gs(name)['source'] = map(os.path.normpath, s)
                app.mark_built(name)
                app.save_settings()
            elif kind == 'error':
                app.gs(name)['error'] = s
                app.save_settings()
            elif kind == 'checked':
                app.busy.pop(name, None)
                app.scan_done += 1
            elif kind == 'rebuild_start':
                app.busy[name] = 'starting'
                app.scan_current = name
            elif kind == 'rebuilt':
                app.busy.pop(name, None)
                if s:
                    app.rebuild_failed(name, s)
                else:
                    app.gs(name).pop('error', None)
                    app.mark_built(name)
                app.save_settings()
                app.scan_done += 1
                self.sprites = {k: v for k, v in self.sprites.items() if k[0] != name}   # its exe's walk: again
            elif kind == 'rebuild_end':
                app.rebuilding, app.scan_note = False, s
                if app.updating:
                    app.updating, app.scan_note = False, s.replace('Built', 'Updated', 1).replace(' again', ' to this version', 1)
                note = app.scan_note
                if app.scan_after:   # the start's update done: now the search for games not built yet
                    app.scan_after = False
                    app.scan(quiet=True)
                if self._wait == 'update' and app.scanning:   # the search goes on under the same panel: one OK at the end
                    self._wait_first = note
                elif self._wait in ('rebuild', 'update'):
                    self.waited(note)
            elif kind == 'scan_end':
                app.scanning = False
                app.scan_note, app.settings['rejects'] = s
                app.save_settings()
                if self._wait == 'scan':
                    self.waited(app.scan_note)
                elif self._wait == 'update':   # the update, then the search: how both went (a search that found nothing
                    found = '' if app.scan_note.startswith('No new supported game') else app.scan_note   # not said)
                    self.waited(' '.join(n for n in (self._wait_first, found) if n) or app.scan_note)
                    self._wait_first = ''
            elif kind == 'done':
                app.busy.pop(name, None)
                if s:
                    app.gs(name)['error'] = s
                else:
                    app.mark_built(name)
                app.save_settings()
                self.sprites = {k: v for k, v in self.sprites.items() if k[0] != name}
            elif kind == 'screen':   # a screen downloaded: its pictures made again
                self.covers = {k: v for k, v in self.covers.items() if k[0] != name}
                self.pictures.forget(name)
                self.pic_version[name] = self.pic_version.get(name, 0) + 1
            if name:
                changed.add(name)
        return changed

    # ---- playing ----

    # ---- playing ----
    @Property(bool, notify=playingChanged)
    def playing(self):
        return self.proc is not None

    @Property(str, notify=playingChanged)
    def playingTitle(self):
        return self.playing_title

    @Slot(str)
    def play(self, name, slot=0):   # slot: a save state's, the game goes on from it
        g = self.by_name[name]
        if not self.app.ready(g) or self.proc is not None:
            return
        self.videoStop()
        self.proc, self.playing_title = self.app.play(g, slot), g['title']
        self.playingChanged.emit()

    @Slot(str)
    def cont(self, name):   # Continue (X): from the slot saved last (the user: on the main screen, beside Play)
        saved = self.app.states(self.by_name[name])
        if saved:
            self.play(name, max(saved, key=lambda s: s[1])[0])

    # ---- the controller, read here; its presses go to QML as the keys' ----
    def poll(self):
        changed = self.take_messages()
        if changed:   # built, being built, failed, a screen: those cards again (a game built joins Ready to play)
            self.update_games(changed)
        self.update_status()
        if self.proc is not None and self.proc.poll() is not None:   # the game is over: back, its keys let go first
            self.proc, self.wait_release = None, True
            self.update_games(self.app.count_played())   # its time played in the facts
            self.playingChanged.emit()
        self.update_music()
        now, held = time.monotonic(), self.pad.held()
        # only while our window is in front: Recomp Launcher's overlay or another program uses the controller then
        # (its guide, the user 2026-12-07); back in front, only the presses made from then on count
        if self.proc is None and QGuiApplication.focusWindow() is not None:
            if self.wait_release:
                self.wait_release = bool(held)
            else:
                for what in held - self.held:   # just pressed
                    self.pressed.emit(what)
                    self.next_repeat[what] = now + 0.35
                for what in held & self.held & {'up', 'down', 'left', 'right', 'lt', 'rt'}:   # held: again and again
                    if now >= self.next_repeat.get(what, now):
                        self.pressed.emit(what)
                        self.next_repeat[what] = now + 0.11
        self.held = held
