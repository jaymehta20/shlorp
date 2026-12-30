"""Makes menubar.svg from dog.svg: only the head, in one colour, bold enough for a menu bar.

Run: python3 menubar.py && python3 png.py menubar.svg ../../shared/dog-menu.png
"""

from pathlib import Path

from png import boxes

here = Path(__file__).resolve().parent
OUTLINE, FUR, INNER_EAR = '#1a201b', '#3d4e52', '#f2a898'


def head(dog):
    """The dark squares of the head, as a set of (x, y)."""
    colours = {
        (column, row): colour
        for x, y, w, h, colour in boxes(dog)
        for column in range(x, x + w)
        for row in range(y, y + h)
    }
    dark = {at for at, colour in colours.items() if colour in (OUTLINE, FUR, INNER_EAR)}
    return {(x, y) for x, y in dark if y < 26 or (y <= 28 and 8 <= x <= 23)}  # no chest


def widen_cheeks(squares):
    """The dark fur along both sides, one square thicker."""
    for y in range(9, 26):
        x = min(x for x, row in squares if row == y)
        while (x, y) in squares and x < 16:
            x += 1
        if x < 9:
            squares |= {(x, y), (31 - x, y)}


def draw_eyes(squares):
    """Solid, with round corners and one light in each."""
    top, bottom = 13, 17
    for left in (9, 19):
        right = left + 3
        eye = {(x, y) for x in range(left, right + 1) for y in range(top, bottom + 1)}
        corners = {(x, y) for x in (left, right) for y in (top, bottom)}
        light = {(left + 1, top + 1)}
        around = range(8, 13) if left == 9 else range(19, 24)
        squares -= {(x, y) for x in around for y in range(top, bottom + 1)}
        squares |= eye - corners - light


squares = head((here / 'dog.svg').read_text())
widen_cheeks(squares)
draw_eyes(squares)
in_order = sorted(squares, key=lambda at: (at[1], at[0]))
path = ''.join(f'M{x} {y + 1}h1v1h-1z' for x, y in in_order)
(here / 'menubar.svg').write_text(
    '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 32 32" shape-rendering="crispEdges">'
    f'<path fill="#000000" d="{path}"/></svg>'
)
