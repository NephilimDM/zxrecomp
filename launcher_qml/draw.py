"""The launcher's soft shapes as pictures (Pillow), which backend.py's image provider hands to Main.qml: rounded
rectangles and discs, the rainbow, its slanted stripes, the shelf cursor's glowing ring and the panels' cursor row.
Drawn SS times larger and scaled down, so their curves and slants are smooth. Its colours are the window's."""
import functools
import math

from PIL import Image, ImageChops, ImageColor, ImageDraw, ImageFilter

BG, LINE, TEXT, DIM, OK, BUSY, ERR = '#101012', '#2e2e33', '#ececf0', '#9b9ba4', '#7fd18b', '#e5b25d', '#ee7b7b'
RAINBOW = ('#e8312a', '#f5c518', '#2db84b', '#1fa9e0')   # the Spectrum's stripes: red, yellow, green, cyan
SS = 4


def rounded(w, h, r, fill, outline=None, width=0):
    """An antialiased rounded rectangle as an RGBA picture: r = h // 2 makes a pill, with w = h a disc."""
    im = Image.new('RGBA', (w * SS, h * SS), (0, 0, 0, 0))
    ImageDraw.Draw(im).rounded_rectangle((0, 0, w * SS - 1, h * SS - 1), r * SS, fill=fill, outline=outline,
                                         width=width * SS)
    return im.resize((w, h), Image.LANCZOS)


@functools.lru_cache(maxsize=None)
def corners(w, h, r):   # the alpha that rounds a w x h picture's corners
    return rounded(w, h, r, 'white').getchannel('A')


def with_corners(im, r):
    im = im.convert('RGBA')
    im.putalpha(corners(im.width, im.height, r))
    return im


def star(d, fill):
    """The favourites' star, d wide, on a slightly larger one in the window's dark: it shows on any picture."""
    im = Image.new('RGBA', (d * SS, d * SS), (0, 0, 0, 0))
    for size, colour in ((0.5, BG), (0.39, fill)):
        ImageDraw.Draw(im).polygon([(d * SS * (0.5 + r * math.sin(math.pi * i / 5)), d * SS * (0.53 - r * math.cos(math.pi * i / 5)))
                                    for i in range(10) for r in (size * (0.45 if i % 2 else 1),)], fill=colour)
    return im.resize((d, d), Image.LANCZOS)


def rainbow(w, h):
    """The rainbow's colours across a w x h picture, slanted as its stripes: red at the top left, blue at the bottom
    right (the user: the cursor rainbow, not white)."""
    strip = Image.frombytes('RGB', (len(RAINBOW), 1), bytes(v for c in RAINBOW for v in ImageColor.getrgb(c)))
    strip = strip.resize((w + h, 1), Image.BILINEAR)
    im = Image.new('RGBA', (w, h))
    for y in range(h):
        im.paste(strip.crop((y, 0, y + w, 1)), (0, y))
    return im


def glow_frames(w, h, r, t, spread, n=12):
    """The cursor around a w x h card: a rainbow ring t thick and its light, breathing over n pictures (drawn at
    x - spread)."""
    W, H = w + 2 * spread, h + 2 * spread
    ring = Image.new('L', (W * SS, H * SS), 0)
    ImageDraw.Draw(ring).rounded_rectangle(((spread - t) * SS, (spread - t) * SS, (spread + w + t) * SS - 1,
                                            (spread + h + t) * SS - 1), (r + t) * SS, outline=255, width=t * SS)
    ring = ring.resize((W, H), Image.LANCZOS)
    light = ring.filter(ImageFilter.GaussianBlur(spread / 2.5))
    colours, out = rainbow(W, H), []
    for k in range(n):
        gain = 2.0 + 2.5 * (0.5 - 0.5 * math.cos(2 * math.pi * k / n))   # dim, bright, dim
        im = colours.copy()
        im.putalpha(ImageChops.lighter(ring, light.point(lambda v, g=gain: min(255, int(v * g)))))
        out.append(im)
    return out


def rainbow_row(w, h, r, t, fill):   # the panels' cursor: a rounded row edged in the rainbow
    edge = rainbow(w, h)
    edge.putalpha(rounded(w, h, r, None, 'white', t).getchannel('A'))
    return Image.alpha_composite(rounded(w, h, r, fill), edge)


def stripes_image(t, h):
    """The rainbow's four slanted stripes, each t wide and h high."""
    im = Image.new('RGBA', ((4 * t + h) * SS, h * SS), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    for i, colour in enumerate(RAINBOW):
        x = i * t * SS
        d.polygon([(x, h * SS), (x + t * SS, h * SS), (x + (t + h) * SS, 0), (x + h * SS, 0)], fill=colour)
    return im.resize((4 * t + h, h), Image.LANCZOS)
