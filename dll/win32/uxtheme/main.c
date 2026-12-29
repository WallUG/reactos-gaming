/*
 * Win32 5.1 Themes
 *
 * Copyright (C) 2003 Kevin Koltzau
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301, USA
 */

#include "uxthemep.h"

/***********************************************************************/

BOOL WINAPI DllMain(HINSTANCE hInstDLL, DWORD fdwReason, LPVOID lpv)
{
    TRACE("%p 0x%x %p: stub\n", hInstDLL, fdwReason, lpv);
    switch(fdwReason) {
        case DLL_PROCESS_ATTACH:
            DisableThreadLibraryCalls(hInstDLL);
            UXTHEME_InitSystem(hInstDLL);
            break;
        case DLL_PROCESS_DETACH:
            UXTHEME_UnInitSystem(hInstDLL);
            break;
        case DLL_THREAD_ATTACH:
            break;
        case DLL_THREAD_DETACH:
            UXTHEME_DeleteParseErrorInfo();
            break;
    }
    return TRUE;
}

BOOL WINAPI BeginPanningFeedback(
    HWND hwnd
)
{
     TRACE("Here");
    return 1;
}
BOOL WINAPI EndPanningFeedback(
   HWND hwnd,
   BOOL fAnimateBack
)
{
    TRACE("Here");
    return 1;
}
BOOL WINAPI UpdatePanningFeedback(
     HWND hwnd,
     LONG lTotalOverpanOffsetX,
     LONG lTotalOverpanOffsetY,
     BOOL fInInertia
)
{
      TRACE("Here");
    return TRUE;
}

static LONG g_PreferredAppMode = 0;

VOID WINAPI RefreshImmersiveColorPolicyState(VOID)
{
    TRACE("()\n");
}

BOOL WINAPI ShouldAppsUseDarkMode(VOID)
{
    TRACE("()\n");
    return FALSE;
}

BOOL WINAPI AllowDarkModeForWindow(HWND hWnd, BOOL bAllow)
{
    TRACE("(%p, %d)\n", hWnd, bAllow);
    return (hWnd != NULL);
}

BOOL WINAPI GetIsImmersiveColorUsingHighContrast(LONG eMode)
{
    TRACE("(%ld)\n", eMode);
    return FALSE;
}

LONG WINAPI SetPreferredAppMode(LONG eMode)
{
    LONG prev = g_PreferredAppMode;
    TRACE("(%ld)\n", eMode);
    g_PreferredAppMode = eMode;
    return prev;
}

VOID WINAPI FlushMenuThemes(VOID)
{
    TRACE("()\n");
}

BOOL WINAPI IsDarkModeAllowedForWindow(HWND hWnd)
{
    TRACE("(%p)\n", hWnd);
    return FALSE;
}

BOOL WINAPI ShouldSystemUseDarkMode(VOID)
{
    TRACE("()\n");
    return FALSE;
}

BOOL WINAPI IsDarkModeAllowedForApp(VOID)
{
    TRACE("()\n");
    return FALSE;
}
