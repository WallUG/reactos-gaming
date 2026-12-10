#!/usr/bin/env python3
# PROJECT:     ReactOS Gaming (NT6)
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Generate the WoW64 thunks of the win32k services whose
#              arguments need no conversion
#
# Most win32k services take handles, numbers and pointers to structures that
# have the same layout in i386 and amd64 (RECT, POINT, LOGFONTW...). Their
# WoW64 thunk only widens each argument: a handle or a signed number is sign
# extended, an unsigned pointer-sized number or a pointer zero extended (a
# 32-bit process lives below 2 GB, so both give the same pointer), a FLOAT
# keeps its bits (on amd64 it travels in an XMM register). This script reads
# the prototypes of win32ss/include/ntuser.h and sdk/include/psdk/ntgdi.h,
# keeps the services of w32ksvc32.h (the order of the i386 stubs) whose every
# parameter and return value falls into one of those kinds (also an enum, a
# POINT by value in two slots, a 4-byte structure by value, and the PVOID
# parameters listed in PLAIN_BUFFERS), checks that the parameters fill the
# argument count of w32ksvc32.h, and writes their thunks.
# Anything else (PVOID buffers, structures with pointers or handles, 64-bit
# numbers, pointers returned) is left to a thunk written by hand in user.c or
# gdi.c, or to the stub that raises an exception; the report says why.
#
# Usage:
#   gen_wow64win.py [--check] [--report]
#     --check   fail if dll/win32/wow64win/generated.c is out of date
#     --report  print the services left out and why

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SVC = ROOT / 'win32ss/w32ksvc32.h'
PROTO_HEADERS = [ROOT / 'win32ss/include/ntuser.h', ROOT / 'sdk/include/psdk/ntgdi.h',
                 ROOT / 'win32ss/include/ntgdibad.h']
HANDWRITTEN = [ROOT / 'dll/win32/wow64win/user.c', ROOT / 'dll/win32/wow64win/gdi.c']
OUTPUT = ROOT / 'dll/win32/wow64win/generated.c'

# Handles: sign extended
HANDLE_TYPES = {
    'HANDLE', 'HDC', 'HGDIOBJ', 'HBRUSH', 'HPEN', 'HFONT', 'HBITMAP', 'HRGN', 'HPALETTE',
    'HCOLORSPACE', 'HICON', 'HCURSOR', 'HWND', 'HMENU', 'HACCEL', 'HKL', 'HDESK', 'HWINSTA',
    'HHOOK', 'HWINEVENTHOOK', 'HMONITOR', 'HIMC', 'HDWP', 'HMETAFILE', 'HENHMETAFILE',
    'HLSURF', 'HSURF', 'HDEV', 'HUMPD', 'HSPRITE', 'HRAWINPUT', 'HKEY', 'HGLOBAL', 'HLOCAL',
    'HTOUCHINPUT', 'HGESTUREINFO', 'HPOWERNOTIFY', 'HDEVNOTIFY', 'HSYNTHETICPOINTERDEVICE',
}
# Module bases and procedures of the 32-bit code: zero extended
MODULE_TYPES = {'HINSTANCE', 'HMODULE', 'TIMERPROC', 'WNDPROC', 'HOOKPROC', 'WINEVENTPROC',
                'SENDASYNCPROC', 'DLGPROC', 'PROC', 'FARPROC', 'MONITORENUMPROC'}
# Procedure types among them: cast to the declared type in the call
PROC_TYPES = MODULE_TYPES - {'HINSTANCE', 'HMODULE'}
# 32-bit numbers (and smaller): passed in one slot as they are
INT_TYPES = {
    'INT', 'int', 'UINT', 'LONG', 'ULONG', 'DWORD', 'BOOL', 'BOOLEAN', 'BYTE', 'UCHAR', 'CHAR', 'WORD',
    'USHORT', 'SHORT', 'WCHAR', 'COLORREF', 'FLONG', 'ATOM', 'LCID', 'UINT32', 'INT32',
    'DWORD32', 'LONG32', 'ULONG32', 'NTSTATUS', 'LANGID', 'RTL_ATOM', 'ACCESS_MASK',
}
SIGNED_INT_TYPES = {'INT', 'int', 'LONG', 'BOOL', 'CHAR', 'SHORT', 'INT32', 'LONG32', 'NTSTATUS'}
FLOAT_TYPES = {'FLOAT', 'FLOATL'}
UPTR_TYPES = {'ULONG_PTR', 'DWORD_PTR', 'UINT_PTR', 'SIZE_T', 'WPARAM'}
SPTR_TYPES = {'LONG_PTR', 'INT_PTR', 'LPARAM', 'SSIZE_T', 'LRESULT'}

# What a pointer may point to: the same layout in i386 and amd64
SAFE_POINTEES = {
    'VOID_TEXT',  # placeholder, never matches
    'POINT', 'POINTL', 'POINTS', 'RECT', 'RECTL', 'SIZE', 'SIZEL', 'INT', 'UINT', 'LONG', 'ULONG',
    'DWORD', 'BYTE', 'UCHAR', 'CHAR', 'WORD', 'USHORT', 'SHORT', 'WCHAR', 'BOOL', 'COLORREF',
    'LOGFONTW', 'ENUMLOGFONTEXDVW', 'TEXTMETRICW', 'TMW_INTERNAL', 'GLYPHMETRICS', 'MAT2', 'ABC',
    'ABCFLOAT', 'KERNINGPAIR', 'XFORM', 'XFORML', 'COLORADJUSTMENT', 'PALETTEENTRY',
    'LOGPALETTE', 'BITMAPINFO', 'BITMAPINFOHEADER', 'RGNDATA', 'TRIVERTEX', 'DEVMODEW',
    'LOGPEN', 'LOGCOLORSPACEW', 'FONTSIGNATURE', 'CHARSETINFO', 'SCROLLINFO', 'SCROLLBARINFO',
    'WINDOWPLACEMENT', 'TITLEBARINFO', 'TITLEBARINFOEX', 'MONITORINFO', 'MONITORINFOEXW',
    'LASTINPUTINFO', 'ALTTABINFO', 'FLOAT', 'FIXED', 'PANOSE', 'EMRMODIFYWORLDTRANSFORM',
    'GLYPHSET', 'DESIGNVECTOR', 'TEXTMETRICA', 'LOGFONTA', 'FIX', 'POINTFIX', 'PATHDATA_NONE',
    'BLENDFUNCTION', 'SBDATA', 'FINDEXISTINGCURICONPARAM', 'RAWINPUTHEADER_NONE', 'GUID',
    'IMEINFO', 'STYLESTRUCT', 'MINMAXINFO', 'TPMPARAMS', 'SIZE_T_NONE', 'RTL_ATOM', 'LUID',
    'WINDOWINFO', 'GRADIENT_RECT', 'GRADIENT_TRIANGLE', 'WCRANGE', 'KBDLLHOOKSTRUCT_NONE',
    'ACCEL', 'CHWIDTHINFO', 'DEVCAPS', 'RASTERIZER_STATUS', 'LOGCOLORSPACEEXW', 'FONT_FILE_INFO',
    'UNIVERSAL_FONT_ID', 'SETSCROLLBARINFO', 'FONTFAMILYINFO',
}
# Pointer typedefs to one of the safe pointees
POINTER_TYPEDEFS = {
    'LPPOINT': 'POINT', 'PPOINT': 'POINT', 'PPOINTL': 'POINTL', 'LPPOINTL': 'POINTL',
    'LPRECT': 'RECT', 'PRECT': 'RECT', 'LPCRECT': 'RECT', 'PRECTL': 'RECTL', 'LPRECTL': 'RECTL',
    'LPCRECTL': 'RECTL', 'PSIZE': 'SIZE', 'LPSIZE': 'SIZE', 'PSIZEL': 'SIZEL', 'LPSIZEL': 'SIZEL',
    'PINT': 'INT', 'LPINT': 'INT', 'PUINT': 'UINT', 'LPUINT': 'UINT', 'PLONG': 'LONG',
    'LPLONG': 'LONG', 'PULONG': 'ULONG', 'PDWORD': 'DWORD', 'LPDWORD': 'DWORD', 'PBYTE': 'BYTE',
    'LPBYTE': 'BYTE', 'PUCHAR': 'UCHAR', 'PWORD': 'WORD', 'LPWORD': 'WORD', 'PUSHORT': 'USHORT',
    'PSHORT': 'SHORT', 'PWSTR': 'WCHAR', 'LPWSTR': 'WCHAR', 'PCWSTR': 'WCHAR', 'LPCWSTR': 'WCHAR',
    'PWCHAR': 'WCHAR', 'PWCH': 'WCHAR', 'PCWCH': 'WCHAR', 'LPWCH': 'WCHAR', 'LPCWCH': 'WCHAR',
    'PSTR': 'CHAR', 'LPSTR': 'CHAR', 'PCSTR': 'CHAR', 'LPCSTR': 'CHAR', 'PCHAR': 'CHAR',
    'PBOOL': 'BOOL', 'LPBOOL': 'BOOL', 'PLOGFONTW': 'LOGFONTW', 'LPLOGFONTW': 'LOGFONTW',
    'PENUMLOGFONTEXDVW': 'ENUMLOGFONTEXDVW', 'PTEXTMETRICW': 'TEXTMETRICW',
    'LPTEXTMETRICW': 'TEXTMETRICW', 'PTMW_INTERNAL': 'TMW_INTERNAL',
    'LPGLYPHMETRICS': 'GLYPHMETRICS', 'LPMAT2': 'MAT2', 'LPABC': 'ABC', 'PABC': 'ABC',
    'LPABCFLOAT': 'ABCFLOAT', 'LPKERNINGPAIR': 'KERNINGPAIR', 'PKERNINGPAIR': 'KERNINGPAIR',
    'LPXFORM': 'XFORM', 'PXFORM': 'XFORM', 'PCOLORADJUSTMENT': 'COLORADJUSTMENT',
    'LPCOLORADJUSTMENT': 'COLORADJUSTMENT', 'LPPALETTEENTRY': 'PALETTEENTRY',
    'PPALETTEENTRY': 'PALETTEENTRY', 'LPBITMAPINFO': 'BITMAPINFO', 'PBITMAPINFO': 'BITMAPINFO',
    'LPRGNDATA': 'RGNDATA', 'PRGNDATA': 'RGNDATA', 'PTRIVERTEX': 'TRIVERTEX',
    'LPDEVMODEW': 'DEVMODEW', 'PDEVMODEW': 'DEVMODEW', 'LPLOGCOLORSPACEW': 'LOGCOLORSPACEW',
    'PFONTSIGNATURE': 'FONTSIGNATURE', 'LPFONTSIGNATURE': 'FONTSIGNATURE',
    'LPCHARSETINFO': 'CHARSETINFO', 'LPSCROLLINFO': 'SCROLLINFO', 'LPCSCROLLINFO': 'SCROLLINFO',
    'PSCROLLBARINFO': 'SCROLLBARINFO', 'LPWINDOWPLACEMENT': 'WINDOWPLACEMENT',
    'PTITLEBARINFO': 'TITLEBARINFO', 'LPMONITORINFO': 'MONITORINFO', 'PLASTINPUTINFO': 'LASTINPUTINFO',
    'PALTTABINFO': 'ALTTABINFO', 'PFLOAT': 'FLOAT', 'PFLOATL': 'FLOAT', 'LPFIXED': 'FIXED',
    'LPGLYPHSET': 'GLYPHSET', 'PSBDATA': 'SBDATA', 'LPGUID': 'GUID', 'PWINDOWINFO': 'WINDOWINFO',
    'PGLYPHSET': 'GLYPHSET', 'PDESIGNVECTOR': 'DESIGNVECTOR', 'LPTPMPARAMS': 'TPMPARAMS',
    'PPOINTFIX': 'POINTFIX', 'PLUID': 'LUID', 'PWCRANGE': 'WCRANGE', 'LPACCEL': 'ACCEL',
    'PACCEL': 'ACCEL', 'LPLOGPALETTE': 'LOGPALETTE', 'PLOGPALETTE': 'LOGPALETTE',
    'PCHWIDTHINFO': 'CHWIDTHINFO', 'PDEVCAPS': 'DEVCAPS', 'LPRASTERIZER_STATUS': 'RASTERIZER_STATUS',
    'PLOGCOLORSPACEEXW': 'LOGCOLORSPACEEXW', 'PFONT_FILE_INFO': 'FONT_FILE_INFO',
    'PUNIVERSAL_FONT_ID': 'UNIVERSAL_FONT_ID', 'PSETSCROLLBARINFO': 'SETSCROLLBARINFO',
    'PFONTFAMILYINFO': 'FONTFAMILYINFO',
}

# Enumerations: an int
ENUM_TYPES = {'ARCTYPE'}
# Structures of 4 bytes passed by value: one slot, and a ULONG for the amd64 ABI
STRUCT32_TYPES = {'BLENDFUNCTION'}

# PVOID parameters that hold plain data (no pointer or handle inside: font
# data, widths, outlines, palette entries, gamma ramps, gradient meshes, ICM
# profiles and bits, packed DIBs, clipboard bytes, object information, name
# lists) or a client pointer win32k only keeps: (service, parameter)
PLAIN_BUFFERS = {
    ('NtGdiAddRemoteFontToDC', 'pvBuffer'),
    ('NtGdiAddFontMemResourceEx', 'pvBuffer'),
    ('NtGdiCheckBitmapBits', 'pvBits'),
    ('NtGdiCreateColorTransform', 'pvSrcProfile'),
    ('NtGdiCreateColorTransform', 'pvDestProfile'),
    ('NtGdiCreateColorTransform', 'pvTargetProfile'),
    ('NtGdiCreateDIBBrush', 'pv'),
    ('NtGdiCreateDIBBrush', 'pClient'),
    ('NtGdiDdSetGammaRamp', 'lpGammaRamp'),
    ('NtGdiDoPalette', 'pEntries'),
    ('NtGdiGetCharABCWidthsW', 'pvBuf'),
    ('NtGdiGetCharWidthW', 'pvBuf'),
    ('NtGdiGetDeviceGammaRamp', 'lpGammaRamp'),
    ('NtGdiSetDeviceGammaRamp', 'lpGammaRamp'),
    ('NtGdiGetFontData', 'pvBuf'),
    ('NtGdiGetFontResourceInfoInternalW', 'pvBuf'),
    ('NtGdiGetGlyphOutline', 'pvBuf'),
    ('NtGdiGradientFill', 'pMesh'),
    ('NtGdiIcmBrushInfo', 'pvBits'),
    ('NtGdiUnmapMemFont', 'pvView'),
    ('NtUserBuildNameList', 'lpBuffer'),
    ('NtUserConvertMemHandle', 'pData'),
    ('NtUserCreateLocalMemHandle', 'pData'),
    ('NtUserDrawIconEx', 'pDIXData'),
    ('NtUserGetObjectInformation', 'pvInformation'),
    ('NtUserSetObjectInformation', 'pvInformation'),
    ('NtUserGetRawInputDeviceInfo', 'pData'),
}

# Services whose arguments look plain but are not, by what win32k does with them
EXCLUDED = {
    'NtUserSetClassLong': 'GCW_ATOM and GCLP_MENUNAME take a PUNICODE_STRING',
    'NtGdiEnumFontOpen': 'the enumeration id may be a kernel address',
    'NtGdiEnumFontClose': 'the enumeration id may be a kernel address',
    'NtUserCallNextHookEx': 'lParam points to a hook structure that needs conversion',
    'NtUserSetWindowsHookAW': 'the hook callbacks are not thunked yet',
    'NtUserValidateTimerCallback': 'the timer procedure is a pointer (zero extended), not an LPARAM',
    'NtUserSetDbgTag': 'debug service, not in the win32u import library of every build',
}


def strip_comments(text):
    text = re.sub(r'/\*.*?\*/', ' ', text, flags=re.S)
    return re.sub(r'//[^\n]*', ' ', text)


def strip_annotations(text):
    """Drop SAL annotations (with their balanced argument lists) and IN/OUT/OPTIONAL."""
    out = []
    i = 0
    while i < len(text):
        m = re.match(r'\b(_[A-Za-z][A-Za-z0-9_]*_|__in\w*|__out\w*|__inout\w*|__deref\w*|__kernel_entry)\b', text[i:])
        if m and (i == 0 or not (text[i - 1].isalnum() or text[i - 1] == '_')):
            i += m.end()
            while i < len(text) and text[i] == ' ':
                i += 1
            if i < len(text) and text[i] == '(':
                depth = 0
                while i < len(text):
                    if text[i] == '(':
                        depth += 1
                    elif text[i] == ')':
                        depth -= 1
                        if depth == 0:
                            i += 1
                            break
                    i += 1
            continue
        out.append(text[i])
        i += 1
    text = ''.join(out)
    text = re.sub(r'\b(IN|OUT|OPTIONAL|CONST|const|__ptr64|FAR|NEAR|UNALIGNED|struct)\b', ' ', text)
    return text


def parse_prototypes(paths):
    protos = {}
    pattern = re.compile(r'([A-Za-z_][A-Za-z0-9_ \*]*?)\s+(?:NTAPI|APIENTRY|WINAPI)\s+(Nt(?:User|Gdi)[A-Za-z0-9_]+)\s*\(([^;{]*?)\)\s*;', re.S)
    for path in paths:
        text = strip_annotations(strip_comments(path.read_text(encoding='latin-1')))
        for m in pattern.finditer(text):
            ret = m.group(1).split()
            ret = [t for t in ret if t not in ('W32KAPI', 'NTSYSAPI', 'NTSYSCALLAPI', 'DECLSPEC_IMPORT', 'extern', 'static', 'inline')]
            name = m.group(2)
            params_text = ' '.join(m.group(3).split())
            params = []
            if params_text.strip() not in ('', 'VOID', 'void'):
                for p in params_text.split(','):
                    p = p.strip()
                    stars = p.count('*')
                    tokens = p.replace('*', ' ').split()
                    if not tokens:
                        params = None
                        break
                    if len(tokens) >= 2:
                        typ, pname = ' '.join(tokens[:-1]), tokens[-1]
                    else:
                        typ, pname = tokens[0], 'arg'
                    if '[' in pname:
                        stars += 1
                        pname = pname.split('[')[0]
                    params.append((typ, stars, pname))
            protos.setdefault(name, (' '.join(ret), params))
    return protos


def parse_services(path):
    services = []
    skip = False
    for line in path.read_text(encoding='latin-1').splitlines():
        line = line.strip()
        if line == '#ifdef _WIN64':
            skip = True
        elif re.match(r'^#endif.*_WIN64', line):
            skip = False
        elif not skip:
            m = re.match(r'^SVC_\(([A-Za-z0-9_]+),\s*([0-9]+)\)', line)
            if m:
                services.append(('Nt' + m.group(1), int(m.group(2))))
    return services


def classify(typ, stars):
    """(kind, abi type) of one parameter, or (None, reason)."""
    base = typ.split()[-1] if typ.split() else typ
    if stars == 0:
        if base == 'POINT':
            return 'point', 'POINT'
        if base in STRUCT32_TYPES:
            return 'struct32', base
        if base in ENUM_TYPES:
            return 'int', 'LONG'
        if base in HANDLE_TYPES:
            return 'handle', 'HANDLE'
        if base in MODULE_TYPES:
            return 'ptr', 'PVOID'
        if base in INT_TYPES:
            return ('int', 'LONG') if base in SIGNED_INT_TYPES else ('uint', 'ULONG')
        if base in FLOAT_TYPES:
            return 'float', 'FLOAT'
        if base in UPTR_TYPES:
            return 'uptr', 'ULONG_PTR'
        if base in SPTR_TYPES:
            return 'sptr', 'LONG_PTR'
        if base in POINTER_TYPEDEFS:
            return 'ptr', 'PVOID'
        return None, 'type %s' % base
    if stars == 1 and (base in SAFE_POINTEES or base in POINTER_TYPEDEFS):
        if base in POINTER_TYPEDEFS:
            return None, 'pointer to pointer %s' % base
        return 'ptr', 'PVOID'
    return None, 'pointer %s%s' % (base, '*' * stars)


def classify_return(ret):
    base = ret.split()[-1] if ret.split() else ret
    if base in ('VOID', 'void'):
        return 'void', 'VOID'
    if base in HANDLE_TYPES:
        return 'handle', 'HANDLE'
    if base in INT_TYPES:
        return ('int', 'LONG') if base in SIGNED_INT_TYPES else ('uint', 'ULONG')
    if base in UPTR_TYPES:
        return 'uptr', 'ULONG_PTR'
    if base in SPTR_TYPES:
        return 'sptr', 'LONG_PTR'
    return None, 'returns %s' % ret


def win32u_exports(path):
    """The services the amd64 win32u.dll exports (wow64win imports them)."""
    names = set()
    for line in path.read_text(encoding='latin-1').splitlines():
        m = re.match(r'^@\s+stdcall\s+((?:-\S+\s+)*)(Nt(?:User|Gdi)[A-Za-z0-9_]+)\(', line.strip())
        if not m:
            continue
        arch = re.search(r'-arch=(\S+)', m.group(1))
        if arch and not any(a in arch.group(1).split(',') for a in ('x86_64', 'amd64', 'win64')):
            continue
        names.add(m.group(2))
    return names


def handwritten_thunks():
    names = set()
    for path in HANDWRITTEN:
        for m in re.finditer(r'^NTSTATUS WINAPI wow64_(Nt[A-Za-z0-9_]+)\(', path.read_text(encoding='latin-1'), re.M):
            names.add(m.group(1))
    return names


def generate():
    protos = parse_prototypes(PROTO_HEADERS)
    services = parse_services(SVC)
    native = win32u_exports(ROOT / 'win32ss/win32u/win32u.spec')
    handwritten = handwritten_thunks()
    thunks, report = [], []
    for name, count in services:
        if name in handwritten:
            continue
        if name in EXCLUDED:
            report.append((name, EXCLUDED[name]))
            continue
        if name not in native:
            report.append((name, 'not exported by the amd64 win32u'))
            continue
        if name not in protos:
            report.append((name, 'no prototype'))
            continue
        ret, params = protos[name]
        if params is None:
            report.append((name, 'unparsed parameters'))
            continue
        rkind, rtype = classify_return(ret)
        if rkind is None:
            report.append((name, rtype))
            continue
        kinds = []
        for typ, stars, pname in params:
            if (name, pname) in PLAIN_BUFFERS:
                kind, abi = 'ptr', 'PVOID'
            else:
                kind, abi = classify(typ, stars)
            if kind is None:
                kinds = None
                report.append((name, abi))
                break
            kinds.append((kind, abi, typ.split()[-1]))
        if kinds is None:
            continue
        slots = sum(2 if k[0] == 'point' else 1 for k in kinds)
        if slots != count:
            report.append((name, '%d slots for %d' % (slots, count)))
            continue
        thunks.append((name, rkind, rtype, kinds))

    out = []
    out.append('/*')
    out.append(' * PROJECT:     ReactOS Gaming (NT6)')
    out.append(' * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)')
    out.append(' * PURPOSE:     WoW64 layer of win32k: the thunks that only widen their arguments')
    out.append(' *')
    out.append(' * GENERATED by tools/nt6/gen_wow64win.py from win32ss/include/ntuser.h,')
    out.append(' * sdk/include/psdk/ntgdi.h and win32ss/w32ksvc32.h: do not edit. Each service')
    out.append(' * here takes only handles (sign extended), numbers, FLOATs and pointers to')
    out.append(' * data of the same layout in i386 and amd64, and returns a number or a handle;')
    out.append(' * it is called with those ABI types. %d services; the others have a thunk' % len(thunks))
    out.append(' * written by hand (user.c, gdi.c) or raise the stub exception.')
    out.append(' */')
    out.append('')
    out.append('#include "wow64win.h"')
    out.append('')
    for t in sorted(STRUCT32_TYPES):
        out.append('C_ASSERT(sizeof(%s) == sizeof(ULONG));' % t)
    out.append('')
    # ntgdi.h needs the engine headers: the NtGdi services are declared here
    # with the ABI types; the NtUser ones keep their prototypes of ntuser.h
    for name, rkind, rtype, kinds in thunks:
        if name.startswith('NtGdi'):
            out.append('%s NTAPI %s(%s);' % (rtype, name, ', '.join(k[1] for k in kinds) or 'VOID'))
    out.append('')
    for name, rkind, rtype, kinds in thunks:
        out.append('NTSTATUS WINAPI wow64_%s(UINT *args)' % name)
        out.append('{')
        values = []
        for i, (kind, abi, decl) in enumerate(kinds):
            if kind == 'handle':
                out.append('    HANDLE a%d = get_handle(&args);' % i)
            elif kind == 'int':
                out.append('    LONG a%d = (LONG)get_ulong(&args);' % i)
            elif kind == 'uint':
                out.append('    ULONG a%d = get_ulong(&args);' % i)
            elif kind == 'uptr':
                out.append('    ULONG_PTR a%d = get_ulong(&args);' % i)
            elif kind == 'sptr':
                out.append('    LONG_PTR a%d = (LONG)get_ulong(&args);' % i)
            elif kind == 'ptr':
                out.append('    PVOID a%d = get_ptr(&args);' % i)
            elif kind == 'float':
                out.append('    ULONG b%d = get_ulong(&args);' % i)
                out.append('    FLOAT a%d;' % i)
            elif kind == 'struct32':
                out.append('    ULONG b%d = get_ulong(&args);' % i)
                out.append('    %s a%d;' % (abi, i))
            elif kind == 'point':
                out.append('    LONG x%d = (LONG)get_ulong(&args);' % i)
                out.append('    LONG y%d = (LONG)get_ulong(&args);' % i)
                out.append('    POINT a%d;' % i)
            if kind == 'ptr' and decl in PROC_TYPES:
                values.append('(%s)a%d' % (decl, i))
            else:
                values.append('a%d' % i)
        for i, (kind, abi, decl) in enumerate(kinds):
            if kind in ('float', 'struct32'):
                out.append('    memcpy(&a%d, &b%d, sizeof(a%d));' % (i, i, i))
            elif kind == 'point':
                out.append('    a%d.x = x%d;' % (i, i))
                out.append('    a%d.y = y%d;' % (i, i))
        call = '%s(%s)' % (name, ', '.join(values))
        if not kinds:
            out.append('    (void)args;')
        if rkind == 'void':
            out.append('    %s;' % call)
            out.append('    return 0;')
        elif rkind == 'handle':
            out.append('    return HandleToUlong(%s);' % call)
        elif rkind in ('uptr', 'sptr'):
            out.append('    return (NTSTATUS)(ULONG)%s;' % call)
        else:
            out.append('    return (NTSTATUS)%s;' % call)
        out.append('}')
        out.append('')
    return '\n'.join(out), thunks, report


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--check', action='store_true')
    parser.add_argument('--report', action='store_true')
    args = parser.parse_args()
    text, thunks, report = generate()
    if args.report:
        for name, why in report:
            print('%-45s %s' % (name, why))
        print('%d generated, %d left out' % (len(thunks), len(report)))
    if args.check:
        current = OUTPUT.read_text(encoding='latin-1') if OUTPUT.exists() else ''
        if current != text:
            print('%s is out of date' % OUTPUT, file=sys.stderr)
            return 1
        return 0
    if not args.report:
        OUTPUT.write_text(text, encoding='latin-1')
        print('%s: %d thunks, %d services left out' % (OUTPUT, len(thunks), len(report)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
