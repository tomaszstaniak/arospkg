#!/usr/bin/env python3
"""Write an AROS PNG tool icon from a picture.

usage: make-icon.py PICTURE.png OUT.info

An AROS PNG icon is a PNG with an `icOn` chunk after its header (the icon's
type, stack and tool types), followed by a second PNG shown while the icon is
selected: the same picture at 70 percent brightness. Needs Pillow.

    python3 tools/make-icon.py release/icons/source/PkgManager-64.png \\
        release/icons/PkgManager.info
"""
import io
import struct
import sys
import zlib

from PIL import Image

TYPE, STACK, FRAMELESS, TOOLTYPE = 0x8000100F, 0x80001009, 0x80001010, 0x8000100B
WBTOOL, STACK_SIZE, TOOLTYPES = 3, 65536, ("DONOTWAIT",)
HEADER = 8 + 25                         # the PNG signature and its IHDR chunk


def png(image):
    out = io.BytesIO()
    image.save(out, "PNG", optimize=True)
    return out.getvalue()


def chunk(name, data):
    return (struct.pack(">L", len(data)) + name + data
            + struct.pack(">L", zlib.crc32(name + data)))


def main():
    source, target = sys.argv[1:]
    normal = Image.open(source).convert("RGBA")
    r, g, b, a = normal.split()
    dark = [c.point(lambda v: int(v * 0.7 + 0.5)) for c in (r, g, b)]
    selected = Image.merge("RGBA", dark + [a])
    tags = b"".join(struct.pack(">LL", t, v) for t, v in
                    ((TYPE, WBTOOL), (STACK, STACK_SIZE), (FRAMELESS, 1)))
    for text in TOOLTYPES:
        tags += struct.pack(">L", TOOLTYPE) + text.encode("latin-1") + b"\0"
    first = png(normal)
    with open(target, "wb") as f:
        f.write(first[:HEADER] + chunk(b"icOn", tags) + first[HEADER:] + png(selected))


if __name__ == "__main__":
    main()
