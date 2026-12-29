#!/usr/bin/env python3
"""Generate the ReactOS Gaming boot screen bitmaps (4 bpp, 16 colours, RLE4).

gaming_header.bmp  640x80  header band: graphics card (fan side) + project name
gaming_footer.bmp  640x59  footer band: POST lane LEDs (sockets) + PCIe edge fingers

Both share PALETTE; the header blit loads it into the VGA DAC. The fan blades are
drawn with the three palette slots FAN_SLOTS: the kernel turns the fan by rotating
the colours of those slots (no pixel is redrawn). Index LED_ON is only used by the
LEDs, so the heartbeat is also a palette change. The geometry and the colours must
match ntoskrnl/inbv/logo.h (VID_GAMING_*).
"""

import argparse
import math
import struct
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

BLADE, BLADE_MID, BLADE_GAP = 0x8EA2B3, 0x4F6478, 0x000000
LED_ON, LED_DIM = 0x47E87A, 0x1D7A44
PALETTE = [
    0x000000, 0x0B1522, 0x16263A, 0x22364E,
    0x33495F, 0x4F6478, 0x8EA2B3, 0x0F1B29,
    0x0E3A22, BLADE, LED_ON, BLADE_MID,
    0xF2CF63, 0x2FA8FF, BLADE_GAP, 0xFFFFFF,
]
FAN_SLOTS = (9, 11, 14)
I_LED_OFF, I_LED_ON = 8, 10
RGB = [((c >> 16) & 255, (c >> 8) & 255, c & 255) for c in PALETTE]

WIDTH = 640
HEADER_H = 80
FOOTER_H = 59
FAN = 56
FAN_X, FAN_Y = 40, 8
BLADES = 7
ACT_LED = (212, 14, 224, 18)
LED_COUNT, LED_LEFT, LED_TOP, LED_W, LED_H, LED_PITCH = 16, 99, 20, 22, 8, 28

FONT_BOLD = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"
FONT_MONO = "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf"

NEUTRAL = [1, 2, 3, 4, 5, 6, 13, 15]


def quantize(rgb, allowed):
    pixels = np.asarray(rgb.convert("RGB"), dtype=np.int32)
    table = np.array([RGB[i] for i in allowed], dtype=np.int32)
    dist = ((pixels[:, :, None, :] - table[None, None, :, :]) ** 2).sum(axis=3)
    return np.array(allowed, dtype=np.uint8)[dist.argmin(axis=2)]


def encode_rle4(index):
    height, width = index.shape
    out = bytearray()
    for y in range(height - 1, -1, -1):
        row = [int(v) for v in index[y]]
        x = 0
        while x < width:
            run = 1
            while x + run < width and run < 255 and row[x + run] == row[x]:
                run += 1
            if run >= 2 or x + 1 == width:
                out += bytes((run, (row[x] << 4) | row[x]))
                x += run
            else:
                out += bytes((2, (row[x] << 4) | row[x + 1]))
                x += 2
        out += b"\x00\x00"
    out += b"\x00\x01"
    return bytes(out)


def decode_rle4(data, width, height):
    """Replays drivers/base/bootvid/common.c RleBitBlt (encoded mode only)."""
    image = np.zeros((height, width), dtype=np.uint8)
    fills = pixels = 0
    y, x, i = height - 1, 0, 0
    while True:
        count, value = data[i], data[i + 1]
        i += 2
        if count:
            hi, lo = value >> 4, value & 15
            count = min(count, width - x)
            if hi == lo:
                image[y, x:x + count] = hi
                fills += 1
            else:
                for k in range(count):
                    image[y, x + k] = hi if k % 2 == 0 else lo
                pixels += count
            x += count
        elif value == 0:
            y, x = y - 1, 0
        elif value == 1:
            return image, fills, pixels
        else:
            raise ValueError("unexpected RLE4 escape")


def write_bmp4(path, index):
    height, width = index.shape
    bits = encode_rle4(index)
    decoded, _, _ = decode_rle4(bits, width, height)
    assert (decoded == index).all()
    palette = b"".join(struct.pack("<BBBB", b, g, r, 0) for r, g, b in RGB)
    info = struct.pack("<IiiHHIIiiII", 40, width, height, 1, 4, 2, len(bits), 0, 0, 16, 16)
    offset = 14 + len(info) + len(palette)
    head = struct.pack("<2sIHHI", b"BM", offset + len(bits), 0, 0, offset)
    Path(path).write_bytes(head + info + palette + bits)


def fan():
    out = np.full((FAN, FAN), 4, dtype=np.uint8)
    c = (FAN - 1) / 2.0
    for y in range(FAN):
        for x in range(FAN):
            dx, dy = x - c, y - c
            r = math.hypot(dx, dy)
            if r > 27.6:
                continue
            if r > 25.6:
                out[y, x] = 5
            elif r > 8.6:
                theta = math.atan2(dy, dx) / (2 * math.pi)
                sweep = 0.45 * (r - 8.6) / 17.0
                u = (theta * BLADES - sweep) % 1.0
                out[y, x] = FAN_SLOTS[int(u * len(FAN_SLOTS)) % len(FAN_SLOTS)]
            elif r > 7.0:
                out[y, x] = 3
            elif r > 2.6:
                out[y, x] = 4
            else:
                out[y, x] = 13
    return out


def header():
    img = Image.new("RGB", (WIDTH, HEADER_H), RGB[1])
    d = ImageDraw.Draw(img)
    d.rectangle((0, 0, WIDTH - 1, 37), fill=RGB[2])
    d.line((0, 38, WIDTH - 1, 38), fill=RGB[3])
    d.line((0, 78, WIDTH - 1, 78), fill=RGB[13])
    d.line((0, 79, WIDTH - 1, 79), fill=RGB[3])

    d.rounded_rectangle((24, 6, 236, 63), radius=7, fill=RGB[4], outline=RGB[5])
    d.rectangle((104, 13, 204, 57), fill=RGB[3])
    for y in range(16, 56, 3):
        d.line((107, y, 201, y), fill=RGB[5])
    d.rectangle((24, 63, 236, 68), fill=RGB[8])
    d.line((24, 63, 236, 63), fill=RGB[5])
    for x in range(64, 228, 4):
        if 116 <= x <= 124:
            continue
        d.rectangle((x, 69, x + 2, 75), fill=RGB[12])

    d.fontmode = "1"
    big = ImageFont.truetype(FONT_BOLD, 30)
    small = ImageFont.truetype(FONT, 13)
    d.text((268, 6), "ReactOS", font=big, fill=RGB[15])
    w = d.textlength("ReactOS ", font=big)
    d.text((268 + w, 6), "Gaming", font=big, fill=RGB[13])
    d.text((270, 50), "NT 6.0   ·   3D   ·   GPU", font=small, fill=RGB[6])

    index = quantize(img, NEUTRAL + [8, 12])
    a = ACT_LED
    index[a[1]:a[3] + 1, a[0]:a[2] + 1] = 3
    index[a[1] + 1:a[3], a[0] + 1:a[2]] = I_LED_OFF
    index[FAN_Y:FAN_Y + FAN, FAN_X:FAN_X + FAN] = fan()
    return index


def footer():
    img = Image.new("RGB", (WIDTH, FOOTER_H), RGB[1])
    d = ImageDraw.Draw(img)
    d.line((0, 0, WIDTH - 1, 0), fill=RGB[3])
    d.line((0, 1, WIDTH - 1, 1), fill=RGB[13])
    d.fontmode = "1"
    mono = ImageFont.truetype(FONT_MONO, 11)
    d.text((32, LED_TOP - 3), "POST", font=mono, fill=RGB[6])
    d.text((560, LED_TOP - 3), "PCIe x16", font=mono, fill=RGB[6])
    return quantize(img, NEUTRAL)


def led_sockets(screen):
    top = 480 - FOOTER_H + LED_TOP
    for i in range(LED_COUNT):
        x = LED_LEFT + i * LED_PITCH
        screen[top - 1:top + LED_H + 1, x - 1:x + LED_W + 1] = 3
        screen[top:top + LED_H, x:x + LED_W] = I_LED_OFF


def render(screen, tick, lit, act):
    pal = list(RGB)
    colours = (BLADE, BLADE_MID, BLADE_GAP)
    for slot, index in enumerate(FAN_SLOTS):
        c = colours[(slot - tick) % len(FAN_SLOTS)]
        pal[index] = ((c >> 16) & 255, (c >> 8) & 255, c & 255)
    frame = screen.copy()
    for i in range(lit):
        x = LED_LEFT + i * LED_PITCH
        y = 480 - FOOTER_H + LED_TOP
        frame[y:y + LED_H, x:x + LED_W] = I_LED_ON
    if act:
        a = ACT_LED
        frame[a[1] + 1:a[3], a[0] + 1:a[2]] = I_LED_ON
    image = Image.fromarray(frame, "P")
    image.putpalette([v for rgb in pal for v in rgb])
    return image.convert("RGB")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--preview", type=Path, default=None)
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    head = header()
    foot = footer()
    write_bmp4(args.out / "gaming_header.bmp", head)
    write_bmp4(args.out / "gaming_footer.bmp", foot)
    if args.preview:
        screen = np.full((480, WIDTH), 7, dtype=np.uint8)
        screen[0:HEADER_H] = head
        screen[480 - FOOTER_H:] = foot
        led_sockets(screen)
        render(screen, 0, 11, True).save(args.preview)
        frames = [render(screen, t, min(16, t), (0xB38D >> (t % 16)) & 1).crop((0, 0, 320, 80))
                  for t in range(24)]
        frames[0].save(args.preview.with_suffix(".gif"), save_all=True,
                       append_images=frames[1:], duration=80, loop=0)


if __name__ == "__main__":
    main()
