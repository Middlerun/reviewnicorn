#!/usr/bin/env python3
"""Draws the app icon: a white unicorn's head with a rainbow horn, between angle brackets, on dark purple.

Writes resources/AppIcon.svg, then from it resources/AppIcon.png (the one the app is built with) and
resources/AppIcon.icns (the macOS app bundle's icon).
The PNG needs rsvg-convert: librsvg2-tools on Fedora, librsvg on Homebrew.

Usage: scripts/make-icon.py        (on a desktop without rsvg-convert, run it in the build container:
       distrobox enter reviewnicorn-build -- scripts/make-icon.py)

To adjust the icon, change the numbers below and run it again.
"""
import math
import shutil
import struct
import subprocess
import sys
import zlib
from pathlib import Path

SIZE = 1024

# Background: a rounded tile, inset from the canvas the way desktop icons are, darker towards the bottom.
TILE = (100, 100, 824, 824)  # x, y, width, height
TILE_RADIUS = 186
TILE_TOP, TILE_BOTTOM = "#5e3697", "#2d1657"
CENTRE = (TILE[0] + TILE[2] / 2, TILE[1] + TILE[3] / 2)

# Angle brackets either side, centred on the tile's height.
BRACKET_WIDTH = 46
BRACKET_HALF_HEIGHT = 140
BRACKETS = [(172, 262), (852, 762)]  # x of the point, x of the ends of the arms

# The head, facing right, designed in a 400 x 400 box with y pointing down, and drawn this many times larger.
HEAD_SCALE = 1.16
HEAD_START = (96, 400)  # base of the neck, at the back
# Each step is a line to a point, or a curve as (control 1, control 2, end).
HEAD = [
    ((70, 372), (74, 338), (104, 318)),    # mane lock 1
    ((66, 296), (68, 258), (100, 238)),    # mane lock 2
    ((70, 214), (84, 176), (128, 160)),    # mane lock 3
    ((112, 132), (140, 112), (180, 112)),  # mane up to the poll
    (190, 40),                             # ear tip
    ((214, 60), (228, 84), (232, 108)),    # ear, front edge
    ((262, 122), (286, 152), (300, 190)),  # forehead
    ((318, 232), (352, 262), (368, 300)),  # nose bridge
    ((384, 326), (376, 352), (350, 356)),  # nose
    ((330, 360), (310, 354), (296, 340)),  # lips and chin
    ((280, 326), (262, 318), (246, 318)),  # jaw
    ((236, 340), (240, 374), (250, 400)),  # throat
]
# Eye and nostril, cut out in a background colour: centre x, centre y, radius x, radius y.
HOLES = [(273, 209, 11, 13), (351.5, 325, 5.5, 7)]
HOLE_COLOUR = "#432374"

# Horn: a long spike from the forehead, striped across its length from base to tip.
HORN_BASE_A, HORN_BASE_B, HORN_TIP = (226, 104), (272, 138), (348, -34)
RAINBOW = ["#f55b56", "#fda53b", "#fedc50", "#62ce79", "#48a7f5", "#af7cef"]

# Where the head goes. The centre of the head's own area is put on this point; the horn doesn't count,
# because the head carries the visual weight, so the horn sticks up from a head that looks centred.
# It sits a little below the tile's centre: dead centre looks too high, since the horn adds some weight above.
HEAD_DROP = 30
HEAD_CENTRE = (CENTRE[0], CENTRE[1] + HEAD_DROP)


def number(value):
    return f"{value:.2f}".rstrip("0").rstrip(".")


def head_outline(steps_per_curve=48):
    """The head's outline as a many-sided polygon, for measuring."""
    points = [HEAD_START]
    current = HEAD_START
    for step in HEAD:
        if isinstance(step[0], tuple):
            c1, c2, end = step
            for i in range(1, steps_per_curve + 1):
                t = i / steps_per_curve
                a, b, c, d = (1 - t) ** 3, 3 * (1 - t) ** 2 * t, 3 * (1 - t) * t * t, t ** 3
                points.append((a * current[0] + b * c1[0] + c * c2[0] + d * end[0],
                               a * current[1] + b * c1[1] + c * c2[1] + d * end[1]))
            current = end
        else:
            points.append(step)
            current = step
    return points


def centre_of_area(points):
    area = cx = cy = 0.0
    for (x0, y0), (x1, y1) in zip(points, points[1:] + points[:1]):
        cross = x0 * y1 - x1 * y0
        area += cross
        cx += (x0 + x1) * cross
        cy += (y0 + y1) * cross
    return cx / (3 * area), cy / (3 * area)


def svg():
    head_path = f"M{number(HEAD_START[0])} {number(HEAD_START[1])}"
    for step in HEAD:
        if isinstance(step[0], tuple):
            head_path += " C" + " ".join(f"{number(x)} {number(y)}" for x, y in step)
        else:
            head_path += f" L{number(step[0])} {number(step[1])}"
    head_path += " Z"

    middle = centre_of_area(head_outline())
    shift = (HEAD_CENTRE[0] - HEAD_SCALE * middle[0], HEAD_CENTRE[1] - HEAD_SCALE * middle[1])

    # Bands run across the horn's axis. Each starts a little early, under the one before, so no gap shows between them.
    base = ((HORN_BASE_A[0] + HORN_BASE_B[0]) / 2, (HORN_BASE_A[1] + HORN_BASE_B[1]) / 2)
    axis = (HORN_TIP[0] - base[0], HORN_TIP[1] - base[1])
    band = math.hypot(*axis) / len(RAINBOW)
    bands = "\n".join(
        f'        <rect x="{number(i * band - 12)}" y="-80" width="{number(band + 13)}" height="160" fill="{colour}"/>'
        for i, colour in enumerate(RAINBOW))

    holes = "\n".join(
        f'    <ellipse cx="{number(x)}" cy="{number(y)}" rx="{number(rx)}" ry="{number(ry)}" fill="{HOLE_COLOUR}"/>'
        for x, y, rx, ry in HOLES)
    brackets = "\n".join(
        f'    <path d="M{arm} {number(CENTRE[1] - BRACKET_HALF_HEIGHT)} L{point} {number(CENTRE[1])} L{arm} {number(CENTRE[1] + BRACKET_HALF_HEIGHT)}"/>'
        for point, arm in BRACKETS)
    horn = " ".join(f"{number(x)} {number(y)}" for x, y in (HORN_BASE_A, HORN_TIP, HORN_BASE_B))

    return f'''<?xml version="1.0" encoding="UTF-8"?>
<!-- Made by scripts/make-icon.py: change the numbers there, not here. -->
<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {SIZE} {SIZE}" width="{SIZE}" height="{SIZE}">
  <defs>
    <linearGradient id="tile" gradientUnits="userSpaceOnUse" x1="0" y1="{TILE[1]}" x2="0" y2="{TILE[1] + TILE[3]}">
      <stop offset="0" stop-color="{TILE_TOP}"/>
      <stop offset="1" stop-color="{TILE_BOTTOM}"/>
    </linearGradient>
    <clipPath id="horn">
      <polygon points="{horn}"/>
    </clipPath>
  </defs>
  <rect x="{TILE[0]}" y="{TILE[1]}" width="{TILE[2]}" height="{TILE[3]}" rx="{TILE_RADIUS}" fill="url(#tile)"/>
  <g fill="none" stroke="#ffffff" stroke-width="{BRACKET_WIDTH}" stroke-linecap="round" stroke-linejoin="round">
{brackets}
  </g>
  <g transform="translate({number(shift[0])} {number(shift[1])}) scale({HEAD_SCALE})">
    <path fill="#ffffff" d="{head_path}"/>
{holes}
    <g clip-path="url(#horn)">
      <g transform="translate({number(base[0])} {number(base[1])}) rotate({math.degrees(math.atan2(axis[1], axis[0])):.3f})">
{bands}
      </g>
    </g>
  </g>
</svg>
'''


def main():
    resources = Path(__file__).resolve().parent.parent / "resources"
    vector = resources / "AppIcon.svg"
    vector.write_text(svg())
    print(f"Wrote {vector}")
    if not shutil.which("rsvg-convert"):
        sys.exit("rsvg-convert isn't installed, so AppIcon.png was left as it was.")
    picture = resources / "AppIcon.png"
    subprocess.run(["rsvg-convert", "-w", str(SIZE), "-h", str(SIZE), str(vector), "-o", str(picture)], check=True)
    print(f"Wrote {picture}")
    bundle = resources / "AppIcon.icns"
    bundle.write_bytes(icns(vector))
    print(f"Wrote {bundle}")


# The modern macOS icon chunks, each a PNG of the given pixel size. The 16x16, 32x32 and 64x64
# points are covered by the retina chunks; PNG data is not valid for the old icp4/icp5/icp6 keys on
# macOS 10.15 and later, which scramble them, so those are written as RGB plus an alpha mask instead.
ICNS_SIZES = [("ic07", 128), ("ic08", 256), ("ic09", 512), ("ic10", 1024),
              ("ic11", 32), ("ic12", 64), ("ic13", 256), ("ic14", 512)]


def png_rgba(data):
    """Decodes the 8-bit RGBA non-interlaced PNGs rsvg-convert writes, as rows of (r, g, b, a)."""
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG")
    offset, idat, width, height = 8, [], 0, 0
    while offset < len(data):
        length = struct.unpack(">I", data[offset:offset + 4])[0]
        kind = data[offset + 4:offset + 8]
        payload = data[offset + 8:offset + 8 + length]
        if kind == b"IHDR":
            width, height, depth, color, _, _, interlace = struct.unpack(">IIBBBBB", payload)
            if (depth, color, interlace) != (8, 6, 0):
                raise ValueError("expected an 8-bit non-interlaced RGBA PNG")
        elif kind == b"IDAT":
            idat.append(payload)
        elif kind == b"IEND":
            break
        offset += 12 + length
    raw = zlib.decompress(b"".join(idat))
    stride = width * 4
    rows, previous, offset = [], bytearray(stride), 0
    for _ in range(height):
        filter_type = raw[offset]
        offset += 1
        row = bytearray(raw[offset:offset + stride])
        offset += stride
        for i in range(stride):
            left = row[i - 4] if i >= 4 else 0
            up = previous[i]
            upper_left = previous[i - 4] if i >= 4 else 0
            if filter_type == 1:
                row[i] = (row[i] + left) & 0xff
            elif filter_type == 2:
                row[i] = (row[i] + up) & 0xff
            elif filter_type == 3:
                row[i] = (row[i] + ((left + up) >> 1)) & 0xff
            elif filter_type == 4:
                p = left + up - upper_left
                pa, pb, pc = abs(p - left), abs(p - up), abs(p - upper_left)
                predictor = left if pa <= pb and pa <= pc else up if pb <= pc else upper_left
                row[i] = (row[i] + predictor) & 0xff
        rows.append(bytes(row))
        previous = row
    return width, height, rows


def packbits_rle(data):
    """The run-length coding the old 32-bit icon types use, one channel at a time."""
    out = bytearray()
    i = 0
    while i < len(data):
        run = 1
        while i + run < len(data) and data[i + run] == data[i] and run < 130:
            run += 1
        if run >= 3:
            out.extend((125 + run, data[i]))
            i += run
            continue
        end = i
        while end < len(data) and end - i < 128:
            if end + 2 < len(data) and data[end] == data[end + 1] == data[end + 2]:
                break
            end += 1
        count = max(1, end - i)
        out.append(count - 1)
        out.extend(data[i:i + count])
        i += count
    return bytes(out)


def legacy_icons(vector):
    """24-bit RGB icons with 8-bit alpha masks for 16x16 and 32x32, which older macOS uses."""
    entries = []
    for size, rgb_type, mask_type in [(16, "is32", "s8mk"), (32, "il32", "l8mk")]:
        png = subprocess.run(["rsvg-convert", "-w", str(size), "-h", str(size), str(vector)], check=True, capture_output=True).stdout
        width, height, rows = png_rgba(png)
        if (width, height) != (size, size):
            raise ValueError("unexpected PNG dimensions")
        rgb = b"".join(packbits_rle(bytes(row[i + channel] for row in rows for i in range(0, len(row), 4))) for channel in range(3))
        alpha = bytes(row[i + 3] for row in rows for i in range(0, len(row), 4))
        entries.append((rgb_type, rgb))
        entries.append((mask_type, alpha))
    return entries


def icns(vector):
    """The macOS icon file, AppIcon.icns: the icon at every size macOS asks for."""
    pictures = {}
    # The tile already sits inside its canvas with the margin the Dock and Finder expect.
    for size in sorted({size for _, size in ICNS_SIZES}):
        pictures[size] = subprocess.run(["rsvg-convert", "-w", str(size), "-h", str(size), str(vector)], check=True, capture_output=True).stdout
    chunks = legacy_icons(vector) + [(name, pictures[size]) for name, size in ICNS_SIZES]
    entries = b"".join(name.encode() + struct.pack(">I", len(data) + 8) + data for name, data in chunks)
    return b"icns" + struct.pack(">I", len(entries) + 8) + entries


if __name__ == "__main__":
    main()
