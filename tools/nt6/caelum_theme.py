#!/usr/bin/env python3
"""Generate the Caelum visual style (media/themes/Caelum) from Lunar.

Caelum is the Lunar theme with a Vista/7 "Basic"-like non-client area and
taskbar: light blue window frame with rounded top corners, dark caption text,
glossy caption buttons with a red close button, a dark taskbar with rounded
task buttons and a round start button. Every bitmap that this script writes is
drawn here; the rest of the resources are Lunar's, referenced from its
directory by caelum.rc.

Usage: caelum_theme.py [--tree <reactos source tree>]
"""

import argparse
import re
from pathlib import Path

from PIL import Image, ImageDraw

MAGENTA = (255, 0, 255)

ACTIVE = {
    "outline": (60, 80, 105),
    "highlight": (245, 250, 255),
    "top": (219, 234, 250),
    "bottom": (185, 209, 234),
    "inner": (130, 152, 180),
}
INACTIVE = {
    "outline": (110, 125, 145),
    "highlight": (250, 252, 255),
    "top": (238, 243, 249),
    "bottom": (215, 226, 238),
    "inner": (165, 180, 200),
}

SYSMETRICS = {
    "ActiveCaption": "185 209 234",
    "Background": "30 80 140",
    "Btnface": "240 240 240",
    "CaptionFont": None,
    "CaptionText": "0 0 0",
    "GradientActiveCaption": "215 228 242",
    "GradientInactiveCaption": "235 240 246",
    "GrayText": "109 109 109",
    "Highlight": "51 153 255",
    "HotTracking": "0 102 204",
    "InactiveCaption": "215 226 238",
    "InactiveCaptionText": "67 78 84",
    "Menu": "240 240 240",
    "MenuBar": "240 240 240",
    "MenuHilight": "51 153 255",
    "MenuText": "0 0 0",
    "SmallCaptionFont": None,
}

CAPTION_FONT = {"Normal": 9, "LargeFonts": 10, "ExtraLarge": 11}

FRAME_PART = {
    "ImageCount": "2",
    "ImageLayout": "vertical",
    "SizingType": "stretch",
    "Transparent": "FALSE",
    "Borderonly": "FALSE",
}

CAPTION_PART = {
    "ImageCount": "2",
    "ImageFile": r"ReactOS\FrameCaption.bmp",
    "ImageLayout": "vertical",
    "SizingMargins": "8, 8, 8, 2",
    "SizingType": "stretch",
    "Transparent": "True",
    "TransparentColor": "255 0 255",
}

OVERRIDES = {
    "Window.Caption": dict(CAPTION_PART, ContentMargins="8, 8, 2, 0",
                           CaptionMargins="8, 8, 2, 0"),
    "Window.Caption(Active)": {"TextShadowType": "None"},
    "Window.Caption(Inactive)": {"TextShadowType": "None"},
    "Window.Caption(Disabled)": {"TextShadowType": "None", "TEXTCOLOR": "120 120 120"},
    "Window.MaxCaption": dict(CAPTION_PART, ImageFile=r"ReactOS\FrameMaxCaption.bmp",
                              SizingMargins="1, 1, 2, 2", Transparent="False",
                              TransparentColor=None),
    "Window.MaxCaption(Active)": {"TextShadowType": "None"},
    "Window.MinCaption": dict(CAPTION_PART),
    "Window.SmallCaption": dict(CAPTION_PART),
    "Window.FrameLeft": dict(FRAME_PART, ImageFile=r"ReactOS\FrameLeft.bmp",
                             SizingMargins="1, 1, 0, 0"),
    "Window.FrameRight": dict(FRAME_PART, ImageFile=r"ReactOS\FrameRight.bmp",
                              SizingMargins="1, 1, 0, 0"),
    "Window.FrameBottom": dict(FRAME_PART, ImageFile=r"ReactOS\FrameBottom.bmp",
                               SizingMargins="1, 1, 1, 1"),
    "Window.SmallFrameLeft": dict(FRAME_PART, ImageFile=r"ReactOS\FrameLeft.bmp",
                                  SizingMargins="1, 1, 0, 0"),
    "Window.SmallFrameRight": dict(FRAME_PART, ImageFile=r"ReactOS\FrameRight.bmp",
                                   SizingMargins="1, 1, 0, 0"),
    "Window.SmallFrameBottom": dict(FRAME_PART, ImageFile=r"ReactOS\FrameBottom.bmp",
                                    SizingMargins="1, 1, 1, 1"),
    "Window.Dialog": {"BorderColor": "240 240 240", "FillColor": "240 240 240"},
    "Start::Button": {"SizingType": "TrueSize", "Transparent": "False"},
    "TaskBand::Toolbar.Button": {"SizingMargins": "4, 4, 4, 4"},
    "TaskBand::Toolbar.DropdownButton": {"SizingMargins": "4, 4, 4, 4"},
}

for button in ("CloseButton", "MaxButton", "MinButton", "RestoreButton", "HelpButton"):
    OVERRIDES[f"Window.{button}"] = {"ImageFile": rf"ReactOS\{button}.bmp",
                                     "GlyphType": "None",
                                     "SizingMargins": "4, 4, 4, 4",
                                     "TRANSPARENT": "true",
                                     "TRANSPARENTCOLOR": "255 0 255"}


def lerp(a, b, t):
    return tuple(round(x + (y - x) * t) for x, y in zip(a, b))


def rounded_mask(w, h, r, top=True, bottom=True):
    mask = [[True] * w for _ in range(h)]
    corners = []
    if top:
        corners += [(r, r, range(r), range(r)), (w - r, r, range(w - r, w), range(r))]
    if bottom:
        corners += [(r, h - r, range(r), range(h - r, h)),
                    (w - r, h - r, range(w - r, w), range(h - r, h))]
    for cx, cy, xs, ys in corners:
        for y in ys:
            for x in xs:
                dx, dy = x + 0.5 - cx, y + 0.5 - cy
                if dx * dx + dy * dy > r * r:
                    mask[y][x] = False
    return mask


def outline_of(mask):
    h, w = len(mask), len(mask[0])
    edge = [[False] * w for _ in range(h)]
    for y in range(h):
        for x in range(w):
            if not mask[y][x]:
                continue
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                nx, ny = x + dx, y + dy
                if nx < 0 or ny < 0 or nx >= w or ny >= h or not mask[ny][nx]:
                    edge[y][x] = True
    return edge


def caption_state(pal, w=52, h=30, r=7, rounded=True):
    img = Image.new("RGB", (w, h), MAGENTA)
    mask = rounded_mask(w, h, r, top=rounded, bottom=False)
    edge = outline_of(mask)
    for y in range(h):
        t = y / (h - 1)
        base = lerp(pal["top"], pal["bottom"], t)
        if y < h // 2:
            base = lerp(base, (255, 255, 255), 0.25 * (1 - y / (h // 2)))
        for x in range(w):
            if not mask[y][x]:
                continue
            color = base
            if edge[y][x] and y < h - 1:
                color = pal["outline"]
            elif y == 1 or (y > 0 and mask[y - 1][x] and edge[y - 1][x] and y < r + 1):
                color = pal["highlight"]
            img.putpixel((x, y), color)
    return img


def stack(states):
    w = states[0].width
    out = Image.new("RGB", (w, sum(s.height for s in states)), MAGENTA)
    y = 0
    for s in states:
        out.paste(s, (0, y))
        y += s.height
    return out


def frame_side(pal, mirror):
    img = Image.new("RGB", (8, 8), pal["bottom"])
    d = ImageDraw.Draw(img)
    outer, inner = (0, 7) if not mirror else (7, 0)
    d.line([(outer, 0), (outer, 7)], fill=pal["outline"])
    d.line([(inner, 0), (inner, 7)], fill=pal["inner"])
    return img


def frame_bottom(pal):
    img = Image.new("RGB", (8, 8), pal["bottom"])
    d = ImageDraw.Draw(img)
    d.line([(0, 0), (7, 0)], fill=pal["inner"])
    d.line([(0, 7), (7, 7)], fill=pal["outline"])
    d.line([(0, 0), (0, 7)], fill=pal["outline"])
    d.line([(7, 0), (7, 7)], fill=pal["outline"])
    return img


BUTTON_STYLES = {
    "plain": [
        ((84, 104, 130), (250, 252, 255), (205, 218, 235), (40, 50, 62)),
        ((60, 110, 170), (225, 242, 255), (130, 190, 240), (20, 40, 70)),
        ((40, 70, 110), (150, 180, 215), (95, 135, 185), (10, 20, 40)),
        ((150, 160, 175), (240, 243, 247), (220, 226, 234), (160, 165, 172)),
    ],
    "close": [
        ((110, 40, 30), (240, 160, 140), (200, 75, 55), (255, 255, 255)),
        ((130, 40, 25), (255, 185, 160), (235, 90, 60), (255, 255, 255)),
        ((90, 25, 15), (190, 90, 70), (150, 40, 25), (235, 235, 235)),
        ((150, 120, 115), (230, 205, 200), (205, 170, 165), (240, 230, 228)),
    ],
}

INACTIVE_FADE = 0.45


def glyph_points(kind, w, h):
    cx, cy = w // 2, h // 2
    pts = []
    if kind == "close":
        x0, y0 = (w - 11) // 2, (h - 10) // 2
        for j in range(10):
            pts += [(x0 + j, y0 + j), (x0 + j + 1, y0 + j),
                    (x0 + 10 - j, y0 + j), (x0 + 9 - j, y0 + j)]
    elif kind == "max":
        for x in range(cx - 4, cx + 5):
            pts += [(x, cy - 4), (x, cy - 3), (x, cy + 4)]
        for y in range(cy - 4, cy + 5):
            pts += [(cx - 4, y), (cx + 4, y)]
    elif kind == "min":
        for x in range(cx - 4, cx + 4):
            pts += [(x, cy + 3), (x, cy + 4)]
    elif kind == "restore":
        for x in range(cx - 2, cx + 5):
            pts += [(x, cy - 5), (x, cy - 4)]
        for y in range(cy - 5, cy + 2):
            pts += [(cx + 4, y)]
        for x in range(cx - 4, cx + 3):
            pts += [(x, cy - 2), (x, cy - 1), (x, cy + 4)]
        for y in range(cy - 2, cy + 5):
            pts += [(cx - 4, y), (cx + 2, y)]
    elif kind == "help":
        for x in range(cx - 2, cx + 2):
            pts += [(x, cy - 5)]
        pts += [(cx - 3, cy - 4), (cx + 2, cy - 4), (cx + 2, cy - 3), (cx + 1, cy - 2),
                (cx, cy - 1), (cx - 1, cy), (cx - 1, cy + 1), (cx - 1, cy + 4),
                (cx, cy + 4), (cx - 1, cy + 3), (cx, cy + 3)]
        pts += [(x + 1, y) for x, y in pts]
    return [(x, y) for x, y in pts if 0 <= x < w and 0 <= y < h]


def caption_button(kind, w=21, h=20):
    style = BUTTON_STYLES["close" if kind == "close" else "plain"]
    states = []
    for inactive in (False, True):
        for border, top, bottom, glyph in style:
            if inactive:
                border, top, bottom = (lerp(c, (225, 232, 240), INACTIVE_FADE)
                                       for c in (border, top, bottom))
                glyph = lerp(glyph, (150, 160, 170), INACTIVE_FADE)
            img = Image.new("RGB", (w, h), MAGENTA)
            mask = rounded_mask(w, h, 3)
            edge = outline_of(mask)
            for y in range(h):
                t = y / (h - 1)
                if t < 0.45:
                    fill = lerp((255, 255, 255), top, 0.35 + t)
                else:
                    fill = lerp(top, bottom, (t - 0.45) / 0.55 * 0.9 + 0.1)
                for x in range(w):
                    if mask[y][x]:
                        img.putpixel((x, y), border if edge[y][x] else fill)
            pts = glyph_points(kind, w, h)
            halo = (125, 38, 26) if kind == "close" else (255, 255, 255)
            if inactive:
                halo = lerp(halo, (225, 232, 240), INACTIVE_FADE)
            for x, y in pts:
                for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1),
                               (1, 1), (-1, 1), (1, -1), (-1, -1)):
                    if 0 <= x + dx < w and 0 <= y + dy < h and (x + dx, y + dy) not in pts \
                            and mask[y + dy][x + dx] and not edge[y + dy][x + dx]:
                        img.putpixel((x + dx, y + dy), halo)
            for x, y in pts:
                img.putpixel((x, y), glyph)
            states.append(img)
    return stack(states)


TASKBAR_ROWS = [(120, 140, 165), (78, 92, 112), (62, 74, 92), (52, 63, 80)]
TASKBAR_TOP = (46, 56, 72)
TASKBAR_BOTTOM = (16, 21, 30)


def taskbar_column(n=30):
    rows = list(TASKBAR_ROWS)
    rest = n - len(rows)
    rows += [lerp(TASKBAR_TOP, TASKBAR_BOTTOM, i / (rest - 1)) for i in range(rest)]
    return rows


def taskbar_background(vertical):
    rows = taskbar_column()
    if vertical:
        img = Image.new("RGB", (len(rows), 1))
        for i, c in enumerate(rows):
            img.putpixel((i, 0), c)
        return img
    img = Image.new("RGB", (1, len(rows)))
    for i, c in enumerate(rows):
        img.putpixel((0, i), c)
    return img


def taskbar_tray():
    img = Image.new("RGB", (1, 30))
    for i, c in enumerate(taskbar_column()):
        img.putpixel((0, i), lerp(c, (0, 0, 0), 0.18))
    return img


TASKBAND_STATES = [
    ((95, 110, 132), (78, 92, 112), (40, 50, 66)),
    ((140, 180, 225), (90, 125, 170), (45, 70, 110)),
    ((150, 175, 205), (120, 150, 190), (70, 95, 135)),
    ((70, 80, 95), (55, 64, 80), (35, 42, 55)),
    ((160, 190, 225), (110, 140, 180), (60, 85, 125)),
    ((185, 215, 245), (125, 160, 205), (70, 100, 145)),
]


def taskband_button(w=26, h=24):
    states = []
    for border, top, bottom in TASKBAND_STATES:
        img = Image.new("RGB", (w, h), MAGENTA)
        mask = rounded_mask(w, h, 3)
        edge = outline_of(mask)
        for y in range(h):
            t = y / (h - 1)
            fill = lerp(top, bottom, t)
            if y < h // 2:
                fill = lerp(fill, (255, 255, 255), 0.12 * (1 - y / (h // 2)))
            for x in range(w):
                if mask[y][x]:
                    img.putpixel((x, y), border if edge[y][x] else fill)
        states.append(img)
    return stack(states)


ORB_STATES = [
    ((20, 60, 120), (70, 150, 230), (150, 210, 255)),
    ((30, 90, 160), (100, 185, 255), (190, 235, 255)),
    ((10, 40, 90), (45, 110, 190), (110, 170, 230)),
]


def start_button(w=51, h=26, scale=4):
    rows = taskbar_column(h)
    states = []
    for rim, body, glow in ORB_STATES:
        big = Image.new("RGB", (w * scale, h * scale))
        bd = ImageDraw.Draw(big)
        for y in range(h * scale):
            bd.line([(0, y), (w * scale, y)], fill=rows[y // scale])
        cx, cy, r = (w * scale) // 2, (h * scale) // 2, (h * scale) // 2 - scale
        for i in range(r, 0, -1):
            t = i / r
            color = lerp(glow, body, min(1.0, t * 1.15)) if t < 0.95 else rim
            bd.ellipse([cx - i, cy - i + scale, cx + i, cy + i + scale], fill=color)
        hi = int(r * 0.7)
        for i in range(hi, 0, -1):
            t = i / hi
            bd.ellipse([cx - i, cy - r + scale * 2, cx + i, cy - r + scale * 2 + int(i * 1.1)],
                       fill=lerp((255, 255, 255), body, 0.35 + 0.65 * t))
        ring = int(r * 0.42)
        bd.ellipse([cx - ring, cy - ring + scale, cx + ring, cy + ring + scale],
                   outline=(255, 255, 255), width=scale * 2)
        bd.ellipse([cx - scale, cy - scale + scale, cx + scale, cy + scale + scale],
                   fill=(255, 255, 255))
        states.append(big.resize((w, h), Image.LANCZOS))
    return stack(states)


BITMAPS = {
    "REACTOS_FRAMECAPTION": lambda: stack([caption_state(ACTIVE), caption_state(INACTIVE)]),
    "REACTOS_FRAMEMAXCAPTION": lambda: stack([caption_state(ACTIVE, rounded=False),
                                              caption_state(INACTIVE, rounded=False)]),
    "REACTOS_FRAMELEFT": lambda: stack([frame_side(ACTIVE, False), frame_side(INACTIVE, False)]),
    "REACTOS_FRAMERIGHT": lambda: stack([frame_side(ACTIVE, True), frame_side(INACTIVE, True)]),
    "REACTOS_FRAMEBOTTOM": lambda: stack([frame_bottom(ACTIVE), frame_bottom(INACTIVE)]),
    "REACTOS_CLOSEBUTTON": lambda: caption_button("close"),
    "REACTOS_MAXBUTTON": lambda: caption_button("max"),
    "REACTOS_MINBUTTON": lambda: caption_button("min"),
    "REACTOS_RESTOREBUTTON": lambda: caption_button("restore"),
    "REACTOS_HELPBUTTON": lambda: caption_button("help"),
    "REACTOS_STARTBUTTON": start_button,
    "REACTOS_TASKBANDBUTTON": taskband_button,
    "REACTOS_TASKBARBACKGROUND": lambda: taskbar_background(False),
    "REACTOS_TASKBARBACKGROUNDVERTICAL": lambda: taskbar_background(True),
    "REACTOS_TASKBARTRAY": taskbar_tray,
}

NEW_RESOURCES = ("REACTOS_FRAMEMAXCAPTION", "REACTOS_FRAMELEFT", "REACTOS_FRAMERIGHT", "REACTOS_FRAMEBOTTOM")

SIZES = (("Normal", "NormalReactOS.INI"),
         ("LargeFonts", "LargeFontsReactOS.INI"),
         ("ExtraLarge", "ExtraLargeReactOS.INI"))


def parse_ini(text):
    sections = []
    current = [None, []]
    for line in text.splitlines():
        m = re.match(r"\s*\[(.+)\]\s*$", line)
        if m:
            sections.append(current)
            current = [m.group(1), []]
        else:
            current[1].append(line)
    sections.append(current)
    return sections


def apply_overrides(lines, values):
    pending = {k.lower(): (k, v) for k, v in values.items()}
    out = []
    for line in lines:
        m = re.match(r"\s*([^=;\s][^=]*?)\s*=", line)
        key = m.group(1).lower() if m else None
        if key in pending:
            name, value = pending.pop(key)
            if value is not None:
                out.append(f"{m.group(1)} = {value}")
            continue
        out.append(line)
    while out and not out[-1].strip():
        out.pop()
    for name, value in pending.values():
        if value is not None:
            out.append(f"{name} = {value}")
    out.append("")
    return out


def make_ini(text, size):
    font = f"Source Sans Pro, {CAPTION_FONT[size]}"
    overrides = dict(OVERRIDES)
    metrics = dict(SYSMETRICS, CaptionFont=font, SmallCaptionFont=font)
    overrides["SysMetrics"] = metrics
    sections = parse_ini(text)
    out = []
    seen = set()
    for name, lines in sections:
        if name is not None:
            out.append(f"[{name}]")
            seen.add(name)
        out += apply_overrides(lines, overrides.get(name, {})) if name in overrides else lines
    for name, values in overrides.items():
        if name not in seen:
            out.append(f"[{name}]")
            out += apply_overrides([], values)
    return "\n".join(out).rstrip("\n") + "\n"


def make_rc(lunar_rc):
    text = lunar_rc.read_text(encoding="utf-8")
    text = text.replace('"Lunar Theme\\0"', '"Caelum Theme\\0"')
    text = text.replace('"Lunar\\0"', '"Caelum\\0"')
    text = text.replace('"lunar.msstyles\\0"', '"caelum.msstyles\\0"')
    text = text.replace('{L"ReactOS\\0\\0"}', '{L"Caelum\\0\\0"}')
    text = text.replace("REACTOS_INI", "CAELUM_INI")
    text = text.replace("ReactOS_utf16.INI", "Caelum_utf16.INI")

    def bitmap_line(m):
        name, path = m.group(1), m.group(2)
        if name[:-4] in BITMAPS:
            return f'{name} BITMAP "{path}"'
        return f'{name} BITMAP "../../Lunar/lunar.msstyles/{path}"'

    text = re.sub(r'^(\w+_BMP) BITMAP "([^"]+)"', bitmap_line, text, flags=re.M)
    extra = "".join(f'{n}_BMP BITMAP "bitmaps/{n}.bmp"\n' for n in NEW_RESOURCES)
    text = text.replace("\n/* These three", "\n" + extra + "\n/* These three", 1)
    text = text[:text.index("/* UTF-8 */")]
    text += "/* UTF-8 */\n#pragma code_page(65001)\n\n"
    for lang in LANGUAGES:
        macro = "LANGUAGE_" + lang.replace("-", "_").upper()
        text += f'#ifdef {macro}\n    #include "lang/{lang}.rc"\n#endif\n'
    return text


LANGUAGES = {
    "en-US": ("LANG_ENGLISH, SUBLANG_ENGLISH_US",
              ("Normal", "Large Fonts", "Extra Large Fonts"), "Visual Style",
              "Visual Style for ReactOS"),
    "es-ES": ("LANG_SPANISH, SUBLANG_NEUTRAL",
              ("Normal", "Fuentes grandes", "Fuentes extra grandes"), "Estilo visual",
              "Estilo visual para ReactOS"),
}


def make_lang(lang):
    language, sizes, kind, description = LANGUAGES[lang]
    size_lines = "".join(f'{3000 + i}, "{s}"\n' for i, s in enumerate(sizes))
    size_lines2 = "".join(f'{4000 + i}, "{s}"\n' for i, s in enumerate(sizes))
    return (f"LANGUAGE {language}\n\n"
            "STRINGTABLE\n{\n1000, \"Caelum\"\n}\n\n"
            "STRINGTABLE\n{\n2000, \"Caelum\"\n}\n\n"
            f"STRINGTABLE\n{{\n{size_lines}}}\n\n"
            f"STRINGTABLE\n{{\n{size_lines2}}}\n\n"
            "STRINGTABLE\n{\n"
            "5000, \"Caelum\"\n"
            f"5001, \"{kind}\"\n"
            "5002, \"ReactOS Project\"\n"
            "5003, \"ReactOS Gaming NT6, built on top of Lunar\"\n"
            "5004, \"Released under GNU/GPL 2.0, 2026\"\n"
            "5005, \"https://reactos.org/\"\n"
            "5006, \"1.0\"\n"
            f"5007, \"{description}\"\n"
            "}\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--tree", type=Path,
                        default=Path(__file__).resolve().parents[2])
    args = parser.parse_args()
    lunar = args.tree / "media/themes/Lunar/lunar.msstyles"
    caelum = args.tree / "media/themes/Caelum/caelum.msstyles"
    (caelum / "bitmaps").mkdir(parents=True, exist_ok=True)
    (caelum / "textfiles").mkdir(parents=True, exist_ok=True)
    for name, build in BITMAPS.items():
        build().save(caelum / "bitmaps" / f"{name}.bmp")
    for size, source in SIZES:
        text = (lunar / "textfiles" / source).read_text(encoding="utf-8")
        (caelum / "textfiles" / f"{size}Caelum.INI").write_text(make_ini(text, size),
                                                                encoding="utf-8",
                                                                newline="\r\n")
    (caelum / "caelum.rc").write_text(make_rc(lunar / "lunar.rc"), encoding="utf-8")
    (caelum / "lang").mkdir(exist_ok=True)
    for lang in LANGUAGES:
        (caelum / "lang" / f"{lang}.rc").write_text(make_lang(lang), encoding="utf-8")
    print(f"written: {caelum}")


if __name__ == "__main__":
    main()
