"""The launcher's state and logic behind its window (backend.py): the games (launcher.py's recipes), the settings
(settings.json), each game's state, its pictures (the archives' screens, a gamelist's), options, cheats and .ini,
playing it (and the time played), and the long jobs (a game's build, the games folder's search, every game built
again) in processes of their own (jobs.py). It was the Tk launcher's App (launcher_ui.py), kept without its window
when the Tk launcher went (the user, 2026-12-04: "io abbandonerei il launcher TK").

Settings go to settings.json next to the launcher (or %APPDATA%\\ZX Recomp when that folder is read-only), the screens
into a screens folder beside it: downloaded once from the Spectrum archives ([about] screens in each recipe), so the
player sees each game before choosing a file. A gamelist.xml beside the game's file (Batocera's, RetroBat's:
core.gamelist) gives its pictures instead, and its facts and video."""
import atexit
import datetime
import io
import json
import multiprocessing
import os
import subprocess
import threading
import time
import urllib.parse
import urllib.request

from PIL import Image, ImageChops

import jobs
import launcher as core

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))   # the source tree (the jobs' sys.path)
SCREEN_SOURCES = ('https://zxinfo.dk/media', 'https://worldofspectrum.org')   # the same /pub/sinclair paths on both
# what every game starts with (the menu changes them; a game's options, for that game alone)
DEFAULTS = {'fullscreen': False, 'clash': False, 'bg': False, 'border': 'mini', 'shader': 'Pixel', 'music': 'beeper',
            'bezel': False, 'stereo': False}
# the Bezel option's frames (the user, 2026-12-06): the Bezel Project's, which has no licence to ship them, so each
# player's launcher downloads those of its games with Bezel on (as RetroPie's downloader does), never in the release
BEZELS = ('https://raw.githubusercontent.com/thebezelproject/bezelproject-ZXSpectrum/master/retroarch/overlay/'
          'GameBezels/ZXSpectrum/')
BEZEL_NAMES = {'IK+': 'International Karate+', 'Saboteur!': 'Saboteur', 'Saboteur II': 'Saboteur II - Avenging Angel',
               "Daley Thompson's Decathlon: Day 1": "Daley Thompson's Decathlon",   # one frame for both days
               "Daley Thompson's Decathlon: Day 2": "Daley Thompson's Decathlon",
               'Dizzy': 'Dizzy - The Ultimate Cartoon Adventure', 'Treasure Island Dizzy': 'Dizzy II - Treasure Island Dizzy',
               'Fantasy World Dizzy': 'Dizzy III - Fantasy World Dizzy', 'Tornado Low Level': 'T.L.L. - Tornado Low Level',
               'Horace and the Spiders': 'Horace & the Spiders', 'Bugaboo (The Flea)': 'Bugaboo the Flea'}


def bezel_name(title):
    """The Bezel Project's file of a game: "Atic Atac (Europe).png", "Great Escape, The (Europe).png" (all 42 checked
    against its list, 2026-12-15)."""
    t = BEZEL_NAMES.get(title, title)
    return (t[4:] + ', The' if t.startswith('The ') else t) + ' (Europe).png'


def shader_names(folder):
    """The shaders the runtime lists (video.c scan()): Pixel, then the files in
    folder\\shaders itself. The ini takes the file name, the games show it without extension."""
    base = os.path.join(folder, 'shaders')
    files = [f for f in os.listdir(base) if os.path.splitext(f)[1].lower() in ('.glsl', '.glslp', '.slangp')
             and os.path.isfile(os.path.join(base, f))] if os.path.isdir(base) else []
    return ['Pixel'] + sorted(files, key=str.lower)


def shader_label(name):
    return os.path.splitext(name)[0]


def played_text(s):
    """A game's time played and when it was last started (the game's settings: played seconds, last epoch), or None."""
    if not s.get('last'):
        return None
    secs = s.get('played', 0)
    h, m = divmod(secs // 60, 60)
    total = 'less than a minute' if secs < 60 else f'{h} h {m} min' if h else f'{m} min'
    days = (datetime.date.today() - datetime.date.fromtimestamp(s['last'])).days
    when = ('today' if days <= 0 else 'yesterday' if days == 1 else f'{days} days ago' if days < 7
            else datetime.date.fromtimestamp(s['last']).strftime('%d %b %Y').lstrip('0'))
    return f'{total}  ·  last played {when}'


class Engine:
    def __init__(self):
        self.core = core
        self.games = core.recipes()
        self.out_root = core.GAMES
        core.clean_work(self.out_root)   # work folders a launcher that stopped mid-build (or an older one) left there
        self.settings_file, self.settings = self.load_settings()
        self.running = {}    # game name -> (its process, when it started): its time played is added when it ends
        atexit.register(self.count_played, True)   # the launcher closed first: the time until then
        self.busy = {}       # game name -> last progress line while building
        self.gamelists = {}  # a game's file -> its gamelist.xml entry (core.gamelist), looked up once a session
        self.blanks = {}     # a gamelist picture -> whether it is empty (blank_picture)
        self.cleans = {}     # ... -> whether it is the Spectrum's pixels as they are (clean_picture)
        # the search of the games folder, the builds and Build all again: processes of their own (jobs.py), their
        # messages read by backend.Backend.poll: (kind, game, data)
        self.msgs = multiprocessing.get_context('spawn').Queue()
        self.scanning, self.scan_note, self.rebuilding = False, '', False   # the search: running, how the last went
        self.scan_done, self.scan_total, self.scan_current = 0, 0, None   # its games checked, of, and the one tried
        self.updating = self.scan_after = False   # a rebuild of the games an update changed; then the search
        self.scan_quiet = False   # the search going on is the one at start (scan(quiet=True))

    # ---- settings ----
    def load_settings(self):
        os.makedirs(self.core.HOME, exist_ok=True)
        path = os.path.join(self.core.HOME, 'settings.json')
        try:
            with open(path, 'a'):
                pass
        except OSError:   # read-only launcher folder
            path = os.path.join(os.environ.get('APPDATA') or os.environ.get('XDG_CONFIG_HOME')   # Linux: ~/.config
                                or os.path.join(os.path.expanduser('~'), '.config'), 'ZX Recomp', 'settings.json')
            os.makedirs(os.path.dirname(path), exist_ok=True)
        try:
            with open(path, encoding='utf-8') as f:
                data = json.load(f)
        except (OSError, ValueError):
            data = {}
        data.setdefault('games', {})
        if 'defaults' not in data:   # from before the defaults: every game had fullscreen and clash, False unless switched on
            for s in data['games'].values():
                for k in ('fullscreen', 'clash'):
                    if s.get(k) is False:
                        del s[k]
        data['defaults'] = {**DEFAULTS, **data.get('defaults', {})}
        return path, data

    def save_settings(self):
        with open(self.settings_file, 'w', encoding='utf-8') as f:
            json.dump(self.settings, f, indent=1)

    def gs(self, name):   # the game's own settings: those it has not got follow the defaults
        return self.settings['games'].setdefault(name, {})

    def opt(self, g, key):
        """A setting of the game: its own, else the default (g None: the default)."""
        return (self.gs(g['name']) if g else {}).get(key, self.settings['defaults'][key])

    def set_opt(self, g, key, value):   # g None: the default
        (self.gs(g['name']) if g else self.settings['defaults'])[key] = value
        self.save_settings()
        if key == 'bezel' and value:   # its frame (or every game's, from the menu) downloaded now
            self.fetch_bezels()

    def view(self):   # the shelf's order (sort), kept in settings.json
        v = self.settings.setdefault('view', {})
        v.setdefault('show', 'all')
        v.setdefault('sort', 'title')
        return v

    # ---- game state ----
    def folder(self, game):   # where its exe is: the games folder (an older launcher's: a folder of its own)
        return os.path.dirname(self.exe(game))

    def exe(self, game):
        return self.core.game_exe(self.out_root, game['title'])

    def ready(self, game):
        return os.path.exists(self.exe(game)) and game['name'] not in self.busy

    def busy_text(self, name):
        s = self.busy[name]
        return s if s.startswith('Trying ') else 'Building: ' + s

    def status(self, game):
        """(text, kind) for the game's state: kind 'busy', 'err', 'ok' or 'dim' (its colour)."""
        if game['name'] in self.busy:
            return self.busy_text(game['name']), 'busy'
        err = self.gs(game['name']).get('error')
        if err:
            return err.split('\n')[0], 'err'
        if self.refused(game['name']):
            return 'Its file is no longer supported: add another copy', 'err'
        if self.ready(game):
            return 'Ready to play', 'ok'
        return 'Needs your copy of the game', 'dim'

    # ---- screens (the archives' loading and in-game screens of each game) ----
    def screen_file(self, path):
        """Where the screen at this archive path is kept: named after the path, so a recipe may
        reorder its screens or change one without showing an old file."""
        return os.path.join(os.path.dirname(self.settings_file), 'screens', path.strip('/').replace('/', '_'))

    def gamelist(self, g):
        """The entry of the game's file in a gamelist.xml beside it (Batocera, RetroBat), else the games folder's
        gamelist.xml entry named like the game (a game built from a file kept elsewhere), {} when none."""
        s = self.gs(g['name'])
        path = s.get('source') or s.get('file')
        key = (path or g['name'], self.settings.get('folder'))   # a game without a file: looked up by its own name
        if key not in self.gamelists:   # the folder may be on a network drive: not at every page
            try:
                info = self.core.gamelist(path) if path else {}
                if not info and self.settings.get('folder'):
                    info = self.core.gamelist_by_name(self.settings['folder'], g)
            except OSError:
                info = {}
            self.gamelists[key] = info
        return self.gamelists[key]

    def scraped(self, g, i):   # the gamelist's picture for screen i, unless it has nothing on it
        pics = self.gamelist(g).get('pictures', [])
        p = pics[i] if i < len(pics) else None
        return p if p and not self.blank_picture(p) else None

    def picture(self, g, i):   # the gamelist's picture in screen i's place, or None (then the archive's screen)
        p = self.scraped(g, i)
        if p and not self.clean_picture(p):   # a scaled, smoothed scrape: the archive's screen if it is here (the
            screens = g['about'].get('screens', [])   # user: keep the better one)
            if i < len(screens) and os.path.exists(self.screen_file(screens[i])):
                return None
        return p

    def clean_picture(self, path):
        """A scraped picture as good as the archive's: the Spectrum's pixels as they are (256 x 192 or a whole multiple
        of it, a few colours), not a scaled, smoothed capture (the user's: 640 x 480 with thousands of colours)."""
        if path not in self.cleans:
            try:
                im = Image.open(path)
                w, h = im.size
                cols = im.convert('RGB').getcolors(64)   # None: more than 64
                self.cleans[path] = bool(cols) and w % 256 == 0 and h % 192 == 0 and w // 256 == h // 192
            except OSError:
                self.cleans[path] = False
        return self.cleans[path]

    def blank_picture(self, path):
        """A scraped picture with nothing on it: greys only and almost all black (the user's Sabre Wulf: a black screen
        and two lines). Looked at once a session."""
        if path not in self.blanks:
            try:
                im = Image.open(path).convert('RGB')
                r, g, b = im.split()
                grey = max(ImageChops.difference(r, g).getextrema()[1], ImageChops.difference(g, b).getextrema()[1]) < 24
                lit = sum(im.convert('L').histogram()[41:])   # at full size: a thin line stays thin
                self.blanks[path] = grey and lit < im.width * im.height * 0.05   # Sabre Wulf's: 3 %
            except OSError:
                self.blanks[path] = False   # shown as before: the page says when it cannot be read
        return self.blanks[path]

    def fetch_screens(self):
        """Downloads the screens not on this PC yet, in the background; each one that arrives is drawn where the
        window shows it ('screen' message). Without the internet the games show a placeholder until next time.
        A clean gamelist picture takes a screen's place: that one is not downloaded (one scaled or smoothed: it is, the
        better of the two is shown)."""
        todo = [(g, path) for g in self.games for i, path in enumerate(g['about'].get('screens', []))
                if not (self.scraped(g, i) and self.clean_picture(self.scraped(g, i)))
                and not os.path.exists(self.screen_file(path))]
        if not todo:
            return

        def worker():
            for g, path in todo:
                for base in SCREEN_SOURCES:
                    try:
                        req = urllib.request.Request(base + path, headers={'User-Agent': f'ZX Recomp/{self.core.VERSION}'})
                        with urllib.request.urlopen(req, timeout=10) as r:
                            data = r.read(1 << 20)
                    except (OSError, ValueError):
                        continue
                    if data[:4] != b'GIF8':
                        continue
                    target = self.screen_file(path)
                    os.makedirs(os.path.dirname(target), exist_ok=True)
                    with open(target + '.part', 'wb') as f:
                        f.write(data)
                    os.replace(target + '.part', target)
                    self.msgs.put(('screen', g['name'], None))
                    break
        threading.Thread(target=worker, daemon=True).start()

    def bezel_file(self, g):   # the game's bezel on this PC, a QOI (what the game reads: spectrum.c's --bezel)
        return os.path.join(os.path.dirname(self.settings_file), 'bezels', g['name'] + '.qoi')

    def fetch_bezels(self):
        """The bezels of the games with Bezel on that are not on this PC yet, in the background: downloaded from the
        Bezel Project and made QOIs. Without the internet the game plays without one until next time."""
        todo = [g for g in self.games if self.opt(g, 'bezel') and not os.path.exists(self.bezel_file(g))]
        if not todo:
            return

        def worker():
            for g in todo:
                target = self.bezel_file(g)
                if os.path.exists(target):   # another worker's meanwhile
                    continue
                try:
                    req = urllib.request.Request(BEZELS + urllib.parse.quote(bezel_name(g['title'])),
                                                 headers={'User-Agent': f'ZX Recomp/{self.core.VERSION}'})
                    with urllib.request.urlopen(req, timeout=20) as r:
                        data = r.read(16 << 20)
                    if data[:8] != b'\x89PNG\r\n\x1a\n':
                        continue
                    os.makedirs(os.path.dirname(target), exist_ok=True)
                    Image.open(io.BytesIO(data)).convert('RGBA').save(target + '.part', 'QOI')
                    os.replace(target + '.part', target)
                    self.msgs.put(('bezel', g['name'], None))   # its card's facts made again (Bezel: on)
                except (OSError, ValueError, Image.DecompressionBombError):
                    continue
        threading.Thread(target=worker, daemon=True).start()

    # ---- the long jobs: a process each (jobs.py), so the window keeps its 60 frames a second ----
    def spawn(self, kind, args):
        multiprocessing.get_context('spawn').Process(target=jobs.run, args=(kind, args, self.msgs, ROOT),
                                                     daemon=True).start()

    def start_build(self, g, path):
        name = g['name']
        if name in self.busy:
            return
        self.busy[name] = 'starting'
        self.gs(name).pop('error', None)
        self.spawn('build', (name, path, self.out_root))

    def scan(self, quiet=False):
        """The games folder searched for the games not built yet, each built from the best file of it found there.
        quiet: the search at start, which says nothing when there is nothing to do."""
        folder = self.settings.get('folder')
        if self.scanning or self.rebuilding or not folder:
            return
        if not os.path.isdir(folder):
            self.scan_note = '' if quiet else 'The folder is not there (an unplugged drive?)'
            return
        todo = [g for g in self.games if (not self.ready(g) or self.needs_file(g)) and g['name'] not in self.busy]
        if not todo:
            self.scan_note = '' if quiet else 'Every supported game is already built: nothing to look for.'
            return
        self.scanning, self.scan_note, self.scan_quiet = True, 'Looking for your games...', quiet
        self.scan_done, self.scan_total, self.scan_current = 0, len(todo), None
        rejects = json.loads(json.dumps(self.settings.get('rejects', {})))
        unpack = os.path.join(os.path.dirname(self.settings_file), 'From zip files')
        self.spawn('scan', (folder, todo, self.out_root, unpack, rejects))

    def rebuildable(self):   # the built games whose file is still there: (game, file)
        return [(g, self.gs(g['name'])['file']) for g in self.games
                if self.ready(g) and os.path.isfile(self.gs(g['name']).get('file') or '') and not self.refused(g['name'])]

    def needs_file(self, g):   # an update changed it and its file is refused or gone: the search looks for another one
        s = self.gs(g['name'])
        return self.ready(g) and (self.refused(g['name']) or not os.path.isfile(s.get('file') or '')
                                  and s.get('stamp') != self.core.build_stamp(g['name']))

    def refused(self, name):   # built from a file this version no longer supports
        stamp = self.gs(name).get('refused')
        return bool(stamp) and stamp == self.core.build_stamp(name)

    def rebuild_failed(self, name, error):   # the game built before stays
        self.gs(name)['error'] = error
        if self.core.NOT_SUPPORTED in error:
            self.gs(name)['refused'] = self.core.build_stamp(name)

    def rebuild_all(self):   # every built game made again from its file (the menu's Build every game again)
        self.rebuild([(g['name'], f) for g, f in self.rebuildable() if g['name'] not in self.busy])

    def rebuild(self, todo, updating=False):
        if self.scanning or self.rebuilding or not todo:
            return
        self.rebuilding, self.updating = True, updating
        self.scan_done, self.scan_total, self.scan_current = 0, len(todo), None
        self.spawn('rebuild', (todo, {g['name']: g['title'] for g in self.games}, self.out_root))

    def mark_built(self, name):   # what its exe was made from (launcher.build_stamp): an update that changes it
        self.gs(name)['stamp'] = self.core.build_stamp(name)   # builds it again (update_games)
        self.gs(name).pop('refused', None)

    def outdated(self):   # the built games an update changed (their recipe, the runtime, the translator)
        return [(g['name'], f) for g, f in self.rebuildable()
                if g['name'] not in self.busy and self.gs(g['name']).get('stamp') != self.core.build_stamp(g['name'])]

    def update_games(self):
        """At start (the user, 2026-12-10): the built games an update changed are built again from their files, then
        the games folder is searched for games not built yet (new ones too), as before."""
        todo = self.outdated()
        if todo:
            self.scan_after = bool(self.settings.get('folder'))
            self.rebuild(todo, updating=True)
        elif self.settings.get('folder'):
            self.scan(quiet=True)

    # ---- save states: the game's menu (Save state, F8) writes "<exe name>.stateN" next to the exe, with its picture
    # ".stateN.bmp"; the game's options go on from the one saved last (--load-state N) ----
    STATE_SLOTS = 4

    def states(self, g):   # [(slot, its time (epoch seconds), its picture or None)], the slots saved
        base = os.path.splitext(self.exe(g))[0]
        out = []
        for n in range(1, self.STATE_SLOTS + 1):
            p = f'{base}.state{n}'
            if os.path.exists(p):
                out.append((n, os.path.getmtime(p), p + '.bmp' if os.path.exists(p + '.bmp') else None))
        return out

    # ---- playing ----
    def play(self, g, slot=0):
        self.sync_ini(g)
        written = self.gs(g['name']).setdefault('ini', {})
        for key in self.INI_KEYS:   # the game reads these from its ini and writes them back when switched (bezel:
            v = self.opt(g, key)    # the menu's choice; its frame comes with --bezel)
            written[key] = ('on' if v else 'off') if key in self.INI_ONOFF else v
            self.ini_set(g, key, written[key])
        self.save_settings()
        args = ([self.exe(g)] + (['--fullscreen'] if self.opt(g, 'fullscreen') else [])
                + (['--clash'] if g.get('clash') and self.opt(g, 'clash') else [])
                + (['--bg'] if g.get('backgrounds') and self.opt(g, 'bg') else [])
                + (['--bezel', self.bezel_file(g)] if self.opt(g, 'bezel') and os.path.exists(self.bezel_file(g)) else [])
                + (['--music', self.opt(g, 'music')] if g.get('audio') else [])
                + [x for i, n in enumerate(self.cheat_names(g)) if n in self.cheats_on(g) for x in ('--cheat', str(i))]
                + (['--load-state', str(slot)] if slot else []))   # a save state: the game goes on from it
        env = None
        if core.FROZEN and not core.WINDOWS:   # Linux: the game with the PC's own libraries, not those the release
            env = {k: v for k, v in os.environ.items() if not k.startswith('LD_LIBRARY_PATH')}   # unpacked (PyInstaller
            if 'LD_LIBRARY_PATH_ORIG' in os.environ:                                             # points LD_LIBRARY_PATH
                env['LD_LIBRARY_PATH'] = os.environ['LD_LIBRARY_PATH_ORIG']                      # there, the PC's kept)
        proc = subprocess.Popen(args, cwd=self.folder(g), env=env)   # the window waits for it
        self.gs(g['name'])['last'] = int(time.time())   # last played: when it started (Last played, Recent)
        self.save_settings()
        self.running[g['name']] = (proc, time.monotonic())
        return proc

    def last_played(self, g):   # when it was last started (epoch seconds), 0 never
        return self.settings['games'].get(g['name'], {}).get('last', 0)

    def played(self, g):   # "3 h 20 min  ·  last played yesterday", None if never played
        return played_text(self.settings['games'].get(g['name'], {}))

    def count_played(self, closing=False):
        """The games that ended (closing: all of them, the launcher closing first): their time added to played."""
        done = [n for n, (p, _) in self.running.items() if closing or p.poll() is not None]
        for n in done:
            self.gs(n)['played'] = self.gs(n).get('played', 0) + int(time.monotonic() - self.running.pop(n)[1])
        if done:
            self.save_settings()
        return done

    # ---- options: what a game starts with ----
    def options(self, g):
        """[(name, value shown, change(step))] for the game (g None: what every game starts with): display, sound,
        cheats. An action's value is None: only A does it."""
        rows = []

        def flip(key):
            return lambda step: self.set_opt(g, key, not self.opt(g, key))

        def cycle(key, values):
            def change(step):
                v = self.opt(g, key)
                self.set_opt(g, key, values[(values.index(v) + step) % len(values)] if v in values else values[0])
            return change
        rows.append(('Full screen', 'on' if self.opt(g, 'fullscreen') else 'off', flip('fullscreen')))
        if not g or g.get('clash'):
            rows.append(('Colour clash fix', 'on' if self.opt(g, 'clash') else 'off', flip('clash')))
        if not g or g.get('backgrounds'):
            rows.append(('Background', 'on' if self.opt(g, 'bg') else 'off', flip('bg')))
        rows.append(('Border', self.opt(g, 'border').capitalize(), cycle('border', ['full', 'mini', 'none'])))
        rows.append(('Bezel (full screen)', 'on' if self.opt(g, 'bezel') else 'off', flip('bezel')))
        if not g or g.get('audio') or g.get('ay'):   # beeper, and synth and AY where the game has them
            music = ['beeper'] + (['synth'] if not g or g.get('audio') else []) + (['ay'] if g and g.get('ay') else [])
            rows.append(('Music', 'AY' if self.opt(g, 'music') == 'ay' else self.opt(g, 'music').capitalize(), cycle('music', music)))
        if not g or g.get('stereo'):   # only where it does something (recomp.stereo_of)
            rows.append(('Stereo', 'on' if self.opt(g, 'stereo') else 'off', flip('stereo')))
        rows.append(('Shader', shader_label(self.opt(g, 'shader')), cycle('shader', self.shader_list(g))))
        if g:
            on = self.cheats_on(g)
            for n in self.cheat_names(g):
                rows.append((f'Cheat: {n}', 'on' if n in on else 'off',
                             lambda step, n=n: self.set_cheat(g, n, n not in self.cheats_on(g))))
        return rows

    def shader_list(self, g):   # the shaders the game's folder has (or the release's set), Pixel first
        folder = self.folder(g) if g and os.path.isdir(os.path.join(self.folder(g), 'shaders')) \
            else os.path.dirname(self.core.find('shaders'))
        return shader_names(folder)

    def cheat_names(self, g):
        """The cheats of the release built, in --cheat N's order (in its exe, by the build; an older launcher's
        cheats.txt), else the recipe's (an edition may have fewer: Lunar Jetman's main tape has no Immunity)."""
        text = self.game_file(g, 'CHEATS', 'cheats.txt')
        return [n for n in text.decode('utf-8').splitlines() if n.strip()] if text is not None else g.get('cheats', [])

    def game_file(self, g, resource, file):
        """What the build put in the game's exe (resource), or a file of that name next to it (an older launcher's,
        and the tests'), as bytes; None when neither is there. Not kept: a read takes under a millisecond."""
        data = self.core.read_resource(self.exe(g), resource)
        if data is None and os.path.exists(os.path.join(self.folder(g), file)):
            with open(os.path.join(self.folder(g), file), 'rb') as f:
                data = f.read()
        return data

    def cheats_on(self, g):   # those switched on for the game (by name), that its release has
        names = self.cheat_names(g)
        return [n for n in self.gs(g['name']).get('cheats', []) if n in names]

    def set_cheat(self, g, name, on):
        s = self.gs(g['name'])
        now = [n for n in s.get('cheats', []) if n != name] + ([name] if on else [])
        if now:
            s['cheats'] = now
        else:
            s.pop('cheats', None)
        self.save_settings()

    # ---- the game's .ini, which the game writes too (F6 border, F2 shader) ----
    INI_KEYS = ('border', 'shader', 'bezel', 'clash', 'bg', 'fullscreen', 'music', 'stereo')   # the game keeps these in its ini
    INI_ONOFF = ('bezel', 'clash', 'bg', 'fullscreen', 'stereo')   # on or off there, True or False in the settings

    def sync_ini(self, g):
        """F6 and F2 in the game write its border and shader to its ini, F3, F4, F7 and F11 its colours, background,
        music and full screen, its menu all of them and its bezel (on, off): a value there that the launcher did not
        write becomes the game's own setting."""
        s = self.gs(g['name'])
        written = s.setdefault('ini', {})
        changed = False
        for key in self.INI_KEYS:
            v = self.ini_get(g, key, None)
            default = self.settings['defaults'][key]
            if key in self.INI_ONOFF:
                default = 'on' if default else 'off'
            if v is None or v == written.get(key) or (key not in written and v == default):
                continue
            written[key] = v
            s[key] = v == 'on' if key in self.INI_ONOFF else v
            changed = True
        if changed:
            self.save_settings()

    def ini(self, g):   # "Alien 8.ini" next to its exe (an older launcher's folder: zxrecomp.ini)
        return self.core.beside(self.exe(g), '.ini', 'zxrecomp.ini')

    def ini_get(self, g, key, default):
        """A key=value of the game's .ini (the game writes it too: shader, border)."""
        try:
            with open(self.ini(g), encoding='latin-1') as f:
                for line in f:
                    if line.startswith(key + '='):
                        return line[len(key) + 1:].strip() or default
        except OSError:
            pass
        return default

    def ini_set(self, g, key, value):   # keeps the other keys
        lines = []
        try:
            with open(self.ini(g), encoding='latin-1') as f:
                lines = [l.rstrip('\n') for l in f if l.strip() and not l.startswith(key + '=')]
        except OSError:
            pass
        os.makedirs(self.folder(g), exist_ok=True)
        with open(self.ini(g), 'w', encoding='latin-1') as f:
            f.write(''.join(l + '\n' for l in lines) + f'{key}={value}\n')
