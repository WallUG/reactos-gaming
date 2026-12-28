/*
 * PROJECT:     ReactOS Gaming
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     What the Direct3D runtimes take from <winternl.h> in LiberNT
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * <winternl.h> is not for the modules of this tree, and the NDK defines the
 * types of <winioctl.h> again.
 */

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef LONG NTSTATUS;

#ifndef NT_SUCCESS
#define NT_SUCCESS(Status) ((NTSTATUS)(Status) >= 0)
#endif

typedef struct _UNICODE_STRING
{
    USHORT Length;
    USHORT MaximumLength;
    PWSTR Buffer;
} UNICODE_STRING, *PUNICODE_STRING;
typedef const UNICODE_STRING *PCUNICODE_STRING;

typedef struct _OBJECT_ATTRIBUTES
{
    ULONG Length;
    HANDLE RootDirectory;
    PUNICODE_STRING ObjectName;
    ULONG Attributes;
    PVOID SecurityDescriptor;
    PVOID SecurityQualityOfService;
} OBJECT_ATTRIBUTES, *POBJECT_ATTRIBUTES;

#define OBJ_INHERIT 0x00000002L

VOID
NTAPI
RtlInitUnicodeString(
    _Out_ PUNICODE_STRING DestinationString,
    _In_opt_z_ PCWSTR SourceString);

#ifdef __cplusplus
}
#endif

/* Constants that are newer than the headers of sdk/include/psdk */
#ifndef WS_EX_NOREDIRECTIONBITMAP
#define WS_EX_NOREDIRECTIONBITMAP 0x00200000L
#endif

#ifndef MAXSIZE_T
#define MAXSIZE_T ((SIZE_T)~(SIZE_T)0)
#endif
