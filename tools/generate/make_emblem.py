#!/usr/bin/env python3
"""Every icon of Project Horizons, from assets/icons/roundedIcon.png and circularIcon.png (rendered from the artwork's
SVGs).

Writes assets/projecthorizons.png (Linux, Discord Rich Presence), .ico (Windows, assets/projecthorizons.rc), .icns (macOS,
ProjectHorizons.app), runtime/src/platform/app_icon_rgba.inc (the windows' icon, app_icon.cpp), runtime/src/ui/emblem.inc (the
menus' emblem, theme_emblem in runtime/src/ui/theme.cpp) and android/res/mipmap-*/ic_launcher*.png.
Needs Pillow."""
import io
import os
import struct

from PIL import Image


def draw(size, circle=False):
    """The app icon, size px square: assets/icons/roundedIcon.png, or circularIcon.png for Android's round icon."""
    return Image.open('assets/icons/circularIcon.png' if circle else 'assets/icons/roundedIcon.png').convert('RGBA').resize(
        (size, size), Image.LANCZOS)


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
    os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
    draw(512).save('assets/projecthorizons.png', optimize=True)
    sizes = [16, 24, 32, 48, 64, 128, 256]
    draw(256).save('assets/projecthorizons.ico', sizes=[(s, s) for s in sizes], append_images=[draw(s) for s in sizes[:-1]])
    with open('assets/projecthorizons.icns', 'wb') as f:
        f.write(icns())
    for path, size in (('runtime/src/platform/app_icon_rgba.inc', 128), ('runtime/src/ui/emblem.inc', 256)):
        px = draw(size).tobytes()
        with open(path, 'w') as f:
            f.write(f'// {size}x{size} RGBA: the emblem (tools/generate/make_emblem.py)\n')
            for i in range(0, len(px), 32):
                f.write(','.join(str(b) for b in px[i:i + 32]) + ',\n')
    for name, size in (('mdpi', 48), ('hdpi', 72), ('xhdpi', 96), ('xxhdpi', 144), ('xxxhdpi', 192)):
        folder = f'android/res/mipmap-{name}'
        os.makedirs(folder, exist_ok=True)
        draw(size).save(f'{folder}/ic_launcher.png', optimize=True)
        draw(size, circle=True).save(f'{folder}/ic_launcher_round.png', optimize=True)


if __name__ == '__main__':
    main()
