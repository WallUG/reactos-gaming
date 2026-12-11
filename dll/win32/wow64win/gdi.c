/*
 * PROJECT:     ReactOS Gaming (NT6)
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     WoW64 layer of win32k: thunks of the GDI services
 *
 * Adapted from LiberNT (dll/win32/wow64win/gdi.c, the __REACTOS__ thunks)
 * to the services of this win32k (win32ss/include/ntgdi.h).
 */

#include "wow64win.h"

/* win32u.dll (win32ss/include/ntgdi.h, which needs the whole GDI engine headers) */
BOOL NTAPI NtGdiInit(VOID);
BOOL NTAPI NtGdiExtTextOutW(HDC hdc, INT x, INT y, UINT options, LPRECT rect, LPWSTR string,
                            INT count, LPINT dx, DWORD code_page);
INT NTAPI NtGdiExtGetObjectW(HANDLE handle, INT count, LPVOID buffer);
HBITMAP NTAPI NtGdiCreateDIBSection(HDC hdc, HANDLE section, DWORD offset, LPBITMAPINFO bmi, DWORD usage,
                                    UINT header_size, FLONG flags, ULONG_PTR color_space, PVOID *bits);
BOOL NTAPI NtGdiDeleteObjectApp(HANDLE handle);
HFONT NTAPI NtGdiHfontCreate(const ENUMLOGFONTEXDVW *logfont, ULONG size, ULONG type /* LFTYPE */,
                             FLONG flags, PVOID client_data);

HDC NTAPI NtGdiOpenDCW(PUNICODE_STRING device, DEVMODEW *devmode, PUNICODE_STRING output, ULONG type,
                       BOOL display, HANDLE spool, PVOID umdhpdev);
ULONG NTAPI NtGdiGetOutlineTextMetricsInternalW(HDC hdc, ULONG size, OUTLINETEXTMETRICW *otm, PVOID tmdiff);
DWORD NTAPI NtGdiGetCharacterPlacementW(HDC hdc, PCWCH str, INT count, INT max_extent, LPGCP_RESULTSW results,
                                        DWORD flags);

/* Font services whose public headers depend on the full GDI engine. */
typedef struct
{
    DWORD iTechnology;
    DWORD iUniq;
    DWORD dwUnknown;
} REALIZATION_INFO64;

typedef struct
{
    DWORD size;
    DWORD flags;
    DWORD cache_num;
    DWORD instance_id;
    DWORD file_count;
    WORD face_index;
    WORD simulations;
} FONT_REALIZATION_INFO64;

typedef struct
{
    FILETIME writetime;
    LARGE_INTEGER size;
    WCHAR path[1];
} FONT_FILE_INFO64;

typedef struct
{
    SHORT emSize, emPointSize, emOrientation, emMasterHeight, emMinScale;
    SHORT emMaxScale, emMasterUnits, emCapHeight, emXHeight;
    SHORT emLowerCaseAscent, emLowerCaseDescent, emSlant, emSuperScript;
    SHORT emSubScript, emSuperScriptSize, emSubScriptSize, emUnderlineOffset;
    SHORT emUnderlineWidth, emDoubleUpperUnderlineOffset;
    SHORT emDoubleLowerUnderlineOffset, emDoubleUpperUnderlineWidth;
    SHORT emDoubleLowerUnderlineWidth, emStrikeOutOffset, emStrikeOutWidth;
    WORD emKernPairs, emKernTracks;
} EXTTEXTMETRIC64;

INT NTAPI NtGdiAddFontResourceW(PCWCH files, ULONG cwc, ULONG count, FLONG flags,
                                DWORD pid_tid, const void *dv);
ULONG NTAPI NtGdiEnumObjects(HDC hdc, INT type, ULONG size, PVOID buffer);
BOOL NTAPI NtGdiGetETM(HDC hdc, EXTTEXTMETRIC64 *etm);
DWORD NTAPI NtGdiGetFontFileData(UINT collection_id, UINT file_index, PULONGLONG offset,
                                 PVOID buffer, SIZE_T size);
DWORD NTAPI NtGdiGetFontFileInfo(UINT collection_id, UINT file_index, FONT_FILE_INFO64 *info,
                                 SIZE_T size, PSIZE_T actual_size);
BOOL NTAPI NtGdiGetFontRealizationInfo(HDC hdc, FONT_REALIZATION_INFO64 *info);
BOOL NTAPI NtGdiGetRealizationInfo(HDC hdc, REALIZATION_INFO64 *info, HFONT font);
INT NTAPI NtGdiDescribePixelFormat(HDC hdc, INT ipfd, UINT cjpfd, PIXELFORMATDESCRIPTOR *ppfd);

C_ASSERT(sizeof(REALIZATION_INFO64) == 12);
C_ASSERT(sizeof(FONT_REALIZATION_INFO64) == 24);
C_ASSERT(sizeof(EXTTEXTMETRIC64) == 52);
C_ASSERT(sizeof(LOGBRUSH32) == 12);
C_ASSERT(sizeof(LOGBRUSH) == 16);
C_ASSERT(sizeof(PIXELFORMATDESCRIPTOR) == 40);

/* POLYPATBLT of sdk/include/psdk/ntgdi.h */
typedef struct
{
    INT nXLeft;
    INT nYLeft;
    INT nWidth;
    INT nHeight;
    HBRUSH hBrush;
} POLYPATBLT64;

BOOL NTAPI NtGdiPolyPatBlt(HDC hdc, DWORD rop, POLYPATBLT64 *poly, DWORD count, DWORD mode);

/* Handle types (GDI_HANDLE_GET_TYPE and GDILoObjType of win32ss/include) */
#define WOW64WIN_GDI_TYPE_MASK       0x007f0000
#define WOW64WIN_GDI_TYPE_BITMAP     0x00050000
#define WOW64WIN_GDI_TYPE_DIBSECTION 0x00250000
#define WOW64WIN_GDI_TYPE_BRUSH      0x00100000
#define WOW64WIN_GDI_TYPE_PEN        0x00300000
#define WOW64WIN_GDI_TYPE_EXTPEN     0x00500000

/* What GetObject returns with a pointer-sized member */
typedef struct
{
    INT bmType;
    INT bmWidth;
    INT bmHeight;
    INT bmWidthBytes;
    WORD bmPlanes;
    WORD bmBitsPixel;
    ULONG bmBits;
} BITMAP32;

typedef struct
{
    BITMAP32 dsBm;
    BITMAPINFOHEADER dsBmih;
    DWORD dsBitfields[3];
    ULONG dshSection;
    DWORD dsOffset;
} DIBSECTION32;

typedef struct
{
    DWORD elpPenStyle;
    DWORD elpWidth;
    UINT elpBrushStyle;
    COLORREF elpColor;
    ULONG elpHatch;
    DWORD elpNumEntries;
    DWORD elpStyleEntry[1];
} EXTLOGPEN32;

/* LOGBRUSH32 comes from wingdi.h */

C_ASSERT(sizeof(BITMAP32) == 24);
C_ASSERT(sizeof(DIBSECTION32) == 84);
C_ASSERT(FIELD_OFFSET(EXTLOGPEN32, elpStyleEntry) == 24);
C_ASSERT(sizeof(LOGBRUSH32) == 12);

NTSTATUS WINAPI wow64_NtGdiInit(UINT *args)
{
    (void)args;
    return NtGdiInit();
}

/* The RECT, the string and the widths have the same layout in both */
NTSTATUS WINAPI wow64_NtGdiExtTextOutW(UINT *args)
{
    HDC hdc = get_handle(&args);
    INT x = get_ulong(&args);
    INT y = get_ulong(&args);
    UINT options = get_ulong(&args);
    LPRECT rect = get_ptr(&args);
    LPWSTR string = get_ptr(&args);
    INT count = get_ulong(&args);
    LPINT dx = get_ptr(&args);
    DWORD code_page = get_ulong(&args);

    return NtGdiExtTextOutW(hdc, x, y, options, rect, string, count, dx, code_page);
}

/*
 * BITMAP, DIBSECTION, EXTLOGPEN and LOGBRUSH carry a pointer or a handle and
 * change size; LOGPEN, LOGFONTW, the palette count and LOGCOLORSPACEW do not.
 */
NTSTATUS WINAPI wow64_NtGdiExtGetObjectW(UINT *args)
{
    HANDLE handle = get_handle(&args);
    INT count = get_ulong(&args);
    void *buffer = get_ptr(&args);

    switch (HandleToUlong(handle) & WOW64WIN_GDI_TYPE_MASK)
    {
        case WOW64WIN_GDI_TYPE_BITMAP:
        case WOW64WIN_GDI_TYPE_DIBSECTION:
        {
            BITMAP32 *bitmap32 = buffer;
            DIBSECTION32 *dib32 = buffer;
            DIBSECTION dib;
            INT ret;

            if (buffer)
            {
                if (count < (INT)sizeof(*bitmap32)) return 0;
                count = count < (INT)sizeof(*dib32) ? sizeof(BITMAP) : sizeof(DIBSECTION);
            }

            ret = NtGdiExtGetObjectW(handle, count, buffer ? &dib : NULL);
            if (!ret) return 0;

            if (bitmap32)
            {
                bitmap32->bmType = dib.dsBm.bmType;
                bitmap32->bmWidth = dib.dsBm.bmWidth;
                bitmap32->bmHeight = dib.dsBm.bmHeight;
                bitmap32->bmWidthBytes = dib.dsBm.bmWidthBytes;
                bitmap32->bmPlanes = dib.dsBm.bmPlanes;
                bitmap32->bmBitsPixel = dib.dsBm.bmBitsPixel;
                bitmap32->bmBits = PtrToUlong(dib.dsBm.bmBits);
            }
            if (ret != sizeof(DIBSECTION)) return sizeof(BITMAP32);

            if (dib32)
            {
                dib32->dsBmih = dib.dsBmih;
                dib32->dsBitfields[0] = dib.dsBitfields[0];
                dib32->dsBitfields[1] = dib.dsBitfields[1];
                dib32->dsBitfields[2] = dib.dsBitfields[2];
                dib32->dshSection = HandleToUlong(dib.dshSection);
                dib32->dsOffset = dib.dsOffset;
            }
            return sizeof(DIBSECTION32);
        }

        case WOW64WIN_GDI_TYPE_PEN:
        case WOW64WIN_GDI_TYPE_EXTPEN:
        {
            EXTLOGPEN32 *pen32 = buffer;
            EXTLOGPEN *pen = NULL;
            ULONG grow = FIELD_OFFSET(EXTLOGPEN, elpStyleEntry) - FIELD_OFFSET(EXTLOGPEN32, elpStyleEntry);

            /* An old style pen answers a LOGPEN, the same in both */
            if (count == sizeof(LOGPEN)) return NtGdiExtGetObjectW(handle, count, buffer);

            if (pen32 && count && !(pen = Wow64AllocateTemp(count + grow))) return 0;
            count = NtGdiExtGetObjectW(handle, count + grow, pen);

            if (count == sizeof(LOGPEN))
            {
                if (buffer) memcpy(buffer, pen, count);
            }
            else if (count)
            {
                if (pen32)
                {
                    pen32->elpPenStyle = pen->elpPenStyle;
                    pen32->elpWidth = pen->elpWidth;
                    pen32->elpBrushStyle = pen->elpBrushStyle;
                    pen32->elpColor = pen->elpColor;
                    pen32->elpHatch = (ULONG)pen->elpHatch;
                    pen32->elpNumEntries = pen->elpNumEntries;
                }
                count -= FIELD_OFFSET(EXTLOGPEN, elpStyleEntry);
                if (count && pen32) memcpy(pen32->elpStyleEntry, pen->elpStyleEntry, count);
                count += FIELD_OFFSET(EXTLOGPEN32, elpStyleEntry);
            }
            return count;
        }

        case WOW64WIN_GDI_TYPE_BRUSH:
        {
            LOGBRUSH32 brush32;
            LOGBRUSH brush;

            if (!buffer) return NtGdiExtGetObjectW(handle, count, NULL) ? sizeof(brush32) : 0;
            if (!NtGdiExtGetObjectW(handle, count ? sizeof(brush) : 0, &brush)) return 0;

            brush32.lbStyle = brush.lbStyle;
            brush32.lbColor = brush.lbColor;
            brush32.lbHatch = (ULONG)brush.lbHatch;
            memcpy(buffer, &brush32, min((UINT)count, sizeof(brush32)));
            return sizeof(brush32);
        }

        default:
            return NtGdiExtGetObjectW(handle, count, buffer);
    }
}

/*
 * The bits are mapped in this process by win32k; the 32-bit code can only use
 * them below 4 GB, so a bitmap above is freed and the call fails.
 */
NTSTATUS WINAPI wow64_NtGdiCreateDIBSection(UINT *args)
{
    HDC hdc = get_handle(&args);
    HANDLE section = get_handle(&args);
    DWORD offset = get_ulong(&args);
    LPBITMAPINFO bmi = get_ptr(&args);   /* same layout */
    DWORD usage = get_ulong(&args);
    UINT header_size = get_ulong(&args);
    FLONG flags = get_ulong(&args);
    ULONG_PTR color_space = get_ulong(&args);
    ULONG *bits32 = get_ptr(&args);
    PVOID bits = bits32 ? ULongToPtr(*bits32) : NULL;
    HBITMAP ret;

    ret = NtGdiCreateDIBSection(hdc, section, offset, bmi, usage, header_size, flags,
                                color_space, bits32 ? &bits : NULL);
    if (ret && (ULONG_PTR)bits > MAXULONG)
    {
        NtGdiDeleteObjectApp(ret);
        set_last_error32(ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }
    if (bits32) *bits32 = PtrToUlong(bits);
    return HandleToUlong(ret);
}

/* ENUMLOGFONTEXDVW has the same layout in both; the client data is a pointer */
NTSTATUS WINAPI wow64_NtGdiHfontCreate(UINT *args)
{
    const ENUMLOGFONTEXDVW *logfont = get_ptr(&args);
    ULONG size = get_ulong(&args);
    ULONG type = get_ulong(&args);
    FLONG flags = get_ulong(&args);
    PVOID client_data = get_ptr(&args);

    return HandleToUlong(NtGdiHfontCreate(logfont, size, type, flags, client_data));
}

/* The DHPDEV of a user-mode driver comes back narrowed (after LiberNT) */
NTSTATUS WINAPI wow64_NtGdiOpenDCW(UINT *args)
{
    UNICODE_STRING32 *device32 = get_ptr(&args);
    DEVMODEW *devmode = get_ptr(&args);   /* same layout */
    UNICODE_STRING32 *output32 = get_ptr(&args);
    ULONG type = get_ulong(&args);
    BOOL display = get_ulong(&args);
    HANDLE spool = get_handle(&args);
    ULONG *dhpdev32 = get_ptr(&args);
    UNICODE_STRING device, output;
    PVOID dhpdev = NULL;
    HDC ret;

    ret = NtGdiOpenDCW(unicode_str_32to64(&device, device32), devmode, unicode_str_32to64(&output, output32),
                       type, display, spool, dhpdev32 ? &dhpdev : NULL);
    if (dhpdev32) *dhpdev32 = PtrToUlong(dhpdev);
    return HandleToUlong(ret);
}

/* The four name members are offsets from the structure, which is 16 bytes smaller in 32 bits */
typedef struct
{
    UINT otmSize;
    TEXTMETRICW otmTextMetrics;
    BYTE otmFiller;
    PANOSE otmPanoseNumber;
    UINT otmfsSelection;
    UINT otmfsType;
    INT otmsCharSlopeRise;
    INT otmsCharSlopeRun;
    INT otmItalicAngle;
    UINT otmEMSquare;
    INT otmAscent;
    INT otmDescent;
    UINT otmLineGap;
    UINT otmsCapEmHeight;
    UINT otmsXHeight;
    RECT otmrcFontBox;
    INT otmMacAscent;
    INT otmMacDescent;
    UINT otmMacLineGap;
    UINT otmusMinimumPPEM;
    POINT otmptSubscriptSize;
    POINT otmptSubscriptOffset;
    POINT otmptSuperscriptSize;
    POINT otmptSuperscriptOffset;
    UINT otmsStrikeoutSize;
    INT otmsStrikeoutPosition;
    INT otmsUnderscoreSize;
    INT otmsUnderscorePosition;
    ULONG otmpFamilyName;
    ULONG otmpFaceName;
    ULONG otmpStyleName;
    ULONG otmpFullName;
} OUTLINETEXTMETRIC32;

C_ASSERT(sizeof(OUTLINETEXTMETRIC32) == 216);
C_ASSERT(FIELD_OFFSET(OUTLINETEXTMETRIC32, otmpFamilyName) == FIELD_OFFSET(OUTLINETEXTMETRICW, otmpFamilyName));

static ULONG otm_offset_64to32(PSTR offset, ULONG diff)
{
    return offset ? PtrToUlong(offset) - diff : 0;
}

NTSTATUS WINAPI wow64_NtGdiGetOutlineTextMetricsInternalW(UINT *args)
{
    HDC hdc = get_handle(&args);
    ULONG size = get_ulong(&args);
    OUTLINETEXTMETRIC32 *otm32 = get_ptr(&args);
    PVOID tmdiff = get_ptr(&args);   /* TMDIFF: plain */
    const ULONG diff = sizeof(OUTLINETEXTMETRICW) - sizeof(OUTLINETEXTMETRIC32);
    OUTLINETEXTMETRICW *otm = NULL, otm_buf;
    OUTLINETEXTMETRIC32 out;
    ULONG ret, size64 = 0;

    if (otm32 && size)
    {
        if (size <= sizeof(*otm32))
        {
            otm = &otm_buf;
            size64 = sizeof(otm_buf);
        }
        else
        {
            size64 = size + diff;
            if (!(otm = Wow64AllocateTemp(size64))) return 0;
        }
    }

    ret = NtGdiGetOutlineTextMetricsInternalW(hdc, size64, otm, tmdiff);
    if (!ret) return 0;
    if (otm)
    {
        memcpy(&out, otm, FIELD_OFFSET(OUTLINETEXTMETRIC32, otmpFamilyName));
        if (out.otmSize >= sizeof(*otm)) out.otmSize -= diff;
        out.otmpFamilyName = otm_offset_64to32(otm->otmpFamilyName, diff);
        out.otmpFaceName = otm_offset_64to32(otm->otmpFaceName, diff);
        out.otmpStyleName = otm_offset_64to32(otm->otmpStyleName, diff);
        out.otmpFullName = otm_offset_64to32(otm->otmpFullName, diff);
        memcpy(otm32, &out, min(size, sizeof(out)));
        /* The names follow the structure */
        if (ret > sizeof(*otm) && size > sizeof(out))
            memcpy(otm32 + 1, otm + 1, min(ret - sizeof(*otm), size - sizeof(out)));
    }
    return ret >= sizeof(OUTLINETEXTMETRICW) ? ret - diff : ret;
}

/* POLYPATBLT carries a brush handle */
NTSTATUS WINAPI wow64_NtGdiPolyPatBlt(UINT *args)
{
    HDC hdc = get_handle(&args);
    DWORD rop = get_ulong(&args);
    const struct { INT x, y, cx, cy; ULONG brush; } *poly32 = get_ptr(&args);
    DWORD count = get_ulong(&args);
    DWORD mode = get_ulong(&args);
    POLYPATBLT64 *poly = NULL;
    DWORD i;

    if (poly32 && count)
    {
        if (!(poly = Wow64AllocateTemp(count * sizeof(*poly)))) return FALSE;
        for (i = 0; i < count; i++)
        {
            poly[i].nXLeft = poly32[i].x;
            poly[i].nYLeft = poly32[i].y;
            poly[i].nWidth = poly32[i].cx;
            poly[i].nHeight = poly32[i].cy;
            poly[i].hBrush = LongToHandle(poly32[i].brush);
        }
    }
    return NtGdiPolyPatBlt(hdc, rop, poly, count, mode);
}

/* GCP_RESULTSW holds pointers to the 32-bit arrays, written in place */
NTSTATUS WINAPI wow64_NtGdiGetCharacterPlacementW(UINT *args)
{
    HDC hdc = get_handle(&args);
    PCWCH str = get_ptr(&args);
    INT count = get_ulong(&args);
    INT max_extent = get_ulong(&args);
    struct
    {
        DWORD lStructSize;
        ULONG lpOutString;
        ULONG lpOrder;
        ULONG lpDx;
        ULONG lpCaretPos;
        ULONG lpClass;
        ULONG lpGlyphs;
        UINT nGlyphs;
        INT nMaxFit;
    } *results32 = get_ptr(&args);
    DWORD flags = get_ulong(&args);
    GCP_RESULTSW results;
    DWORD ret;

    if (!results32) return NtGdiGetCharacterPlacementW(hdc, str, count, max_extent, NULL, flags);
    results.lStructSize = sizeof(results);
    results.lpOutString = ULongToPtr(results32->lpOutString);
    results.lpOrder = ULongToPtr(results32->lpOrder);
    results.lpDx = ULongToPtr(results32->lpDx);
    results.lpCaretPos = ULongToPtr(results32->lpCaretPos);
    results.lpClass = ULongToPtr(results32->lpClass);
    results.lpGlyphs = ULongToPtr(results32->lpGlyphs);
    results.nGlyphs = results32->nGlyphs;
    results.nMaxFit = results32->nMaxFit;
    ret = NtGdiGetCharacterPlacementW(hdc, str, count, max_extent, &results, flags);
    results32->nGlyphs = results.nGlyphs;
    results32->nMaxFit = results.nMaxFit;
    return ret;
}

NTSTATUS WINAPI wow64_NtGdiAddFontResourceW(UINT *args)
{
    const WCHAR *files = get_ptr(&args);
    ULONG cwc = get_ulong(&args);
    ULONG count = get_ulong(&args);
    FLONG flags = get_ulong(&args);
    DWORD pid_tid = get_ulong(&args);
    const void *dv = get_ptr(&args);

    return NtGdiAddFontResourceW(files, cwc, count, flags, pid_tid, dv);
}

NTSTATUS WINAPI wow64_NtGdiEnumObjects(UINT *args)
{
    HDC hdc = get_handle(&args);
    INT type = get_ulong(&args);
    ULONG size = get_ulong(&args);
    PVOID buffer = get_ptr(&args);
    LOGBRUSH32 *brushes32 = buffer;
    LOGBRUSH *brushes;
    ULONG count, ret, i;

    if (type != OBJ_BRUSH || !buffer || !size)
        return NtGdiEnumObjects(hdc, type, size, buffer);

    count = size / sizeof(*brushes32);
    if (!count) return NtGdiEnumObjects(hdc, type, size, buffer);
    if (!(brushes = Wow64AllocateTemp(count * sizeof(*brushes)))) return 0;

    ret = NtGdiEnumObjects(hdc, type, count * sizeof(*brushes), brushes);
    for (i = 0; i < ret && i < count; i++)
    {
        brushes32[i].lbStyle = brushes[i].lbStyle;
        brushes32[i].lbColor = brushes[i].lbColor;
        brushes32[i].lbHatch = (ULONG)brushes[i].lbHatch;
    }
    return ret;
}

NTSTATUS WINAPI wow64_NtGdiGetETM(UINT *args)
{
    HDC hdc = get_handle(&args);
    EXTTEXTMETRIC64 *etm = get_ptr(&args);

    return NtGdiGetETM(hdc, etm);
}

NTSTATUS WINAPI wow64_NtGdiGetFontFileData(UINT *args)
{
    UINT collection_id = get_ulong(&args);
    UINT file_index = get_ulong(&args);
    PULONGLONG offset = get_ptr(&args);
    PVOID buffer = get_ptr(&args);
    SIZE_T size = get_ulong(&args);

    return NtGdiGetFontFileData(collection_id, file_index, offset, buffer, size);
}

NTSTATUS WINAPI wow64_NtGdiGetFontFileInfo(UINT *args)
{
    UINT collection_id = get_ulong(&args);
    UINT file_index = get_ulong(&args);
    FONT_FILE_INFO64 *info = get_ptr(&args);
    SIZE_T size = get_ulong(&args);
    ULONG *needed32 = get_ptr(&args);
    SIZE_T needed = 0;
    DWORD ret;

    ret = NtGdiGetFontFileInfo(collection_id, file_index, info, size,
                               needed32 ? &needed : NULL);
    /* Native failures leave the caller's size untouched. */
    if (ret && needed32) *needed32 = (ULONG)needed;
    return ret;
}

NTSTATUS WINAPI wow64_NtGdiGetFontRealizationInfo(UINT *args)
{
    HDC hdc = get_handle(&args);
    FONT_REALIZATION_INFO64 *info = get_ptr(&args);

    return NtGdiGetFontRealizationInfo(hdc, info);
}

NTSTATUS WINAPI wow64_NtGdiGetRealizationInfo(UINT *args)
{
    HDC hdc = get_handle(&args);
    REALIZATION_INFO64 *info = get_ptr(&args);
    HFONT font = get_handle(&args);

    return NtGdiGetRealizationInfo(hdc, info, font);
}

/* PIXELFORMATDESCRIPTOR (wingdi.h) is flat: the kernel writes it directly into
   the caller's buffer, so the 32-bit pointer is passed as it is. */
NTSTATUS WINAPI wow64_NtGdiDescribePixelFormat(UINT *args)
{
    HDC hdc = get_handle(&args);
    INT format = get_ulong(&args);
    UINT size = get_ulong(&args);
    PIXELFORMATDESCRIPTOR *descr = get_ptr(&args);

    return NtGdiDescribePixelFormat(hdc, format, size, descr);
}
