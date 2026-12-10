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
