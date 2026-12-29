#!/usr/bin/env python3
"""Generate Aster resources from original art and ReactOS' GPL Modern theme.

No LiberNT resource is read or embedded. The generated msstyles is standalone at
runtime; unchanged Modern bitmaps are referenced from their source directory at
resource-compile time instead of being duplicated in this directory.
"""

from pathlib import Path
import re
import shutil

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[3]
THEME = ROOT / "media/themes/Aster/aster.msstyles"
MODERN = ROOT / "media/themes/Modern/modern.msstyles"
BITMAPS = THEME / "bitmaps"
TEXTFILES = THEME / "textfiles/Aster"
LANG = THEME / "lang"

SURFACE = (32, 36, 42)
CAPTION = (38, 43, 51)
TASKBAR = (29, 34, 40)
ACCENT = (42, 132, 220)
TEXT = (235, 238, 242)
MUTED = (150, 155, 160)
TRANSPARENT = (255, 0, 255)

SYS_METRICS = {
    "activeborder": "58 64 72",
    "activecaption": "38 43 51",
    "appworkspace": "24 27 31",
    "background": "24 27 31",
    "btnface": "45 50 58",
    "btnhighlight": "72 80 90",
    "btnshadow": "30 34 40",
    "btntext": "235 238 242",
    "captionbarheight": "24",
    "captionbarwidth": "22",
    "captionfont": "Source Sans Pro, 9",
    "captiontext": "245 245 245",
    "dkshadow3d": "14 17 20",
    "gradientactivecaption": "38 43 51",
    "gradientinactivecaption": "58 64 72",
    "graytext": "150 155 160",
    "highlight": "42 132 220",
    "highlighttext": "255 255 255",
    "hottracking": "96 190 255",
    "inactiveborder": "48 54 62",
    "inactivecaption": "58 64 72",
    "inactivecaptiontext": "160 165 170",
    "infobk": "43 48 55",
    "infotext": "235 238 242",
    "light3d": "72 80 90",
    "menu": "38 43 51",
    "menubar": "38 43 51",
    "menufont": "Source Sans Pro, 9",
    "menuhilight": "42 132 220",
    "menutext": "235 238 242",
    "msgboxfont": "Source Sans Pro, 9",
    "icontitlefont": "Source Sans Pro, 9",
    "paddedborderwidth": "4",
    "scrollbar": "48 54 62",
    "smallcaptionfont": "Source Sans Pro, 9",
    "smcaptionbarheight": "22",
    "smcaptionbarwidth": "22",
    "statusfont": "Source Sans Pro, 9",
    "window": "32 36 42",
    "windowframe": "58 64 72",
    "windowtext": "235 238 242",
}

VALUE_COLORS = {
    "239 238 243": "45 50 58",
    "255 255 255": "32 36 42",
    "235 235 228": "38 43 51",
    "214 223 247": "48 54 62",
    "2 72 178": "42 132 220",
}

TEXT_COLORS = {
    "28 28 28": "235 238 242",
    "42 42 42": "235 238 242",
    "75 75 75": "235 238 242",
    "82 82 82": "220 225 232",
    "112 112 112": "200 205 212",
    "127 124 115": "160 165 170",
}

BACKGROUND_RESOURCES = {
    "DARK_CAPTIONBUTTON_BMP": "ASTER_CAPTIONBUTTON.bmp",
    "DARK_CLOSEBUTTON_BMP": "ASTER_CLOSEBUTTON.bmp",
    "DARK_SMALLCLOSEBUTTON_BMP": "ASTER_SMALLCLOSEBUTTON.bmp",
}

GLYPH_STEMS = ("CLOSE", "MINIMIZE", "MAXIMIZE", "RESTORE", "HELP")
GLYPH_SIZES = (6, 9, 13, 19, 23)

SURFACE_PREFIXES = (
    "DARK_EXPLORERBARTOOLBARBACKGROUND",
    "DARK_FRAME",
    "DARK_SMALLFRAME",
    "DARK_STARTBUTTON",
    "DARK_STATUSBACKGROUND",
    "DARK_STATUSPANE",
    "DARK_TASKBARBACKGROUND",
    "DARK_TASKBARSIZINGBAR",
    "DARK_TASKBARTRAY",
    "DARK_TASKBANDBUTTON",
    "DARK_TASKBANDFLASH",
    "DARK_TASKBANDHOVER",
    "DARK_TOOLBARBACKGROUND",
)


def glyph_resource_name(stem, size):
    suffix = "" if size == 13 else str(size)
    return f"DARK_{stem}GLYPH{suffix}_BMP"


def glyph_file_name(stem, size):
    suffix = "" if size == 13 else str(size)
    return f"ASTER_{stem}GLYPH{suffix}.bmp"


def is_transparent(pixel):
    return tuple(pixel[:3]) == TRANSPARENT


def draw_glyph(draw, stem, size, top, color):
    """Draw an original, flat glyph inside one square frame."""
    def point(x, y):
        return (round(x * (size - 1)), top + round(y * (size - 1)))

    width = max(1, size // 9)
    if stem == "CLOSE":
        draw.line((*point(0.30, 0.30), *point(0.70, 0.70)), fill=color, width=width)
        draw.line((*point(0.70, 0.30), *point(0.30, 0.70)), fill=color, width=width)
    elif stem == "MINIMIZE":
        draw.line((*point(0.25, 0.63), *point(0.75, 0.63)), fill=color, width=width)
    elif stem == "MAXIMIZE":
        draw.rectangle((*point(0.25, 0.25), *point(0.75, 0.75)), outline=color, width=width)
    elif stem == "RESTORE":
        draw.rectangle((*point(0.38, 0.20), *point(0.78, 0.60)), outline=color, width=width)
        draw.rectangle((*point(0.22, 0.40), *point(0.62, 0.80)), outline=color, width=width)
    elif stem == "HELP":
        try:
            font = ImageFont.truetype(
                "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", max(5, size - 2)
            )
        except OSError:
            font = ImageFont.load_default()
        box = draw.textbbox((0, 0), "?", font=font)
        x = (size - (box[2] - box[0])) // 2 - box[0]
        y = top + (size - (box[3] - box[1])) // 2 - box[1]
        draw.text((x, y), "?", font=font, fill=color)


def generate_glyphs():
    for stem in GLYPH_STEMS:
        for size in GLYPH_SIZES:
            image = Image.new("RGB", (size, size * 8), TRANSPARENT)
            draw = ImageDraw.Draw(image)
            for state in range(8):
                color = MUTED if state == 3 else TEXT
                draw_glyph(draw, stem, size, state * size, color)
            image.save(BITMAPS / glyph_file_name(stem, size))


def generate_caption_background(filename, close=False):
    if close:
        states = [CAPTION, (174, 54, 48), (145, 43, 40), CAPTION,
                  (190, 64, 55), CAPTION, CAPTION, CAPTION]
    else:
        states = [CAPTION, (55, 70, 84), (31, 95, 153), CAPTION,
                  (48, 61, 73), CAPTION, CAPTION, CAPTION]
    image = Image.new("RGB", (21, 168))
    draw = ImageDraw.Draw(image)
    for state, color in enumerate(states):
        draw.rectangle((0, state * 21, 20, state * 21 + 20), fill=color)
    image.save(BITMAPS / filename)


def blend(first, second, amount):
    return tuple(round(a * (1.0 - amount) + b * amount) for a, b in zip(first, second))


def recolor_surface(source, destination, start_button=False):
    """Map Modern surface art to Aster's darker, blue-slate material."""
    image = Image.open(source).convert("RGB")
    output = Image.new("RGB", image.size)
    src = image.load()
    dst = output.load()
    for y in range(image.height):
        for x in range(image.width):
            pixel = src[x, y]
            if is_transparent(pixel):
                dst[x, y] = pixel
                continue
            high = max(pixel)
            low = min(pixel)
            luminance = (0.2126 * pixel[0] + 0.7152 * pixel[1] + 0.0722 * pixel[2]) / 255.0
            saturation = 0.0 if high == 0 else (high - low) / high
            if start_button and saturation < 0.18 and luminance > 0.58:
                dst[x, y] = TEXT
            elif saturation < 0.18:
                value = round(27 + luminance * 36)
                dst[x, y] = (value, value + 4, value + 9)
            else:
                amount = min(0.18, 0.04 + saturation * 0.12)
                color = blend(TASKBAR, ACCENT, amount)
                shade = 0.72 + luminance * 0.38
                dst[x, y] = tuple(min(255, round(channel * shade)) for channel in color)
    output.save(destination)


def recolor_scroll_resource(source, destination):
    """Keep Modern's scrollbar geometry but use Aster tracks and contrast."""
    image = Image.open(source).convert("RGB")
    output = Image.new("RGB", image.size)
    src = image.load()
    dst = output.load()
    stem = source.stem
    is_glyph = "GLYPH" in stem
    is_arrow = stem == "DARK_SCROLLARROWS"
    is_thumb = "THUMB" in stem and "GRIPPER" not in stem
    states = [(48, 54, 62), (58, 70, 82), (42, 132, 220), (38, 43, 51)]
    frame_height = image.width if is_arrow or is_glyph else image.height // 4
    for y in range(image.height):
        frame = (y // frame_height) if image.height % frame_height == 0 else 0
        state = frame % 4
        for x in range(image.width):
            pixel = src[x, y]
            if is_transparent(pixel):
                dst[x, y] = pixel
                continue
            if is_glyph:
                dst[x, y] = MUTED if state == 3 else TEXT
                continue
            luminance = (0.2126 * pixel[0] + 0.7152 * pixel[1] + 0.0722 * pixel[2]) / 255.0
            if is_arrow:
                base = states[state]
                adjustment = round((luminance - 0.93) * 85)
            elif is_thumb:
                base = states[state]
                adjustment = round((luminance - 0.60) * 55)
            else:
                base = (32, 36, 42)
                adjustment = round((luminance - 0.93) * 45)
            dst[x, y] = tuple(max(16, min(235, channel + adjustment)) for channel in base)
    output.save(destination)


def generate_bitmap_resources():
    generate_caption_background("ASTER_CAPTIONBUTTON.bmp")
    generate_caption_background("ASTER_CLOSEBUTTON.bmp", close=True)
    generate_caption_background("ASTER_SMALLCLOSEBUTTON.bmp", close=True)
    generate_glyphs()

    for source in (MODERN / "bitmaps/Dark").glob("DARK_*.bmp"):
        destination = BITMAPS / f"ASTER_{source.stem[5:]}.bmp"
        if source.stem.startswith("DARK_SCROLL"):
            recolor_scroll_resource(source, destination)
        elif source.stem.startswith(SURFACE_PREFIXES):
            recolor_surface(
                source,
                destination,
                start_button=source.stem == "DARK_STARTBUTTON",
            )


def normalized_value(value):
    return " ".join(value.split())


def write_ini():
    source = (MODERN / "textfiles/Dark/RegularDark.INI").read_text().splitlines()
    output = [
        "; Aster visual style for ReactOS",
        "; Original palette, metrics and caption glyphs; derived from Modern (GPL-3.0).",
        "; LiberNT resources are not used.",
        "",
    ]
    in_metrics = False
    seen_metrics = set()
    for line in source:
        section = re.fullmatch(r"\s*\[([^]]+)]\s*", line)
        if section:
            if in_metrics:
                for key, value in SYS_METRICS.items():
                    if key not in seen_metrics:
                        output.append(f"{key} = {value}")
            in_metrics = section.group(1).lower() == "sysmetrics"
            output.append(line)
            continue

        match = re.match(r"^(\s*)([A-Za-z0-9]+)(\s*=\s*)(.*?)\s*$", line)
        if not match:
            output.append(line)
            continue

        indent, key, separator, value = match.groups()
        lower_key = key.lower()
        if lower_key in ("textshadowtype", "textshadowcolor", "textshadowoffset"):
            continue

        comment = ""
        if ";" in value:
            value, comment_text = value.split(";", 1)
            comment = ";" + comment_text
        value = value.strip()
        normalized = normalized_value(value)

        if in_metrics and lower_key in SYS_METRICS:
            value = SYS_METRICS[lower_key]
            seen_metrics.add(lower_key)
        elif lower_key == "font" and normalized.lower().startswith("tahoma"):
            value = "Source Sans Pro, 9" + (", Bold" if "bold" in normalized.lower() else "")
        elif lower_key == "textcolor" and normalized in TEXT_COLORS:
            value = TEXT_COLORS[normalized]
        elif lower_key in ("fillcolor", "bordercolor") and normalized in VALUE_COLORS:
            value = VALUE_COLORS[normalized]
        elif lower_key == "fillcolorhint" and normalized in VALUE_COLORS:
            value = VALUE_COLORS[normalized]
        elif lower_key in ("accentcolorhint", "bordercolorhint"):
            value = "96 190 255" if lower_key == "accentcolorhint" else "42 132 220"

        output.append(f"{indent}{key}{separator}{value}{comment}")

    if in_metrics:
        for key, value in SYS_METRICS.items():
            if key not in seen_metrics:
                output.append(f"{key} = {value}")
    (TEXTFILES / "RegularAster.INI").write_text("\n".join(output) + "\n")


def replacement_path(resource, original_path):
    filename = Path(original_path).name
    if resource in BACKGROUND_RESOURCES:
        return f"bitmaps/{BACKGROUND_RESOURCES[resource]}"
    for stem in GLYPH_STEMS:
        for size in GLYPH_SIZES:
            if resource == glyph_resource_name(stem, size):
                return f"bitmaps/{glyph_file_name(stem, size)}"
    if resource.startswith("DARK_SCROLL") or resource.startswith(SURFACE_PREFIXES):
        return f"bitmaps/ASTER_{resource[5:-4]}.bmp"
    return f"../../Modern/modern.msstyles/bitmaps/Dark/{filename}"


def write_rc():
    modern_lines = (MODERN / "modern.rc").read_text().splitlines()
    output = [
        "#define REACTOS_VERSION_DLL",
        '#define REACTOS_STR_FILE_DESCRIPTION\t"Aster Theme\\0"',
        '#define REACTOS_STR_INTERNAL_NAME\t"Aster\\0"',
        '#define REACTOS_STR_ORIGINAL_FILENAME\t"aster.msstyles\\0"',
        "#include <reactos/version.rc>",
        "",
        "#include <windows.h>",
        "",
        "LANGUAGE LANG_NEUTRAL, SUBLANG_NEUTRAL",
        "",
        '1 COLORNAMES\t\t\t\t\t{L"Aster\\0\\0"}',
        "COMBO COMBODATA\t\t\t\t\t{0x0003,0x0003, 0x0000, 0x0003, 0x0006, 0x0001,0x0004,0x0007,0x0002,0x0005,0x08,}",
        "1 PACKTHEM_VERSION\t\t\t\t{0x03,}",
        '1 FILERESNAMES\t\t\t\t\t{L"ASTER_INI\\0\\0"}',
        '1 SIZENAMES\t\t\t\t\t{L"Normal Size\\0\\0"}',
        "1 MINDEPTH\t\t\t\t\t\t{0x000F,0x000F,0x000F,0x000F,0x000F,0x000F,0x000F,0x000F,0x000F,0x0000,}",
        "",
        'ASTER_INI TEXTFILE\t"textfiles/Aster/RegularAster_utf16.INI"',
        'THEMES_INI TEXTFILE\t\t\t\t{L"\\r\\n"}',
        "",
    ]
    bitmap_pattern = re.compile(r'^(DARK_[A-Z0-9_]+_BMP)\s+BITMAP\s+"(.*)"$')
    for line in modern_lines:
        match = bitmap_pattern.match(line.strip())
        if match:
            resource, path = match.groups()
            output.append(f'{resource} BITMAP "{replacement_path(resource, path)}"')
        elif line.startswith("/* UTF-8 */"):
            output.extend(["", "/* UTF-8 */", "#pragma code_page(65001)", ""])
        elif re.match(r"\s*#ifdef LANGUAGE_", line) or re.match(r"\s*#endif", line):
            output.append(line)
        elif '#include "lang/' in line:
            output.append(line)
    (THEME / "aster.rc").write_text("\n".join(output) + "\n")


def write_language_files():
    replacements = {
        "1000": "Aster",
        "1001": "Aster",
        "2000": "Aster",
        "2001": "Aster",
        "5000": "Aster",
        "5003": "Aster, an original ReactOS visual style",
        "5004": "GPL-3.0-or-later; derived from Modern (2018)",
        "5007": "Aster theme for ReactOS",
    }
    for source in (MODERN / "lang").glob("*.rc"):
        lines = source.read_text().splitlines()
        output = []
        for line in lines:
            match = re.match(r"^(\s*)(1000|1001|2000|2001|5000|5003|5004|5007),\s*\".*\"(\s*)$", line)
            if match:
                indent, resource_id, trailing = match.groups()
                line = f'{indent}{resource_id}, "{replacements[resource_id]}"{trailing}'
            line = line.replace("PROJECT:     Modern Theme", "PROJECT:     Aster Theme")
            output.append(line)
        (LANG / source.name).write_text("\n".join(output) + "\n")


def main():
    for directory in (BITMAPS, TEXTFILES, LANG):
        if directory.exists():
            shutil.rmtree(directory)
        directory.mkdir(parents=True, exist_ok=True)
    generate_bitmap_resources()
    write_ini()
    write_rc()
    write_language_files()
    shutil.copyfile(MODERN / "LICENSE", THEME / "LICENSE")


if __name__ == "__main__":
    main()
