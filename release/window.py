"""Draws what you see when you open Shlorp.dmg: the end of the website, with room for two icons.

Makes window.png and window@2x.png. Run: uv run --with pillow python3 window.py
"""

import sys
from dataclasses import replace
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

here = Path(__file__).resolve().parent
root = here.parent
sys.path.insert(0, str(root / 'site/art'))
from land import DAY, WIDTH, land, rgb  # noqa: E402

SQUARE = 4  # one husky pixel is 4 pixels of a Retina screen, so 2 points: 600 x 480 points
INK = '#1C1B1A'


def put_dog(picture):
    """Behind a drift of snow, high enough to stay in view when Finder shows its bars."""
    dog = Image.open(root / 'shared/dog.png').convert('RGBA')
    picture.alpha_composite(dog, (WIDTH // 2 - 16, 154))
    snow, shade = (*rgb(DAY.snow), 255), (*rgb(DAY.shade), 255)
    for x in range(128, 173):  # the whole collar shows, and only the feet are in the snow
        top = 184 + (x * 7 % 5 < 2) - (12 <= abs(x - 150) <= 16)
        for y in range(top, 192):
            picture.putpixel((x, y), snow)
        if x % 2 == 0 and 134 <= x <= 166:
            picture.putpixel((x, top + 2), shade)


def draw_arrow(draw):
    """In the same squares as the rest."""
    shaft = [(x, y) for x in range(134, 167) for y in (81, 82, 83)]
    head = [(169 - i - t, 82 + side * i) for i in range(9) for t in range(4) for side in (-1, 1)]
    for x, y in shaft + head:
        x, y = x * SQUARE, y * SQUARE
        draw.rectangle([x, y, x + SQUARE - 1, y + SQUARE - 1], INK)


def write_words(draw, words, letter_spacing):
    font = ImageFont.truetype(str(root / 'shared/GoogleSansFlex.ttf'), 60)
    wanted = {'Weight': 600, 'Optical Size': 30}
    axes = [(axis['name'].decode(), axis['default']) for axis in font.get_variation_axes()]
    font.set_variation_by_axes([wanted.get(name, default) for name, default in axes])
    widths = [font.getlength(letter) + letter_spacing for letter in words]
    x = (WIDTH * SQUARE - sum(widths)) / 2
    for letter, width in zip(words, widths):
        draw.text((x, 100), letter, INK, font, 'lm')
        x += width


picture = land(replace(DAY, orb=(262, 34, 9)), height=214, lower=26).convert('RGBA')
put_dog(picture)
size = (WIDTH * SQUARE, picture.height * SQUARE)
picture = picture.convert('RGB').resize(size, Image.NEAREST)
draw = ImageDraw.Draw(picture)
draw_arrow(draw)
write_words(draw, 'Drag Shlorp into Applications', letter_spacing=-1.6)  # as on the website

half = picture.resize((size[0] // 2, size[1] // 2), Image.LANCZOS)
for file, image, scale in (('window.png', half, 1), ('window@2x.png', picture, 2)):
    dpi = (72 * scale, 72 * scale)
    image.quantize(96, dither=0).save(here / file, dpi=dpi, optimize=True)
