/*
 * PROJECT:     ReactOS Gaming (NT6)
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     WoW64 layer of win32k: thunks of the USER services
 *
 * Adapted from LiberNT (dll/win32/wow64win/user.c, the __REACTOS__ thunks)
 * to the services of this win32k (win32ss/include/ntuser.h).
 */

#include "wow64win.h"

PFNCLIENT32 Wow64ClientProcsA;
PFNCLIENT32 Wow64ClientProcsW;
BOOLEAN Wow64ClientProcsKnown;
PSERVERINFO Wow64ServerInfo;

/*
 * The connection of the 32-bit user32 to win32k: the shared USER section is
 * the one win32k mapped into the process, and 32-bit code reaches it only
 * below 4 GB.
 */
NTSTATUS WINAPI wow64_NtUserProcessConnect(UINT *args)
{
    HANDLE process = get_handle(&args);
    USERCONNECT32 *connect32 = get_ptr(&args);
    ULONG size = get_ulong(&args);
    USERCONNECT connect;
    NTSTATUS status;
    UINT i;

    if (!connect32 || size != sizeof(*connect32)) return STATUS_UNSUCCESSFUL;

    RtlZeroMemory(&connect, sizeof(connect));
    connect.ulVersion = connect32->ulVersion;
    connect.ulCurrentVersion = connect32->ulCurrentVersion;
    connect.dwDispatchCount = connect32->dwDispatchCount;
    status = NtUserProcessConnect(process, &connect, sizeof(connect));
    if (!NT_SUCCESS(status)) return status;

    if ((ULONG_PTR)connect.siClient.psi > MAXULONG ||
        (ULONG_PTR)connect.siClient.aheList > MAXULONG ||
        (ULONG_PTR)connect.siClient.pDispInfo > MAXULONG ||
        (ULONG_PTR)connect.siClient.DefWindowMsgs.abMsgs > MAXULONG ||
        (ULONG_PTR)connect.siClient.DefWindowSpecMsgs.abMsgs > MAXULONG)
    {
        DbgPrint("wow64win: the shared USER section is beyond 4 GB (%p)\n", connect.siClient.psi);
        return STATUS_INVALID_ADDRESS;
    }
    for (i = 0; i < FNID_NUM; i++)
        if ((ULONG_PTR)connect.siClient.awmControl[i].abMsgs > MAXULONG) return STATUS_INVALID_ADDRESS;

    if (process == NtCurrentProcess()) Wow64ServerInfo = connect.siClient.psi;

    connect32->ulVersion = connect.ulVersion;
    connect32->ulCurrentVersion = connect.ulCurrentVersion;
    connect32->dwDispatchCount = connect.dwDispatchCount;
    connect32->siClient.psi = PtrToUlong(connect.siClient.psi);
    connect32->siClient.aheList = PtrToUlong(connect.siClient.aheList);
    connect32->siClient.pDispInfo = PtrToUlong(connect.siClient.pDispInfo);
    /* A kernel address less a user one: 32-bit code only reads it */
    connect32->siClient.ulSharedDelta = (ULONG)connect.siClient.ulSharedDelta;
    for (i = 0; i < FNID_NUM; i++)
    {
        connect32->siClient.awmControl[i].maxMsgs = connect.siClient.awmControl[i].maxMsgs;
        connect32->siClient.awmControl[i].abMsgs = PtrToUlong(connect.siClient.awmControl[i].abMsgs);
    }
    connect32->siClient.DefWindowMsgs.maxMsgs = connect.siClient.DefWindowMsgs.maxMsgs;
    connect32->siClient.DefWindowMsgs.abMsgs = PtrToUlong(connect.siClient.DefWindowMsgs.abMsgs);
    connect32->siClient.DefWindowSpecMsgs.maxMsgs = connect.siClient.DefWindowSpecMsgs.maxMsgs;
    connect32->siClient.DefWindowSpecMsgs.abMsgs = PtrToUlong(connect.siClient.DefWindowSpecMsgs.abMsgs);
    return status;
}

/*
 * The client procedures of the 32-bit user32, widened: win32k keeps them for
 * this process (ppi->ClientProcs) and calls windows back with them; the
 * 32-bit tables stay here to map procedures in the callbacks.
 */
NTSTATUS WINAPI wow64_NtUserInitializeClientPfnArrays(UINT *args)
{
    const PFNCLIENT32 *procs_a32 = get_ptr(&args);
    const PFNCLIENT32 *procs_w32 = get_ptr(&args);
    const PFNCLIENTWORKER32 *workers32 = get_ptr(&args);
    HINSTANCE user_module = get_ptr(&args);
    ULONG_PTR procs_a[WOW64WIN_PFNCLIENT_COUNT], procs_w[WOW64WIN_PFNCLIENT_COUNT];
    ULONG_PTR workers[WOW64WIN_PFNCLIENTWORKER_COUNT];
    NTSTATUS status;
    UINT i;

    if (!procs_a32 || !procs_w32 || !workers32) return STATUS_INVALID_PARAMETER;

    for (i = 0; i < WOW64WIN_PFNCLIENT_COUNT; i++)
    {
        procs_a[i] = procs_a32->Functions[i];
        procs_w[i] = procs_w32->Functions[i];
    }
    for (i = 0; i < WOW64WIN_PFNCLIENTWORKER_COUNT; i++)
        workers[i] = workers32->Functions[i];

    status = NtUserInitializeClientPfnArrays((PPFNCLIENT)procs_a, (PPFNCLIENT)procs_w,
                                             (PPFNCLIENTWORKER)workers, user_module);
    if (!NT_SUCCESS(status)) return status;

    Wow64ClientProcsA = *procs_a32;
    Wow64ClientProcsW = *procs_w32;
    Wow64ClientProcsKnown = TRUE;
    return status;
}

/*
 * The routines of these calls take numbers, handles or pointers to data of the same
 * layout. A handle has to be sign-extended, as win32k creates them: the ones of GDI
 * have the top bit set once their entry has been used 128 times.
 */
static DWORD_PTR param_handle(DWORD_PTR param)
{
    return (DWORD_PTR)LongToHandle((LONG)param);
}

NTSTATUS WINAPI wow64_NtUserCallNoParam(UINT *args)
{
    DWORD routine = get_ulong(&args);

    return (NTSTATUS)NtUserCallNoParam(routine);
}

NTSTATUS WINAPI wow64_NtUserCallOneParam(UINT *args)
{
    DWORD_PTR param = get_ulong(&args);
    DWORD routine = get_ulong(&args);

    switch (routine)
    {
        case ONEPARAM_ROUTINE_WINDOWFROMDC:
        case ONEPARAM_ROUTINE_RELEASEDC:
        case ONEPARAM_ROUTINE_REALIZEPALETTE:
        case ONEPARAM_ROUTINE_REPLYMESSAGE: /* An LRESULT */
            param = param_handle(param);
            break;
    }

    return (NTSTATUS)NtUserCallOneParam(param, routine);
}

NTSTATUS WINAPI wow64_NtUserCallTwoParam(UINT *args)
{
    DWORD_PTR param1 = get_ulong(&args);
    DWORD_PTR param2 = get_ulong(&args);
    DWORD routine = get_ulong(&args);

    switch (routine)
    {
        case TWOPARAM_ROUTINE_SETGUITHRDHANDLE:
            param2 = param_handle(param2);
            break;
        case TWOPARAM_ROUTINE_ENABLEWINDOW:
        case TWOPARAM_ROUTINE_REDRAWTITLE:
        case TWOPARAM_ROUTINE_SETMENUBARHEIGHT:
        case TWOPARAM_ROUTINE_SHOWOWNEDPOPUPS:
        case TWOPARAM_ROUTINE_SWITCHTOTHISWINDOW:
        case TWOPARAM_ROUTINE_ROS_GETCALLPROCINFO:
        case TWOPARAM_ROUTINE_ROS_QUERYMENU:
        case TWOPARAM_ROUTINE_ROS_UPDATEUISTATE:
            param1 = param_handle(param1);
            break;
    }

    return (NTSTATUS)NtUserCallTwoParam(param1, param2, routine);
}

NTSTATUS WINAPI wow64_NtUserCallHwnd(UINT *args)
{
    HWND hwnd = get_handle(&args);
    DWORD routine = get_ulong(&args);

    return (NTSTATUS)NtUserCallHwnd(hwnd, routine);
}

NTSTATUS WINAPI wow64_NtUserCallHwndLock(UINT *args)
{
    HWND hwnd = get_handle(&args);
    DWORD routine = get_ulong(&args);

    return NtUserCallHwndLock(hwnd, routine);
}

NTSTATUS WINAPI wow64_NtUserCallHwndOpt(UINT *args)
{
    HWND hwnd = get_handle(&args);
    DWORD routine = get_ulong(&args);

    return HandleToUlong(NtUserCallHwndOpt(hwnd, routine));
}

NTSTATUS WINAPI wow64_NtUserCallHwndParam(UINT *args)
{
    HWND hwnd = get_handle(&args);
    DWORD_PTR param = get_ulong(&args);
    DWORD routine = get_ulong(&args);

    return NtUserCallHwndParam(hwnd, param, routine);
}

NTSTATUS WINAPI wow64_NtUserCallHwndParamLock(UINT *args)
{
    HWND hwnd = get_handle(&args);
    DWORD_PTR param = get_ulong(&args);
    DWORD routine = get_ulong(&args);

    if (routine == TWOPARAM_ROUTINE_VALIDATERGN)
        param = param_handle(param);

    return NtUserCallHwndParamLock(hwnd, param, routine);
}

NTSTATUS WINAPI wow64_NtUserGetThreadState(UINT *args)
{
    DWORD routine = get_ulong(&args);

    return (NTSTATUS)NtUserGetThreadState(routine);
}

NTSTATUS WINAPI wow64_NtUserFindExistingCursorIcon(UINT *args)
{
    UNICODE_STRING32 *module32 = get_ptr(&args);
    UNICODE_STRING32 *resource32 = get_ptr(&args);
    FINDEXISTINGCURICONPARAM *param = get_ptr(&args);  /* same layout */
    UNICODE_STRING module, resource;

    return HandleToUlong(NtUserFindExistingCursorIcon(unicode_str_32to64(&module, module32),
                                                      unicode_str_32to64(&resource, resource32),
                                                      param));
}

typedef struct
{
    UINT cbSize;
    UINT style;
    ULONG lpfnWndProc;
    INT cbClsExtra;
    INT cbWndExtra;
    ULONG hInstance;
    ULONG hIcon;
    ULONG hCursor;
    ULONG hbrBackground;
    ULONG lpszMenuName;
    ULONG lpszClassName;
    ULONG hIconSm;
} WNDCLASSEXW32;

typedef struct
{
    ULONG pszClientAnsiMenuName;
    ULONG pwszClientUnicodeMenuName;
    ULONG pusMenuName;
} CLSMENUNAME32;

C_ASSERT(sizeof(WNDCLASSEXW32) == 0x30);

NTSTATUS WINAPI wow64_NtUserRegisterClassExWOW(UINT *args)
{
    const WNDCLASSEXW32 *wc32 = get_ptr(&args);
    UNICODE_STRING32 *name32 = get_ptr(&args);
    UNICODE_STRING32 *version32 = get_ptr(&args);
    CLSMENUNAME32 *menu_name32 = get_ptr(&args);
    DWORD fnid = get_ulong(&args);
    DWORD flags = get_ulong(&args);
    DWORD *wow = get_ptr(&args);
    UNICODE_STRING name, version, menu_string;
    CLSMENUNAME menu_name, *menu_name_ptr = NULL;
    WNDCLASSEXW wc;

    if (!wc32 || wc32->cbSize != sizeof(*wc32))
    {
        set_last_error32(ERROR_INVALID_PARAMETER);
        return 0;
    }

    wc.cbSize = sizeof(wc);
    wc.style = wc32->style;
    wc.lpfnWndProc = ULongToPtr(wc32->lpfnWndProc);
    wc.cbClsExtra = wc32->cbClsExtra;
    wc.cbWndExtra = wc32->cbWndExtra;
    wc.hInstance = ULongToPtr(wc32->hInstance);
    wc.hIcon = LongToHandle(wc32->hIcon);
    wc.hCursor = LongToHandle(wc32->hCursor);
    wc.hbrBackground = LongToHandle(wc32->hbrBackground);
    wc.lpszMenuName = ULongToPtr(wc32->lpszMenuName);
    wc.lpszClassName = ULongToPtr(wc32->lpszClassName);
    wc.hIconSm = LongToHandle(wc32->hIconSm);

    if (menu_name32)
    {
        menu_name.pszClientAnsiMenuName = ULongToPtr(menu_name32->pszClientAnsiMenuName);
        menu_name.pwszClientUnicodeMenuName = ULongToPtr(menu_name32->pwszClientUnicodeMenuName);
        menu_name.pusMenuName = unicode_str_32to64(&menu_string, ULongToPtr(menu_name32->pusMenuName));
        menu_name_ptr = &menu_name;
    }

    return NtUserRegisterClassExWOW(&wc,
                                    unicode_str_32to64(&name, name32),
                                    unicode_str_32to64(&version, version32),
                                    menu_name_ptr,
                                    fnid,
                                    flags,
                                    wow);
}

NTSTATUS WINAPI wow64_NtUserGetClassInfo(UINT *args)
{
    HINSTANCE instance = get_ptr(&args);
    UNICODE_STRING32 *name32 = get_ptr(&args);
    WNDCLASSEXW32 *wc32 = get_ptr(&args);
    ULONG *menu_name32 = get_ptr(&args);
    BOOL ansi = get_ulong(&args);
    UNICODE_STRING name;
    WNDCLASSEXW wc;
    LPWSTR menu_name = NULL;
    BOOL ret;

    RtlZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    ret = NtUserGetClassInfo(instance, unicode_str_32to64(&name, name32), &wc, menu_name32 ? &menu_name : NULL, ansi);
    if (!ret) return 0;

    wc32->style = wc.style;
    wc32->lpfnWndProc = PtrToUlong(wc.lpfnWndProc);
    wc32->cbClsExtra = wc.cbClsExtra;
    wc32->cbWndExtra = wc.cbWndExtra;
    wc32->hInstance = PtrToUlong(wc.hInstance);
    wc32->hIcon = HandleToUlong(wc.hIcon);
    wc32->hCursor = HandleToUlong(wc.hCursor);
    wc32->hbrBackground = HandleToUlong(wc.hbrBackground);
    wc32->lpszMenuName = PtrToUlong(wc.lpszMenuName);
    wc32->lpszClassName = PtrToUlong(wc.lpszClassName);
    wc32->hIconSm = HandleToUlong(wc.hIconSm);
    if (menu_name32) *menu_name32 = PtrToUlong(menu_name);
    return ret;
}

/* LARGE_STRING of the i386 user32; a class name may also be an atom */
typedef struct
{
    ULONG Length;
    ULONG MaximumLength:31;
    ULONG bAnsi:1;
    ULONG Buffer;
} LARGE_STRING32;

C_ASSERT(sizeof(LARGE_STRING32) == 0xc);

static PLARGE_STRING large_str_32to64(LARGE_STRING *str, const LARGE_STRING32 *str32)
{
    if ((ULONG_PTR)str32 <= 0xffff) return (PLARGE_STRING)str32;
    str->Length = str32->Length;
    str->MaximumLength = str32->MaximumLength;
    str->bAnsi = str32->bAnsi;
    str->Buffer = ULongToPtr(str32->Buffer);
    return str;
}

NTSTATUS WINAPI wow64_NtUserCreateWindowEx(UINT *args)
{
    DWORD ex_style = get_ulong(&args);
    LARGE_STRING32 *class_name32 = get_ptr(&args);
    LARGE_STRING32 *version32 = get_ptr(&args);
    LARGE_STRING32 *window_name32 = get_ptr(&args);
    DWORD style = get_ulong(&args);
    int x = get_ulong(&args);
    int y = get_ulong(&args);
    int width = get_ulong(&args);
    int height = get_ulong(&args);
    HWND parent = get_handle(&args);
    HMENU menu = get_handle(&args);
    HINSTANCE instance = get_ptr(&args);
    PVOID params = get_ptr(&args);
    DWORD flags = get_ulong(&args);
    PVOID acbi_buffer = get_ptr(&args);
    LARGE_STRING class_name, version, window_name;

    return HandleToUlong(NtUserCreateWindowEx(ex_style,
                                              large_str_32to64(&class_name, class_name32),
                                              large_str_32to64(&version, version32),
                                              large_str_32to64(&window_name, window_name32),
                                              style, x, y, width, height,
                                              parent, menu, instance, params, flags, acbi_buffer));
}

NTSTATUS WINAPI wow64_NtUserDestroyWindow(UINT *args)
{
    HWND hwnd = get_handle(&args);

    return NtUserDestroyWindow(hwnd);
}

NTSTATUS WINAPI wow64_NtUserDefSetText(UINT *args)
{
    HWND hwnd = get_handle(&args);
    LARGE_STRING32 *text32 = get_ptr(&args);
    LARGE_STRING text;

    return NtUserDefSetText(hwnd, large_str_32to64(&text, text32));
}

/*
 * A message 32-bit code hands to win32k: its lParam in the native layout
 * when it points to a structure with pointers or handles, back in the 32-bit
 * one after the call; a number is sign extended, as LPARAM is. As Wine and
 * LiberNT (message_call_32to64).
 */
static BOOL message_call(HWND hwnd, UINT msg, WPARAM wparam, ULONG lparam32, ULONG_PTR result_info, DWORD type, BOOL ansi)
{
    LPARAM lparam = (LONG)lparam32;
    BOOL ret;

    if (!lparam32) return NtUserMessageCall(hwnd, msg, wparam, 0, result_info, type, ansi);

    switch (msg)
    {
        case WM_NCCREATE:
        case WM_CREATE:
        {
            CREATESTRUCT32 *cs32 = ULongToPtr(lparam32);
            CREATESTRUCTW cs;

            cs.lpCreateParams = ULongToPtr(cs32->lpCreateParams);
            cs.hInstance = ULongToPtr(cs32->hInstance);
            cs.hMenu = LongToHandle(cs32->hMenu);
            cs.hwndParent = LongToHandle(cs32->hwndParent);
            cs.cy = cs32->cy;
            cs.cx = cs32->cx;
            cs.y = cs32->y;
            cs.x = cs32->x;
            cs.style = cs32->style;
            cs.lpszName = ULongToPtr(cs32->lpszName);
            cs.lpszClass = ULongToPtr(cs32->lpszClass);
            cs.dwExStyle = cs32->dwExStyle;
            ret = NtUserMessageCall(hwnd, msg, wparam, (LPARAM)&cs, result_info, type, ansi);
            cs32->lpCreateParams = PtrToUlong(cs.lpCreateParams);
            cs32->hInstance = PtrToUlong(cs.hInstance);
            cs32->hMenu = HandleToUlong(cs.hMenu);
            cs32->hwndParent = HandleToUlong(cs.hwndParent);
            cs32->cy = cs.cy;
            cs32->cx = cs.cx;
            cs32->y = cs.y;
            cs32->x = cs.x;
            cs32->style = cs.style;
            cs32->dwExStyle = cs.dwExStyle;
            return ret;
        }

        case WM_WINDOWPOSCHANGING:
        case WM_WINDOWPOSCHANGED:
        {
            WINDOWPOS32 *winpos32 = ULongToPtr(lparam32);
            WINDOWPOS winpos;

            winpos_32to64(&winpos, winpos32);
            ret = NtUserMessageCall(hwnd, msg, wparam, (LPARAM)&winpos, result_info, type, ansi);
            winpos_64to32(&winpos, winpos32);
            return ret;
        }

        case WM_NCCALCSIZE:
            if (wparam)
            {
                NCCALCSIZE_PARAMS32 *params32 = ULongToPtr(lparam32);
                NCCALCSIZE_PARAMS params;
                WINDOWPOS winpos;

                params.rgrc[0] = params32->rgrc[0];
                params.rgrc[1] = params32->rgrc[1];
                params.rgrc[2] = params32->rgrc[2];
                params.lppos = params32->lppos ? &winpos : NULL;
                if (params32->lppos) winpos_32to64(&winpos, ULongToPtr(params32->lppos));
                ret = NtUserMessageCall(hwnd, msg, wparam, (LPARAM)&params, result_info, type, ansi);
                params32->rgrc[0] = params.rgrc[0];
                params32->rgrc[1] = params.rgrc[1];
                params32->rgrc[2] = params.rgrc[2];
                if (params32->lppos) winpos_64to32(&winpos, ULongToPtr(params32->lppos));
                return ret;
            }
            break;

        case WM_COMPAREITEM:
        {
            COMPAREITEMSTRUCT32 *cis32 = ULongToPtr(lparam32);
            COMPAREITEMSTRUCT cis;

            cis.CtlType = cis32->CtlType;
            cis.CtlID = cis32->CtlID;
            cis.hwndItem = LongToHandle(cis32->hwndItem);
            cis.itemID1 = cis32->itemID1;
            cis.itemData1 = cis32->itemData1;
            cis.itemID2 = cis32->itemID2;
            cis.itemData2 = cis32->itemData2;
            cis.dwLocaleId = cis32->dwLocaleId;
            return NtUserMessageCall(hwnd, msg, wparam, (LPARAM)&cis, result_info, type, ansi);
        }

        case WM_DELETEITEM:
        {
            DELETEITEMSTRUCT32 *dis32 = ULongToPtr(lparam32);
            DELETEITEMSTRUCT dis;

            dis.CtlType = dis32->CtlType;
            dis.CtlID = dis32->CtlID;
            dis.itemID = dis32->itemID;
            dis.hwndItem = LongToHandle(dis32->hwndItem);
            dis.itemData = dis32->itemData;
            return NtUserMessageCall(hwnd, msg, wparam, (LPARAM)&dis, result_info, type, ansi);
        }

        case WM_MEASUREITEM:
        {
            MEASUREITEMSTRUCT32 *mis32 = ULongToPtr(lparam32);
            MEASUREITEMSTRUCT mis;

            mis.CtlType = mis32->CtlType;
            mis.CtlID = mis32->CtlID;
            mis.itemID = mis32->itemID;
            mis.itemWidth = mis32->itemWidth;
            mis.itemHeight = mis32->itemHeight;
            mis.itemData = mis32->itemData;
            ret = NtUserMessageCall(hwnd, msg, wparam, (LPARAM)&mis, result_info, type, ansi);
            mis32->CtlType = mis.CtlType;
            mis32->CtlID = mis.CtlID;
            mis32->itemID = mis.itemID;
            mis32->itemWidth = mis.itemWidth;
            mis32->itemHeight = mis.itemHeight;
            mis32->itemData = (ULONG)mis.itemData;
            return ret;
        }

        case WM_DRAWITEM:
        {
            DRAWITEMSTRUCT32 *dis32 = ULongToPtr(lparam32);
            DRAWITEMSTRUCT dis;

            dis.CtlType = dis32->CtlType;
            dis.CtlID = dis32->CtlID;
            dis.itemID = dis32->itemID;
            dis.itemAction = dis32->itemAction;
            dis.itemState = dis32->itemState;
            dis.hwndItem = LongToHandle(dis32->hwndItem);
            dis.hDC = LongToHandle(dis32->hDC);
            dis.rcItem = dis32->rcItem;
            dis.itemData = dis32->itemData;
            return NtUserMessageCall(hwnd, msg, wparam, (LPARAM)&dis, result_info, type, ansi);
        }

        case WM_COPYDATA:
        {
            COPYDATASTRUCT32 *cds32 = ULongToPtr(lparam32);
            COPYDATASTRUCT cds;

            cds.dwData = cds32->dwData;
            cds.cbData = cds32->cbData;
            cds.lpData = ULongToPtr(cds32->lpData);
            return NtUserMessageCall(hwnd, msg, wparam, (LPARAM)&cds, result_info, type, ansi);
        }

        case WM_HELP:
        {
            HELPINFO32 *hi32 = ULongToPtr(lparam32);
            HELPINFO hi;

            hi.cbSize = sizeof(hi);
            hi.iContextType = hi32->iContextType;
            hi.iCtrlId = hi32->iCtrlId;
            hi.hItemHandle = LongToHandle(hi32->hItemHandle);
            hi.dwContextId = hi32->dwContextId;
            hi.MousePos = hi32->MousePos;
            return NtUserMessageCall(hwnd, msg, wparam, (LPARAM)&hi, result_info, type, ansi);
        }

        case WM_GETDLGCODE:
        {
            MSG32 *msg32 = ULongToPtr(lparam32);
            MSG msg64;

            msg64.hwnd = LongToHandle(msg32->hwnd);
            msg64.message = msg32->message;
            msg64.wParam = msg32->wParam;
            msg64.lParam = msg32->lParam;
            msg64.time = msg32->time;
            msg64.pt = msg32->pt;
            return NtUserMessageCall(hwnd, msg, wparam, (LPARAM)&msg64, result_info, type, ansi);
        }

        case WM_NEXTMENU:
        {
            MDINEXTMENU32 *next32 = ULongToPtr(lparam32);
            MDINEXTMENU next;

            next.hmenuIn = LongToHandle(next32->hmenuIn);
            next.hmenuNext = LongToHandle(next32->hmenuNext);
            next.hwndNext = LongToHandle(next32->hwndNext);
            ret = NtUserMessageCall(hwnd, msg, wparam, (LPARAM)&next, result_info, type, ansi);
            next32->hmenuIn = HandleToUlong(next.hmenuIn);
            next32->hmenuNext = HandleToUlong(next.hmenuNext);
            next32->hwndNext = HandleToUlong(next.hwndNext);
            return ret;
        }
    }

    return NtUserMessageCall(hwnd, msg, wparam, lparam, result_info, type, ansi);
}

/* What ResultInfo points to, by the type of the call (win32ss/user/ntuser/message.c) */
typedef struct
{
    UINT uFlags;
    UINT uTimeout;
    ULONG Result;
} DOSENDMESSAGE32;

typedef struct
{
    ULONG CallBack;
    ULONG Context;
} CALL_BACK_INFO32;

typedef struct
{
    DWORD flags;
    DWORD recipients;
    ULONG hDesk;
    ULONG hWnd;
    LUID luid;
} BROADCASTPARM32;

NTSTATUS WINAPI wow64_NtUserMessageCall(UINT *args)
{
    HWND hwnd = get_handle(&args);
    UINT msg = get_ulong(&args);
    WPARAM wparam = get_ulong(&args);
    ULONG lparam = get_ulong(&args);
    PVOID result_info32 = get_ptr(&args);
    DWORD type = get_ulong(&args);
    BOOL ansi = get_ulong(&args);
    BOOL ret;

    switch (type)
    {
        /* An LRESULT */
        case FNID_DEFWINDOWPROC:
        case FNID_CALLWNDPROC:
        case FNID_CALLWNDPROCRET:
        case FNID_SCROLLBAR:
        case FNID_DESKTOP:
        case FNID_MENU:
        case FNID_SENDMESSAGE:
            if (result_info32)
            {
                /* Unchanged when win32k does not write it */
                LRESULT result = *(LONG *)result_info32;

                ret = message_call(hwnd, msg, wparam, lparam, (ULONG_PTR)&result, type, ansi);
                *(LONG *)result_info32 = (LONG)result;
                return ret;
            }
            return message_call(hwnd, msg, wparam, lparam, 0, type, ansi);

        case FNID_SENDMESSAGEFF:
        case FNID_SENDMESSAGEWTOOPTION:
            if (result_info32)
            {
                DOSENDMESSAGE32 *dsm32 = result_info32;
                DOSENDMESSAGE dsm;

                dsm.uFlags = dsm32->uFlags;
                dsm.uTimeout = dsm32->uTimeout;
                dsm.Result = dsm32->Result;
                ret = message_call(hwnd, msg, wparam, lparam, (ULONG_PTR)&dsm, type, ansi);
                dsm32->uFlags = dsm.uFlags;
                dsm32->uTimeout = dsm.uTimeout;
                dsm32->Result = (ULONG)dsm.Result;
                return ret;
            }
            return message_call(hwnd, msg, wparam, lparam, 0, type, ansi);

        case FNID_SENDMESSAGECALLBACK:
            if (result_info32)
            {
                CALL_BACK_INFO32 *info32 = result_info32;
                CALL_BACK_INFO info;

                info.CallBack = ULongToPtr(info32->CallBack);
                info.Context = info32->Context;
                return message_call(hwnd, msg, wparam, lparam, (ULONG_PTR)&info, type, ansi);
            }
            return message_call(hwnd, msg, wparam, lparam, 0, type, ansi);

        case FNID_BROADCASTSYSTEMMESSAGE:
            if (result_info32)
            {
                BROADCASTPARM32 *parm32 = result_info32;
                BROADCASTPARM parm;

                parm.flags = parm32->flags;
                parm.recipients = parm32->recipients;
                parm.hDesk = LongToHandle(parm32->hDesk);
                parm.hWnd = LongToHandle(parm32->hWnd);
                parm.luid = parm32->luid;
                ret = message_call(hwnd, msg, wparam, lparam, (ULONG_PTR)&parm, type, ansi);
                parm32->flags = parm.flags;
                parm32->recipients = parm.recipients;
                parm32->hDesk = HandleToUlong(parm.hDesk);
                parm32->hWnd = HandleToUlong(parm.hWnd);
                parm32->luid = parm.luid;
                return ret;
            }
            return message_call(hwnd, msg, wparam, lparam, 0, type, ansi);
    }

    /* FNID_SENDNOTIFYMESSAGE, FNID_MESSAGEWND: nothing behind ResultInfo */
    return message_call(hwnd, msg, wparam, lparam, (ULONG_PTR)result_info32, type, ansi);
}

/* Numbers, handles and pointers to data of the same layout in both: no conversion */
NTSTATUS WINAPI wow64_NtUserShowWindow(UINT *args)
{
    HWND hwnd = get_handle(&args);
    LONG cmd = get_ulong(&args);

    return NtUserShowWindow(hwnd, cmd);
}

NTSTATUS WINAPI wow64_NtUserShowWindowAsync(UINT *args)
{
    HWND hwnd = get_handle(&args);
    LONG cmd = get_ulong(&args);

    return NtUserShowWindowAsync(hwnd, cmd);
}

NTSTATUS WINAPI wow64_NtUserSetWindowPos(UINT *args)
{
    HWND hwnd = get_handle(&args);
    HWND after = get_handle(&args);
    int x = get_ulong(&args);
    int y = get_ulong(&args);
    int cx = get_ulong(&args);
    int cy = get_ulong(&args);
    UINT flags = get_ulong(&args);

    return NtUserSetWindowPos(hwnd, after, x, y, cx, cy, flags);
}

NTSTATUS WINAPI wow64_NtUserMoveWindow(UINT *args)
{
    HWND hwnd = get_handle(&args);
    int x = get_ulong(&args);
    int y = get_ulong(&args);
    int width = get_ulong(&args);
    int height = get_ulong(&args);
    BOOL repaint = get_ulong(&args);

    return NtUserMoveWindow(hwnd, x, y, width, height, repaint);
}

NTSTATUS WINAPI wow64_NtUserGetDC(UINT *args)
{
    HWND hwnd = get_handle(&args);

    return HandleToUlong(NtUserGetDC(hwnd));
}

NTSTATUS WINAPI wow64_NtUserGetDCEx(UINT *args)
{
    HWND hwnd = get_handle(&args);
    HANDLE region = get_handle(&args);
    ULONG flags = get_ulong(&args);

    return HandleToUlong(NtUserGetDCEx(hwnd, region, flags));
}

NTSTATUS WINAPI wow64_NtUserGetWindowDC(UINT *args)
{
    HWND hwnd = get_handle(&args);

    return HandleToUlong(NtUserGetWindowDC(hwnd));
}

NTSTATUS WINAPI wow64_NtUserRedrawWindow(UINT *args)
{
    HWND hwnd = get_handle(&args);
    const RECT *rect = get_ptr(&args);
    HRGN region = get_handle(&args);
    UINT flags = get_ulong(&args);

    return NtUserRedrawWindow(hwnd, rect, region, flags);
}

NTSTATUS WINAPI wow64_NtUserInvalidateRect(UINT *args)
{
    HWND hwnd = get_handle(&args);
    const RECT *rect = get_ptr(&args);
    BOOL erase = get_ulong(&args);

    return NtUserInvalidateRect(hwnd, rect, erase);
}

NTSTATUS WINAPI wow64_NtUserInvalidateRgn(UINT *args)
{
    HWND hwnd = get_handle(&args);
    HRGN region = get_handle(&args);
    BOOL erase = get_ulong(&args);

    return NtUserInvalidateRgn(hwnd, region, erase);
}

NTSTATUS WINAPI wow64_NtUserValidateRect(UINT *args)
{
    HWND hwnd = get_handle(&args);
    const RECT *rect = get_ptr(&args);

    return NtUserValidateRect(hwnd, rect);
}

NTSTATUS WINAPI wow64_NtUserGetUpdateRect(UINT *args)
{
    HWND hwnd = get_handle(&args);
    RECT *rect = get_ptr(&args);
    BOOL erase = get_ulong(&args);

    return NtUserGetUpdateRect(hwnd, rect, erase);
}

NTSTATUS WINAPI wow64_NtUserGetUpdateRgn(UINT *args)
{
    HWND hwnd = get_handle(&args);
    HRGN region = get_handle(&args);
    BOOL erase = get_ulong(&args);

    return NtUserGetUpdateRgn(hwnd, region, erase);
}

NTSTATUS WINAPI wow64_NtUserSetFocus(UINT *args)
{
    HWND hwnd = get_handle(&args);

    return HandleToUlong(NtUserSetFocus(hwnd));
}

NTSTATUS WINAPI wow64_NtUserSetActiveWindow(UINT *args)
{
    HWND hwnd = get_handle(&args);

    return HandleToUlong(NtUserSetActiveWindow(hwnd));
}

NTSTATUS WINAPI wow64_NtUserGetForegroundWindow(UINT *args)
{
    (void)args;
    return HandleToUlong(NtUserGetForegroundWindow());
}

NTSTATUS WINAPI wow64_NtUserSetCapture(UINT *args)
{
    HWND hwnd = get_handle(&args);

    return HandleToUlong(NtUserSetCapture(hwnd));
}

NTSTATUS WINAPI wow64_NtUserSetWindowLong(UINT *args)
{
    HWND hwnd = get_handle(&args);
    DWORD index = get_ulong(&args);
    LONG value = get_ulong(&args);
    BOOL ansi = get_ulong(&args);

    /* win32k only takes the indexes of a pointer with the size of a pointer */
    switch ((INT)index)
    {
    case GWLP_HINSTANCE:
    case GWLP_WNDPROC:
        return NtUserSetWindowLongPtr(hwnd, index, (ULONG)value, ansi);
    case GWLP_HWNDPARENT:
        return NtUserSetWindowLongPtr(hwnd, index, (LONG_PTR)value, ansi);
    }

    return NtUserSetWindowLong(hwnd, index, value, ansi);
}

NTSTATUS WINAPI wow64_NtUserGetCPD(UINT *args)
{
    HWND hwnd = get_handle(&args);
    GETCPD flags = get_ulong(&args);
    ULONG_PTR proc = get_ulong(&args);

    return (NTSTATUS)NtUserGetCPD(hwnd, flags, proc);
}

NTSTATUS WINAPI wow64_NtUserGetSystemMenu(UINT *args)
{
    HWND hwnd = get_handle(&args);
    BOOL revert = get_ulong(&args);

    return HandleToUlong(NtUserGetSystemMenu(hwnd, revert));
}

NTSTATUS WINAPI wow64_NtUserDrawCaption(UINT *args)
{
    HWND hwnd = get_handle(&args);
    HDC hdc = get_handle(&args);
    LPCRECT rect = get_ptr(&args);
    UINT flags = get_ulong(&args);

    return NtUserDrawCaption(hwnd, hdc, rect, flags);
}

NTSTATUS WINAPI wow64_NtUserGetKeyState(UINT *args)
{
    INT key = get_ulong(&args);

    return NtUserGetKeyState(key);
}

NTSTATUS WINAPI wow64_NtUserGetAsyncKeyState(UINT *args)
{
    INT key = get_ulong(&args);

    return NtUserGetAsyncKeyState(key);
}

NTSTATUS WINAPI wow64_NtUserSetCursor(UINT *args)
{
    HCURSOR cursor = get_handle(&args);

    return HandleToUlong(NtUserSetCursor(cursor));
}

NTSTATUS WINAPI wow64_NtUserSetWindowRgn(UINT *args)
{
    HWND hwnd = get_handle(&args);
    HRGN region = get_handle(&args);
    BOOL redraw = get_ulong(&args);

    return NtUserSetWindowRgn(hwnd, region, redraw);
}

NTSTATUS WINAPI wow64_NtUserGetAncestor(UINT *args)
{
    HWND hwnd = get_handle(&args);
    UINT type = get_ulong(&args);

    return HandleToUlong(NtUserGetAncestor(hwnd, type));
}

NTSTATUS WINAPI wow64_NtUserSetParent(UINT *args)
{
    HWND child = get_handle(&args);
    HWND parent = get_handle(&args);

    return HandleToUlong(NtUserSetParent(child, parent));
}

NTSTATUS WINAPI wow64_NtUserQueryWindow(UINT *args)
{
    HWND hwnd = get_handle(&args);
    DWORD index = get_ulong(&args);

    return (NTSTATUS)NtUserQueryWindow(hwnd, index);
}

/* WINDOWPLACEMENT, TITLEBARINFO, SCROLLBARINFO, SBDATA and SCROLLINFO: the same layout in both */
NTSTATUS WINAPI wow64_NtUserGetWindowPlacement(UINT *args)
{
    HWND hwnd = get_handle(&args);
    WINDOWPLACEMENT *placement = get_ptr(&args);

    return NtUserGetWindowPlacement(hwnd, placement);
}

NTSTATUS WINAPI wow64_NtUserGetTitleBarInfo(UINT *args)
{
    HWND hwnd = get_handle(&args);
    TITLEBARINFO *info = get_ptr(&args);

    return NtUserGetTitleBarInfo(hwnd, info);
}

NTSTATUS WINAPI wow64_NtUserGetScrollBarInfo(UINT *args)
{
    HWND hwnd = get_handle(&args);
    LONG id = get_ulong(&args);
    SCROLLBARINFO *info = get_ptr(&args);

    return NtUserGetScrollBarInfo(hwnd, id, info);
}

NTSTATUS WINAPI wow64_NtUserSBGetParms(UINT *args)
{
    HWND hwnd = get_handle(&args);
    int bar = get_ulong(&args);
    PSBDATA data = get_ptr(&args);
    SCROLLINFO *info = get_ptr(&args);

    return NtUserSBGetParms(hwnd, bar, data, info);
}

/* PAINTSTRUCT starts with the HDC */
typedef struct
{
    ULONG hdc;
    BOOL fErase;
    RECT rcPaint;
    BOOL fRestore;
    BOOL fIncUpdate;
    BYTE rgbReserved[32];
} PAINTSTRUCT32;

C_ASSERT(sizeof(PAINTSTRUCT32) == 0x40);

static PAINTSTRUCT *paintstruct_32to64(PAINTSTRUCT *ps, const PAINTSTRUCT32 *ps32)
{
    if (!ps32) return NULL;
    ps->hdc = LongToHandle(ps32->hdc);
    ps->fErase = ps32->fErase;
    ps->rcPaint = ps32->rcPaint;
    ps->fRestore = ps32->fRestore;
    ps->fIncUpdate = ps32->fIncUpdate;
    memcpy(ps->rgbReserved, ps32->rgbReserved, sizeof(ps->rgbReserved));
    return ps;
}

static void paintstruct_64to32(PAINTSTRUCT32 *ps32, const PAINTSTRUCT *ps)
{
    ps32->hdc = HandleToUlong(ps->hdc);
    ps32->fErase = ps->fErase;
    ps32->rcPaint = ps->rcPaint;
    ps32->fRestore = ps->fRestore;
    ps32->fIncUpdate = ps->fIncUpdate;
    memcpy(ps32->rgbReserved, ps->rgbReserved, sizeof(ps32->rgbReserved));
}

NTSTATUS WINAPI wow64_NtUserBeginPaint(UINT *args)
{
    HWND hwnd = get_handle(&args);
    PAINTSTRUCT32 *ps32 = get_ptr(&args);
    PAINTSTRUCT ps;
    HDC hdc;

    RtlZeroMemory(&ps, sizeof(ps));
    hdc = NtUserBeginPaint(hwnd, ps32 ? &ps : NULL);
    if (ps32) paintstruct_64to32(ps32, &ps);
    return HandleToUlong(hdc);
}

NTSTATUS WINAPI wow64_NtUserEndPaint(UINT *args)
{
    HWND hwnd = get_handle(&args);
    const PAINTSTRUCT32 *ps32 = get_ptr(&args);
    PAINTSTRUCT ps;

    return NtUserEndPaint(hwnd, paintstruct_32to64(&ps, ps32));
}

NTSTATUS WINAPI wow64_NtUserValidateTimerCallback(UINT *args)
{
    TIMERPROC proc = get_ptr(&args);

    return NtUserValidateTimerCallback((LPARAM)proc);
}

NTSTATUS WINAPI wow64_NtUserGetMessage(UINT *args)
{
    MSG32 *msg32 = get_ptr(&args);
    HWND hwnd = get_handle(&args);
    UINT first = get_ulong(&args);
    UINT last = get_ulong(&args);
    MSG msg;
    INT ret;

    ret = NtUserGetMessage(&msg, hwnd, first, last);
    if (ret != -1) msg_64to32(&msg, msg32);
    return ret;
}

NTSTATUS WINAPI wow64_NtUserPeekMessage(UINT *args)
{
    MSG32 *msg32 = get_ptr(&args);
    HWND hwnd = get_handle(&args);
    UINT first = get_ulong(&args);
    UINT last = get_ulong(&args);
    UINT flags = get_ulong(&args);
    MSG msg;

    if (!NtUserPeekMessage(msg32 ? &msg : NULL, hwnd, first, last, flags)) return FALSE;
    msg_64to32(&msg, msg32);
    return TRUE;
}

NTSTATUS WINAPI wow64_NtUserTranslateMessage(UINT *args)
{
    const MSG32 *msg32 = get_ptr(&args);
    UINT flags = get_ulong(&args);
    MSG msg;

    return NtUserTranslateMessage(msg_32to64(&msg, msg32), flags);
}

NTSTATUS WINAPI wow64_NtUserDispatchMessage(UINT *args)
{
    const MSG32 *msg32 = get_ptr(&args);
    MSG msg;

    return NtUserDispatchMessage(msg_32to64(&msg, msg32));
}

NTSTATUS WINAPI wow64_NtUserCallMsgFilter(UINT *args)
{
    MSG32 *msg32 = get_ptr(&args);
    INT code = get_ulong(&args);
    MSG msg;
    BOOL ret;

    if (!msg32) return NtUserCallMsgFilter(NULL, code);
    msg.hwnd = LongToHandle(msg32->hwnd);
    msg.message = msg32->message;
    msg.wParam = msg32->wParam;
    msg.lParam = msg32->lParam;
    msg.time = msg32->time;
    msg.pt = msg32->pt;
    ret = NtUserCallMsgFilter(&msg, code);
    msg32->hwnd = HandleToUlong(msg.hwnd);
    msg32->message = msg.message;
    msg32->wParam = (ULONG)msg.wParam;
    msg32->lParam = (LONG)msg.lParam;
    msg32->time = msg.time;
    msg32->pt = msg.pt;
    return ret;
}

NTSTATUS WINAPI wow64_NtUserGetClassName(UINT *args)
{
    HWND hwnd = get_handle(&args);
    BOOL real = get_ulong(&args);
    UNICODE_STRING32 *name32 = get_ptr(&args);
    UNICODE_STRING name;
    INT ret;

    ret = NtUserGetClassName(hwnd, real, unicode_str_32to64(&name, name32));
    if (name32) name32->Length = name.Length;
    return ret;
}

NTSTATUS WINAPI wow64_NtUserRegisterWindowMessage(UINT *args)
{
    UNICODE_STRING32 *name32 = get_ptr(&args);
    UNICODE_STRING name;

    return NtUserRegisterWindowMessage(unicode_str_32to64(&name, name32));
}

/* The class name may be an atom in Buffer: ULongToPtr keeps it */
NTSTATUS WINAPI wow64_NtUserFindWindowEx(UINT *args)
{
    HWND parent = get_handle(&args);
    HWND child = get_handle(&args);
    UNICODE_STRING32 *class32 = get_ptr(&args);
    UNICODE_STRING32 *title32 = get_ptr(&args);
    DWORD unknown = get_ulong(&args);
    UNICODE_STRING class, title;

    return HandleToUlong(NtUserFindWindowEx(parent, child,
                                            unicode_str_32to64(&class, class32),
                                            unicode_str_32to64(&title, title32),
                                            unknown));
}

/* win32k writes the name into the 32-bit buffer and leaves Length alone */
NTSTATUS WINAPI wow64_NtUserGetAtomName(UINT *args)
{
    ATOM atom = get_ulong(&args);
    UNICODE_STRING32 *name32 = get_ptr(&args);
    UNICODE_STRING name;

    return NtUserGetAtomName(atom, unicode_str_32to64(&name, name32));
}

/*
 * The menu names are the pointers user32 gave when registering the class, for
 * it to free them. This win32k does not return them yet (UserUnregisterClass
 * gets NULL), so they go and come back as they are.
 */
NTSTATUS WINAPI wow64_NtUserUnregisterClass(UINT *args)
{
    UNICODE_STRING32 *name32 = get_ptr(&args);
    HINSTANCE instance = get_ptr(&args);
    CLSMENUNAME32 *menu_name32 = get_ptr(&args);
    UNICODE_STRING name;
    CLSMENUNAME menu_name;
    BOOL ret;

    if (menu_name32)
    {
        menu_name.pszClientAnsiMenuName = ULongToPtr(menu_name32->pszClientAnsiMenuName);
        menu_name.pwszClientUnicodeMenuName = ULongToPtr(menu_name32->pwszClientUnicodeMenuName);
        menu_name.pusMenuName = ULongToPtr(menu_name32->pusMenuName);
    }

    ret = NtUserUnregisterClass(unicode_str_32to64(&name, name32), instance,
                                menu_name32 ? &menu_name : NULL);

    if (ret && menu_name32)
    {
        menu_name32->pszClientAnsiMenuName = PtrToUlong(menu_name.pszClientAnsiMenuName);
        menu_name32->pwszClientUnicodeMenuName = PtrToUlong(menu_name.pwszClientUnicodeMenuName);
        menu_name32->pusMenuName = PtrToUlong(menu_name.pusMenuName);
    }
    return ret;
}

/* The monitors come back as handles: a 64-bit list is filled and narrowed */
NTSTATUS WINAPI wow64_NtUserEnumDisplayMonitors(UINT *args)
{
    HDC hdc = get_handle(&args);
    LPCRECT clip = get_ptr(&args);
    ULONG *monitors32 = get_ptr(&args);
    LPRECT rects = get_ptr(&args);   /* same layout */
    DWORD size = get_ulong(&args);
    HMONITOR *monitors = NULL;
    INT ret, i;

    if (monitors32 && size && !(monitors = Wow64AllocateTemp(size * sizeof(*monitors))))
    {
        set_last_error32(ERROR_NOT_ENOUGH_MEMORY);
        return -1;
    }

    ret = NtUserEnumDisplayMonitors(hdc, clip, monitors32 ? monitors : NULL, rects, size);
    if (monitors)
    {
        for (i = 0; i < ret && (DWORD)i < size; i++)
            monitors32[i] = HandleToUlong(monitors[i]);
    }
    return ret;
}

/* DEVMODEW and the video parameters have the same layout in both */
NTSTATUS WINAPI wow64_NtUserChangeDisplaySettings(UINT *args)
{
    UNICODE_STRING32 *device32 = get_ptr(&args);
    LPDEVMODEW devmode = get_ptr(&args);
    DWORD flags = get_ulong(&args);
    LPVOID param = get_ptr(&args);
    UNICODE_STRING device;

    return NtUserChangeDisplaySettings(unicode_str_32to64(&device, device32), devmode, flags, param);
}

/* CURSORDATA of the i386 user32 (win32ss/include/ntuser.h), after LiberNT */
typedef struct
{
    ULONG lpName;
    ULONG lpModName;
    USHORT rt;
    USHORT dummy;
    ULONG CURSORF_flags;
    SHORT xHotspot;
    SHORT yHotspot;
    ULONG hbmMask;
    ULONG hbmColor;
    ULONG hbmAlpha;
    RECT rcBounds;
    ULONG hbmUserAlpha;
    ULONG bpp;
    ULONG cx;
    ULONG cy;
    UINT cpcur;
    UINT cicur;
    ULONG aspcur;
    ULONG aicur;
    ULONG ajifRate;
    UINT iicur;
} CURSORDATA32;

C_ASSERT(sizeof(CURSORDATA32) == 0x58);
C_ASSERT(FIELD_OFFSET(CURSORDATA32, hbmMask) == 0x14);
C_ASSERT(FIELD_OFFSET(CURSORDATA32, aspcur) == 0x48);
C_ASSERT(sizeof(CURSORDATA) == 0x88);
C_ASSERT(FIELD_OFFSET(CURSORDATA, hbmMask) == 0x20);
C_ASSERT(FIELD_OFFSET(CURSORDATA, aspcur) == 0x68);

static void cursordata_32to64(CURSORDATA *data, const CURSORDATA32 *data32)
{
    data->lpName = ULongToPtr(data32->lpName);
    data->lpModName = ULongToPtr(data32->lpModName);
    data->rt = data32->rt;
    data->dummy = data32->dummy;
    data->CURSORF_flags = data32->CURSORF_flags;
    data->xHotspot = data32->xHotspot;
    data->yHotspot = data32->yHotspot;
    data->hbmMask = LongToHandle(data32->hbmMask);
    data->hbmColor = LongToHandle(data32->hbmColor);
    data->hbmAlpha = LongToHandle(data32->hbmAlpha);
    data->rcBounds = data32->rcBounds;
    data->hbmUserAlpha = LongToHandle(data32->hbmUserAlpha);
    data->bpp = data32->bpp;
    data->cx = data32->cx;
    data->cy = data32->cy;
    data->cpcur = data32->cpcur;
    data->cicur = data32->cicur;
    data->aspcur = NULL;
    data->aicur = ULongToPtr(data32->aicur);
    data->ajifRate = ULongToPtr(data32->ajifRate);
    data->iicur = data32->iicur;
}

/* An animated cursor (CURSORF_ACON) carries its frames as CURSORDATA too */
NTSTATUS WINAPI wow64_NtUserSetCursorIconData(UINT *args)
{
    HCURSOR cursor = get_handle(&args);
    UNICODE_STRING32 *module32 = get_ptr(&args);
    UNICODE_STRING32 *res_name32 = get_ptr(&args);
    const CURSORDATA32 *data32 = get_ptr(&args);
    const CURSORDATA32 *frames32;
    UNICODE_STRING module, res_name;
    CURSORDATA data, *frames;
    UINT i;

    if (!data32)
    {
        set_last_error32(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    cursordata_32to64(&data, data32);
    if (data.CURSORF_flags & CURSORF_ACON)
    {
        if (!data.cpcur || data.cpcur > 1000)
        {
            set_last_error32(ERROR_INVALID_PARAMETER);
            return FALSE;
        }
        if (!(frames = Wow64AllocateTemp(data.cpcur * sizeof(*frames))))
        {
            set_last_error32(ERROR_NOT_ENOUGH_MEMORY);
            return FALSE;
        }
        frames32 = ULongToPtr(data32->aspcur);
        for (i = 0; i < data.cpcur; i++) cursordata_32to64(&frames[i], &frames32[i]);
        data.aspcur = frames;
    }

    return NtUserSetCursorIconData(cursor,
                                   unicode_str_32to64(&module, module32),
                                   unicode_str_32to64(&res_name, res_name32),
                                   &data);
}

typedef struct
{
    BOOL fIcon;
    DWORD xHotspot;
    DWORD yHotspot;
    ULONG hbmMask;
    ULONG hbmColor;
} ICONINFO32;

/* win32k may change Buffer (an integer resource), Length and MaximumLength */
NTSTATUS WINAPI wow64_NtUserGetIconInfo(UINT *args)
{
    HICON icon = get_handle(&args);
    ICONINFO32 *info32 = get_ptr(&args);
    UNICODE_STRING32 *module32 = get_ptr(&args);
    UNICODE_STRING32 *res_name32 = get_ptr(&args);
    DWORD *bpp = get_ptr(&args);
    BOOL internal = get_ulong(&args);
    UNICODE_STRING module, res_name;
    ICONINFO info;

    if (!NtUserGetIconInfo(icon, info32 ? &info : NULL,
                           unicode_str_32to64(&module, module32),
                           unicode_str_32to64(&res_name, res_name32),
                           bpp, internal))
        return FALSE;

    if (info32)
    {
        info32->fIcon = info.fIcon;
        info32->xHotspot = info.xHotspot;
        info32->yHotspot = info.yHotspot;
        info32->hbmMask = HandleToUlong(info.hbmMask);
        info32->hbmColor = HandleToUlong(info.hbmColor);
    }
    if (module32)
    {
        module32->Length = module.Length;
        module32->MaximumLength = module.MaximumLength;
        module32->Buffer = PtrToUlong(module.Buffer);
    }
    if (res_name32)
    {
        res_name32->Length = res_name.Length;
        res_name32->MaximumLength = res_name.MaximumLength;
        res_name32->Buffer = PtrToUlong(res_name.Buffer);
    }
    return TRUE;
}

/* Hooks */

NTSTATUS WINAPI wow64_NtUserSetWindowsHookEx(UINT *args)
{
    HINSTANCE instance = get_ptr(&args);
    UNICODE_STRING32 *module32 = get_ptr(&args);
    DWORD thread_id = get_ulong(&args);
    INT id = get_ulong(&args);
    HOOKPROC proc = get_ptr(&args);
    BOOL ansi = get_ulong(&args);
    UNICODE_STRING module;

    return HandleToUlong(NtUserSetWindowsHookEx(instance, unicode_str_32to64(&module, module32),
                                                thread_id, id, proc, ansi));
}

NTSTATUS WINAPI wow64_NtUserSetWindowsHookAW(UINT *args)
{
    INT id = get_ulong(&args);
    HOOKPROC proc = get_ptr(&args);
    BOOL ansi = get_ulong(&args);

    return HandleToUlong(NtUserSetWindowsHookAW(id, proc, ansi));
}

NTSTATUS WINAPI wow64_NtUserSetWinEventHook(UINT *args)
{
    UINT event_min = get_ulong(&args);
    UINT event_max = get_ulong(&args);
    HMODULE module_handle = get_ptr(&args);
    UNICODE_STRING32 *module32 = get_ptr(&args);
    WINEVENTPROC proc = get_ptr(&args);
    DWORD process_id = get_ulong(&args);
    DWORD thread_id = get_ulong(&args);
    UINT flags = get_ulong(&args);
    UNICODE_STRING module;

    return HandleToUlong(NtUserSetWinEventHook(event_min, event_max, module_handle,
                                               unicode_str_32to64(&module, module32),
                                               proc, process_id, thread_id, flags));
}

static void hook_createstruct_32to64(const CREATESTRUCT32 *from, CREATESTRUCTW *to)
{
    to->lpCreateParams = ULongToPtr(from->lpCreateParams);
    to->hInstance = ULongToPtr(from->hInstance);
    to->hMenu = LongToHandle(from->hMenu);
    to->hwndParent = LongToHandle(from->hwndParent);
    to->cy = from->cy;
    to->cx = from->cx;
    to->y = from->y;
    to->x = from->x;
    to->style = from->style;
    to->lpszName = ULongToPtr(from->lpszName);
    to->lpszClass = ULongToPtr(from->lpszClass);
    to->dwExStyle = from->dwExStyle;
}

static void hook_mouse_32to64(const MOUSEHOOKSTRUCT32 *from, MOUSEHOOKSTRUCT *to)
{
    to->pt = from->pt;
    to->hwnd = LongToHandle(from->hwnd);
    to->wHitTestCode = from->wHitTestCode;
    to->dwExtraInfo = from->dwExtraInfo;
}

/*
 * The lParam of a message seen by WH_CALLWNDPROC(RET), for the next hooks:
 * the structures that change size are rebuilt in data (win32k copies them,
 * lParamMemorySize); numbers, strings, RECT, MINMAXINFO and STYLESTRUCT are
 * the same. These hooks cannot change the message, so nothing comes back.
 */
union hook_message_data
{
    CREATESTRUCTW cs;
    WINDOWPOS winpos;
    struct
    {
        NCCALCSIZE_PARAMS params;
        WINDOWPOS winpos;
    } nccalc;
    MEASUREITEMSTRUCT measure;
    DRAWITEMSTRUCT draw;
    HELPINFO help;
    MDINEXTMENU next;
    COPYDATASTRUCT copy;
};

static LPARAM hook_message_lparam_32to64(UINT msg, ULONG wparam, LONG lparam32, union hook_message_data *data)
{
    void *ptr = ULongToPtr(lparam32);

    if (!lparam32) return 0;
    switch (msg)
    {
        case WM_CREATE:
        case WM_NCCREATE:
            hook_createstruct_32to64(ptr, &data->cs);
            return (LPARAM)&data->cs;

        case WM_WINDOWPOSCHANGING:
        case WM_WINDOWPOSCHANGED:
            winpos_32to64(&data->winpos, ptr);
            return (LPARAM)&data->winpos;

        case WM_NCCALCSIZE:
            if (wparam)
            {
                const NCCALCSIZE_PARAMS32 *ncp32 = ptr;

                data->nccalc.params.rgrc[0] = ncp32->rgrc[0];
                data->nccalc.params.rgrc[1] = ncp32->rgrc[1];
                data->nccalc.params.rgrc[2] = ncp32->rgrc[2];
                data->nccalc.params.lppos = NULL;
                if (ncp32->lppos)
                {
                    winpos_32to64(&data->nccalc.winpos, ULongToPtr(ncp32->lppos));
                    data->nccalc.params.lppos = &data->nccalc.winpos;
                }
                return (LPARAM)&data->nccalc.params;
            }
            break;

        case WM_MEASUREITEM:
        {
            const MEASUREITEMSTRUCT32 *mis32 = ptr;

            data->measure.CtlType = mis32->CtlType;
            data->measure.CtlID = mis32->CtlID;
            data->measure.itemID = mis32->itemID;
            data->measure.itemWidth = mis32->itemWidth;
            data->measure.itemHeight = mis32->itemHeight;
            data->measure.itemData = mis32->itemData;
            return (LPARAM)&data->measure;
        }

        case WM_DRAWITEM:
        {
            const DRAWITEMSTRUCT32 *dis32 = ptr;

            data->draw.CtlType = dis32->CtlType;
            data->draw.CtlID = dis32->CtlID;
            data->draw.itemID = dis32->itemID;
            data->draw.itemAction = dis32->itemAction;
            data->draw.itemState = dis32->itemState;
            data->draw.hwndItem = LongToHandle(dis32->hwndItem);
            data->draw.hDC = LongToHandle(dis32->hDC);
            data->draw.rcItem = dis32->rcItem;
            data->draw.itemData = dis32->itemData;
            return (LPARAM)&data->draw;
        }

        case WM_HELP:
        {
            const HELPINFO32 *hi32 = ptr;

            data->help.cbSize = sizeof(data->help);
            data->help.iContextType = hi32->iContextType;
            data->help.iCtrlId = hi32->iCtrlId;
            data->help.hItemHandle = LongToHandle(hi32->hItemHandle);
            data->help.dwContextId = hi32->dwContextId;
            data->help.MousePos = hi32->MousePos;
            return (LPARAM)&data->help;
        }

        case WM_NEXTMENU:
        {
            const MDINEXTMENU32 *next32 = ptr;

            data->next.hmenuIn = LongToHandle(next32->hmenuIn);
            data->next.hmenuNext = LongToHandle(next32->hmenuNext);
            data->next.hwndNext = LongToHandle(next32->hwndNext);
            return (LPARAM)&data->next;
        }

        case WM_COPYDATA:
        {
            const COPYDATASTRUCT32 *cds32 = ptr;

            data->copy.dwData = cds32->dwData;
            data->copy.cbData = cds32->cbData;
            data->copy.lpData = ULongToPtr(cds32->lpData);
            return (LPARAM)&data->copy;
        }
    }
    return (LONG)lparam32;
}

/*
 * The next hook of the chain, from a 32-bit hook procedure. win32k tells the
 * type of the hook being called (NOPARAM_ROUTINE_ROS_GETCURRENTHOOK) and the
 * lParam is converted for it, the changes the next hooks may make written
 * back. After LiberNT (80df049cf3f), which does not follow the
 * WH_CALLWNDPROC(RET) chains: here they are, with the lParam of the message
 * rebuilt. The journal and debug hooks are not called by this win32k.
 */
NTSTATUS WINAPI wow64_NtUserCallNextHookEx(UINT *args)
{
    INT code = get_ulong(&args);
    WPARAM wparam = get_ulong(&args);
    void *lparam32 = get_ptr(&args);
    BOOL ansi = get_ulong(&args);
    ULONG_PTR current = NtUserCallNoParam(NOPARAM_ROUTINE_ROS_GETCURRENTHOOK);
    LRESULT ret;

    if (!current) return 0;

    switch ((INT)current + WH_MINHOOK - 1)
    {
        case WH_CALLWNDPROC:
        {
            const CWPSTRUCT32 *cwp32 = lparam32;
            union hook_message_data data;
            CWPSTRUCT cwp;

            LRESULT result = 0;

            if (!cwp32) break;
            cwp.hwnd = LongToHandle(cwp32->hwnd);
            cwp.message = cwp32->message;
            cwp.wParam = cwp32->wParam;
            cwp.lParam = hook_message_lparam_32to64(cwp32->message, cwp32->wParam, cwp32->lParam, &data);
            NtUserMessageCall(cwp.hwnd, cwp.message, cwp.wParam, cwp.lParam,
                              (ULONG_PTR)&result, FNID_CALLWNDPROC, ansi);
            return (NTSTATUS)result;
        }

        case WH_CALLWNDPROCRET:
        {
            const CWPRETSTRUCT32 *cwpr32 = lparam32;
            union hook_message_data data;
            CWPRETSTRUCT cwpr;

            PCLIENTINFO client_info;
            DWORD saved_data;
            LRESULT result = 0;

            if (!cwpr32) break;
            client_info = GetWin32ClientInfo();
            saved_data = client_info->dwHookData;
            cwpr.lResult = cwpr32->lResult;
            cwpr.hwnd = LongToHandle(cwpr32->hwnd);
            cwpr.message = cwpr32->message;
            cwpr.wParam = cwpr32->wParam;
            cwpr.lParam = hook_message_lparam_32to64(cwpr32->message, cwpr32->wParam, cwpr32->lParam, &data);
            client_info->dwHookData = cwpr.lResult;
            NtUserMessageCall(cwpr.hwnd, cwpr.message, cwpr.wParam, cwpr.lParam,
                              (ULONG_PTR)&result, FNID_CALLWNDPROCRET, ansi);
            client_info->dwHookData = saved_data;
            return (NTSTATUS)result;
        }

        case WH_JOURNALRECORD:
        case WH_JOURNALPLAYBACK:
        case WH_DEBUG:
            return 0;

        case WH_MSGFILTER:
        case WH_SYSMSGFILTER:
        case WH_GETMESSAGE:
        {
            MSG msg;

            if (!lparam32) break;
            ret = NtUserCallNextHookEx(code, wparam, (LPARAM)msg_32to64(&msg, lparam32), ansi);
            msg_64to32(&msg, lparam32);
            return (NTSTATUS)ret;
        }

        case WH_MOUSE:
        {
            MOUSEHOOKSTRUCT hook;

            if (!lparam32) break;
            hook_mouse_32to64(lparam32, &hook);
            return (NTSTATUS)NtUserCallNextHookEx(code, wparam, (LPARAM)&hook, ansi);
        }

        case WH_MOUSE_LL:
        {
            const MSLLHOOKSTRUCT32 *hook32 = lparam32;
            MSLLHOOKSTRUCT hook;

            if (!hook32) break;
            hook.pt = hook32->pt;
            hook.mouseData = hook32->mouseData;
            hook.flags = hook32->flags;
            hook.time = hook32->time;
            hook.dwExtraInfo = hook32->dwExtraInfo;
            return (NTSTATUS)NtUserCallNextHookEx(code, wparam, (LPARAM)&hook, ansi);
        }

        case WH_KEYBOARD_LL:
        {
            const KBDLLHOOKSTRUCT32 *hook32 = lparam32;
            KBDLLHOOKSTRUCT hook;

            if (!hook32) break;
            hook.vkCode = hook32->vkCode;
            hook.scanCode = hook32->scanCode;
            hook.flags = hook32->flags;
            hook.time = hook32->time;
            hook.dwExtraInfo = hook32->dwExtraInfo;
            return (NTSTATUS)NtUserCallNextHookEx(code, wparam, (LPARAM)&hook, ansi);
        }

        case WH_CBT:
            switch (code)
            {
                case HCBT_CREATEWND:
                {
                    CBT_CREATEWND32 *cbt32 = lparam32;
                    CREATESTRUCT32 *cs32;
                    CBT_CREATEWNDW cbt;
                    CREATESTRUCTW cs;

                    if (!cbt32 || !(cs32 = ULongToPtr(cbt32->lpcs))) break;
                    hook_createstruct_32to64(cs32, &cs);
                    cbt.lpcs = &cs;
                    cbt.hwndInsertAfter = LongToHandle(cbt32->hwndInsertAfter);
                    ret = NtUserCallNextHookEx(code, wparam, (LPARAM)&cbt, ansi);
                    cs32->x = cs.x;
                    cs32->y = cs.y;
                    cs32->cx = cs.cx;
                    cs32->cy = cs.cy;
                    cbt32->hwndInsertAfter = HandleToUlong(cbt.hwndInsertAfter);
                    return (NTSTATUS)ret;
                }

                case HCBT_ACTIVATE:
                {
                    const CBTACTIVATESTRUCT32 *cbt32 = lparam32;
                    CBTACTIVATESTRUCT cbt;

                    if (!cbt32) break;
                    cbt.fMouse = cbt32->fMouse;
                    cbt.hWndActive = LongToHandle(cbt32->hWndActive);
                    return (NTSTATUS)NtUserCallNextHookEx(code, wparam, (LPARAM)&cbt, ansi);
                }

                case HCBT_CLICKSKIPPED:
                {
                    MOUSEHOOKSTRUCT hook;

                    if (!lparam32) break;
                    hook_mouse_32to64(lparam32, &hook);
                    return (NTSTATUS)NtUserCallNextHookEx(code, wparam, (LPARAM)&hook, ansi);
                }
            }
            break;
    }

    /* A RECT (HCBT_MOVESIZE), a number or nothing: the same in both */
    return (NTSTATUS)NtUserCallNextHookEx(code, wparam, (LPARAM)lparam32, ansi);
}

/* System parameters: most are numbers or flat structures; these carry pointers or handles (after LiberNT) */
NTSTATUS WINAPI wow64_NtUserSystemParametersInfo(UINT *args)
{
    UINT action = get_ulong(&args);
    UINT val = get_ulong(&args);
    void *ptr = get_ptr(&args);
    UINT winini = get_ulong(&args);

    switch (action)
    {
        case SPI_GETSERIALKEYS:
            if (ptr)
            {
                struct
                {
                    UINT cbSize;
                    DWORD dwFlags;
                    ULONG lpszActivePort;
                    ULONG lpszPort;
                    UINT iBaudRate;
                    UINT iPortState;
                    UINT iActive;
                } *keys32 = ptr;
                SERIALKEYSW keys;

                if (keys32->cbSize != sizeof(*keys32)) return FALSE;
                memset(&keys, 0, sizeof(keys));
                keys.cbSize = sizeof(keys);
                if (!NtUserSystemParametersInfo(action, val, &keys, winini)) return FALSE;
                keys32->dwFlags = keys.dwFlags;
                keys32->lpszActivePort = PtrToUlong(keys.lpszActivePort);
                keys32->lpszPort = PtrToUlong(keys.lpszPort);
                keys32->iBaudRate = keys.iBaudRate;
                keys32->iPortState = keys.iPortState;
                keys32->iActive = keys.iActive;
                return TRUE;
            }
            break;

        case SPI_GETSOUNDSENTRY:
            if (ptr)
            {
                struct
                {
                    UINT cbSize;
                    DWORD dwFlags;
                    DWORD iFSTextEffect;
                    DWORD iFSTextEffectMSec;
                    DWORD iFSTextEffectColorBits;
                    DWORD iFSGrafEffect;
                    DWORD iFSGrafEffectMSec;
                    DWORD iFSGrafEffectColor;
                    DWORD iWindowsEffect;
                    DWORD iWindowsEffectMSec;
                    ULONG lpszWindowsEffectDLL;
                    DWORD iWindowsEffectOrdinal;
                } *entry32 = ptr;
                SOUNDSENTRYW entry;

                if (entry32->cbSize != sizeof(*entry32)) return FALSE;
                memset(&entry, 0, sizeof(entry));
                entry.cbSize = sizeof(entry);
                if (!NtUserSystemParametersInfo(action, val, &entry, winini)) return FALSE;
                entry32->dwFlags = entry.dwFlags;
                entry32->iFSTextEffect = entry.iFSTextEffect;
                entry32->iFSTextEffectMSec = entry.iFSTextEffectMSec;
                entry32->iFSTextEffectColorBits = entry.iFSTextEffectColorBits;
                entry32->iFSGrafEffect = entry.iFSGrafEffect;
                entry32->iFSGrafEffectMSec = entry.iFSGrafEffectMSec;
                entry32->iFSGrafEffectColor = entry.iFSGrafEffectColor;
                entry32->iWindowsEffect = entry.iWindowsEffect;
                entry32->iWindowsEffectMSec = entry.iWindowsEffectMSec;
                entry32->lpszWindowsEffectDLL = PtrToUlong(entry.lpszWindowsEffectDLL);
                entry32->iWindowsEffectOrdinal = entry.iWindowsEffectOrdinal;
                return TRUE;
            }
            break;

        case SPI_GETHIGHCONTRAST:
        case SPI_SETHIGHCONTRAST:
            if (ptr)
            {
                struct
                {
                    UINT cbSize;
                    DWORD dwFlags;
                    ULONG lpszDefaultScheme;
                } *info32 = ptr;
                HIGHCONTRASTW info;

                /* This win32k copies the scheme name into the caller's buffer */
                if (info32->cbSize != sizeof(*info32)) return FALSE;
                if (val == sizeof(*info32)) val = sizeof(info);
                info.cbSize = sizeof(info);
                info.dwFlags = info32->dwFlags;
                info.lpszDefaultScheme = ULongToPtr(info32->lpszDefaultScheme);
                if (!NtUserSystemParametersInfo(action, val, &info, winini)) return FALSE;
                if (action == SPI_GETHIGHCONTRAST) info32->dwFlags = info.dwFlags;
                return TRUE;
            }
            break;

        case SPI_GETDEFAULTINPUTLANG:
            if (ptr)
            {
                HKL hkl = 0;

                if (!NtUserSystemParametersInfo(action, val, &hkl, winini)) return FALSE;
                *(ULONG *)ptr = HandleToUlong(hkl);
                return TRUE;
            }
            break;

        case SPI_SETDESKWALLPAPER:
            /* user32 passes a UNICODE_STRING */
            if (ptr)
            {
                UNICODE_STRING str;

                return NtUserSystemParametersInfo(action, val, unicode_str_32to64(&str, ptr), winini);
            }
            break;
    }

    return NtUserSystemParametersInfo(action, val, ptr, winini);
}

/* Menus */

typedef struct
{
    UINT cbSize;
    UINT fMask;
    UINT fType;
    UINT fState;
    UINT wID;
    ULONG hSubMenu;
    ULONG hbmpChecked;
    ULONG hbmpUnchecked;
    ULONG dwItemData;
    ULONG dwTypeData;
    UINT cch;
    ULONG hbmpItem;
} MENUITEMINFOW32;

typedef struct
{
    DWORD cbSize;
    DWORD fMask;
    DWORD dwStyle;
    UINT cyMax;
    ULONG hbrBack;
    DWORD dwContextHelpID;
    ULONG dwMenuData;
} MENUINFO32;

C_ASSERT(sizeof(MENUITEMINFOW32) == 48);
C_ASSERT(sizeof(MENUINFO32) == 28);

/*
 * bInsert: TRUE inserts, FALSE sets, THUNKED_MENUITEMINFO_ROS_GETW reads
 * (the WoW64 GetMenuItemInfo, LiberNT d1c23fc2f7d) and is written back.
 */
NTSTATUS WINAPI wow64_NtUserThunkedMenuItemInfo(UINT *args)
{
    HMENU menu = get_handle(&args);
    UINT item = get_ulong(&args);
    BOOL by_position = get_ulong(&args);
    BOOL insert = get_ulong(&args);
    MENUITEMINFOW32 *info32 = get_ptr(&args);
    UNICODE_STRING32 *caption32 = get_ptr(&args);
    UNICODE_STRING caption;
    MENUITEMINFOW info;
    BOOL full, ret;

    if (!info32)
        return NtUserThunkedMenuItemInfo(menu, item, by_position, insert, NULL,
                                         unicode_str_32to64(&caption, caption32));

    /* A MENUITEMINFO of Windows 98/NT4 ends before hbmpItem */
    full = info32->cbSize >= sizeof(*info32);
    memset(&info, 0, sizeof(info));
    info.cbSize = sizeof(info);
    info.fMask = info32->fMask;
    info.fType = info32->fType;
    info.fState = info32->fState;
    info.wID = info32->wID;
    info.hSubMenu = LongToHandle(info32->hSubMenu);
    info.hbmpChecked = LongToHandle(info32->hbmpChecked);
    info.hbmpUnchecked = LongToHandle(info32->hbmpUnchecked);
    info.dwItemData = info32->dwItemData;
    info.dwTypeData = ULongToPtr(info32->dwTypeData);
    info.cch = info32->cch;
    if (full) info.hbmpItem = LongToHandle(info32->hbmpItem);

    ret = NtUserThunkedMenuItemInfo(menu, item, by_position, insert, &info,
                                    unicode_str_32to64(&caption, caption32));

    if (ret && insert == THUNKED_MENUITEMINFO_ROS_GETW)
    {
        info32->fType = info.fType;
        info32->fState = info.fState;
        info32->wID = info.wID;
        info32->hSubMenu = HandleToUlong(info.hSubMenu);
        info32->hbmpChecked = HandleToUlong(info.hbmpChecked);
        info32->hbmpUnchecked = HandleToUlong(info.hbmpUnchecked);
        info32->dwItemData = (ULONG)info.dwItemData;
        info32->dwTypeData = PtrToUlong(info.dwTypeData);
        info32->cch = info.cch;
        if (full) info32->hbmpItem = HandleToUlong(info.hbmpItem);
    }
    return ret;
}

NTSTATUS WINAPI wow64_NtUserThunkedMenuInfo(UINT *args)
{
    HMENU menu = get_handle(&args);
    const MENUINFO32 *info32 = get_ptr(&args);
    MENUINFO info;

    if (!info32) return NtUserThunkedMenuInfo(menu, NULL);
    if (info32->cbSize != sizeof(*info32))
    {
        set_last_error32(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    info.cbSize = sizeof(info);
    info.fMask = info32->fMask;
    info.dwStyle = info32->dwStyle;
    info.cyMax = info32->cyMax;
    info.hbrBack = LongToHandle(info32->hbrBack);
    info.dwContextHelpID = info32->dwContextHelpID;
    info.dwMenuData = info32->dwMenuData;
    return NtUserThunkedMenuInfo(menu, &info);
}

NTSTATUS WINAPI wow64_NtUserGetMenuBarInfo(UINT *args)
{
    HWND hwnd = get_handle(&args);
    LONG id = get_ulong(&args);
    LONG item = get_ulong(&args);
    struct
    {
        DWORD cbSize;
        RECT rcBar;
        ULONG hMenu;
        ULONG hwndMenu;
        BOOL fBarFocused:1;
        BOOL fFocused:1;
    } *info32 = get_ptr(&args);
    MENUBARINFO info;

    if (!info32 || info32->cbSize != sizeof(*info32))
    {
        set_last_error32(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    info.cbSize = sizeof(info);
    if (!NtUserGetMenuBarInfo(hwnd, id, item, &info)) return FALSE;
    info32->rcBar = info.rcBar;
    info32->hMenu = HandleToUlong(info.hMenu);
    info32->hwndMenu = HandleToUlong(info.hwndMenu);
    info32->fBarFocused = info.fBarFocused;
    info32->fFocused = info.fFocused;
    return TRUE;
}

/* Input */

typedef struct
{
    DWORD type;
    union
    {
        struct
        {
            LONG dx;
            LONG dy;
            DWORD mouseData;
            DWORD dwFlags;
            DWORD time;
            ULONG dwExtraInfo;
        } mi;
        struct
        {
            WORD wVk;
            WORD wScan;
            DWORD dwFlags;
            DWORD time;
            ULONG dwExtraInfo;
        } ki;
        HARDWAREINPUT hi;
    };
} INPUT32;

typedef struct
{
    int x;
    int y;
    DWORD time;
    ULONG dwExtraInfo;
} MOUSEMOVEPOINT32;

C_ASSERT(sizeof(INPUT32) == 28);
C_ASSERT(sizeof(MOUSEMOVEPOINT32) == 16);

NTSTATUS WINAPI wow64_NtUserSendInput(UINT *args)
{
    UINT count = get_ulong(&args);
    INPUT32 *inputs32 = get_ptr(&args);
    INT size = get_ulong(&args);
    INPUT *inputs;
    UINT i;

    if (size != sizeof(*inputs32) || !count)
    {
        set_last_error32(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (!inputs32)
    {
        set_last_error32(ERROR_NOACCESS);
        return 0;
    }
    if (!(inputs = Wow64AllocateTemp(count * sizeof(*inputs))))
    {
        set_last_error32(ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }

    for (i = 0; i < count; i++)
    {
        memset(&inputs[i], 0, sizeof(inputs[i]));
        inputs[i].type = inputs32[i].type;
        switch (inputs[i].type)
        {
            case INPUT_MOUSE:
                inputs[i].mi.dx = inputs32[i].mi.dx;
                inputs[i].mi.dy = inputs32[i].mi.dy;
                inputs[i].mi.mouseData = inputs32[i].mi.mouseData;
                inputs[i].mi.dwFlags = inputs32[i].mi.dwFlags;
                inputs[i].mi.time = inputs32[i].mi.time;
                inputs[i].mi.dwExtraInfo = inputs32[i].mi.dwExtraInfo;
                break;
            case INPUT_KEYBOARD:
                inputs[i].ki.wVk = inputs32[i].ki.wVk;
                inputs[i].ki.wScan = inputs32[i].ki.wScan;
                inputs[i].ki.dwFlags = inputs32[i].ki.dwFlags;
                inputs[i].ki.time = inputs32[i].ki.time;
                inputs[i].ki.dwExtraInfo = inputs32[i].ki.dwExtraInfo;
                break;
            case INPUT_HARDWARE:
                inputs[i].hi = inputs32[i].hi;
                break;
        }
    }

    return NtUserSendInput(count, inputs, sizeof(*inputs));
}

typedef struct
{
    DWORD dwType;
    DWORD dwSize;
    ULONG hDevice;
    ULONG wParam;
} RAWINPUTHEADER32;

typedef struct
{
    USHORT usUsagePage;
    USHORT usUsage;
    DWORD dwFlags;
    ULONG hwndTarget;
} RAWINPUTDEVICE32;

typedef struct
{
    ULONG hDevice;
    DWORD dwType;
} RAWINPUTDEVICELIST32;

C_ASSERT(sizeof(RAWINPUTHEADER32) == 16);
C_ASSERT(sizeof(RAWINPUTDEVICE32) == 12);
C_ASSERT(sizeof(RAWINPUTDEVICELIST32) == 8);

NTSTATUS WINAPI wow64_NtUserRegisterRawInputDevices(UINT *args)
{
    const RAWINPUTDEVICE32 *devices32 = get_ptr(&args);
    UINT count = get_ulong(&args);
    UINT size = get_ulong(&args);
    RAWINPUTDEVICE *devices;
    UINT i;

    if (size != sizeof(*devices32))
    {
        set_last_error32(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (count && !devices32)
    {
        set_last_error32(ERROR_NOACCESS);
        return FALSE;
    }
    if (!(devices = Wow64AllocateTemp((SIZE_T)count * sizeof(*devices))))
    {
        set_last_error32(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }

    for (i = 0; i < count; i++)
    {
        devices[i].usUsagePage = devices32[i].usUsagePage;
        devices[i].usUsage = devices32[i].usUsage;
        devices[i].dwFlags = devices32[i].dwFlags;
        devices[i].hwndTarget = LongToHandle(devices32[i].hwndTarget);
    }
    return NtUserRegisterRawInputDevices(devices, count, sizeof(*devices));
}

/* The two lists: the caller may say that its buffer has room for any number of
   entries, so the temporary one is limited to those that exist, with a margin
   for the ones that appear in between */
#define RAW_LIST_MARGIN 16

NTSTATUS WINAPI wow64_NtUserGetRegisteredRawInputDevices(UINT *args)
{
    RAWINPUTDEVICE32 *devices32 = get_ptr(&args);
    UINT *count = get_ptr(&args);
    UINT size = get_ulong(&args);
    RAWINPUTDEVICE *devices;
    UINT i, ret, room = 0;

    if (size != sizeof(*devices32) || !count)
    {
        set_last_error32(ERROR_INVALID_PARAMETER);
        return ~0u;
    }
    if (!devices32 || !*count) return NtUserGetRegisteredRawInputDevices((RAWINPUTDEVICE *)devices32, count, sizeof(*devices));

    if (NtUserGetRegisteredRawInputDevices(NULL, &room, sizeof(*devices)) == ~0u) return ~0u;
    room = min(*count, room + RAW_LIST_MARGIN);
    if (!(devices = Wow64AllocateTemp((SIZE_T)room * sizeof(*devices))))
    {
        set_last_error32(ERROR_NOT_ENOUGH_MEMORY);
        return ~0u;
    }

    ret = NtUserGetRegisteredRawInputDevices(devices, &room, sizeof(*devices));
    if (ret == ~0u)
    {
        *count = room;
        return ret;
    }
    for (i = 0; i < ret; i++)
    {
        devices32[i].usUsagePage = devices[i].usUsagePage;
        devices32[i].usUsage = devices[i].usUsage;
        devices32[i].dwFlags = devices[i].dwFlags;
        devices32[i].hwndTarget = HandleToUlong(devices[i].hwndTarget);
    }
    return ret;
}

NTSTATUS WINAPI wow64_NtUserGetRawInputDeviceList(UINT *args)
{
    RAWINPUTDEVICELIST32 *devices32 = get_ptr(&args);
    UINT *count = get_ptr(&args);
    UINT size = get_ulong(&args);
    RAWINPUTDEVICELIST *devices;
    UINT i, ret, room = 0;

    if (size != sizeof(*devices32))
    {
        set_last_error32(ERROR_INVALID_PARAMETER);
        return ~0u;
    }
    if (!count)
    {
        set_last_error32(ERROR_NOACCESS);
        return ~0u;
    }
    if (!devices32) return NtUserGetRawInputDeviceList(NULL, count, sizeof(*devices));

    if (NtUserGetRawInputDeviceList(NULL, &room, sizeof(*devices)) == ~0u) return ~0u;
    room = min(*count, room + RAW_LIST_MARGIN);
    if (!(devices = Wow64AllocateTemp((SIZE_T)max(room, 1) * sizeof(*devices))))
    {
        set_last_error32(ERROR_NOT_ENOUGH_MEMORY);
        return ~0u;
    }

    ret = NtUserGetRawInputDeviceList(devices, &room, sizeof(*devices));
    if (ret == ~0u)
    {
        *count = room;
        return ret;
    }
    for (i = 0; i < ret; i++)
    {
        devices32[i].hDevice = HandleToUlong(devices[i].hDevice);
        devices32[i].dwType = devices[i].dwType;
    }
    return ret;
}

NTSTATUS WINAPI wow64_NtUserGetRawInputData(UINT *args)
{
    HRAWINPUT handle = get_handle(&args);
    UINT command = get_ulong(&args);
    RAWINPUTHEADER32 *data32 = get_ptr(&args);
    UINT *size32 = get_ptr(&args);
    UINT header_size = get_ulong(&args);
    RAWINPUT input, *data = &input;
    UINT ret, size = sizeof(input);

    if (header_size != sizeof(*data32) || (command != RID_INPUT && command != RID_HEADER))
    {
        set_last_error32(ERROR_INVALID_PARAMETER);
        return ~0u;
    }
    if (!size32)
    {
        set_last_error32(ERROR_NOACCESS);
        return ~0u;
    }

    /* The mouse and the keyboard fit in a RAWINPUT; only the reports of the
       other devices may be longer and need their size first */
    ret = NtUserGetRawInputData(handle, command, data32 ? data : NULL, &size, sizeof(data->header));
    if (ret == ~0u)
    {
        if (!data32 || NtUserGetRawInputData(handle, command, NULL, &size, sizeof(data->header)) == ~0u || size <= sizeof(input))
            return ~0u;
        if (!(data = Wow64AllocateTemp(size)))
        {
            set_last_error32(ERROR_NOT_ENOUGH_MEMORY);
            return ~0u;
        }
        ret = NtUserGetRawInputData(handle, command, data, &size, sizeof(data->header));
        if (ret == ~0u) return ret;
    }

    if (!data32)
    {
        *size32 = size - sizeof(data->header) + sizeof(*data32);
        return ret;
    }

    size = ret - sizeof(data->header);
    if (*size32 < sizeof(*data32) + size)
    {
        set_last_error32(ERROR_INSUFFICIENT_BUFFER);
        return ~0u;
    }
    data32->dwType = data->header.dwType;
    data32->dwSize = data->header.dwSize - sizeof(data->header) + sizeof(*data32);
    data32->hDevice = HandleToUlong(data->header.hDevice);
    data32->wParam = data->header.wParam;
    memcpy(data32 + 1, &data->data, size);
    return sizeof(*data32) + size;
}

NTSTATUS WINAPI wow64_NtUserGetRawInputBuffer(UINT *args)
{
    RAWINPUT *data = get_ptr(&args);
    UINT *size = get_ptr(&args);
    UINT header_size = get_ulong(&args);

    if (header_size != sizeof(RAWINPUTHEADER32))
    {
        set_last_error32(ERROR_INVALID_PARAMETER);
        return ~0u;
    }

    /* This one gives a 32-bit program the 64-bit structure, unlike
       NtUserGetRawInputData: that is the documented behavior */
    return NtUserGetRawInputBuffer(data, size, sizeof(RAWINPUTHEADER));
}

NTSTATUS WINAPI wow64_NtUserTrackMouseEvent(UINT *args)
{
    struct
    {
        DWORD cbSize;
        DWORD dwFlags;
        ULONG hwndTrack;
        DWORD dwHoverTime;
    } *info32 = get_ptr(&args);
    TRACKMOUSEEVENT info;
    BOOL ret;

    if (!info32 || info32->cbSize != sizeof(*info32))
    {
        set_last_error32(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    info.cbSize = sizeof(info);
    info.dwFlags = info32->dwFlags;
    info.hwndTrack = LongToHandle(info32->hwndTrack);
    info.dwHoverTime = info32->dwHoverTime;
    ret = NtUserTrackMouseEvent(&info);
    /* TME_QUERY fills the structure */
    info32->dwFlags = info.dwFlags;
    info32->hwndTrack = HandleToUlong(info.hwndTrack);
    info32->dwHoverTime = info.dwHoverTime;
    return ret;
}

NTSTATUS WINAPI wow64_NtUserGetMouseMovePointsEx(UINT *args)
{
    UINT size = get_ulong(&args);
    MOUSEMOVEPOINT32 *in32 = get_ptr(&args);
    MOUSEMOVEPOINT32 *out32 = get_ptr(&args);
    int count = get_ulong(&args);
    DWORD resolution = get_ulong(&args);
    MOUSEMOVEPOINT in, out[64];
    int ret, i;

    if (size != sizeof(MOUSEMOVEPOINT32) || count < 0 || count > ARRAYSIZE(out))
    {
        set_last_error32(ERROR_INVALID_PARAMETER);
        return -1;
    }
    if (!in32 || (!out32 && count))
    {
        set_last_error32(ERROR_NOACCESS);
        return -1;
    }

    in.x = in32->x;
    in.y = in32->y;
    in.time = in32->time;
    in.dwExtraInfo = in32->dwExtraInfo;
    ret = NtUserGetMouseMovePointsEx(sizeof(MOUSEMOVEPOINT), &in, out32 ? out : NULL, count, resolution);
    for (i = 0; i < ret && out32; i++)
    {
        out32[i].x = out[i].x;
        out32[i].y = out[i].y;
        out32[i].time = out[i].time;
        out32[i].dwExtraInfo = (ULONG)out[i].dwExtraInfo;
    }
    return ret;
}

NTSTATUS WINAPI wow64_NtUserGetCursorInfo(UINT *args)
{
    struct
    {
        DWORD cbSize;
        DWORD flags;
        ULONG hCursor;
        POINT ptScreenPos;
    } *info32 = get_ptr(&args);
    CURSORINFO info;

    if (!info32) return NtUserGetCursorInfo(NULL);
    info.cbSize = sizeof(info);
    if (!NtUserGetCursorInfo(&info)) return FALSE;
    info32->flags = info.flags;
    info32->hCursor = HandleToUlong(info.hCursor);
    info32->ptScreenPos = info.ptScreenPos;
    return TRUE;
}

NTSTATUS WINAPI wow64_NtUserGetGUIThreadInfo(UINT *args)
{
    DWORD id = get_ulong(&args);
    struct
    {
        DWORD cbSize;
        DWORD flags;
        ULONG hwndActive;
        ULONG hwndFocus;
        ULONG hwndCapture;
        ULONG hwndMenuOwner;
        ULONG hwndMoveSize;
        ULONG hwndCaret;
        RECT rcCaret;
    } *info32 = get_ptr(&args);
    GUITHREADINFO info;

    if (!info32 || info32->cbSize != sizeof(*info32))
    {
        set_last_error32(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    info.cbSize = sizeof(info);
    if (!NtUserGetGUIThreadInfo(id, &info)) return FALSE;
    info32->flags = info.flags;
    info32->hwndActive = HandleToUlong(info.hwndActive);
    info32->hwndFocus = HandleToUlong(info.hwndFocus);
    info32->hwndCapture = HandleToUlong(info.hwndCapture);
    info32->hwndMenuOwner = HandleToUlong(info.hwndMenuOwner);
    info32->hwndMoveSize = HandleToUlong(info.hwndMoveSize);
    info32->hwndCaret = HandleToUlong(info.hwndCaret);
    info32->rcCaret = info.rcCaret;
    return TRUE;
}

NTSTATUS WINAPI wow64_NtUserGetComboBoxInfo(UINT *args)
{
    HWND hwnd = get_handle(&args);
    struct
    {
        DWORD cbSize;
        RECT rcItem;
        RECT rcButton;
        DWORD stateButton;
        ULONG hwndCombo;
        ULONG hwndItem;
        ULONG hwndList;
    } *info32 = get_ptr(&args);
    COMBOBOXINFO info;

    if (!info32 || info32->cbSize != sizeof(*info32))
    {
        set_last_error32(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    info.cbSize = sizeof(info);
    if (!NtUserGetComboBoxInfo(hwnd, &info)) return FALSE;
    info32->rcItem = info.rcItem;
    info32->rcButton = info.rcButton;
    info32->stateButton = info.stateButton;
    info32->hwndCombo = HandleToUlong(info.hwndCombo);
    info32->hwndItem = HandleToUlong(info.hwndItem);
    info32->hwndList = HandleToUlong(info.hwndList);
    return TRUE;
}

NTSTATUS WINAPI wow64_NtUserFlashWindowEx(UINT *args)
{
    struct
    {
        UINT cbSize;
        ULONG hwnd;
        DWORD dwFlags;
        UINT uCount;
        DWORD dwTimeout;
    } *info32 = get_ptr(&args);
    FLASHWINFO info;

    if (!info32)
    {
        set_last_error32(ERROR_NOACCESS);
        return FALSE;
    }
    if (info32->cbSize != sizeof(*info32))
    {
        set_last_error32(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    info.cbSize = sizeof(info);
    info.hwnd = LongToHandle(info32->hwnd);
    info.dwFlags = info32->dwFlags;
    info.uCount = info32->uCount;
    info.dwTimeout = info32->dwTimeout;
    return NtUserFlashWindowEx(&info);
}

NTSTATUS WINAPI wow64_NtUserTranslateAccelerator(UINT *args)
{
    HWND hwnd = get_handle(&args);
    HACCEL accel = get_handle(&args);
    MSG32 *msg32 = get_ptr(&args);
    MSG msg;

    if (!msg32) return NtUserTranslateAccelerator(hwnd, accel, NULL);
    return NtUserTranslateAccelerator(hwnd, accel, msg_32to64(&msg, msg32));
}

/* The handles come back narrowed; *needed counts them as win32k does */
NTSTATUS WINAPI wow64_NtUserBuildHwndList(UINT *args)
{
    HDESK desktop = get_handle(&args);
    HWND parent = get_handle(&args);
    BOOLEAN children = (BOOLEAN)get_ulong(&args);
    ULONG thread_id = get_ulong(&args);
    ULONG count = get_ulong(&args);
    ULONG *list32 = get_ptr(&args);
    ULONG *needed = get_ptr(&args);
    HWND *list = NULL;
    NTSTATUS status;
    ULONG i;

    if (list32 && count && !(list = Wow64AllocateTemp(count * sizeof(*list)))) return STATUS_NO_MEMORY;
    status = NtUserBuildHwndList(desktop, parent, children, thread_id, count, list32 ? list : NULL, needed);
    if (NT_SUCCESS(status) && list && needed)
    {
        for (i = 0; i < min(*needed, count); i++) list32[i] = HandleToUlong(list[i]);
    }
    return status;
}

NTSTATUS WINAPI wow64_NtUserGetKeyboardLayoutList(UINT *args)
{
    ULONG size = get_ulong(&args);
    ULONG *layouts32 = get_ptr(&args);
    HKL *layouts = NULL;
    UINT ret, i;

    if (layouts32 && size && !(layouts = Wow64AllocateTemp(size * sizeof(*layouts)))) return 0;
    ret = NtUserGetKeyboardLayoutList(size, layouts32 ? layouts : NULL);
    for (i = 0; layouts && i < ret && i < size; i++) layouts32[i] = HandleToUlong(layouts[i]);
    return ret;
}

NTSTATUS WINAPI wow64_NtUserDrawCaptionTemp(UINT *args)
{
    HWND hwnd = get_handle(&args);
    HDC hdc = get_handle(&args);
    LPCRECT rect = get_ptr(&args);
    HFONT font = get_handle(&args);
    HICON icon = get_handle(&args);
    UNICODE_STRING32 *str32 = get_ptr(&args);
    UINT flags = get_ulong(&args);
    UNICODE_STRING str;

    return NtUserDrawCaptionTemp(hwnd, hdc, rect, font, icon, unicode_str_32to64(&str, str32), flags);
}

/* HIMC and HKL handles are narrowed on return. IMEINFOEX has the same tail
   after HKL in both builds; the shared helpers also preserve its bitfield. */
NTSTATUS WINAPI wow64_NtUserBuildHimcList(UINT *args)
{
    DWORD thread_id = get_ulong(&args);
    DWORD count = get_ulong(&args);
    ULONG *list32 = get_ptr(&args);
    DWORD *needed = get_ptr(&args);
    HIMC *list = NULL;
    NTSTATUS status;
    DWORD i;

    if (list32 && count && !(list = Wow64AllocateTemp(count * sizeof(*list)))) return STATUS_NO_MEMORY;
    status = NtUserBuildHimcList(thread_id, count, list32 ? list : NULL, needed);
    if (NT_SUCCESS(status) && list && needed)
    {
        for (i = 0; i < min(*needed, count); i++) list32[i] = HandleToUlong(list[i]);
    }
    return status;
}

NTSTATUS WINAPI wow64_NtUserGetImeHotKey(UINT *args)
{
    DWORD id = get_ulong(&args);
    UINT *modifiers = get_ptr(&args);
    UINT *key = get_ptr(&args);
    ULONG *hkl32 = get_ptr(&args);
    HKL hkl = NULL;
    BOOL ret;

    ret = NtUserGetImeHotKey(id, modifiers, key, hkl32 ? &hkl : NULL);
    if (ret && hkl32) *hkl32 = HandleToUlong(hkl);
    return ret;
}

NTSTATUS WINAPI wow64_NtUserGetImeInfoEx(UINT *args)
{
    IMEINFOEX32 *info32 = get_ptr(&args);
    IMEINFOEXCLASS search_type = (IMEINFOEXCLASS)get_ulong(&args);
    IMEINFOEX info;
    BOOL ret;

    if (!info32) return NtUserGetImeInfoEx(NULL, search_type);
    ime_info_ex_32to64(&info, info32);
    ret = NtUserGetImeInfoEx(&info, search_type);
    if (ret) ime_info_ex_64to32(info32, &info);
    return ret;
}

NTSTATUS WINAPI wow64_NtUserSetImeInfoEx(UINT *args)
{
    const IMEINFOEX32 *info32 = get_ptr(&args);
    IMEINFOEX info;

    if (!info32) return NtUserSetImeInfoEx(NULL);
    ime_info_ex_32to64(&info, info32);
    return NtUserSetImeInfoEx(&info);
}

NTSTATUS WINAPI wow64_NtUserLoadKeyboardLayoutEx(UINT *args)
{
    HANDLE file = get_handle(&args);
    DWORD offset = get_ulong(&args);
    PVOID tables = get_ptr(&args);
    HKL old = get_handle(&args);
    UNICODE_STRING32 *klid32 = get_ptr(&args);
    DWORD new_kl = get_ulong(&args);
    UINT flags = get_ulong(&args);
    UNICODE_STRING klid;

    return HandleToUlong(NtUserLoadKeyboardLayoutEx(file, offset, tables, old,
                                                   unicode_str_32to64(&klid, klid32),
                                                   new_kl, flags));
}

NTSTATUS WINAPI wow64_NtUserValidateHandleSecure(UINT *args)
{
    HANDLE handle = get_handle(&args);

    return NtUserValidateHandleSecure(handle);
}

/* Display devices and modes: DISPLAY_DEVICEW and DEVMODEW are the same in both modes */
C_ASSERT(sizeof(DISPLAY_DEVICEW) == 840);
C_ASSERT(sizeof(DEVMODEW) == 220);

NTSTATUS WINAPI wow64_NtUserEnumDisplayDevices(UINT *args)
{
    UNICODE_STRING32 *device32 = get_ptr(&args);
    DWORD index = get_ulong(&args);
    PDISPLAY_DEVICEW info = get_ptr(&args);
    DWORD flags = get_ulong(&args);
    UNICODE_STRING device;

    return NtUserEnumDisplayDevices(unicode_str_32to64(&device, device32), index, info, flags);
}

NTSTATUS WINAPI wow64_NtUserEnumDisplaySettings(UINT *args)
{
    UNICODE_STRING32 *device32 = get_ptr(&args);
    DWORD mode = get_ulong(&args);
    LPDEVMODEW devmode = get_ptr(&args);
    DWORD flags = get_ulong(&args);
    UNICODE_STRING device;

    return NtUserEnumDisplaySettings(unicode_str_32to64(&device, device32), mode, devmode, flags);
}

/* Desktops and window stations */
NTSTATUS WINAPI wow64_NtUserCreateDesktop(UINT *args)
{
    OBJECT_ATTRIBUTES32 *attr32 = get_ptr(&args);
    UNICODE_STRING32 *device32 = get_ptr(&args);
    LPDEVMODEW devmode = get_ptr(&args);
    DWORD flags = get_ulong(&args);
    ACCESS_MASK access = get_ulong(&args);
    OBJECT_ATTRIBUTES64 attr;
    UNICODE_STRING device;

    return HandleToUlong(NtUserCreateDesktop(objattr_32to64(&attr, attr32),
                                             unicode_str_32to64(&device, device32),
                                             devmode, flags, access));
}

NTSTATUS WINAPI wow64_NtUserOpenDesktop(UINT *args)
{
    OBJECT_ATTRIBUTES32 *attr32 = get_ptr(&args);
    DWORD flags = get_ulong(&args);
    ACCESS_MASK access = get_ulong(&args);
    OBJECT_ATTRIBUTES64 attr;

    return HandleToUlong(NtUserOpenDesktop(objattr_32to64(&attr, attr32), flags, access));
}

NTSTATUS WINAPI wow64_NtUserCreateWindowStation(UINT *args)
{
    OBJECT_ATTRIBUTES32 *attr32 = get_ptr(&args);
    ACCESS_MASK access = get_ulong(&args);
    DWORD unknown2 = get_ulong(&args);
    DWORD unknown3 = get_ulong(&args);
    DWORD unknown4 = get_ulong(&args);
    DWORD unknown5 = get_ulong(&args);
    DWORD unknown6 = get_ulong(&args);
    OBJECT_ATTRIBUTES64 attr;

    return HandleToUlong(NtUserCreateWindowStation(objattr_32to64(&attr, attr32), access,
                                                   unknown2, unknown3, unknown4, unknown5, unknown6));
}

NTSTATUS WINAPI wow64_NtUserOpenWindowStation(UINT *args)
{
    OBJECT_ATTRIBUTES32 *attr32 = get_ptr(&args);
    ACCESS_MASK access = get_ulong(&args);
    OBJECT_ATTRIBUTES64 attr;

    return HandleToUlong(NtUserOpenWindowStation(objattr_32to64(&attr, attr32), access));
}

/* A LUID and a SID have no pointers */
NTSTATUS WINAPI wow64_NtUserSetWindowStationUser(UINT *args)
{
    HWINSTA station = get_handle(&args);
    PLUID luid = get_ptr(&args);
    PSID sid = get_ptr(&args);
    DWORD size = get_ulong(&args);

    return NtUserSetWindowStationUser(station, luid, sid, size);
}

/* Clipboard */
typedef struct
{
    UINT uFmtRet;
    BOOL fGlobalHandle;
    ULONG hLocale; /* or hPalette */
} GETCLIPBDATA32;

C_ASSERT(sizeof(GETCLIPBDATA32) == 12);
C_ASSERT(sizeof(GETCLIPBDATA) == 16);
C_ASSERT(sizeof(SETCLIPBDATA) == 8);

NTSTATUS WINAPI wow64_NtUserGetClipboardData(UINT *args)
{
    UINT format = get_ulong(&args);
    GETCLIPBDATA32 *info32 = get_ptr(&args);
    GETCLIPBDATA info;
    HANDLE ret;

    if (!info32) return HandleToUlong(NtUserGetClipboardData(format, NULL));
    /* win32k only writes hLocale or hPalette when there is one */
    info.uFmtRet = info32->uFmtRet;
    info.fGlobalHandle = info32->fGlobalHandle;
    info.hLocale = LongToHandle(info32->hLocale);
    ret = NtUserGetClipboardData(format, &info);
    info32->uFmtRet = info.uFmtRet;
    info32->fGlobalHandle = info.fGlobalHandle;
    info32->hLocale = HandleToUlong(info.hLocale);
    return HandleToUlong(ret);
}

NTSTATUS WINAPI wow64_NtUserSetClipboardData(UINT *args)
{
    UINT format = get_ulong(&args);
    HANDLE data = get_handle(&args);
    PSETCLIPBDATA info = get_ptr(&args);

    return HandleToUlong(NtUserSetClipboardData(format, data, info));
}

/* The class menu name and the class atom are set through a UNICODE_STRING, or a number */
NTSTATUS WINAPI wow64_NtUserSetClassLong(UINT *args)
{
    HWND hwnd = get_handle(&args);
    INT offset = get_ulong(&args);
    ULONG value32 = get_ulong(&args);
    BOOL ansi = get_ulong(&args);
    UNICODE_STRING str;

    if ((offset == GCW_ATOM || offset == GCLP_MENUNAME) && !IS_INTRESOURCE(value32))
    {
        /* NtUserSetClassLong only has 32 bits for the address of the structure */
        return (ULONG)NtUserSetClassLongPtr(hwnd, offset,
                                            (ULONG_PTR)unicode_str_32to64(&str, ULongToPtr(value32)), ansi);
    }
    return NtUserSetClassLong(hwnd, offset, value32, ansi);
}

typedef struct
{
    ATOM Atom;
    ULONG Data;
} PROPLISTITEM32;

C_ASSERT(sizeof(PROPLISTITEM32) == 8);
C_ASSERT(sizeof(PROPLISTITEM) == 16);

/* The size of the buffer is in bytes. The last argument gets the bytes needed if there is no buffer,
 * and the number of entries written if there is one. */
NTSTATUS WINAPI wow64_NtUserBuildPropList(UINT *args)
{
    HWND hwnd = get_handle(&args);
    PROPLISTITEM32 *items32 = get_ptr(&args);
    DWORD size32 = get_ulong(&args);
    DWORD *needed = get_ptr(&args);
    PROPLISTITEM *items = NULL;
    DWORD count = size32 / sizeof(*items32), result = 0, i;
    NTSTATUS status;

    if (!items32)
    {
        status = NtUserBuildPropList(hwnd, NULL, 0, &result);
        if (NT_SUCCESS(status) && needed) *needed = result / sizeof(*items) * sizeof(*items32);
        return status;
    }

    /* Not a whole number of entries: win32k refuses it, if it does not refuse the window first */
    if (!count || size32 % sizeof(*items32) || count > MAXLONG / sizeof(*items))
        return NtUserBuildPropList(hwnd, items32, 1, NULL);
    if (!(items = Wow64AllocateTemp(count * sizeof(*items)))) return STATUS_NO_MEMORY;

    status = NtUserBuildPropList(hwnd, items, count * sizeof(*items), &result);
    if (!NT_SUCCESS(status)) return status;

    for (i = 0; i < result && i < count; i++)
    {
        items32[i].Atom = items[i].Atom;
        items32[i].Data = HandleToUlong(items[i].Data);
    }
    if (needed) *needed = result;
    return status;
}

NTSTATUS WINAPI wow64_NtUserGetKeyboardLayoutName(UINT *args)
{
    UNICODE_STRING32 *name32 = get_ptr(&args);
    UNICODE_STRING name;
    BOOL ret;

    ret = NtUserGetKeyboardLayoutName(unicode_str_32to64(&name, name32));
    if (ret) name32->Length = name.Length;
    return ret;
}

NTSTATUS WINAPI wow64_NtUserRegisterUserApiHook(UINT *args)
{
    UNICODE_STRING32 *module32 = get_ptr(&args);
    UNICODE_STRING32 *function32 = get_ptr(&args);
    DWORD unknown3 = get_ulong(&args);
    DWORD unknown4 = get_ulong(&args);
    UNICODE_STRING module, function;

    return NtUserRegisterUserApiHook(unicode_str_32to64(&module, module32),
                                     unicode_str_32to64(&function, function32),
                                     unknown3, unknown4);
}
