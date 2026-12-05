#!/usr/bin/env python3
"""The Project Horizons emblem, drawn from the numbers below, and every icon made of it.

The leaf of assets/icons/roundedIcon.png on its blue tile, from that picture's own SVG drawing. The menus
draw the same shapes (theme_emblem, runtime/src/ui/theme.cpp), from runtime/src/ui/emblem.inc, which this writes.

The icons come from assets/icons/roundedIcon.png and circularIcon.png (draw); the shapes below still make the
logo SVGs and emblem.inc.

Writes assets/projecthorizons.png (Linux, Discord Rich Presence), .ico (Windows, assets/projecthorizons.rc), .icns (macOS,
ProjectHorizons.app), assets/logo.svg and logo-dark.svg (README.md), runtime/src/app_icon_rgba.inc (the windows' icon,
app_icon.cpp), runtime/src/ui/emblem.inc and android/res/mipmap-*/ic_launcher*.png.
The logo's name (tools/emblem_name.txt) is Noto Sans Bold (SIL Open Font License 1.1), as outlines at 170 px: "Project"
from (500, 225) on the first line, "Dodo" from (500, 405) on the second. Other words need another viewBox in logo().
Needs Pillow."""
import io
import os
import re
import struct

from PIL import Image, ImageDraw

TILE, CORAL = (0, 0, 0), (255, 122, 92)
CREAM, RUST = (255, 243, 220), (201, 74, 46)
# Back to front, on a 1024 px tile: assets/icons/roundedIcon.png, its 239.1 unit box scaled onto the tile: the frame
# (its 4 unit black stroke), the cream face inside the stroke, the blue face and the leaf. Its red circle lies wholly
# under the blue face and is left out. fill: a closed path; line: a path this wide, with round ends; dot: a circle, as
# centre and radius.
SHAPES = (
    ('fill', TILE, 'M213.1 0L810.9 0C928.6 0 1024 95.4 1024 213.1L1024 810.9C1024 928.6 928.6 1024 810.9 1024'
                   'L213.1 1024C95.4 1024 0 928.6 0 810.9L0 213.1C0 95.4 95.4 0 213.1 0Z', 0),
    ('fill', (246, 244, 211), 'M213.1 17.1L810.9 17.1C919.1 17.1 1006.9 104.9 1006.9 213.1L1006.9 810.9'
                              'C1006.9 919.1 919.1 1006.9 810.9 1006.9L213.1 1006.9C104.9 1006.9 17.1 919.1 17.1 810.9'
                              'L17.1 213.1C17.1 104.9 104.9 17.1 213.1 17.1Z', 0),
    ('fill', (120, 194, 215), 'M228.3 48.3L790.4 48.3C888.8 48.3 968.6 128.1 968.6 226.5L968.6 796.5'
                              'C968.6 894.9 888.8 974.7 790.4 974.7L228.3 974.7C129.9 974.7 50.2 894.9 50.2 796.5'
                              'L50.2 226.5C50.2 128.1 129.9 48.3 228.3 48.3Z', 0),
    ('fill', (7, 162, 122), 'M831.8 189.1C835 200.7 828.8 202.2 824.1 208.9C792.9 253.8 741 293.5 712.9 343.7'
                            'C917.4 379.5 930.5 684.1 744.6 752.1C801.6 649 712.7 551.7 604.4 600'
                            'C535.4 630.8 512.5 726.2 574 776'
                            'L657.3 807.6C528.1 848.5 380.4 832.6 251.1 797.4C234.8 793 149.9 767.2 145.1 760.5'
                            'C135.2 746.6 165.7 715.4 172.5 699.6C236.9 548.9 209.9 328.9 384.6 245.4'
                            'C493.2 193.6 610.8 217.5 681.1 315.8C704.2 256.6 730.2 197.6 736.7 133.4'
                            'C750.2 121.6 812.3 187.5 831.8 189.1Z', 0),
)
FIT = 1, 512, 512  # scale, and the point that goes to the tile's centre


def points(path, steps):
    """The path's points on the 16 unit grid (the tile is 1 to 15), each curve in `steps` lines."""
    out = []
    for op, args in re.findall('([MLC])([^MLCZ]*)', path):
        n = [float(v) for v in args.split()]
        if op != 'C':
            out.append((n[0], n[1]))
            continue
        for x1, y1, x2, y2, x3, y3 in zip(*[iter(n)] * 6):
            x0, y0 = out[-1]
            for k in range(1, steps + 1):
                t, s = k / steps, 1 - k / steps
                out.append((s ** 3 * x0 + 3 * s * s * t * x1 + 3 * s * t * t * x2 + t ** 3 * x3,
                            s ** 3 * y0 + 3 * s * s * t * y1 + 3 * s * t * t * y2 + t ** 3 * y3))
    if path.endswith('Z') and out[0] == out[-1]:
        out.pop()
    k, cx, cy = FIT
    return [(8 + (x - cx) * k * 14 / 1024, 8 + (y - cy) * k * 14 / 1024) for x, y in out]


def draw(size, circle=False):
    """The app icon, size px square: assets/icons/roundedIcon.png, or circularIcon.png for Android's round icon."""
    return Image.open('assets/icons/circularIcon.png' if circle else 'assets/icons/roundedIcon.png').convert('RGBA').resize(
        (size, size), Image.LANCZOS)


def draw_dodo(size, circle=False):
    """The emblem, size px square: the tile with round corners, or a disc (Android's round icon). Drawn large and
    reduced by a box filter."""
    n = size * (16 if size < 256 else 8)
    u = n / 16
    im = Image.new('RGBA', (n, n), TILE + (0,))
    d = ImageDraw.Draw(im)
    if circle:
        d.ellipse((u, u, 15 * u - 1, 15 * u - 1), fill=TILE + (255,))
    else:
        d.rounded_rectangle((u, u, 15 * u - 1, 15 * u - 1), radius=3 * u, fill=TILE + (255,))
    for kind, color, path, width in SHAPES:
        p = [(x * u, y * u) for x, y in points(path, 32)]
        r = width * FIT[0] * 14 / 1024 * u / (1 if kind == 'dot' else 2)
        if kind == 'fill':
            d.polygon(p, fill=color + (255,))
            continue
        if kind == 'line':
            d.line(p, fill=color + (255,), width=round(2 * r))
        for x, y in p:  # a line's ends and joints are round
            d.ellipse((x - r, y - r, x + r, y + r), fill=color + (255,))
    return im.resize((size, size), Image.BOX)


def svg_shapes():
    """The shapes, on a 1024 px tile."""
    out = []
    for kind, color, path, width in SHAPES:
        c = '#%02X%02X%02X' % color
        if kind == 'fill':
            out.append(f'<path fill="{c}" d="{path}"/>')
        elif kind == 'line':
            out.append(f'<path fill="none" stroke="{c}" stroke-width="{width}" stroke-linecap="round" d="{path}"/>')
        else:
            x, y = path[1:].split()
            out.append(f'<circle cx="{x}" cy="{y}" r="{width}" fill="{c}"/>')
    k, cx, cy = FIT
    return f'<g transform="translate(512 512) scale({k}) translate({-cx} {-cy})">{"".join(out)}</g>'


def logo(project, dodo):
    """The tile and the name, in these colours."""
    with open('tools/emblem_name.txt') as f:
        names = f.read().split('\n')
    words = ''.join('<path fill="#%02X%02X%02X" d="%s"/>' % (*c, d) for c, d in ((project, names[0]), (dodo, names[1])))
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1143 480" role="img" aria-label="Project Horizons">'
            '<title>Project Horizons</title><g transform="translate(40 40) scale(.39)">'
            '<rect width="1024" height="1024" rx="228" fill="#%02X%02X%02X"/>' % TILE + svg_shapes() + '</g>' + words +
            '</svg>\n')


def emblem_inc():
    """The shapes for theme_emblem, in the 16 unit grid."""
    pts, shapes = [], []
    for kind, color, path, width in SHAPES:
        p = points(path, 10)
        if kind == 'fill' and sum(a[0] * b[1] - b[0] * a[1] for a, b in zip(p, p[1:] + p[:1])) < 0:
            p.reverse()  # clockwise on the screen, for ImGui's smooth edges
        w = width * FIT[0] * 14 / 1024
        shapes.append("    {'%s', IM_COL32(%d, %d, %d, 255), %.4ff, %d, %d},  // %s\n" %
                      (kind[0], *color, w, len(pts), len(p), path[:12]))
        pts += p
    text = ('// The emblem (tools/make_emblem.py), on a grid of 16 units: f: a filled shape; l: a line this wide, with\n'
            '// round ends; d: a circle of this radius.\n'
            'constexpr ImU32 kEmblemTile = IM_COL32(%d, %d, %d, 255);\n'
            'constexpr float kEmblemPoints[][2] = {\n' % TILE)
    for i in range(0, len(pts), 8):
        text += '    ' + ' '.join('{%.3ff, %.3ff},' % p for p in pts[i:i + 8]) + '\n'
    return (text + '};\nconstexpr struct {\n    char kind;\n    ImU32 color;\n    float width;\n'
            '    int first, count;\n} kEmblemShapes[] = {\n' + ''.join(shapes) + '};\n')


def rle(data):
    """The .icns run-length coding: 0-127: n + 1 bytes as they are; 128-255: the next byte n - 125 times."""
    out, lit, i = bytearray(), bytearray(), 0

    def flush():
        for k in range(0, len(lit), 128):
            out.append(len(lit[k:k + 128]) - 1)
            out.extend(lit[k:k + 128])
        lit.clear()

    while i < len(data):
        n = 1
        while i + n < len(data) and n < 130 and data[i + n] == data[i]:
            n += 1
        if n >= 3:
            flush()
            out += bytes((n + 125, data[i]))
        else:
            lit.extend(data[i:i + n])
        i += n
    flush()
    return bytes(out)


def png(im):
    f = io.BytesIO()
    im.save(f, 'PNG', optimize=True)
    return f.getvalue()


def icns():
    """What iconutil makes of 16 to 512 px and their @2x: PNGs, and 16 and 32 px as ARGB (a PNG there is not shown
    as an app's icon)."""
    out = b''
    for kind, size in (('ic04', 16), ('ic05', 32), ('ic11', 32), ('ic12', 64), ('ic07', 128), ('ic13', 256),
                       ('ic08', 256), ('ic14', 512), ('ic09', 512)):
        im = draw(size)
        if kind in ('ic04', 'ic05'):
            r, g, b, a = (c.tobytes() for c in im.split())
            data = b'ARGB' + b''.join(rle(c) for c in (a, r, g, b))
        else:
            data = png(im)
        out += kind.encode() + struct.pack('>I', len(data) + 8) + data
    return b'icns' + struct.pack('>I', len(out) + 8) + out


def main():
    os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
    draw(512).save('assets/projecthorizons.png', optimize=True)
    sizes = [16, 24, 32, 48, 64, 128, 256]
    draw(256).save('assets/projecthorizons.ico', sizes=[(s, s) for s in sizes], append_images=[draw(s) for s in sizes[:-1]])
    with open('assets/projecthorizons.icns', 'wb') as f:
        f.write(icns())
    for name, colors in (('logo', (TILE, RUST)), ('logo-dark', (CREAM, CORAL))):
        with open(f'assets/{name}.svg', 'w') as f:
            f.write(logo(*colors))
    with open('runtime/src/ui/emblem.inc', 'w') as f:
        f.write(emblem_inc())
    px = draw(128).tobytes()
    with open('runtime/src/app_icon_rgba.inc', 'w') as f:
        f.write('// 128x128 RGBA: the emblem (tools/make_emblem.py)\n')
        for i in range(0, len(px), 32):
            f.write(','.join(str(b) for b in px[i:i + 32]) + ',\n')
    for name, size in (('mdpi', 48), ('hdpi', 72), ('xhdpi', 96), ('xxhdpi', 144), ('xxxhdpi', 192)):
        folder = f'android/res/mipmap-{name}'
        os.makedirs(folder, exist_ok=True)
        draw(size).save(f'{folder}/ic_launcher.png', optimize=True)
        draw(size, circle=True).save(f'{folder}/ic_launcher_round.png', optimize=True)


if __name__ == '__main__':
    main()
