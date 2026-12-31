"""Makes GoogleSansFlex.ttf small: Latin letters, and only the weights 400 to 600.

The full font is at github.com/google/fonts, in ofl/googlesansflex.
Run: uv run --with fonttools python3 font.py full.ttf GoogleSansFlex.ttf
"""

import io
import sys

from fontTools import subset
from fontTools.otlLib.optimize import compact
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer

LETTERS = [
    *range(0x20, 0x7F),  # what is on every keyboard
    *range(0xA0, 0x180),  # letters with accents
    *range(0x2010, 0x2027),  # dashes, quotes, dots
    *map(ord, '‰‹›€₹™←↑→↓↵−⌘'),
]
FEATURES = ['kern', 'mark', 'mkmk', 'ccmp', 'locl', 'calt', 'liga', 'tnum', 'case']
AXES = {'wdth': 100, 'slnt': 0, 'ROND': 0, 'opsz': (14, 18, 48), 'wght': (400, 400, 600)}

source, target = sys.argv[1:3]
font = TTFont(source)

options = subset.Options()
options.layout_features = FEATURES
options.name_IDs = ['*']
options.notdef_outline = True
options.hinting = False
subsetter = subset.Subsetter(options)
subsetter.populate(unicodes=LETTERS)
subsetter.subset(font)

# The instancer wants a font that comes from a file.
smaller = io.BytesIO()
font.save(smaller)
smaller.seek(0)
font = instancer.instantiateVariableFont(TTFont(smaller), AXES)
compact(font, 9)  # the same distances between letters, in fewer bytes
font.save(target)
