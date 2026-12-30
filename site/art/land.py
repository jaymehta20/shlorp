"""Draws the pixel landscape behind the demos, one husky pixel to a square.

Run: uv run --with pillow python3 land.py
"""

import math
import os
import random
from dataclasses import dataclass
from pathlib import Path

from PIL import Image

WIDTH = 300
# Two colours mix by turning on more and more of these squares.
PATTERN = [[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]


@dataclass
class Light:
    """The colours of one moment of the day, and what stands in the sky."""

    sky: list  # from the top down
    orb: tuple  # the sun or the moon: x, y, radius
    orb_colour: str
    far: str
    far_snow: str
    middle: str
    trees: str
    near_trees: str
    snow: str
    shade: str
    stars: int = 0
    seed: int = 4


DAY = Light(
    sky=['5aa9e0', '86c2ea', 'b4dbf1', 'dcecee', 'f7ecd8'],
    orb=(228, 57, 9),
    orb_colour='fffaf0',
    far='7f9fc0',
    far_snow='f8fbff',
    middle='5f83a6',
    trees='2f5a5e',
    near_trees='1d3f47',
    snow='ffffff',
    shade='d6e6f2',
)
DUSK = Light(
    sky=['3b3f7c', '6a5597', 'a8709f', 'e09a94', 'f8cf9f'],
    orb=(92, 92, 10),
    orb_colour='fff0c8',
    far='5a4c80',
    far_snow='f3c9c4',
    middle='473f70',
    trees='272a50',
    near_trees='191b38',
    snow='d9cfe8',
    shade='a79fca',
    stars=18,
    seed=11,
)
NIGHT = Light(
    sky=['0b1230', '131e47', '1d2d5e', '2c4275', '45608f'],
    orb=(222, 78, 8),
    orb_colour='f3f1dc',
    far='24345f',
    far_snow='a9bfe2',
    middle='1a2850',
    trees='0e1733',
    near_trees='080e22',
    snow='8ea6cf',
    shade='6680b0',
    stars=90,
    seed=21,
)


def rgb(colour):
    return tuple(bytes.fromhex(colour))


def ridge(seed, base, height, roughness):
    """The top of a row of mountains: halve every piece and move its middle a bit."""
    dice = random.Random(seed)
    points = [0.5, 0.5]
    wobble = 1.0
    while len(points) < WIDTH + 2:
        finer = []
        for a, b in zip(points, points[1:]):
            finer += [a, (a + b) / 2 + (dice.random() - 0.5) * wobble]
        points = finer + [points[-1]]
        wobble *= roughness
    return [base - height * (point - 0.5) for point in points[:WIDTH]]


class Painter:
    def __init__(self, light, height, lower):
        self.light = light
        self.height = height
        self.lower = lower  # everything but the sky this much further down
        self.image = Image.new('RGB', (WIDTH, height + lower))
        self.pixels = self.image.load()

    def dot(self, x, y, colour):
        self.pixels[x, y + self.lower] = colour

    def sky(self):
        colours = [rgb(c) for c in self.light.sky]
        bands = len(colours) - 1
        for y in range(self.height):
            place = min(0.9999, y / (self.height * 0.74)) * bands
            band = int(place)
            for x in range(WIDTH):
                next_one = (place - band) * 16 > PATTERN[y % 4][x % 4] + 0.5
                self.pixels[x, y] = colours[band + next_one]
        dice = random.Random(9)
        for _ in range(self.light.stars):
            x, y = dice.randrange(WIDTH), int(dice.random() ** 1.5 * self.height * 0.5)
            colour = rgb('ffffff' if dice.random() < 0.35 else '9fb4e6')
            if y < 58:  # the page has small words below that
                self.pixels[x, y] = colour

    def orb(self):
        middle_x, middle_y, radius = self.light.orb
        for y in range(middle_y - radius, middle_y + radius + 1):
            for x in range(middle_x - radius, middle_x + radius + 1):
                distance = (x - middle_x) ** 2 + (y - middle_y) ** 2
                if distance <= radius * radius + radius * 0.6:
                    self.dot(x, y, rgb(self.light.orb_colour))

    def mountains(self, tops, colour, snow_depth):
        rock, snow = rgb(colour), rgb(self.light.far_snow)
        for x in range(WIDTH):
            top = int(tops[x])
            slope = tops[min(WIDTH - 1, x + 3)] - tops[max(0, x - 3)]
            sunny = 1.15 if slope < 0 else 0.5
            high = max(0, (140 - top) / 75)
            ragged = 2 * math.sin(x * 1.7) + 1.4 * math.sin(x * 0.6)
            snow_line = snow_depth * sunny * high + ragged
            for y in range(max(0, top), self.height):
                self.dot(x, y, snow if y - top < snow_line else rock)

    def pine(self, x, foot, height, colour, light_colour):
        dark, light = rgb(colour), rgb(light_colour)
        for row in range(height):
            y = foot - height + row
            half = (row % 4) * 0.55 + row * 0.27
            for i in range(-int(half), int(half) + 1):
                if not (0 <= x + i < WIDTH and 0 <= y < self.height):
                    continue
                on_branch = row % 4 == 3 and i < 0 and abs(i) > half - 2.2
                self.dot(x + i, y, light if on_branch or row < 2 else dark)
        for y in range(foot, min(foot + 3, self.height)):  # the trunk
            if 0 <= x < WIDTH:
                self.dot(x, y, dark)

    def ground(self, tops):
        snow, shade = rgb(self.light.snow), rgb(self.light.shade)
        for x in range(WIDTH):
            for y in range(int(tops[x]), self.height):
                depth = (y - tops[x]) / 42 + 0.22 * math.sin(x / 21 + y / 9)
                in_shade = depth * 16 > PATTERN[y % 4][x % 4] + 6
                self.dot(x, y, shade if in_shade else snow)


def land(light, height=190, lower=0):
    painter = Painter(light, height, lower)
    painter.sky()
    painter.orb()
    painter.mountains(ridge(light.seed, 96, 76, 0.56), light.far, 17)
    painter.mountains(ridge(light.seed + 7, 120, 46, 0.55), light.middle, 4)

    ground = [150 + 7 * math.sin(x / 38 + 1) + 3 * math.sin(x / 15) for x in range(WIDTH)]
    dice = random.Random(light.seed + 3)
    for x in range(-2, WIDTH, 3):
        if dice.random() < 0.78:
            foot = int(ground[max(0, min(WIDTH - 1, x))]) + 2
            at = x + dice.randrange(3)
            painter.pine(at, foot, dice.randrange(11, 24), light.trees, light.middle)
    painter.ground(ground)
    for x, tall in ((14, 46), (28, 34), (278, 52), (262, 33), (291, 38), (3, 30)):
        painter.pine(x, int(ground[x]) + 16, tall, light.near_trees, light.snow)
    return painter.image


if __name__ == '__main__':
    public = Path(__file__).resolve().parent.parent / 'public'
    for name, light in (('day', DAY), ('dusk', DUSK), ('night', NIGHT)):
        file = public / f'{name}.png'
        land(light).quantize(64, dither=0).save(file, optimize=True)
        print(name, os.path.getsize(file))
