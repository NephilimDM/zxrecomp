"""The chosen game's character walking in the launcher's window (its [walk]: frames the build took from the player's
copy, in the game's exe): where it is and which frame, in the window's pixels, for Main.qml to draw. Once the Tk Big
Picture's walk (launcher_bp.py, gone with the Tk launcher), step for step.

On the buttons' line: walking (Willy), flying above it with a bob (fly: Jetman), hopping along it (jump), only hopping,
still between one hop and the next (hops: the flea), jumping the
game's things on it (props: Willy's plants) or going in at one and out of another (doors: Booty's Jim); or behind the page in the corner right of the facts: swimming across
(swim: the diver), down the diagonals in a zigzag round the game's things (zigzag: Horace, the isometric heroes), or
taking off from its bottom, up and away (takeoff: Travel with Trashman's lorry, drawn from behind).
Positions in the Spectrum's pixels: x from the line's left end (on it), else from the window's top left; drawn at k
window pixels each (whole ones, but fit). Steps at the game's pace (WALK_TIME); the jumps, the flight's bob, the swim
and the zigzag drawn between them too, at every frame of the window."""
import io
import math
import random

from PIL import Image

# the window's places (its design pixels, 1920 x 1080) and the walk's pace
LINE_Y = 1008   # the buttons' line: the characters walk on it (the strip between the shelf's names and it)
CORNER = (1560, 90, 1900, 700)   # the corner right of the facts (the user's): the zigzag goes down it
WALK_STEP, WALK_TIME, WALK_HIGH, WALK_FIT = 2, 0.075, 56, 62   # the walker: the Spectrum's pixels a frame, seconds a
# frame, design px tall at most (the room under the shelf's names: 92 under one line, 62 under two) and with fit
WALK_ROOM = 90   # design px over the line a hop may reach: the room under a name of one line, less 2
TAKEOFF, AWAY = (1650, 640, 1895, 130), 8   # the takeoff: the drawing's middle from here, towards there (the point it vanishes in), in so
# many seconds, to a ninth of its size
WALK_HOP, WALK_JUMP, WALK_LEAP = 12, 36, 18   # frames a hop (jump), one every WALK_JUMP frames; a jump over a prop: as
# long as Manic Miner's (18 frames)
DOOR_AWAY, DOOR_OUT = 8, 6   # frames gone behind a door, then standing at the one he came out of


class Sprite:
    """A game's frames and props at a window's scale: (n, w, h) of the strip, k, the drawings' middles and widest."""
    def __init__(self, g, walk_png, props_png, s):
        spec, strip = g['walk'], Image.open(io.BytesIO(walk_png)).convert('RGBA')
        frames = spec.get('parts') or spec['frames']   # a count for a wireframe walk (Elite's ship: frames = 8)
        n, h = frames if isinstance(frames, int) else len(frames), strip.height
        w = strip.width // n
        tall = h + spec.get('fly', 0) + 2 * bool(spec.get('fly'))
        k = max(1, int(WALK_HIGH * s / tall))
        if spec.get('fit'):   # true: as tall as the room under the names; a number: that tall (design px)
            k = (WALK_FIT if spec['fit'] is True else spec['fit']) * s / tall
        if spec.get('props') and spec.get('jump'):
            need = max(8 if isinstance(p, int) else p['height'] for p in spec['props']) + 5
            most = WALK_ROOM * s / (h + need)
            if k > most:
                k = most if spec.get('fit') else max(1, int(most))
        self.spec, self.n, self.w, self.h, self.k = spec, n, w, h, k
        frames = [strip.crop((i * w, 0, i * w + w, h)) for i in range(n)]
        boxes = [im.getchannel('A').getbbox() or (0, 0, w, h) for im in frames]
        self.centres = ([(b[0] + b[2]) / 2 for b in boxes], [w - (b[0] + b[2]) / 2 for b in boxes])
        self.widest = max(b[2] - b[0] for b in boxes)
        self.props = []   # (left in props.png, its top, width, height, its drawing's box)
        if props_png and spec.get('props'):
            pstrip, x = Image.open(io.BytesIO(props_png)).convert('RGBA'), 0
            for p in spec['props']:
                pw, ph = (8, 8) if isinstance(p, int) else (p['width'] * 8, p['height'])
                im = pstrip.crop((x, pstrip.height - ph, x + pw, pstrip.height))
                self.props.append((x, pstrip.height - ph, pw, ph, im.getchannel('A').getbbox() or (0, 0, pw, ph)))
                x += pw


class Walker:
    """The walk for a window W x H (the 1920 x 1080 design scaled into it, centred): show(g) for the chosen game,
    tick(dt) at every frame; then frame, mirror, x, y (the drawing's top left), z (its feet, for the depth), front
    (on the line, over the page) and obstacles [{x, y, z, prop}] (the props, where they stand)."""
    def __init__(self, W, H):
        self.resize(W, H)
        self.sprite, self.game, self.mode = None, None, None
        self.x = self.y = 0.0
        self.way, self.k_frame, self.t, self.run, self.hop, self.leap, self.due = 1, 0, 0, 0, None, WALK_LEAP, 0.0
        self.flown = 0.0   # seconds of the takeoff
        self.door = None   # frames since he went in at a door (None: walking)
        self.prev = (0.0, 0.0)   # the position before the last step (swim, zigzag: drawn gliding to the next)
        self.scale = 1
        self.obstacles = []

    def resize(self, W, H):
        self.W, self.H = W, H
        self.s = min(W / 1920, H / 1080)
        self.ox, self.oy = (W - 1920 * self.s) / 2, (H - 1080 * self.s) / 2

    def X(self, x):
        return int(self.ox + x * self.s)

    def Y(self, y):
        return int(self.oy + y * self.s)

    # ---- a game's walk ----
    def show(self, g, sprite):
        """The chosen game's walker (sprite None: none). Another game moving the same way carries on from the last
        one's place and way (the user); a new start otherwise."""
        if sprite is None:
            self.sprite, self.game = None, None
            return
        spec, k, w, h = sprite.spec, sprite.k, sprite.w, sprite.h
        mode = next((m for m in ('swim', 'zigzag', 'takeoff') if spec.get(m)), 'line')
        line = mode == 'line'
        if self.game != g['name']:
            self.k_frame, self.flown = 0, 0.0
            if mode == self.mode and self.sprite is not None:
                self.x, self.y = self.x * self.scale / k, self.y * self.scale / k
                if line:
                    self.x = int(self.x)
            else:
                self.way, self.t, self.x, self.y = 1, 0, 0, 0
                self.sprite = sprite
                if spec.get('swim'):
                    self.x, self.y = self.X(CORNER[0]) / k, self.depth()
                elif spec.get('zigzag'):
                    self.zigzag_top()
                    self.way, self.run = random.choice((-1, 1)), random.uniform(40, 120)
        self.sprite, self.game, self.mode, self.scale, self.line = sprite, g['name'], mode, k, line
        self.hop, self.door, self.obstacles = None, None, []
        props = sprite.props
        if line:
            end = (self.X(1824) - self.X(96)) // k - w
            self.x = max(0, min(end, self.x))
            for j, f in enumerate((0.18, 0.39, 0.61, 0.82) if props else ()):
                px, py, pw, ph, box = props[j % len(props)]
                self.obstacles.append({'x': int(end * f), 'y': self.Y(LINE_Y) / k - ph, 'box': box, 'h': ph,
                                       'prop': j % len(props)})
            self.go = 0   # this hop's way (hops): none yet, and not on a prop, wherever the last game's walker was
            for m in self.middles() if spec.get('hops') else ():
                if abs(m - self.x) < spec['over'] / 2:
                    self.x = m - self.way * spec['over'] / 2
        else:
            x0, y0, x1, y1 = CORNER
            self.x = max(self.X(x0) / k, min(self.X(x1) / k - w, self.x))
            self.y = max(self.Y(y0) / k, min(self.Y(y1) / k - h, self.y))
            for j, (fx, fy) in enumerate(((0.28, 0.24), (0.72, 0.44), (0.3, 0.64), (0.7, 0.86))
                                         if props and mode == 'zigzag' else ()):
                px, py, pw, ph, box = props[j % len(props)]
                self.obstacles.append({'x': (self.X(x0) + (self.X(x1) - self.X(x0)) * fx) / k - pw / 2,
                                       'y': (self.Y(y0) + (self.Y(y1) - self.Y(y0)) * fy) / k - ph, 'box': box,
                                       'prop': j % len(props)})
        self.prev, self.due = (self.x, self.y), 0.0

    # ---- the walk, step for step ----
    def count(self):
        return self.sprite.n - self.sprite.spec.get('air', 0)

    def blocked(self, x, y):
        w, h = self.sprite.w, self.sprite.h
        for ob in self.obstacles:
            bx0, by0, bx1, by1 = ob['box']
            if x < ob['x'] + bx1 + 1 and ob['x'] + bx0 - 1 < x + w and y + h * 3 // 4 < ob['y'] + by1 and ob['y'] + by0 < y + h:
                return True
        return False

    def cycle(self, n):
        shifted = self.sprite.spec.get('shifted')
        return n if shifted is True or not shifted else shifted

    def box(self):
        spec, n = self.sprite.spec, self.count()
        frame = self.k_frame % n
        return self.x - (self.way * (frame % self.cycle(n)) * WALK_STEP if spec.get('shifted') else 0), frame

    def depth(self):
        k, h = self.sprite.k, self.sprite.h
        x0, y0, x1, y1 = CORNER
        return random.uniform(self.Y(y0) / k + 6, self.Y(y1) / k - h - 6)

    def zigzag_top(self):
        k, w = self.sprite.k, self.sprite.w
        x0, y0, x1, y1 = CORNER
        self.x, self.y = random.uniform(self.X(x0) / k, self.X(x1) / k - w), self.Y(y0) / k

    def top(self):
        return min(self.sprite.spec['jump'], WALK_ROOM * self.s / self.sprite.k - self.sprite.h)

    def pace(self):
        moves = self.sprite.spec.get('moves')
        return sum(moves) / len(moves) if moves else WALK_STEP * self.sprite.spec.get('speed', 1)

    def leap_pace(self):   # over a prop: leap_speed times as fast (the Dizzy games' somersault: the user, faster)
        return self.pace() * self.sprite.spec.get('leap_speed', 1)

    def leap_for(self, ob):
        top, pace = self.top(), self.leap_pace()
        x0, y0, x1, y1 = ob['box']
        over = (self.sprite.widest + x1 - x0) / pace + 2 + 2 * (pace > WALK_STEP)
        tall = ob['h'] - y0
        return max(WALK_LEAP, min(48, math.ceil(over / math.sqrt(1 - tall / top)) if top > tall else 48))

    def hop_at(self, t):   # (steps into the hop at step t, the hop's length)
        still = self.sprite.spec.get('hops')   # steps between two hops
        if still:
            return t % (still + WALK_HOP) - still, WALK_HOP
        if self.sprite.spec.get('props'):
            return (t - self.hop if self.hop is not None else 0), self.leap
        return t % WALK_JUMP - (WALK_JUMP - WALK_HOP), WALK_HOP

    def lift(self, t):   # over the line at step t (fractional between steps: drawn smoothly), Spectrum pixels
        spec = self.sprite.spec
        if spec.get('fly'):
            return spec['fly'] + 2 * math.sin(t / 6)
        if spec.get('jump'):
            up, hop = self.hop_at(t)
            top = self.top()
            return top * 4 * up * (hop - up) / hop ** 2 if 0 < up < hop else 0
        return 0

    def middles(self):   # where the walker is when its middle is at each prop's
        return [ob['x'] + (ob['box'][0] + ob['box'][2]) / 2 - self.sprite.w / 2 for ob in self.obstacles]

    def aim(self, end):
        """How far the next hop of one that only hops goes (Bugaboo's flea): over the prop before it, its middle there;
        else its share of the way, in hops as even as they come, to where it takes off for the next prop, or to the line's end."""
        spec = self.sprite.spec
        usual, over = WALK_STEP * spec.get('speed', 1) * (WALK_HOP - 1), spec.get('over', 0)
        if (end - self.x if self.way > 0 else self.x) < 1:
            self.way = -self.way
        ahead = min(((m - self.x) * self.way for m in self.middles() if (m - self.x) * self.way > 0), default=None)
        far = (end - self.x if self.way > 0 else self.x) if ahead is None else ahead - over / 2
        return far / max(1, round(far / usual)) if far >= 1 else ahead + over / 2

    def through(self):
        """In at a door when he comes to its middle, out of another a moment later: True while he does not walk."""
        middles = self.middles()
        if self.door is None:
            here = [m for m in middles if 0 < (m - self.x) * self.way <= WALK_STEP]
            if here:
                self.x, self.door = here[0], 0
            return bool(here)
        self.door += 1
        if self.door == DOOR_AWAY:
            self.x, self.k_frame = random.choice([m for m in middles if m != self.x]), 0
        elif self.door == DOOR_AWAY + DOOR_OUT:
            self.door = None
        return True

    def step(self):
        sp = self.sprite
        spec, k, w, h = sp.spec, sp.k, sp.w, sp.h
        n, step = self.count(), WALK_STEP * spec.get('speed', 1)
        self.prev = (self.x, self.y)
        self.t += 1
        if spec.get('props') and spec.get('jump') and self.hop is not None and self.t - self.hop >= self.leap:
            self.hop = None   # the jump over a prop is over
        if spec.get('swim'):
            x0, y0, x1, y1 = CORNER
            if not self.X(x0) / k <= self.x + self.way * step <= self.X(x1) / k - w:
                self.way, self.y = -self.way, self.depth()
                self.prev = (self.x, self.y)   # a new depth: not glided to
            self.x += self.way * step
            self.y += math.sin(self.t / 9) * 0.6
            self.y = max(self.Y(y0) / k, min(self.Y(y1) / k - h, self.y))
            self.k_frame += 1
        elif spec.get('zigzag'):
            x0, y0, x1, y1 = CORNER
            if self.run <= 0:
                self.way, self.run = -self.way, random.uniform(20, 60)
            if not self.X(x0) / k <= self.x + self.way * step <= self.X(x1) / k - w:
                self.way, self.run = -self.way, random.uniform(20, 60)
            down = step / 2
            if self.blocked(self.x + self.way * step, self.y + down):
                other = self.x - self.way * step
                if self.X(x0) / k <= other <= self.X(x1) / k - w and not self.blocked(other, self.y + down):
                    self.way, self.run = -self.way, random.uniform(20, 60)
                else:
                    down = 0
                    if not self.X(x0) / k <= self.x + self.way * step <= self.X(x1) / k - w:
                        self.way = -self.way
            self.x += self.way * step
            self.y += down
            self.k_frame += 1
            self.run -= step
            if (self.y + h) * k > self.Y(y1):   # at the corner's bottom: again from its top
                self.zigzag_top()
                self.prev = (self.x, self.y)
        elif spec.get('doors') and self.through():
            self.prev = (self.x, self.y)
        else:
            if self.obstacles and self.hop is None and spec.get('jump') and not spec.get('hops'):
                box, frame = self.box()
                me = box + sp.centres[0 if self.way > 0 else 1][frame]
                for ob in self.obstacles:
                    mid = ob['x'] + (ob['box'][0] + ob['box'][2]) / 2
                    leap = self.leap_for(ob)
                    if 0 < (mid - me) * self.way <= leap * self.leap_pace() / 2:
                        self.hop, self.leap = self.t, leap
                        break
            end = (self.X(1824) - self.X(96)) // k - w
            if spec.get('hops'):   # its first frame still, its second about to go, the air's in the hop
                up = self.hop_at(self.t)[0]
                self.k_frame = int(up > -5)
                if up == 0:
                    self.go = self.aim(end) / (WALK_HOP - 1)
                self.x = max(0, min(end, self.x + self.way * self.go * (up > 0)))
                self.prev = (self.x, self.y)
                return
            shifted, moves, cyc = spec.get('shifted'), spec.get('moves'), self.cycle(n)
            if moves:
                step = moves[self.k_frame % n]
            if self.hop is not None and spec.get('props'):
                step *= spec.get('leap_speed', 1)
            ahead = self.x + self.way * step * (cyc if shifted else 1)
            if shifted and self.k_frame % cyc or 0 <= ahead <= end:
                self.x += self.way * step
                self.k_frame = (self.k_frame + 1) % n
            else:
                self.way = -self.way
                self.k_frame = self.k_frame // cyc * cyc + cyc - 1 if shifted else 0
                self.x += self.way * (cyc - 1) * step if shifted else 0
            self.prev = (self.x, self.y)   # on the line the steps are the game's: drawn as they are

    def tick(self, dt):
        """dt seconds since the last frame drawn: the steps due, then where to draw it now."""
        if self.sprite is None:
            return None
        sp = self.sprite
        if self.mode == 'takeoff':
            return self.takeoff(dt)
        self.due += dt
        length = WALK_TIME * sp.spec.get('slow', 1)
        if self.due > 1:   # the window was held (a game ran): not a run of steps at once
            self.due = 0
        while self.due >= length:
            self.due -= length
            self.step()
        f = self.due / length   # how far to the next step
        k, n, h = sp.k, self.count(), sp.h
        frame = self.k_frame % n
        if self.line:
            box, frame = self.box()
            lift = self.lift(self.t + f)
            x, y = self.X(96) + box * k, self.Y(LINE_Y) - (h + lift) * k
            if lift > 0 and sp.spec.get('air'):
                frame = n   # its pose in the air; with two, the second coming down (Decathlon's hurdle jump)
                if sp.spec.get('spin'):   # the air frames in turn through the hop (Monty's somersault)
                    up, hop = self.hop_at(self.t + f)
                    frame = n + min(sp.spec['air'] - 1, int(sp.spec['air'] * up / hop))
                elif sp.spec['air'] > 1 and self.lift(self.t + f + 0.05) < lift:
                    frame = n + 1
            if self.door is not None:   # gone, then standing at the other door, facing us (the frame after the walk's)
                return {'frame': n, 'mirror': False, 'alpha': int(self.door >= DOOR_AWAY), 'x': round(x), 'y': round(y), 'z': 0}
            z = 0
        else:
            px, py = self.prev
            gx, gy = px + (self.x - px) * f, py + (self.y - py) * f   # gliding from the last step to the next
            x, y = gx * k, gy * k
            z = (gy + h) * k   # its feet: in front of a prop it is lower down than
        return {'frame': frame, 'mirror': self.way < 0, 'x': round(x), 'y': round(y), 'z': z}

    def takeoff(self, dt):
        """Up and away in the corner: smaller and nearer the point it vanishes in as the distance grows, slowly at first,
        then a moment without it and again."""
        self.flown = (self.flown + min(dt, 0.1)) % (AWAY + 1.5)
        u = min(1, self.flown / AWAY)
        near, (x0, y0, x1, y1) = 1 / (1 + 8 * u ** 1.6), TAKEOFF
        k, zoom = self.sprite.k * near, near
        x, y = x1 + (x0 - x1) * near, y1 + (y0 - y1) * near + 5 * near * math.sin(self.flown * 2.6)
        return {'frame': 0, 'mirror': False, 'zoom': zoom, 'alpha': max(0, min(1, u / 0.08, (1 - u) / 0.15)), 'z': 0,
                'x': self.ox + x * self.s - self.sprite.w * k / 2, 'y': self.oy + y * self.s - self.sprite.h * k / 2}

    def placed(self):
        """The obstacles where they stand, window pixels: [{x, y, z, prop}] (z: their feet, for the depth)."""
        if self.sprite is None:
            return []
        k = self.sprite.k
        return [{'x': round((self.X(96) / k + ob['x'] if self.line else ob['x']) * k), 'y': round(ob['y'] * k),
                 'z': -1 if self.line else (ob['y'] + ob['box'][3]) * k,   # on the line: behind the walker
                 'prop': ob['prop']} for ob in self.obstacles]
