/*
 * PROJECT:     ReactOS Gaming (NT6)
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     WoW64 layer of win32k: private definitions
 *
 * The thunks take the arguments of a 32-bit win32k system call (an array of
 * ULONGs, as the i386 user32/gdi32 push them), convert what has a different
 * layout and call the native service of win32u.dll, which numbers the calls
 * after w32ksvc64.h. The native layouts come from the headers of win32ss
 * themselves; the 32-bit ones are written here, after LiberNT
 * (dll/win32/wow64win/reactos_user.h), and checked against them.
 */

#pragma once

#include <stdarg.h>

#define WIN32_NO_STATUS
#define _INC_WINDOWS
#define COM_NO_WINDOWS_H
#include <windef.h>
#include <winbase.h>
#include <wingdi.h>
#include <winreg.h>
#include <winuser.h>
#include <imm.h>
#include <immdev.h>
#include <imm32_undoc.h>
#include <ddeml.h>
#include <undocuser.h>

#define NTOS_MODE_USER
#include <ndk/exfuncs.h>
#include <ndk/kefuncs.h>
#include <ndk/ldrfuncs.h>
#include <ndk/umfuncs.h>
#include <ndk/obfuncs.h>
#include <ndk/rtlfuncs.h>
#include <ntstatus.h>

#include <ntusrtyp.h>
#include <ntuser.h>
#include <callback.h>
#include <reactos/wow64shared.h>

/* wow64.dll */
NTSYSAPI PVOID WINAPI Wow64AllocateTemp(SIZE_T Size);
NTSYSAPI NTSTATUS WINAPI Wow64KiUserCallbackDispatcher(ULONG Id, PVOID Args, ULONG Length, PVOID *RetPtr, ULONG *RetLength);

/* Arguments of a 32-bit system call */
static inline ULONG get_ulong(UINT **args) { return *(*args)++; }
static inline HANDLE get_handle(UINT **args) { return LongToHandle((LONG)*(*args)++); }
static inline PVOID get_ptr(UINT **args) { return ULongToPtr(*(*args)++); }

static inline UNICODE_STRING *unicode_str_32to64(UNICODE_STRING *str, const UNICODE_STRING32 *str32)
{
    if (!str32) return NULL;
    str->Length = str32->Length;
    str->MaximumLength = str32->MaximumLength;
    str->Buffer = ULongToPtr(str32->Buffer);
    return str;
}

typedef struct
{
    ULONG Length;
    ULONG RootDirectory;
    ULONG ObjectName;
    ULONG Attributes;
    ULONG SecurityDescriptor;
    ULONG SecurityQualityOfService;
} OBJECT_ATTRIBUTES32;

C_ASSERT(sizeof(OBJECT_ATTRIBUTES32) == 0x18);

/* OBJECT_ATTRIBUTES with what it points to that also changes size */
typedef struct
{
    OBJECT_ATTRIBUTES attr;
    UNICODE_STRING name;
    SECURITY_DESCRIPTOR sd;
} OBJECT_ATTRIBUTES64;

/* A self-relative descriptor is the same in both modes; an absolute one holds pointers */
static inline SECURITY_DESCRIPTOR *secdesc_32to64(SECURITY_DESCRIPTOR *sd, const SECURITY_DESCRIPTOR_RELATIVE *sd32)
{
    const UCHAR *base = (const UCHAR *)sd32;

    if (!sd32) return NULL;
    if (sd32->Control & SE_SELF_RELATIVE) return (SECURITY_DESCRIPTOR *)base;
    sd->Revision = sd32->Revision;
    sd->Sbz1 = sd32->Sbz1;
    sd->Control = sd32->Control;
    sd->Owner = ULongToPtr(sd32->Owner);
    sd->Group = ULongToPtr(sd32->Group);
    sd->Sacl = ULongToPtr(sd32->Sacl);
    sd->Dacl = ULongToPtr(sd32->Dacl);
    return sd;
}

static inline OBJECT_ATTRIBUTES *objattr_32to64(OBJECT_ATTRIBUTES64 *out, const OBJECT_ATTRIBUTES32 *attr32)
{
    RtlZeroMemory(out, sizeof(*out));
    if (!attr32) return NULL;
    /* Left with a length of 0, the kernel refuses it as it does the 32-bit one */
    if (attr32->Length != sizeof(*attr32)) return &out->attr;
    out->attr.Length = sizeof(out->attr);
    out->attr.RootDirectory = LongToHandle(attr32->RootDirectory);
    out->attr.ObjectName = unicode_str_32to64(&out->name, ULongToPtr(attr32->ObjectName));
    out->attr.Attributes = attr32->Attributes;
    out->attr.SecurityDescriptor = secdesc_32to64(&out->sd, ULongToPtr(attr32->SecurityDescriptor));
    out->attr.SecurityQualityOfService = ULongToPtr(attr32->SecurityQualityOfService);
    return &out->attr;
}

/* The last error of the 32-bit thread (TEB32->LastErrorValue) */
static inline void set_last_error32(DWORD error)
{
    TEB32 *teb32 = (TEB32 *)((PUCHAR)NtCurrentTeb() + WOW64_TEB_WOWTEBOFFSET(NtCurrentTeb()));
    teb32->LastErrorValue = error;
}

/* IMEINFOEX only changes its initial HKL. Keep this layout shared with the
   IMMLOADLAYOUT callback so both paths use exactly the same conversion. */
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

C_ASSERT(sizeof(IMEINFOEX32) == 348);
C_ASSERT(sizeof(IMEINFOEX) - FIELD_OFFSET(IMEINFOEX, ImeInfo) ==
         sizeof(IMEINFOEX32) - FIELD_OFFSET(IMEINFOEX32, ImeInfo));

static inline void ime_info_ex_32to64(IMEINFOEX *info, const IMEINFOEX32 *info32)
{
    RtlZeroMemory(info, sizeof(*info));
    info->hkl = LongToHandle(info32->hkl);
    RtlCopyMemory((PUCHAR)info + FIELD_OFFSET(IMEINFOEX, ImeInfo),
                  (const UCHAR *)info32 + FIELD_OFFSET(IMEINFOEX32, ImeInfo),
                  sizeof(*info32) - FIELD_OFFSET(IMEINFOEX32, ImeInfo));
}

static inline void ime_info_ex_64to32(IMEINFOEX32 *info32, const IMEINFOEX *info)
{
    RtlZeroMemory(info32, sizeof(*info32));
    info32->hkl = HandleToUlong(info->hkl);
    RtlCopyMemory((PUCHAR)info32 + FIELD_OFFSET(IMEINFOEX32, ImeInfo),
                  (const UCHAR *)info + FIELD_OFFSET(IMEINFOEX, ImeInfo),
                  sizeof(*info32) - FIELD_OFFSET(IMEINFOEX32, ImeInfo));
}

/* The 32-bit layouts (the i386 user32 of this tree) */
typedef struct _WNDMSG32
{
    ULONG maxMsgs;
    ULONG abMsgs;
} WNDMSG32;

typedef struct _SHAREDINFO32
{
    ULONG psi;
    ULONG aheList;
    ULONG pDispInfo;
    ULONG ulSharedDelta;
    WNDMSG32 awmControl[FNID_NUM];
    WNDMSG32 DefWindowMsgs;
    WNDMSG32 DefWindowSpecMsgs;
} SHAREDINFO32;

typedef struct _USERCONNECT32
{
    ULONG ulVersion;
    ULONG ulCurrentVersion;
    ULONG dwDispatchCount;
    SHAREDINFO32 siClient;
} USERCONNECT32;

/*
 * USERCONNECT of the i386 build (ntuser.h asserts it there) and of this one;
 * csrsrv converts the connection data of USERSRV with these numbers
 * (subsystems/csr/csrsrv/wow64.c).
 */
C_ASSERT(sizeof(USERCONNECT32) == 0x124);
C_ASSERT(sizeof(USERCONNECT) == 0x240);
C_ASSERT(FNID_NUM == 31);
C_ASSERT(FIELD_OFFSET(USERCONNECT, siClient.awmControl) == 0x30);

#define WOW64WIN_PFNCLIENT_COUNT       (sizeof(PFNCLIENT) / sizeof(PVOID))
#define WOW64WIN_PFNCLIENTWORKER_COUNT (sizeof(PFNCLIENTWORKER) / sizeof(PVOID))

typedef struct _PFNCLIENT32
{
    ULONG Functions[WOW64WIN_PFNCLIENT_COUNT];
} PFNCLIENT32;

typedef struct _PFNCLIENTWORKER32
{
    ULONG Functions[WOW64WIN_PFNCLIENTWORKER_COUNT];
} PFNCLIENTWORKER32;

C_ASSERT(sizeof(PFNCLIENT) == WOW64WIN_PFNCLIENT_COUNT * sizeof(PVOID));
C_ASSERT(sizeof(PFNCLIENTWORKER) == WOW64WIN_PFNCLIENTWORKER_COUNT * sizeof(PVOID));

/* 32-bit layouts of what the messages carry */
typedef struct
{
    ULONG lpCreateParams;
    ULONG hInstance;
    ULONG hMenu;
    ULONG hwndParent;
    INT cy;
    INT cx;
    INT y;
    INT x;
    LONG style;
    ULONG lpszName;
    ULONG lpszClass;
    DWORD dwExStyle;
} CREATESTRUCT32;

typedef struct
{
    ULONG hwnd;
    ULONG hwndInsertAfter;
    INT x;
    INT y;
    INT cx;
    INT cy;
    UINT flags;
} WINDOWPOS32;

typedef struct
{
    RECT rgrc[3];
    ULONG lppos;
} NCCALCSIZE_PARAMS32;

typedef struct
{
    UINT CtlType;
    UINT CtlID;
    UINT itemID;
    UINT itemAction;
    UINT itemState;
    ULONG hwndItem;
    ULONG hDC;
    RECT rcItem;
    ULONG itemData;
} DRAWITEMSTRUCT32;

typedef struct
{
    UINT CtlType;
    UINT CtlID;
    UINT itemID;
    UINT itemWidth;
    UINT itemHeight;
    ULONG itemData;
} MEASUREITEMSTRUCT32;

typedef struct
{
    UINT CtlType;
    UINT CtlID;
    UINT itemID;
    ULONG hwndItem;
    ULONG itemData;
} DELETEITEMSTRUCT32;

typedef struct
{
    UINT CtlType;
    UINT CtlID;
    ULONG hwndItem;
    UINT itemID1;
    ULONG itemData1;
    UINT itemID2;
    ULONG itemData2;
    DWORD dwLocaleId;
} COMPAREITEMSTRUCT32;

typedef struct
{
    ULONG dwData;
    DWORD cbData;
    ULONG lpData;
} COPYDATASTRUCT32;

typedef struct
{
    UINT cbSize;
    INT iContextType;
    INT iCtrlId;
    ULONG hItemHandle;
    DWORD dwContextId;
    POINT MousePos;
} HELPINFO32;

typedef struct
{
    ULONG hwnd;
    UINT message;
    ULONG wParam;
    LONG lParam;
    DWORD time;
    POINT pt;
} MSG32;

static inline MSG *msg_32to64(MSG *msg, const MSG32 *msg32)
{
    if (!msg32) return NULL;
    msg->hwnd = LongToHandle(msg32->hwnd);
    msg->message = msg32->message;
    msg->wParam = msg32->wParam;
    msg->lParam = msg32->lParam;
    msg->time = msg32->time;
    msg->pt = msg32->pt;
    return msg;
}

static inline MSG32 *msg_64to32(const MSG *msg64, MSG32 *msg32)
{
    if (!msg32) return NULL;
    msg32->hwnd = HandleToUlong(msg64->hwnd);
    msg32->message = msg64->message;
    msg32->wParam = (ULONG)msg64->wParam;
    msg32->lParam = (LONG)msg64->lParam;
    msg32->time = msg64->time;
    msg32->pt = msg64->pt;
    return msg32;
}

typedef struct
{
    ULONG hmenuIn;
    ULONG hmenuNext;
    ULONG hwndNext;
} MDINEXTMENU32;

/* What the hooks carry */
typedef struct
{
    ULONG lpcs;
    ULONG hwndInsertAfter;
} CBT_CREATEWND32;

typedef struct
{
    BOOL fMouse;
    ULONG hWndActive;
} CBTACTIVATESTRUCT32;

typedef struct
{
    POINT pt;
    ULONG hwnd;
    UINT wHitTestCode;
    ULONG dwExtraInfo;
} MOUSEHOOKSTRUCT32;

typedef struct
{
    POINT pt;
    DWORD mouseData;
    DWORD flags;
    DWORD time;
    ULONG dwExtraInfo;
} MSLLHOOKSTRUCT32;

typedef struct
{
    DWORD vkCode;
    DWORD scanCode;
    DWORD flags;
    DWORD time;
    ULONG dwExtraInfo;
} KBDLLHOOKSTRUCT32;

typedef struct
{
    ULONG lParam;
    ULONG wParam;
    UINT message;
    ULONG hwnd;
} CWPSTRUCT32;

typedef struct
{
    LONG lResult;
    LONG lParam;
    ULONG wParam;
    UINT message;
    ULONG hwnd;
} CWPRETSTRUCT32;

C_ASSERT(sizeof(MOUSEHOOKSTRUCT32) == 20);
C_ASSERT(sizeof(MSLLHOOKSTRUCT32) == 24);
C_ASSERT(sizeof(KBDLLHOOKSTRUCT32) == 20);
C_ASSERT(sizeof(CWPSTRUCT32) == 16);
C_ASSERT(sizeof(CWPRETSTRUCT32) == 20);
C_ASSERT(sizeof(CREATESTRUCT32) == 0x30);
C_ASSERT(sizeof(WINDOWPOS32) == 0x1c);
C_ASSERT(sizeof(NCCALCSIZE_PARAMS32) == 0x34);

static inline void winpos_64to32(const WINDOWPOS *src, WINDOWPOS32 *dst)
{
    WINDOWPOS32 wp;

    wp.hwnd = HandleToUlong(src->hwnd);
    wp.hwndInsertAfter = HandleToUlong(src->hwndInsertAfter);
    wp.x = src->x;
    wp.y = src->y;
    wp.cx = src->cx;
    wp.cy = src->cy;
    wp.flags = src->flags;
    memcpy(dst, &wp, sizeof(wp));
}

static inline void winpos_32to64(WINDOWPOS *dst, const WINDOWPOS32 *src)
{
    dst->hwnd = LongToHandle(src->hwnd);
    dst->hwndInsertAfter = LongToHandle(src->hwndInsertAfter);
    dst->x = src->x;
    dst->y = src->y;
    dst->cx = src->cx;
    dst->cy = src->cy;
    dst->flags = src->flags;
}

/* The client procedures of the 32-bit user32, once it gave them (user.c) */
extern PFNCLIENT32 Wow64ClientProcsA;
extern PFNCLIENT32 Wow64ClientProcsW;
extern BOOLEAN Wow64ClientProcsKnown;

/* The SERVERINFO of win32k as mapped in this process (NtUserProcessConnect) */
extern PSERVERINFO Wow64ServerInfo;

/* The callbacks of win32k into user32, for the native PEB (callback.c) */
extern PVOID Wow64UserCallbacks[USER32_CALLBACK_COUNT];
