"""Makes the fonts in ../../pc and the icon of Shlorp.exe, from ../../shared and ../../design.

Run: uv run --with fonttools --with pillow python3 make.py
"""

from pathlib import Path

from fontTools.otlLib.optimize import compact
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer
from PIL import Image

here = Path(__file__).resolve().parent
root = here.parent.parent

FAMILY, STYLE, UNIQUE_NAME, FULL_NAME, POSTSCRIPT_NAME = 1, 2, 3, 4, 6
OTHER_FAMILY_NAMES = (16, 17, 21, 22, 25)
WINDOWS_ENGLISH = (3, 1, 0x409)


def make_font(weight, style):
    """Windows draws fixed weights more reliably than one variable font."""
    font = instancer.instantiateVariableFont(
        TTFont(root / 'shared/GoogleSansFlex.ttf'), {'wght': weight, 'opsz': 16}
    )
    font['OS/2'].usWeightClass = weight
    del font['STAT']  # or Windows calls the family "Shlorp UI 16pt", and does not find it
    names = font['name']
    for name in OTHER_FAMILY_NAMES:  # one family, three weights
        names.removeNames(nameID=name)
    names.setName('Shlorp UI', FAMILY, *WINDOWS_ENGLISH)
    names.setName(style, STYLE, *WINDOWS_ENGLISH)
    names.setName(f'Shlorp UI {weight}', UNIQUE_NAME, *WINDOWS_ENGLISH)
    names.setName(f'Shlorp UI {weight}', FULL_NAME, *WINDOWS_ENGLISH)
    names.setName(f'ShlorpUI-{weight}', POSTSCRIPT_NAME, *WINDOWS_ENGLISH)
    compact(font, 9)
    font.save(root / f'pc/ui-{weight}.ttf')


def make_icon():
    icon = Image.open(root / 'design/icon/icon-1024.png').convert('RGBA')
    icon = icon.crop(icon.getbbox()).resize((256, 256), Image.LANCZOS)
    sizes = [(size, size) for size in (16, 20, 24, 32, 40, 48, 64, 256)]
    icon.save(here / 'shlorp.ico', sizes=sizes)


make_font(400, 'Regular')
make_font(500, 'Medium')
make_font(600, 'SemiBold')
make_icon()
