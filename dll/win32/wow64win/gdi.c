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
