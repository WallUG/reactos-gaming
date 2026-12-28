/*
 * PROJECT:     ReactOS Gaming (NT6)
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     WoW64 layer of win32k: definitions of the D3DKMT thunks
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * The thunks of this directory are built with the declarations of WDDM 3.2, so
 * they do not see ../wow64win.h; what they need of it is here, with the names
 * of LiberNT (dll/win32/wow64win/wow64win_private.h).
 */

#pragma once

#include <stdarg.h>
#include <string.h>

#include <ntstatus.h>
#define WIN32_NO_STATUS
#include <windef.h>
#include <winbase.h>

#define NTOS_MODE_USER
#include <ndk/exfuncs.h>
#include <ndk/ldrfuncs.h>
#include <ndk/umfuncs.h>
#include <ndk/obfuncs.h>
#include <ndk/rtlfuncs.h>

#include <d3dkmthk.h>

#ifndef W32KAPI
#define W32KAPI DECLSPEC_IMPORT
#endif

#ifndef ARRAY_SIZE
#define ARRAY_SIZE(Array) RTL_NUMBER_OF(Array)
#endif

/* wow64.dll */
NTSYSAPI PVOID WINAPI Wow64AllocateTemp(SIZE_T Size);

typedef struct
{
    ULONG Length;
    ULONG RootDirectory;
    ULONG ObjectName;
    ULONG Attributes;
    ULONG SecurityDescriptor;
    ULONG SecurityQualityOfService;
} OBJECT_ATTRIBUTES32;

struct object_attr64
{
    OBJECT_ATTRIBUTES attr;
    UNICODE_STRING str;
    SECURITY_DESCRIPTOR sd;
};

static inline ULONG get_ulong(UINT **args) { return *(*args)++; }
static inline HANDLE get_handle(UINT **args) { return LongToHandle((LONG)*(*args)++); }
static inline void *get_ptr(UINT **args) { return ULongToPtr(*(*args)++); }

static inline void *get_desc(UINT **args)
{
    ULONG addr = *(*args)++;
    return addr >= 0x10000 ? ULongToPtr(addr) : NULL;
}

static inline void put_addr(ULONG *addr32, void *addr)
{
    if (addr32) *addr32 = PtrToUlong(addr);
}

/* A self-relative descriptor is the same in both modes; an absolute one holds pointers */
static inline PVOID secdesc_32to64(SECURITY_DESCRIPTOR *sd, const SECURITY_DESCRIPTOR_RELATIVE *sd32)
{
    if (!sd32) return NULL;
    if (sd32->Control & SE_SELF_RELATIVE) return (PVOID)sd32;
    sd->Revision = sd32->Revision;
    sd->Sbz1 = sd32->Sbz1;
    sd->Control = sd32->Control;
    sd->Owner = ULongToPtr(sd32->Owner);
    sd->Group = ULongToPtr(sd32->Group);
    sd->Sacl = ULongToPtr(sd32->Sacl);
    sd->Dacl = ULongToPtr(sd32->Dacl);
    return sd;
}

static inline OBJECT_ATTRIBUTES *objattr_32to64(struct object_attr64 *out, const OBJECT_ATTRIBUTES32 *in)
{
    const UNICODE_STRING32 *str32;

    memset(out, 0, sizeof(*out));
    if (!in) return NULL;
    /* Left with a length of 0, the kernel refuses it as it does the 32-bit one */
    if (in->Length != sizeof(*in)) return &out->attr;

    out->attr.Length = sizeof(out->attr);
    out->attr.RootDirectory = LongToHandle(in->RootDirectory);
    out->attr.Attributes = in->Attributes;
    if ((str32 = ULongToPtr(in->ObjectName)))
    {
        out->str.Length = str32->Length;
        out->str.MaximumLength = str32->MaximumLength;
        out->str.Buffer = ULongToPtr(str32->Buffer);
        out->attr.ObjectName = &out->str;
    }
    out->attr.SecurityDescriptor = secdesc_32to64(&out->sd, ULongToPtr(in->SecurityDescriptor));
    out->attr.SecurityQualityOfService = ULongToPtr(in->SecurityQualityOfService);
    return &out->attr;
}
