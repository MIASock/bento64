#!/usr/bin/env python3
"""Draws the small shapes of the home screen (assets/images/home_*.png).

Every picture is a grayscale mask: white where the shape is, black where it is not. The menu
gives them their color. Only needs Python itself. Run it again after changing a shape:

    python3 assets/images/make_home_sprites.py
"""

import math
import os
import struct
import zlib

SAMPLES = 8  # Per direction, for smooth edges


def write_png(path, width, height, pixels):
    def chunk(kind, data):
        body = kind + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body))

    rows = b"".join(b"\0" + bytes(pixels[y * width:(y + 1) * width]) for y in range(height))
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 0, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(rows, 9)))
        f.write(chunk(b"IEND", b""))


def draw(name, width, height, inside):
    pixels = []
    for y in range(height):
        for x in range(width):
            hits = sum(
                inside(x + (i + 0.5) / SAMPLES, y + (j + 0.5) / SAMPLES)
                for i in range(SAMPLES) for j in range(SAMPLES))
            pixels.append(round(255 * hits / SAMPLES ** 2))
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "home_%s.png" % name)
    write_png(path, width, height, pixels)


def disc(cx, cy, r):
    return lambda x, y: (x - cx) ** 2 + (y - cy) ** 2 <= r * r


def round_rect(x0, y0, w, h, r):
    def inside(x, y):
        dx = max(x0 + r - x, x - (x0 + w - r), 0)
        dy = max(y0 + r - y, y - (y0 + h - r), 0)
        return x0 <= x <= x0 + w and y0 <= y <= y0 + h and dx * dx + dy * dy <= r * r
    return inside


def line(x0, y0, x1, y1, width):
    """A line with round ends."""
    def inside(x, y):
        dx, dy = x1 - x0, y1 - y0
        t = ((x - x0) * dx + (y - y0) * dy) / (dx * dx + dy * dy)
        t = min(1, max(0, t))
        return math.hypot(x - x0 - t * dx, y - y0 - t * dy) <= width / 2
    return inside


def ring(cx, cy, r, width):
    return lambda x, y: abs(math.hypot(x - cx, y - cy) - r) <= width / 2


def polygon(*points):
    def inside(x, y):
        result = False
        for i, (xa, ya) in enumerate(points):
            xb, yb = points[i - 1]
            if (ya > y) != (yb > y) and x < (xb - xa) * (y - ya) / (yb - ya) + xa:
                result = not result
        return result
    return inside


def star(cx, cy, r):
    return polygon(*[
        (cx + math.cos(i * math.pi / 5 - math.pi / 2) * (r * 0.45 if i % 2 else r),
         cy + math.sin(i * math.pi / 5 - math.pi / 2) * (r * 0.45 if i % 2 else r))
        for i in range(10)])


def any_of(*shapes):
    return lambda x, y: any(shape(x, y) for shape in shapes)


def shadow(size, inset, blur):
    """The soft shadow of a square. It is stretched to the size of a cover."""
    def edge(v):
        # A blurred edge is the integral of a bell curve
        lo = 0.5 * (1 + math.erf((v - inset) / (blur * math.sqrt(2))))
        hi = 0.5 * (1 + math.erf((size - inset - v) / (blur * math.sqrt(2))))
        return lo * hi

    pixels = [round(255 * edge(x + 0.5) * edge(y + 0.5)) for y in range(size) for x in range(size)]
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "home_shadow.png")
    write_png(path, size, size, pixels)


draw("disc44", 44, 44, disc(22, 22, 22))
draw("disc22", 22, 22, disc(11, 11, 11))
draw("pill", 56, 20, round_rect(0, 0, 56, 20, 10))
draw("tab", 48, 34, round_rect(1, 0, 46, 34, 4))
draw("ring", 56, 44, lambda x, y: round_rect(1, 1, 54, 42, 8)(x, y) and not round_rect(4, 4, 48, 36, 5)(x, y))
draw("corner", 12, 12, disc(12, 12, 12))
draw("up", 12, 10, polygon((0, 9.5), (12, 9.5), (6, 0)))
draw("star", 14, 14, star(7, 7.5, 7))

draw("filter", 24, 24, polygon((1.5, 3), (22.5, 3), (14.5, 12.5), (14.5, 19), (9.5, 22), (9.5, 12.5)))

draw("icon_recent", 24, 24, any_of(ring(12, 12, 9.5, 2.5), line(12, 6.5, 12, 12, 2.5), line(12, 12, 16.5, 14.5, 2.5)))
draw("icon_favorites", 24, 24, star(12, 13, 11.5))
draw("icon_files", 24, 24, any_of(round_rect(1, 4, 11, 8, 2), round_rect(1, 7, 22, 14, 2)))
draw("icon_settings", 24, 24, any_of(
    ring(12, 12, 5.8, 3.5),
    *[line(12 + math.cos(i * math.pi / 4) * 7, 12 + math.sin(i * math.pi / 4) * 7,
           12 + math.cos(i * math.pi / 4) * 9.5, 12 + math.sin(i * math.pi / 4) * 9.5, 4) for i in range(8)]))

shadow(48, 8, 3.5)
