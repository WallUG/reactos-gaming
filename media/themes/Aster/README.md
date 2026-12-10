# Aster

Aster is a ReactOS visual style with an original slate/blue palette, flat
caption glyphs, dark window frames, and a matching taskbar. It is an independent
reimplementation of a modern desktop look; it does **not** contain or reference
LiberNT code, bitmaps, metrics, or other resources.

The source uses ReactOS' existing **Modern** theme as a GPL-licensed base for
control geometry and for bitmaps that Aster does not replace. Those unchanged
bitmaps are referenced from `../../Modern/modern.msstyles` only while compiling
the resource DLL. They are embedded in `aster.msstyles`, so the installed theme
does not depend on Modern being installed.

Aster replaces the caption backgrounds and glyphs, window/taskbar/taskband
surfaces, toolbar/status surfaces, system palette, fonts, and text treatment.
Modern and its translators retain their original copyright. The corresponding
GPL version 3 license is included in `aster.msstyles/LICENSE`.

## Regenerate

The generated files are committed. To regenerate them after changing the art or
palette, run from the repository root:

```sh
python3 media/themes/Aster/generate.py
```

Generation requires Python 3 and Pillow. Building Aster itself does not require
Pillow or run the generator.

## Scope

Aster currently supplies one color scheme and one normal-font size. It uses the
existing ReactOS UXTHEME/non-client renderer. It does not claim to provide
LiberNT's DWM composition, rounded corners, transparency, or shell materials.
