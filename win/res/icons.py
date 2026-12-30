"""Makes ../icons.h: the Phosphor icons of the Mac app as straight lines and beziers.

Direct2D has no parser for SVG paths, and this way every Windows draws them the same.
Run: python3 icons.py
"""

import math
import re
from pathlib import Path

here = Path(__file__).resolve().parent
mac_icons = (here / '../../mac/Sources/Shlorp/Look.swift').read_text()

# In the order of enum Icon in draw.h.
FROM_THE_MAC = ['text', 'link', 'code', 'file', 'search', 'gear', 'check', 'clock', 'laptop', 'phone']
ENTER = (
    'M224,56v96a8,8,0,0,1-8,8H59.31l34.35,34.34a8,8,0,0,1-11.32,11.32l-48-48a8,8,0,0,1,0-11.32'
    'l48-48a8,8,0,0,1,11.32,11.32L59.31,144H208V56a8,8,0,0,1,16,0Z'
)
SPACE = re.compile(r'[\s,]*')
NUMBER = re.compile(r'[\s,]*(-?(?:\d+\.?\d*|\.\d+))')
FLAG = re.compile(r'[\s,]*([01])')  # flags may be glued to the number after them


def path_of(icon):
    return re.search(rf'case {icon} =\s*#"<path d="([^"]+)"/>"#', mac_icons)[1]


def beziers(x0, y0, r, large, sweep, x, y):
    """An SVG arc of a circle as beziers of a quarter turn at most (SVG 1.1, appendix F.6.5)."""
    dx, dy = (x0 - x) / 2, (y0 - y) / 2
    half = math.hypot(dx, dy)
    r = max(r, half)
    side = math.sqrt(max(0, r * r / half**2 - 1)) * (-1 if large == sweep else 1)
    cx, cy = side * dy + (x0 + x) / 2, -side * dx + (y0 + y) / 2
    start = math.atan2(y0 - cy, x0 - cx)
    turn = math.atan2(y - cy, x - cx) - start
    if sweep and turn < 0:
        turn += 2 * math.pi
    if not sweep and turn > 0:
        turn -= 2 * math.pi
    count = max(1, math.ceil(abs(turn) / (math.pi / 2) - 1e-9))
    step = turn / count
    handle = 4 / 3 * math.tan(step / 4)
    for i in range(count):
        a, b = start + step * i, start + step * (i + 1)
        yield (
            cx + r * (math.cos(a) - handle * math.sin(a)),
            cy + r * (math.sin(a) + handle * math.cos(a)),
            cx + r * (math.cos(b) + handle * math.sin(b)),
            cy + r * (math.sin(b) - handle * math.cos(b)),
            cx + r * math.cos(b),
            cy + r * math.sin(b),
        )


def write(command, *numbers):
    return command + ' '.join(f'{n:.2f}'.rstrip('0').rstrip('.') for n in numbers)


def flatten(path):
    """The same path with only M, L, C and Z, all absolute."""
    out = []
    at = 0
    x = y = start_x = start_y = 0
    command = ''

    def number(kind=NUMBER):
        nonlocal at
        found = kind.match(path, at)
        at = found.end()
        return float(found[1])

    while (at := SPACE.match(path, at).end()) < len(path):
        if path[at].isalpha():
            command = path[at]
            at += 1
        # small letters count from where we are
        from_x, from_y = (x, y) if command.islower() else (0, 0)
        match command.upper():
            case 'M':
                x, y = from_x + number(), from_y + number()
                start_x, start_y = x, y
                out.append(write('M', x, y))
                command = 'l' if command == 'm' else 'L'  # what follows without a letter
            case 'L':
                x, y = from_x + number(), from_y + number()
                out.append(write('L', x, y))
            case 'H':
                x = from_x + number()
                out.append(write('L', x, y))
            case 'V':
                y = from_y + number()
                out.append(write('L', x, y))
            case 'C':
                points = [(from_x, from_y)[i % 2] + number() for i in range(6)]
                x, y = points[4:]
                out.append(write('C', *points))
            case 'A':
                radius, _, _ = number(), number(), number()  # circles only
                large, sweep = number(FLAG), number(FLAG)
                end_x, end_y = from_x + number(), from_y + number()
                for curve in beziers(x, y, radius, large, sweep, end_x, end_y):
                    out.append(write('C', *curve))
                x, y = end_x, end_y
            case 'Z':
                out.append('Z')
                x, y = start_x, start_y
            case _:
                raise SystemExit(f'cannot read {command}')
    return ''.join(out)


paths = {icon: path_of(icon) for icon in FROM_THE_MAC} | {'enter': ENTER}
lines = [f'    "{flatten(path)}",  // {icon}\n' for icon, path in paths.items()]
(here / '../icons.h').write_text(
    '// Phosphor, the one icon set. Made by res/icons.py, in the order of enum Icon.\n'
    '// clang-format off\n'
    'static const char *paths[] = {\n' + ''.join(lines) + '};\n'
)
