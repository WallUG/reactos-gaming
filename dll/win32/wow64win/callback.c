/*
 * PROJECT:     ReactOS Gaming (NT6)
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     WoW64 layer of win32k: the callbacks of win32k into user32
 *
 * In a WoW64 process win32k calls back into user mode through the native
 * KiUserCallbackDispatcher, which takes the routine from the native PEB:
 * this table (syscall.c puts it there). Each routine converts the arguments
 * win32k packed (callback.h) to the layout of the i386 user32, has
 * wow64.dll run its callback (Wow64KiUserCallbackDispatcher), and converts
 * what comes back, which win32k reads with the native layout. Adapted from
 * LiberNT (dll/win32/wow64win/reactos_callbacks.c) and the message packing
 * of Wine (dlls/wow64win/user.c).
 */

#include "wow64win.h"

/* The arguments of the callbacks, as the i386 user32 takes them */
typedef struct
{
    ULONG Proc;
    BOOL IsAnsiProc;
    ULONG Wnd;
    UINT Msg;
    ULONG wParam;
    LONG lParam;
    INT lParamBufferSize;
    LONG Result;
} WINDOWPROC_CALLBACK_ARGUMENTS32;

typedef struct
{
    ULONG Callback;
    ULONG Wnd;
    UINT Msg;
    ULONG Context;
    LONG Result;
} SENDASYNCPROC_CALLBACK_ARGUMENTS32;

typedef struct
{
    ULONG hModule;
    ULONG InterSource;
    WCHAR MenuName[1];
} LOADMENU_CALLBACK_ARGUMENTS32;

typedef struct
{
    UNICODE_STRING32 strLibraryName;
    UNICODE_STRING32 strInitFuncName;
    BOOL Unload;
    BOOL ApiHook;
} CLIENT_LOAD_LIBRARY_ARGUMENTS32;

typedef struct
{
    ULONG hImage;
    UINT uType;
    INT cxDesired;
    INT cyDesired;
    UINT fuFlags;
} COPYIMAGE_CALLBACK_ARGUMENTS32;

typedef struct
{
    ULONG hIconSample;
    ULONG hIconHand;
    ULONG hIconQuestion;
    ULONG hIconBang;
    ULONG hIconNote;
    ULONG hIconWindows;
    ULONG hIconSmWindows;
} SETWNDICONS_CALLBACK_ARGUMENTS32;

C_ASSERT(sizeof(WINDOWPROC_CALLBACK_ARGUMENTS32) == 32);
C_ASSERT(sizeof(SENDASYNCPROC_CALLBACK_ARGUMENTS32) == 20);

/* The native layouts are those of callback.h */
C_ASSERT(sizeof(WINDOWPROC_CALLBACK_ARGUMENTS) == 64);
C_ASSERT(sizeof(SENDASYNCPROC_CALLBACK_ARGUMENTS) == 40);

static NTSTATUS bad_length(void)
{
    return NtCallbackReturn(NULL, 0, STATUS_INFO_LENGTH_MISMATCH);
}

static NTSTATUS dispatch(ULONG id, PVOID args, ULONG length)
{
    PVOID ret_ptr = NULL;
    ULONG ret_len = 0;
    NTSTATUS status;

    status = Wow64KiUserCallbackDispatcher(id, args, length, &ret_ptr, &ret_len);
    return NtCallbackReturn(ret_ptr, ret_len, status);
}

/*
 * The procedure a window of this process is called with, as 32-bit code
 * knows it. win32k gives the procedures of this process (the 32-bit user32
 * registered them, NtUserInitializeClientPfnArrays) or of the application,
 * both below 4 GB; but the server procedures and the defaults of the
 * session are those of the native user32, which have a 32-bit counterpart
 * in the same place of the tables. As LiberNT (ros_wow64_map_window_proc).
 */
static BOOL map_window_proc(WNDPROC proc, BOOL ansi, ULONG *proc32)
{
    const PFNCLIENT32 *procs = ansi ? &Wow64ClientProcsA : &Wow64ClientProcsW;
    const PFNCLIENT32 *other = ansi ? &Wow64ClientProcsW : &Wow64ClientProcsA;
    ULONG_PTR address = (ULONG_PTR)proc;
    const ULONG_PTR *native_a, *native_w;
    UINT i;

    if (Wow64ClientProcsKnown)
    {
        /* A procedure of the 32-bit user32: the one of the asked character set */
        for (i = 0; i < WOW64WIN_PFNCLIENT_COUNT; i++)
        {
            if (procs->Functions[i] == address || other->Functions[i] == address)
            {
                *proc32 = procs->Functions[i];
                return TRUE;
            }
        }
    }

    /* A procedure of the application */
    if (address <= MAXULONG)
    {
        *proc32 = (ULONG)address;
        return TRUE;
    }

    if (!Wow64ServerInfo || !Wow64ClientProcsKnown) return FALSE;

    native_a = (const ULONG_PTR *)&Wow64ServerInfo->apfnClientA;
    native_w = (const ULONG_PTR *)&Wow64ServerInfo->apfnClientW;
    for (i = 0; i < WOW64WIN_PFNCLIENT_COUNT; i++)
    {
        if (native_a[i] == address || native_w[i] == address)
        {
            *proc32 = procs->Functions[i];
            return TRUE;
        }
    }
    for (i = 0; i < FNID_NUMSERVERPROC; i++)
    {
        if ((ULONG_PTR)Wow64ServerInfo->aStoCidPfn[i] == address)
        {
            *proc32 = procs->Functions[i];
            return TRUE;
        }
    }
    return FALSE;
}

/*
 * The lParam buffer win32k packed, in the 32-bit layout. Messages whose
 * buffer has no pointer or handle have the same layout and are copied.
 */
static ULONG packed_message_64to32(UINT message, WPARAM wparam, const void *params64, void *params32, ULONG size)
{
    if (!size) return 0;

    switch (message)
    {
        case WM_NCCREATE:
        case WM_CREATE:
        {
            const CREATESTRUCTW *cs64 = params64;
            CREATESTRUCT32 cs32;

            if (size < sizeof(*cs64)) break;
            cs32.lpCreateParams = PtrToUlong(cs64->lpCreateParams);
            cs32.hInstance = PtrToUlong(cs64->hInstance);
            cs32.hMenu = HandleToUlong(cs64->hMenu);
            cs32.hwndParent = HandleToUlong(cs64->hwndParent);
            cs32.cy = cs64->cy;
            cs32.cx = cs64->cx;
            cs32.y = cs64->y;
            cs32.x = cs64->x;
            cs32.style = cs64->style;
            cs32.dwExStyle = cs64->dwExStyle;
            /*
             * The name and the class follow the structure, at offsets from
             * it (MsgiKMToUMMessage makes them pointers): they move with the
             * end of the smaller structure.
             */
            cs32.lpszName = PtrToUlong(cs64->lpszName);
            if (cs32.lpszName) cs32.lpszName -= sizeof(CREATESTRUCTW) - sizeof(CREATESTRUCT32);
            cs32.lpszClass = PtrToUlong(cs64->lpszClass) - (sizeof(CREATESTRUCTW) - sizeof(CREATESTRUCT32));
            memmove((CREATESTRUCT32 *)params32 + 1, cs64 + 1, size - sizeof(*cs64));
            memcpy(params32, &cs32, sizeof(cs32));
            return sizeof(cs32) + size - sizeof(*cs64);
        }

        case WM_NCCALCSIZE:
            if (wparam && size >= sizeof(NCCALCSIZE_PARAMS) + sizeof(WINDOWPOS))
            {
                const NCCALCSIZE_PARAMS *ncp64 = params64;
                NCCALCSIZE_PARAMS32 ncp32;

                ncp32.rgrc[0] = ncp64->rgrc[0];
                ncp32.rgrc[1] = ncp64->rgrc[1];
                ncp32.rgrc[2] = ncp64->rgrc[2];
                ncp32.lppos = 0;
                winpos_64to32((const WINDOWPOS *)(ncp64 + 1), (WINDOWPOS32 *)((BYTE *)params32 + sizeof(ncp32)));
                memcpy(params32, &ncp32, sizeof(ncp32));
                return sizeof(ncp32) + sizeof(WINDOWPOS32);
            }
            break;

        case WM_WINDOWPOSCHANGING:
        case WM_WINDOWPOSCHANGED:
            if (size < sizeof(WINDOWPOS)) break;
            winpos_64to32(params64, params32);
            return sizeof(WINDOWPOS32);

        case WM_DRAWITEM:
        {
            const DRAWITEMSTRUCT *dis64 = params64;
            DRAWITEMSTRUCT32 dis32;

            if (size < sizeof(*dis64)) break;
            dis32.CtlType = dis64->CtlType;
            dis32.CtlID = dis64->CtlID;
            dis32.itemID = dis64->itemID;
            dis32.itemAction = dis64->itemAction;
            dis32.itemState = dis64->itemState;
            dis32.hwndItem = HandleToUlong(dis64->hwndItem);
            dis32.hDC = HandleToUlong(dis64->hDC);
            dis32.rcItem = dis64->rcItem;
            dis32.itemData = (ULONG)dis64->itemData;
            memcpy(params32, &dis32, sizeof(dis32));
            return sizeof(dis32);
        }

        case WM_MEASUREITEM:
        {
            const MEASUREITEMSTRUCT *mis64 = params64;
            MEASUREITEMSTRUCT32 mis32;

            if (size < sizeof(*mis64)) break;
            mis32.CtlType = mis64->CtlType;
            mis32.CtlID = mis64->CtlID;
            mis32.itemID = mis64->itemID;
            mis32.itemWidth = mis64->itemWidth;
            mis32.itemHeight = mis64->itemHeight;
            mis32.itemData = (ULONG)mis64->itemData;
            memcpy(params32, &mis32, sizeof(mis32));
            return sizeof(mis32);
        }

        case WM_DELETEITEM:
        {
            const DELETEITEMSTRUCT *dis64 = params64;
            DELETEITEMSTRUCT32 dis32;

            if (size < sizeof(*dis64)) break;
            dis32.CtlType = dis64->CtlType;
            dis32.CtlID = dis64->CtlID;
            dis32.itemID = dis64->itemID;
            dis32.hwndItem = HandleToUlong(dis64->hwndItem);
            dis32.itemData = (ULONG)dis64->itemData;
            memcpy(params32, &dis32, sizeof(dis32));
            return sizeof(dis32);
        }

        case WM_COMPAREITEM:
        {
            const COMPAREITEMSTRUCT *cis64 = params64;
            COMPAREITEMSTRUCT32 cis32;

            if (size < sizeof(*cis64)) break;
            cis32.CtlType = cis64->CtlType;
            cis32.CtlID = cis64->CtlID;
            cis32.hwndItem = HandleToUlong(cis64->hwndItem);
            cis32.itemID1 = cis64->itemID1;
            cis32.itemData1 = (ULONG)cis64->itemData1;
            cis32.itemID2 = cis64->itemID2;
            cis32.itemData2 = (ULONG)cis64->itemData2;
            cis32.dwLocaleId = cis64->dwLocaleId;
            memcpy(params32, &cis32, sizeof(cis32));
            return sizeof(cis32);
        }

        case WM_COPYDATA:
        {
            const COPYDATASTRUCT *cds64 = params64;
            COPYDATASTRUCT32 cds32;

            if (size < sizeof(*cds64)) break;
            /* The data follows the structure (MsgiKMToUMMessage points lpData there) */
            cds32.dwData = (ULONG)cds64->dwData;
            cds32.cbData = cds64->cbData;
            cds32.lpData = 0;
            memmove((COPYDATASTRUCT32 *)params32 + 1, cds64 + 1, size - sizeof(*cds64));
            memcpy(params32, &cds32, sizeof(cds32));
            return sizeof(cds32) + size - sizeof(*cds64);
        }

        case WM_HELP:
        {
            const HELPINFO *hi64 = params64;
            HELPINFO32 hi32;

            if (size < sizeof(*hi64)) break;
            hi32.cbSize = sizeof(hi32);
            hi32.iContextType = hi64->iContextType;
            hi32.iCtrlId = hi64->iCtrlId;
            hi32.hItemHandle = HandleToUlong(hi64->hItemHandle);
            hi32.dwContextId = (DWORD)hi64->dwContextId;
            hi32.MousePos = hi64->MousePos;
            memcpy(params32, &hi32, sizeof(hi32));
            return sizeof(hi32);
        }

        case WM_GETDLGCODE:
        {
            const MSG *msg64 = params64;
            MSG32 msg32;

            if (size < sizeof(*msg64)) break;
            msg32.hwnd = HandleToUlong(msg64->hwnd);
            msg32.message = msg64->message;
            msg32.wParam = (ULONG)msg64->wParam;
            msg32.lParam = (LONG)msg64->lParam;
            msg32.time = msg64->time;
            msg32.pt = msg64->pt;
            memcpy(params32, &msg32, sizeof(msg32));
            return sizeof(msg32);
        }

        case WM_NEXTMENU:
        {
            const MDINEXTMENU *next64 = params64;
            MDINEXTMENU32 next32;

            if (size < sizeof(*next64)) break;
            next32.hmenuIn = HandleToUlong(next64->hmenuIn);
            next32.hmenuNext = HandleToUlong(next64->hmenuNext);
            next32.hwndNext = HandleToUlong(next64->hwndNext);
            memcpy(params32, &next32, sizeof(next32));
            return sizeof(next32);
        }
    }

    memmove(params32, params64, size);
    return size;
}

/* What the 32-bit window procedure left in the buffer, back in the native layout win32k copies back */
static void packed_result_32to64(UINT message, WPARAM wparam, const void *params32, ULONG size32,
                                 void *params64, ULONG size64)
{
    switch (message)
    {
        case WM_NCCREATE:
        case WM_CREATE:
            if (size32 >= sizeof(CREATESTRUCT32) && size64 >= sizeof(CREATESTRUCTW))
            {
                const CREATESTRUCT32 *cs32 = params32;
                CREATESTRUCTW *cs64 = params64;

                /* The name and the class stay as win32k packed them */
                cs64->lpCreateParams = ULongToPtr(cs32->lpCreateParams);
                cs64->hInstance = ULongToPtr(cs32->hInstance);
                cs64->hMenu = LongToHandle(cs32->hMenu);
                cs64->hwndParent = LongToHandle(cs32->hwndParent);
                cs64->cy = cs32->cy;
                cs64->cx = cs32->cx;
                cs64->y = cs32->y;
                cs64->x = cs32->x;
                cs64->style = cs32->style;
                cs64->dwExStyle = cs32->dwExStyle;
            }
            return;

        case WM_NCCALCSIZE:
            if (wparam && size32 >= sizeof(NCCALCSIZE_PARAMS32) + sizeof(WINDOWPOS32) &&
                size64 >= sizeof(NCCALCSIZE_PARAMS) + sizeof(WINDOWPOS))
            {
                const NCCALCSIZE_PARAMS32 *ncp32 = params32;
                NCCALCSIZE_PARAMS *ncp64 = params64;

                ncp64->rgrc[0] = ncp32->rgrc[0];
                ncp64->rgrc[1] = ncp32->rgrc[1];
                ncp64->rgrc[2] = ncp32->rgrc[2];
                winpos_32to64((WINDOWPOS *)(ncp64 + 1), (const WINDOWPOS32 *)(ncp32 + 1));
            }
            else if (!wparam && size32 >= sizeof(RECT) && size64 >= sizeof(RECT))
            {
                memcpy(params64, params32, sizeof(RECT));
            }
            return;

        case WM_WINDOWPOSCHANGING:
        case WM_WINDOWPOSCHANGED:
            if (size32 >= sizeof(WINDOWPOS32) && size64 >= sizeof(WINDOWPOS))
                winpos_32to64(params64, params32);
            return;

        case WM_MEASUREITEM:
            if (size32 >= sizeof(MEASUREITEMSTRUCT32) && size64 >= sizeof(MEASUREITEMSTRUCT))
            {
                const MEASUREITEMSTRUCT32 *mis32 = params32;
                MEASUREITEMSTRUCT *mis64 = params64;

                mis64->CtlType = mis32->CtlType;
                mis64->CtlID = mis32->CtlID;
                mis64->itemID = mis32->itemID;
                mis64->itemWidth = mis32->itemWidth;
                mis64->itemHeight = mis32->itemHeight;
                mis64->itemData = mis32->itemData;
            }
            return;

        case WM_NEXTMENU:
            if (size32 >= sizeof(MDINEXTMENU32) && size64 >= sizeof(MDINEXTMENU))
            {
                const MDINEXTMENU32 *next32 = params32;
                MDINEXTMENU *next64 = params64;

                next64->hmenuIn = LongToHandle(next32->hmenuIn);
                next64->hmenuNext = LongToHandle(next32->hmenuNext);
                next64->hwndNext = LongToHandle(next32->hwndNext);
            }
            return;

        /* Same layout in both: what the procedure wrote */
        case WM_GETTEXT:
        case WM_ASKCBFORMATNAME:
        case WM_GETMINMAXINFO:
        case WM_GETTITLEBARINFOEX:
        case WM_STYLECHANGING:
        case WM_SIZING:
        case WM_MOVING:
        case SBM_SETSCROLLINFO:
        case SBM_GETSCROLLINFO:
        case SBM_GETSCROLLBARINFO:
        case EM_GETSEL:
        case SBM_GETRANGE:
        case CB_GETEDITSEL:
        case EM_SETRECT:
        case EM_GETRECT:
        case EM_SETRECTNP:
        case LB_GETITEMRECT:
        case CB_GETDROPPEDCONTROLRECT:
            memcpy(params64, params32, min(size32, size64));
            return;
    }
}

static NTSTATUS WINAPI wow64_window_proc(PVOID arg, ULONG size)
{
    WINDOWPROC_CALLBACK_ARGUMENTS *args64 = arg;
    WINDOWPROC_CALLBACK_ARGUMENTS32 *args32, *ret32;
    ULONG len32 = sizeof(*args32);
    ULONG buffer_size = 0;
    PVOID ret_ptr = NULL;
    ULONG ret_len = 0;
    NTSTATUS status;

    if (size < sizeof(*args64)) return bad_length();
    if (args64->lParamBufferSize >= 0)
    {
        buffer_size = args64->lParamBufferSize;
        if (size != sizeof(*args64) + buffer_size) return bad_length();
    }
    else if (size != sizeof(*args64))
    {
        return bad_length();
    }

    /* A 32-bit buffer is never larger than the native one */
    if (!(args32 = Wow64AllocateTemp(sizeof(*args32) + buffer_size)))
        return NtCallbackReturn(NULL, 0, STATUS_NO_MEMORY);
    if (!map_window_proc(args64->Proc, args64->IsAnsiProc, &args32->Proc))
    {
        DbgPrint("wow64win: no 32-bit procedure for %p (message 0x%x)\n", args64->Proc, args64->Msg);
        return NtCallbackReturn(NULL, 0, STATUS_INVALID_ADDRESS);
    }
    args32->IsAnsiProc = args64->IsAnsiProc;
    args32->Wnd = HandleToUlong(args64->Wnd);
    args32->Msg = args64->Msg;
    args32->wParam = (ULONG)args64->wParam;
    args32->lParam = (LONG)args64->lParam;
    args32->lParamBufferSize = args64->lParamBufferSize;
    args32->Result = (LONG)args64->Result;
    if (args64->lParamBufferSize >= 0)
    {
        buffer_size = packed_message_64to32(args64->Msg, args64->wParam, args64 + 1, args32 + 1, buffer_size);
        args32->lParamBufferSize = buffer_size;
        len32 += buffer_size;
    }

    status = Wow64KiUserCallbackDispatcher(USER32_CALLBACK_WINDOWPROC, args32, len32, &ret_ptr, &ret_len);
    if (!NT_SUCCESS(status) || ret_len < sizeof(*args32))
        return NtCallbackReturn(NULL, 0, NT_SUCCESS(status) ? STATUS_INFO_LENGTH_MISMATCH : status);

    ret32 = ret_ptr;
    args64->Result = ret32->Result;
    if (args64->lParamBufferSize >= 0)
        packed_result_32to64(args64->Msg, args64->wParam, ret32 + 1, ret_len - sizeof(*ret32),
                             args64 + 1, args64->lParamBufferSize);
    return NtCallbackReturn(args64, size, status);
}

static NTSTATUS WINAPI wow64_send_async_proc(PVOID arg, ULONG size)
{
    const SENDASYNCPROC_CALLBACK_ARGUMENTS *args64 = arg;
    SENDASYNCPROC_CALLBACK_ARGUMENTS32 args32;

    if (size != sizeof(*args64)) return bad_length();
    args32.Callback = PtrToUlong(args64->Callback);
    args32.Wnd = HandleToUlong(args64->Wnd);
    args32.Msg = args64->Msg;
    args32.Context = (ULONG)args64->Context;
    args32.Result = (LONG)args64->Result;
    return dispatch(USER32_CALLBACK_SENDASYNCPROC, &args32, sizeof(args32));
}

/* The menu handle the 32-bit callback returns, as the native LRESULT */
static NTSTATUS return_handle(NTSTATUS status, PVOID ret_ptr, ULONG ret_len)
{
    LRESULT result;

    if (!NT_SUCCESS(status) || ret_len != sizeof(LONG))
        return NtCallbackReturn(NULL, 0, NT_SUCCESS(status) ? STATUS_INFO_LENGTH_MISMATCH : status);
    result = (LRESULT)LongToHandle(*(LONG *)ret_ptr);
    return NtCallbackReturn(&result, sizeof(result), status);
}

static NTSTATUS WINAPI wow64_load_sysmenu_template(PVOID arg, ULONG size)
{
    PVOID ret_ptr = NULL;
    ULONG ret_len = 0;
    NTSTATUS status;

    if (size) return bad_length();
    status = Wow64KiUserCallbackDispatcher(USER32_CALLBACK_LOADSYSMENUTEMPLATE, arg, 0, &ret_ptr, &ret_len);
    return return_handle(status, ret_ptr, ret_len);
}

static NTSTATUS WINAPI wow64_load_default_cursors(PVOID arg, ULONG size)
{
    PVOID ret_ptr = NULL;
    ULONG ret_len = 0;
    NTSTATUS status;

    if (size != sizeof(BOOL)) return bad_length();
    status = Wow64KiUserCallbackDispatcher(USER32_CALLBACK_LOADDEFAULTCURSORS, arg, size, &ret_ptr, &ret_len);
    return return_handle(status, ret_ptr, ret_len);
}

static NTSTATUS WINAPI wow64_load_menu(PVOID arg, ULONG size)
{
    const LOADMENU_CALLBACK_ARGUMENTS *args64 = arg;
    LOADMENU_CALLBACK_ARGUMENTS32 *args32;
    ULONG len32 = sizeof(*args32);
    PVOID ret_ptr = NULL;
    ULONG ret_len = 0;
    NTSTATUS status;

    if (size < FIELD_OFFSET(LOADMENU_CALLBACK_ARGUMENTS, MenuName)) return bad_length();
    if (!(args32 = Wow64AllocateTemp(size))) return NtCallbackReturn(NULL, 0, STATUS_NO_MEMORY);
    RtlZeroMemory(args32, size);
    args32->hModule = HandleToUlong(args64->hModule);
    args32->InterSource = PtrToUlong(args64->InterSource);
    if (!args64->InterSource)
    {
        ULONG name_size = size - FIELD_OFFSET(LOADMENU_CALLBACK_ARGUMENTS, MenuName);

        memcpy(args32->MenuName, args64->MenuName, name_size);
        len32 = FIELD_OFFSET(LOADMENU_CALLBACK_ARGUMENTS32, MenuName) + name_size;
    }
    status = Wow64KiUserCallbackDispatcher(USER32_CALLBACK_LOADMENU, args32, len32, &ret_ptr, &ret_len);
    return return_handle(status, ret_ptr, ret_len);
}

static NTSTATUS WINAPI wow64_client_thread_startup(PVOID arg, ULONG size)
{
    if (size) return bad_length();
    return dispatch(USER32_CALLBACK_CLIENTTHREADSTARTUP, arg, 0);
}

/* A string of the native arguments (an offset from them) after the 32-bit ones */
static ULONG copy_relative_string32(UNICODE_STRING32 *dst, const UNICODE_STRING *src, const void *base64,
                                    ULONG size64, BYTE *base32, ULONG offset32)
{
    dst->Length = src->Length;
    dst->MaximumLength = src->MaximumLength;
    dst->Buffer = 0;
    if (!src->Buffer) return offset32;
    if ((ULONG_PTR)src->Buffer > size64 || src->MaximumLength > size64 - (ULONG_PTR)src->Buffer) return offset32;
    dst->Buffer = offset32;
    memcpy(base32 + offset32, (const BYTE *)base64 + (ULONG_PTR)src->Buffer, src->MaximumLength);
    return offset32 + src->MaximumLength;
}

static NTSTATUS WINAPI wow64_client_load_library(PVOID arg, ULONG size)
{
    const CLIENT_LOAD_LIBRARY_ARGUMENTS *args64 = arg;
    CLIENT_LOAD_LIBRARY_ARGUMENTS32 *args32;
    ULONG len32 = sizeof(*args32);
    PVOID ret_ptr = NULL;
    ULONG ret_len = 0;
    ULONG_PTR result;
    NTSTATUS status;

    if (size < sizeof(*args64)) return bad_length();
    if (!(args32 = Wow64AllocateTemp(size))) return NtCallbackReturn(NULL, 0, STATUS_NO_MEMORY);
    RtlZeroMemory(args32, size);
    len32 = copy_relative_string32(&args32->strLibraryName, &args64->strLibraryName, args64, size, (BYTE *)args32, len32);
    len32 = copy_relative_string32(&args32->strInitFuncName, &args64->strInitFuncName, args64, size, (BYTE *)args32, len32);
    args32->Unload = args64->Unload;
    args32->ApiHook = args64->ApiHook;
    status = Wow64KiUserCallbackDispatcher(USER32_CALLBACK_CLIENTLOADLIBRARY, args32, len32, &ret_ptr, &ret_len);
    if (!NT_SUCCESS(status) || ret_len < sizeof(BOOL))
        return NtCallbackReturn(NULL, 0, NT_SUCCESS(status) ? STATUS_INFO_LENGTH_MISMATCH : status);
    result = *(BOOL *)ret_ptr;
    return NtCallbackReturn(&result, sizeof(result), status);
}

/* Same layout in both (an LCID and a CHARSETINFO) */
static NTSTATUS WINAPI wow64_get_charset_info(PVOID arg, ULONG size)
{
    PVOID ret_ptr = NULL;
    ULONG ret_len = 0;
    NTSTATUS status;

    if (size != sizeof(GET_CHARSET_INFO)) return bad_length();
    status = Wow64KiUserCallbackDispatcher(USER32_CALLBACK_GETCHARSETINFO, arg, size, &ret_ptr, &ret_len);
    if (!NT_SUCCESS(status) || ret_len != size)
        return NtCallbackReturn(NULL, 0, NT_SUCCESS(status) ? STATUS_INFO_LENGTH_MISMATCH : status);
    memcpy(arg, ret_ptr, size);
    return NtCallbackReturn(arg, size, status);
}

static NTSTATUS WINAPI wow64_copy_image(PVOID arg, ULONG size)
{
    const COPYIMAGE_CALLBACK_ARGUMENTS *args64 = arg;
    COPYIMAGE_CALLBACK_ARGUMENTS32 args32;
    PVOID ret_ptr = NULL;
    ULONG ret_len = 0;
    NTSTATUS status;

    if (size != sizeof(*args64)) return bad_length();
    args32.hImage = HandleToUlong(args64->hImage);
    args32.uType = args64->uType;
    args32.cxDesired = args64->cxDesired;
    args32.cyDesired = args64->cyDesired;
    args32.fuFlags = args64->fuFlags;
    status = Wow64KiUserCallbackDispatcher(USER32_CALLBACK_COPYIMAGE, &args32, sizeof(args32), &ret_ptr, &ret_len);
    return return_handle(status, ret_ptr, ret_len);
}

static NTSTATUS WINAPI wow64_set_wnd_icons(PVOID arg, ULONG size)
{
    SETWNDICONS_CALLBACK_ARGUMENTS *args64 = arg;
    SETWNDICONS_CALLBACK_ARGUMENTS32 args32;
    const SETWNDICONS_CALLBACK_ARGUMENTS32 *ret32;
    PVOID ret_ptr = NULL;
    ULONG ret_len = 0;
    NTSTATUS status;

    if (size != sizeof(*args64)) return bad_length();
    args32.hIconSample = HandleToUlong(args64->hIconSample);
    args32.hIconHand = HandleToUlong(args64->hIconHand);
    args32.hIconQuestion = HandleToUlong(args64->hIconQuestion);
    args32.hIconBang = HandleToUlong(args64->hIconBang);
    args32.hIconNote = HandleToUlong(args64->hIconNote);
    args32.hIconWindows = HandleToUlong(args64->hIconWindows);
    args32.hIconSmWindows = HandleToUlong(args64->hIconSmWindows);
    status = Wow64KiUserCallbackDispatcher(USER32_CALLBACK_SETWNDICONS, &args32, sizeof(args32), &ret_ptr, &ret_len);
    if (!NT_SUCCESS(status) || ret_len != sizeof(args32))
        return NtCallbackReturn(NULL, 0, NT_SUCCESS(status) ? STATUS_INFO_LENGTH_MISMATCH : status);
    ret32 = ret_ptr;
    args64->hIconSample = LongToHandle(ret32->hIconSample);
    args64->hIconHand = LongToHandle(ret32->hIconHand);
    args64->hIconQuestion = LongToHandle(ret32->hIconQuestion);
    args64->hIconBang = LongToHandle(ret32->hIconBang);
    args64->hIconNote = LongToHandle(ret32->hIconNote);
    args64->hIconWindows = LongToHandle(ret32->hIconWindows);
    args64->hIconSmWindows = LongToHandle(ret32->hIconSmWindows);
    return NtCallbackReturn(args64, size, status);
}

typedef struct
{
    ULONG lpString;
    ULONG hdc;
    INT x;
    INT y;
    UINT flags;
    RECT rect;
    UINT count;
    BOOL bRect;
} LPK_CALLBACK_ARGUMENTS32;

C_ASSERT(sizeof(LPK_CALLBACK_ARGUMENTS32) == 44);
C_ASSERT(sizeof(LPK_CALLBACK_ARGUMENTS) == 56);

/* Text win32k draws through user32 (LpkExtTextOut); the string follows, at an offset */
static NTSTATUS WINAPI wow64_lpk(PVOID arg, ULONG size)
{
    const LPK_CALLBACK_ARGUMENTS *args64 = arg;
    LPK_CALLBACK_ARGUMENTS32 *args32;
    ULONG string_size, len32;
    PVOID ret_ptr = NULL;
    ULONG ret_len = 0;
    ULONG_PTR result;
    NTSTATUS status;

    if (size < sizeof(*args64)) return bad_length();
    string_size = size - sizeof(*args64);
    len32 = sizeof(*args32) + string_size;
    if (!(args32 = Wow64AllocateTemp(len32))) return NtCallbackReturn(NULL, 0, STATUS_NO_MEMORY);
    args32->lpString = sizeof(*args32);
    args32->hdc = HandleToUlong(args64->hdc);
    args32->x = args64->x;
    args32->y = args64->y;
    args32->flags = args64->flags;
    args32->rect = args64->rect;
    args32->count = args64->count;
    args32->bRect = args64->bRect;
    if (string_size) memcpy(args32 + 1, args64 + 1, string_size);
    status = Wow64KiUserCallbackDispatcher(USER32_CALLBACK_LPK, args32, len32, &ret_ptr, &ret_len);
    if (!NT_SUCCESS(status) || ret_len != sizeof(BOOL))
        return NtCallbackReturn(NULL, 0, NT_SUCCESS(status) ? STATUS_INFO_LENGTH_MISMATCH : status);
    result = *(BOOL *)ret_ptr;
    return NtCallbackReturn(&result, sizeof(BOOL), status);
}

static NTSTATUS WINAPI wow64_deliver_user_apc(PVOID arg, ULONG size)
{
    if (size) return bad_length();
    return dispatch(USER32_CALLBACK_DELIVERUSERAPC, arg, 0);
}

/*
 * Hooks: HOOKPROC_CALLBACK_ARGUMENTS and the data after it, as the i386
 * user32 reads them (User32CallHookProcFromKernel). After LiberNT
 * (ros_wow64_hook_proc), with the layout of this win32k: the message data of
 * WH_CALLWNDPROC(RET) starts at Extra, and the other hooks put theirs right
 * after the arguments, lParam giving its offset.
 */
typedef struct
{
    INT HookId;
    INT Code;
    ULONG wParam;
    LONG lParam;
    ULONG Proc;
    INT Mod;
    ULONG offPfn;
    BOOLEAN Ansi;
    LONG Result;
    UINT lParamSize;
    WCHAR ModuleName[512];
} HOOKPROC_CALLBACK_ARGUMENTS32;

typedef struct
{
    CREATESTRUCT32 Cs;
    ULONG WndInsertAfter;
} HOOKPROC_CBT_CREATEWND_EXTRA_ARGUMENTS32;

typedef struct
{
    HOOKPROC_CALLBACK_ARGUMENTS32 hpca;
    CWPSTRUCT32 cwps;
    ULONG Extra[4];
} CWP_STRUCT32;

typedef struct
{
    HOOKPROC_CALLBACK_ARGUMENTS32 hpca;
    CWPRETSTRUCT32 cwprs;
    ULONG Extra[4];
} CWPR_STRUCT32;

typedef struct
{
    ULONG hook;
    DWORD event;
    ULONG hwnd;
    LONG idObject;
    LONG idChild;
    DWORD dwEventThread;
    DWORD dwmsEventTime;
    ULONG Proc;
    LONG Mod;
    ULONG offPfn;
} EVENTPROC_CALLBACK_ARGUMENTS32;

C_ASSERT(sizeof(HOOKPROC_CALLBACK_ARGUMENTS32) == 1064);
C_ASSERT(sizeof(HOOKPROC_CALLBACK_ARGUMENTS) == 1096);
C_ASSERT(sizeof(HOOKPROC_CBT_CREATEWND_EXTRA_ARGUMENTS32) == 52);
C_ASSERT(sizeof(HOOKPROC_CBT_CREATEWND_EXTRA_ARGUMENTS) == 88);
C_ASSERT(FIELD_OFFSET(CWP_STRUCT32, Extra) == 1080);
C_ASSERT(FIELD_OFFSET(CWPR_STRUCT32, Extra) == 1084);
C_ASSERT(sizeof(EVENTPROC_CALLBACK_ARGUMENTS32) == 40);
C_ASSERT(sizeof(EVENTPROC_CALLBACK_ARGUMENTS) == 64);

/* win32k passes the pointers of the creator; a class name it keeps in kernel space cannot be given */
static void hook_createstruct_64to32(const CREATESTRUCTW *from, CREATESTRUCT32 *to)
{
    to->lpCreateParams = PtrToUlong(from->lpCreateParams);
    to->hInstance = PtrToUlong(from->hInstance);
    to->hMenu = HandleToUlong(from->hMenu);
    to->hwndParent = HandleToUlong(from->hwndParent);
    to->cy = from->cy;
    to->cx = from->cx;
    to->y = from->y;
    to->x = from->x;
    to->style = from->style;
    to->lpszName = (ULONG_PTR)from->lpszName <= MAXULONG ? PtrToUlong(from->lpszName) : 0;
    to->lpszClass = (ULONG_PTR)from->lpszClass <= MAXULONG ? PtrToUlong(from->lpszClass) : 0;
    to->dwExStyle = from->dwExStyle;
}

static ULONG hook_mouse_64to32(const MOUSEHOOKSTRUCT *from, MOUSEHOOKSTRUCT32 *to)
{
    to->pt = from->pt;
    to->hwnd = HandleToUlong(from->hwnd);
    to->wHitTestCode = from->wHitTestCode;
    to->dwExtraInfo = (ULONG)from->dwExtraInfo;
    return sizeof(*to);
}

/* The data co_IntCallHookProc puts after the arguments; 0 if it is not known */
static ULONG hook_extra_64to32(const HOOKPROC_CALLBACK_ARGUMENTS *args64, const void *extra64, ULONG size64,
                               void *extra32)
{
    switch (args64->HookId)
    {
        case WH_CBT:
            switch (args64->Code)
            {
                case HCBT_CREATEWND:
                {
                    const HOOKPROC_CBT_CREATEWND_EXTRA_ARGUMENTS *create64 = extra64;
                    HOOKPROC_CBT_CREATEWND_EXTRA_ARGUMENTS32 *create32 = extra32;

                    if (size64 < sizeof(*create64)) break;
                    hook_createstruct_64to32(&create64->Cs, &create32->Cs);
                    create32->WndInsertAfter = HandleToUlong(create64->WndInsertAfter);
                    return sizeof(*create32);
                }

                case HCBT_MOVESIZE:
                    if (size64 < sizeof(RECT)) break;
                    memcpy(extra32, extra64, sizeof(RECT));
                    return sizeof(RECT);

                case HCBT_ACTIVATE:
                {
                    const CBTACTIVATESTRUCT *activate64 = extra64;
                    CBTACTIVATESTRUCT32 *activate32 = extra32;

                    if (size64 < sizeof(*activate64)) break;
                    activate32->fMouse = activate64->fMouse;
                    activate32->hWndActive = HandleToUlong(activate64->hWndActive);
                    return sizeof(*activate32);
                }

                case HCBT_CLICKSKIPPED:
                    if (size64 < sizeof(MOUSEHOOKSTRUCT)) break;
                    return hook_mouse_64to32(extra64, extra32);
            }
            break;

        case WH_MOUSE:
            if (size64 < sizeof(MOUSEHOOKSTRUCT)) break;
            return hook_mouse_64to32(extra64, extra32);

        case WH_MOUSE_LL:
        {
            const MSLLHOOKSTRUCT *hook64 = extra64;
            MSLLHOOKSTRUCT32 *hook32 = extra32;

            if (size64 < sizeof(*hook64)) break;
            hook32->pt = hook64->pt;
            hook32->mouseData = hook64->mouseData;
            hook32->flags = hook64->flags;
            hook32->time = hook64->time;
            hook32->dwExtraInfo = (ULONG)hook64->dwExtraInfo;
            return sizeof(*hook32);
        }

        case WH_KEYBOARD_LL:
        {
            const KBDLLHOOKSTRUCT *hook64 = extra64;
            KBDLLHOOKSTRUCT32 *hook32 = extra32;

            if (size64 < sizeof(*hook64)) break;
            hook32->vkCode = hook64->vkCode;
            hook32->scanCode = hook64->scanCode;
            hook32->flags = hook64->flags;
            hook32->time = hook64->time;
            hook32->dwExtraInfo = (ULONG)hook64->dwExtraInfo;
            return sizeof(*hook32);
        }

        case WH_MSGFILTER:
        case WH_SYSMSGFILTER:
        case WH_GETMESSAGE:
            if (size64 < sizeof(MSG)) break;
            msg_64to32(extra64, extra32);
            return sizeof(MSG32);
    }
    return 0;
}

/* The message data of WH_CALLWNDPROC(RET): a CREATESTRUCT keeps its pointers here */
static ULONG hook_message_64to32(UINT message, WPARAM wparam, const void *data64, void *data32, ULONG size)
{
    if (!size) return 0;
    if (message == WM_CREATE || message == WM_NCCREATE)
    {
        if (size < sizeof(CREATESTRUCTW)) return 0;
        hook_createstruct_64to32(data64, data32);
        return sizeof(CREATESTRUCT32);
    }
    return packed_message_64to32(message, wparam, data64, data32, size);
}

static NTSTATUS WINAPI wow64_hook_proc(PVOID arg, ULONG size)
{
    HOOKPROC_CALLBACK_ARGUMENTS *args64 = arg;
    const HOOKPROC_CALLBACK_ARGUMENTS32 *ret32;
    HOOKPROC_CALLBACK_ARGUMENTS32 *args32;
    PVOID ret_ptr = NULL;
    ULONG ret_len = 0, size32;
    NTSTATUS status;

    if (size < sizeof(*args64)) return bad_length();
    if (!(args32 = Wow64AllocateTemp(size + sizeof(CWPR_STRUCT32))))
        return NtCallbackReturn(NULL, 0, STATUS_NO_MEMORY);

    memset(args32, 0, sizeof(*args32));
    args32->HookId = args64->HookId;
    args32->Code = args64->Code;
    args32->wParam = (ULONG)args64->wParam;
    args32->lParam = (LONG)args64->lParam;
    args32->Proc = PtrToUlong(args64->Proc);
    args32->Mod = args64->Mod;
    args32->offPfn = (ULONG)args64->offPfn;
    args32->Ansi = args64->Ansi;
    args32->Result = (LONG)args64->Result;
    args32->lParamSize = args64->lParamSize;
    memcpy(args32->ModuleName, args64->ModuleName, sizeof(args32->ModuleName));
    size32 = sizeof(*args32);

    if (args64->HookId == WH_CALLWNDPROC)
    {
        const CWP_Struct *cwp64 = arg;
        CWP_STRUCT32 *cwp32 = (CWP_STRUCT32 *)args32;
        ULONG packed;

        if (size < sizeof(*cwp64) || size - FIELD_OFFSET(CWP_Struct, Extra) < args64->lParamSize)
            return bad_length();
        cwp32->cwps.lParam = (ULONG)cwp64->cwps.lParam;
        cwp32->cwps.wParam = (ULONG)cwp64->cwps.wParam;
        cwp32->cwps.message = cwp64->cwps.message;
        cwp32->cwps.hwnd = HandleToUlong(cwp64->cwps.hwnd);
        memset(cwp32->Extra, 0, sizeof(cwp32->Extra));
        packed = hook_message_64to32(cwp64->cwps.message, cwp64->cwps.wParam, cwp64->Extra,
                                     cwp32->Extra, args64->lParamSize);
        cwp32->hpca.lParamSize = packed;
        size32 = sizeof(*cwp32) + packed;
    }
    else if (args64->HookId == WH_CALLWNDPROCRET)
    {
        const CWPR_Struct *cwpr64 = arg;
        CWPR_STRUCT32 *cwpr32 = (CWPR_STRUCT32 *)args32;
        ULONG packed;

        if (size < sizeof(*cwpr64) || size - FIELD_OFFSET(CWPR_Struct, Extra) < args64->lParamSize)
            return bad_length();
        cwpr32->cwprs.lResult = (LONG)cwpr64->cwprs.lResult;
        cwpr32->cwprs.lParam = (LONG)cwpr64->cwprs.lParam;
        cwpr32->cwprs.wParam = (ULONG)cwpr64->cwprs.wParam;
        cwpr32->cwprs.message = cwpr64->cwprs.message;
        cwpr32->cwprs.hwnd = HandleToUlong(cwpr64->cwprs.hwnd);
        memset(cwpr32->Extra, 0, sizeof(cwpr32->Extra));
        packed = hook_message_64to32(cwpr64->cwprs.message, cwpr64->cwprs.wParam, cwpr64->Extra,
                                     cwpr32->Extra, args64->lParamSize);
        cwpr32->hpca.lParamSize = packed;
        size32 = sizeof(*cwpr32) + packed;
    }
    else if (size > sizeof(*args64))
    {
        ULONG extra = hook_extra_64to32(args64, args64 + 1, size - sizeof(*args64), args32 + 1);

        if (!extra)
        {
            DbgPrint("wow64win: no 32-bit form for the data of hook %d code %d\n", args64->HookId, args64->Code);
            return NtCallbackReturn(NULL, 0, STATUS_NOT_SUPPORTED);
        }
        args32->lParam = sizeof(*args32);
        size32 += extra;
    }

    status = Wow64KiUserCallbackDispatcher(USER32_CALLBACK_HOOKPROC, args32, size32, &ret_ptr, &ret_len);
    if (!NT_SUCCESS(status)) return NtCallbackReturn(NULL, 0, status);
    if (ret_len < sizeof(*ret32)) return bad_length();
    ret32 = ret_ptr;
    args64->Result = ret32->Result;

    /* What win32k writes back (co_IntCallHookProc) */
    if (args64->HookId == WH_CBT && args64->Code == HCBT_CREATEWND &&
        size >= sizeof(*args64) + sizeof(HOOKPROC_CBT_CREATEWND_EXTRA_ARGUMENTS) &&
        ret_len >= sizeof(*ret32) + sizeof(HOOKPROC_CBT_CREATEWND_EXTRA_ARGUMENTS32))
    {
        HOOKPROC_CBT_CREATEWND_EXTRA_ARGUMENTS *create64 = (HOOKPROC_CBT_CREATEWND_EXTRA_ARGUMENTS *)(args64 + 1);
        const HOOKPROC_CBT_CREATEWND_EXTRA_ARGUMENTS32 *create32 =
            (const HOOKPROC_CBT_CREATEWND_EXTRA_ARGUMENTS32 *)(ret32 + 1);

        create64->WndInsertAfter = LongToHandle(create32->WndInsertAfter);
        create64->Cs.x = create32->Cs.x;
        create64->Cs.y = create32->Cs.y;
        create64->Cs.cx = create32->Cs.cx;
        create64->Cs.cy = create32->Cs.cy;
    }
    else if (args64->HookId == WH_CBT && args64->Code == HCBT_MOVESIZE &&
             size >= sizeof(*args64) + sizeof(RECT) && ret_len >= sizeof(*ret32) + sizeof(RECT))
    {
        memcpy(args64 + 1, ret32 + 1, sizeof(RECT));
    }
    else if (args64->HookId == WH_GETMESSAGE &&
             size >= sizeof(*args64) + sizeof(MSG) && ret_len >= sizeof(*ret32) + sizeof(MSG32))
    {
        msg_32to64((MSG *)(args64 + 1), (const MSG32 *)(ret32 + 1));
    }

    return NtCallbackReturn(args64, size, STATUS_SUCCESS);
}

/* Events are notifications: nothing comes back */
static NTSTATUS WINAPI wow64_event_proc(PVOID arg, ULONG size)
{
    const EVENTPROC_CALLBACK_ARGUMENTS *args64 = arg;
    EVENTPROC_CALLBACK_ARGUMENTS32 args32;

    if (size != sizeof(*args64)) return bad_length();
    args32.hook = HandleToUlong(args64->hook);
    args32.event = args64->event;
    args32.hwnd = HandleToUlong(args64->hwnd);
    args32.idObject = args64->idObject;
    args32.idChild = args64->idChild;
    args32.dwEventThread = args64->dwEventThread;
    args32.dwmsEventTime = args64->dwmsEventTime;
    args32.Proc = PtrToUlong(args64->Proc);
    args32.Mod = (LONG)args64->Mod;
    args32.offPfn = (ULONG)args64->offPfn;
    return dispatch(USER32_CALLBACK_EVENTPROC, &args32, sizeof(args32));
}

/* DDE: the message of DDEPOSTGET_CALLBACK_ARGUMENTS and its data, both ways (after LiberNT) */
typedef struct
{
    INT Type;
    MSG Msg;
    INT size;
    PVOID pvData;
    BYTE buffer[1];
} DDEPOSTGET_ARGUMENTS64;

typedef struct
{
    INT Type;
    MSG32 Msg;
    INT size;
    ULONG pvData;
    BYTE buffer[1];
} DDEPOSTGET_ARGUMENTS32;

C_ASSERT(sizeof(DDEPOSTGET_ARGUMENTS64) == sizeof(DDEPOSTGET_CALLBACK_ARGUMENTS));
C_ASSERT(FIELD_OFFSET(DDEPOSTGET_ARGUMENTS64, buffer) == FIELD_OFFSET(DDEPOSTGET_CALLBACK_ARGUMENTS, buffer));
C_ASSERT(sizeof(DDEPOSTGET_ARGUMENTS32) == 44);

static NTSTATUS dde_callback(ULONG id, PVOID arg, ULONG size)
{
    DDEPOSTGET_ARGUMENTS64 *args64 = arg;
    DDEPOSTGET_ARGUMENTS32 *args32;
    const DDEPOSTGET_ARGUMENTS32 *ret32;
    ULONG data_size, len32, ret_len = 0;
    PVOID ret_ptr = NULL;
    NTSTATUS status;

    if (size < sizeof(*args64)) return bad_length();
    data_size = args64->size > 0 ? args64->size : 0;
    if (data_size > size - FIELD_OFFSET(DDEPOSTGET_ARGUMENTS64, buffer)) return bad_length();
    len32 = sizeof(*args32) + data_size;
    if (!(args32 = Wow64AllocateTemp(len32))) return NtCallbackReturn(NULL, 0, STATUS_NO_MEMORY);
    memset(args32, 0, len32);
    args32->Type = args64->Type;
    msg_64to32(&args64->Msg, &args32->Msg);
    args32->size = args64->size;
    args32->pvData = PtrToUlong(args64->pvData);
    if (data_size) memcpy(args32->buffer, args64->buffer, data_size);

    status = Wow64KiUserCallbackDispatcher(id, args32, len32, &ret_ptr, &ret_len);
    if (!NT_SUCCESS(status)) return NtCallbackReturn(NULL, 0, status);
    if (ret_len < sizeof(*ret32)) return bad_length();
    ret32 = ret_ptr;
    args64->Type = ret32->Type;
    msg_32to64(&args64->Msg, &ret32->Msg);
    args64->size = ret32->size;
    args64->pvData = ULongToPtr(ret32->pvData);
    if (data_size && ret_len >= sizeof(*ret32) + data_size) memcpy(args64->buffer, ret32->buffer, data_size);
    return NtCallbackReturn(args64, size, STATUS_SUCCESS);
}

static NTSTATUS WINAPI wow64_dde_post(PVOID arg, ULONG size)
{
    return dde_callback(USER32_CALLBACK_DDEPOST, arg, size);
}

static NTSTATUS WINAPI wow64_dde_get(PVOID arg, ULONG size)
{
    return dde_callback(USER32_CALLBACK_DDEGET, arg, size);
}

/* The OEM bitmap metrics: plain INTs */
static NTSTATUS WINAPI wow64_set_obm(PVOID arg, ULONG size)
{
    if (size != sizeof(SETOBM_CALLBACK_ARGUMENTS)) return bad_length();
    return dispatch(USER32_CALLBACK_SETOBM, arg, size);
}

/*
 * User-mode printer drivers are 64-bit: as on Windows, a 32-bit process does
 * not load them (Windows uses splwow64). As LiberNT.
 */
static NTSTATUS WINAPI wow64_umpd(PVOID arg, ULONG size)
{
    UNREFERENCED_PARAMETER(arg);
    UNREFERENCED_PARAMETER(size);
    return NtCallbackReturn(NULL, 0, STATUS_NOT_SUPPORTED);
}

/* IME */
typedef struct
{
    ULONG hWnd;
    ULONG hKL;
    UINT vKey;
    LONG lParam;
    DWORD dwHotKeyID;
} IMMPROCESSKEY_ARGUMENTS32;

typedef struct
{
    ULONG hkl;
    IMEINFO ImeInfo;
    WCHAR wszUIClass[16];
    ULONG fdwInitConvMode;
    INT fInitOpen;
    INT fLoadFlag;
    DWORD dwProdVersion;
    DWORD dwImeWinVersion;
    WCHAR wszImeDescription[50];
    WCHAR wszImeFile[80];
    ULONG Flags;
} IMEINFOEX32;

typedef struct
{
    BOOL ret;
    IMEINFOEX32 iiex;
} IMMLOADLAYOUT_OUTPUT32;

C_ASSERT(sizeof(IMMPROCESSKEY_ARGUMENTS32) == 20);
C_ASSERT(sizeof(IMEINFOEX32) == 348);
C_ASSERT(sizeof(IMMLOADLAYOUT_OUTPUT32) == 352);
C_ASSERT(sizeof(IMEINFOEX) - FIELD_OFFSET(IMEINFOEX, ImeInfo) == sizeof(IMEINFOEX32) - FIELD_OFFSET(IMEINFOEX32, ImeInfo));

static NTSTATUS WINAPI wow64_imm_process_key(PVOID arg, ULONG size)
{
    const IMMPROCESSKEY_CALLBACK_ARGUMENTS *args64 = arg;
    IMMPROCESSKEY_ARGUMENTS32 args32;
    PVOID ret_ptr = NULL;
    ULONG ret_len = 0;
    DWORD result;
    NTSTATUS status;

    if (size != sizeof(*args64)) return bad_length();
    args32.hWnd = HandleToUlong(args64->hWnd);
    args32.hKL = HandleToUlong(args64->hKL);
    args32.vKey = args64->vKey;
    args32.lParam = (LONG)args64->lParam;
    args32.dwHotKeyID = args64->dwHotKeyID;
    status = Wow64KiUserCallbackDispatcher(USER32_CALLBACK_IMMPROCESSKEY, &args32, sizeof(args32), &ret_ptr, &ret_len);
    if (!NT_SUCCESS(status)) return NtCallbackReturn(NULL, 0, status);
    if (ret_len != sizeof(result)) return bad_length();
    result = *(DWORD *)ret_ptr;
    return NtCallbackReturn(&result, sizeof(result), STATUS_SUCCESS);
}

static NTSTATUS WINAPI wow64_imm_load_layout(PVOID arg, ULONG size)
{
    const IMMLOADLAYOUT_CALLBACK_ARGUMENTS *args64 = arg;
    const IMMLOADLAYOUT_OUTPUT32 *ret32;
    IMMLOADLAYOUT_CALLBACK_OUTPUT result;
    ULONG layout32, ret_len = 0;
    PVOID ret_ptr = NULL;
    NTSTATUS status;

    if (size != sizeof(*args64)) return bad_length();
    layout32 = HandleToUlong(args64->hKL);
    status = Wow64KiUserCallbackDispatcher(USER32_CALLBACK_IMMLOADLAYOUT, &layout32, sizeof(layout32), &ret_ptr, &ret_len);
    if (!NT_SUCCESS(status)) return NtCallbackReturn(NULL, 0, status);
    if (ret_len != sizeof(*ret32)) return bad_length();
    ret32 = ret_ptr;
    memset(&result, 0, sizeof(result));
    result.ret = ret32->ret;
    result.iiex.hkl = LongToHandle(ret32->iiex.hkl);
    /* From ImeInfo on, the same layout */
    memcpy((PUCHAR)&result.iiex + FIELD_OFFSET(IMEINFOEX, ImeInfo), (const UCHAR *)&ret32->iiex + FIELD_OFFSET(IMEINFOEX32, ImeInfo),
           sizeof(IMEINFOEX32) - FIELD_OFFSET(IMEINFOEX32, ImeInfo));
    return NtCallbackReturn(&result, sizeof(result), STATUS_SUCCESS);
}

PVOID Wow64UserCallbacks[USER32_CALLBACK_COUNT] =
{
    [USER32_CALLBACK_WINDOWPROC]          = wow64_window_proc,
    [USER32_CALLBACK_SENDASYNCPROC]       = wow64_send_async_proc,
    [USER32_CALLBACK_LOADSYSMENUTEMPLATE] = wow64_load_sysmenu_template,
    [USER32_CALLBACK_LOADDEFAULTCURSORS]  = wow64_load_default_cursors,
    [USER32_CALLBACK_HOOKPROC]            = wow64_hook_proc,
    [USER32_CALLBACK_EVENTPROC]           = wow64_event_proc,
    [USER32_CALLBACK_LOADMENU]            = wow64_load_menu,
    [USER32_CALLBACK_CLIENTTHREADSTARTUP] = wow64_client_thread_startup,
    [USER32_CALLBACK_CLIENTLOADLIBRARY]   = wow64_client_load_library,
    [USER32_CALLBACK_GETCHARSETINFO]      = wow64_get_charset_info,
    [USER32_CALLBACK_COPYIMAGE]           = wow64_copy_image,
    [USER32_CALLBACK_SETWNDICONS]         = wow64_set_wnd_icons,
    [USER32_CALLBACK_DELIVERUSERAPC]      = wow64_deliver_user_apc,
    [USER32_CALLBACK_DDEPOST]             = wow64_dde_post,
    [USER32_CALLBACK_DDEGET]              = wow64_dde_get,
    [USER32_CALLBACK_SETOBM]              = wow64_set_obm,
    [USER32_CALLBACK_LPK]                 = wow64_lpk,
    [USER32_CALLBACK_UMPD]                = wow64_umpd,
    [USER32_CALLBACK_IMMPROCESSKEY]       = wow64_imm_process_key,
    [USER32_CALLBACK_IMMLOADLAYOUT]       = wow64_imm_load_layout,
};
