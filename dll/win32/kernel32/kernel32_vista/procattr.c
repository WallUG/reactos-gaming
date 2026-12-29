/*
 * PROJECT:     ReactOS Win32 Base API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     NT6 process and thread attribute lists
 */

#include "k32_vista.h"

typedef struct _BASEP_PROC_THREAD_ATTRIBUTE
{
    DWORD_PTR Attribute;
    SIZE_T Size;
    PVOID Value;
} BASEP_PROC_THREAD_ATTRIBUTE;

typedef struct _PROC_THREAD_ATTRIBUTE_LIST
{
    DWORD PresentFlags;
    DWORD MaxCount;
    DWORD Count;
    DWORD Pad;
    DWORD_PTR Unknown;
    BASEP_PROC_THREAD_ATTRIBUTE Attributes[ANYSIZE_ARRAY];
} PROC_THREAD_ATTRIBUTE_LIST;

BOOL
WINAPI
InitializeProcThreadAttributeList(
    _Out_writes_bytes_to_opt_(*lpSize, *lpSize) LPPROC_THREAD_ATTRIBUTE_LIST lpAttributeList,
    _In_ DWORD dwAttributeCount,
    _Reserved_ DWORD dwFlags,
    _When_(lpAttributeList == NULL, _Out_) _When_(lpAttributeList != NULL, _Inout_) PSIZE_T lpSize)
{
    SIZE_T Needed;
    BOOL Ret = FALSE;

    if (dwFlags || !lpSize)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    Needed = FIELD_OFFSET(PROC_THREAD_ATTRIBUTE_LIST, Attributes[dwAttributeCount]);
    if (lpAttributeList && *lpSize >= Needed)
    {
        lpAttributeList->PresentFlags = 0;
        lpAttributeList->MaxCount = dwAttributeCount;
        lpAttributeList->Count = 0;
        lpAttributeList->Pad = 0;
        lpAttributeList->Unknown = 0;
        Ret = TRUE;
    }
    else
    {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
    }

    *lpSize = Needed;
    return Ret;
}

BOOL
WINAPI
UpdateProcThreadAttribute(
    _Inout_ LPPROC_THREAD_ATTRIBUTE_LIST lpAttributeList,
    _In_ DWORD dwFlags,
    _In_ DWORD_PTR Attribute,
    _In_reads_bytes_opt_(cbSize) PVOID lpValue,
    _In_ SIZE_T cbSize,
    _Out_writes_bytes_opt_(cbSize) PVOID lpPreviousValue,
    _In_opt_ PSIZE_T lpReturnSize)
{
    DWORD Mask;
    BASEP_PROC_THREAD_ATTRIBUTE *Entry;

    if (dwFlags || lpPreviousValue || lpReturnSize || !lpAttributeList)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    if (lpAttributeList->Count >= lpAttributeList->MaxCount)
    {
        SetLastError(ERROR_GEN_FAILURE);
        return FALSE;
    }

    switch (Attribute)
    {
        case PROC_THREAD_ATTRIBUTE_PARENT_PROCESS:
            if (cbSize != sizeof(HANDLE))
                goto BadLength;
            break;

        case PROC_THREAD_ATTRIBUTE_HANDLE_LIST:
        case PROC_THREAD_ATTRIBUTE_JOB_LIST:
            if (cbSize == 0 || (cbSize % sizeof(HANDLE)))
                goto BadLength;
            break;

        case PROC_THREAD_ATTRIBUTE_IDEAL_PROCESSOR:
            if (cbSize != sizeof(PROCESSOR_NUMBER))
                goto BadLength;
            break;

        case PROC_THREAD_ATTRIBUTE_GROUP_AFFINITY:
            if (cbSize != sizeof(GROUP_AFFINITY))
                goto BadLength;
            break;

        case PROC_THREAD_ATTRIBUTE_PREFERRED_NODE:
            if (cbSize != sizeof(USHORT))
                goto BadLength;
            break;

        case PROC_THREAD_ATTRIBUTE_MITIGATION_POLICY:
            if (cbSize != sizeof(DWORD) && cbSize != sizeof(DWORD64) && cbSize != 2 * sizeof(DWORD64))
                goto BadLength;
            break;

        case PROC_THREAD_ATTRIBUTE_CHILD_PROCESS_POLICY:
        case PROC_THREAD_ATTRIBUTE_PROTECTION_LEVEL:
        case PROC_THREAD_ATTRIBUTE_ALL_APPLICATION_PACKAGES_POLICY:
            if (cbSize != sizeof(DWORD))
                goto BadLength;
            break;

        case PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES:
            if (cbSize != 2 * sizeof(PVOID) + 2 * sizeof(DWORD))
                goto BadLength;
            break;

        case PROC_THREAD_ATTRIBUTE_MACHINE_TYPE:
            if (cbSize != sizeof(USHORT))
                goto BadLength;
            break;

        default:
            SetLastError(ERROR_NOT_SUPPORTED);
            return FALSE;
    }

    Mask = 1UL << (Attribute & PROC_THREAD_ATTRIBUTE_NUMBER);
    if (lpAttributeList->PresentFlags & Mask)
    {
        SetLastError(ERROR_OBJECT_NAME_EXISTS);
        return FALSE;
    }
    lpAttributeList->PresentFlags |= Mask;

    Entry = &lpAttributeList->Attributes[lpAttributeList->Count++];
    Entry->Attribute = Attribute;
    Entry->Size = cbSize;
    Entry->Value = lpValue;
    return TRUE;

BadLength:
    SetLastError(ERROR_BAD_LENGTH);
    return FALSE;
}

VOID
WINAPI
DeleteProcThreadAttributeList(
    _Inout_ LPPROC_THREAD_ATTRIBUTE_LIST lpAttributeList)
{
}
