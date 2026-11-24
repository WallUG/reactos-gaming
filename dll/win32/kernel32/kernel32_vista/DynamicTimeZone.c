/*
 * PROJECT:     ReactOS Win32 Base API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     NT6 GetDynamicTimeZoneInformation
 */

#include "k32_vista.h"
#include <winreg.h>
#include <ndk/cmfuncs.h>

static
NTSTATUS
BasepOpenKey(
    _Out_ PHANDLE KeyHandle,
    _In_ PCWSTR Path,
    _In_opt_ HANDLE Root)
{
    UNICODE_STRING Name;
    OBJECT_ATTRIBUTES ObjectAttributes;

    RtlInitUnicodeString(&Name, Path);
    InitializeObjectAttributes(&ObjectAttributes, &Name, OBJ_CASE_INSENSITIVE, Root, NULL);
    return NtOpenKey(KeyHandle, KEY_READ, &ObjectAttributes);
}

static
BOOLEAN
BasepQueryValue(
    _In_ HANDLE KeyHandle,
    _In_ PCWSTR ValueName,
    _In_ ULONG Type,
    _Out_writes_bytes_(Size) PVOID Data,
    _In_ ULONG Size)
{
    UCHAR Buffer[FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + 128 * sizeof(WCHAR)];
    PKEY_VALUE_PARTIAL_INFORMATION Info = (PKEY_VALUE_PARTIAL_INFORMATION)Buffer;
    UNICODE_STRING Name;
    ULONG Length;
    NTSTATUS Status;

    RtlInitUnicodeString(&Name, ValueName);
    Status = NtQueryValueKey(KeyHandle, &Name, KeyValuePartialInformation,
                             Info, sizeof(Buffer), &Length);
    if (!NT_SUCCESS(Status) || Info->Type != Type || Info->DataLength > Size)
        return FALSE;

    RtlZeroMemory(Data, Size);
    RtlCopyMemory(Data, Info->Data, Info->DataLength);
    return TRUE;
}

static
VOID
BasepFindTimeZoneKeyName(
    _In_ PCWSTR StandardName,
    _Out_writes_(Count) PWSTR KeyName,
    _In_ ULONG Count)
{
    UCHAR Buffer[FIELD_OFFSET(KEY_BASIC_INFORMATION, Name) + 128 * sizeof(WCHAR)];
    PKEY_BASIC_INFORMATION Info = (PKEY_BASIC_INFORMATION)Buffer;
    WCHAR SubKeyName[128], Std[32];
    HANDLE ZonesKey, ZoneKey;
    ULONG Index, Length;
    NTSTATUS Status;

    if (!StandardName[0])
        return;

    Status = BasepOpenKey(&ZonesKey,
                          L"\\Registry\\Machine\\Software\\Microsoft\\Windows NT\\CurrentVersion\\Time Zones",
                          NULL);
    if (!NT_SUCCESS(Status))
        return;

    for (Index = 0; ; Index++)
    {
        Status = NtEnumerateKey(ZonesKey, Index, KeyBasicInformation,
                                Info, sizeof(Buffer) - sizeof(WCHAR), &Length);
        if (Status == STATUS_NO_MORE_ENTRIES)
            break;
        if (!NT_SUCCESS(Status) || Info->NameLength >= sizeof(SubKeyName))
            continue;

        RtlCopyMemory(SubKeyName, Info->Name, Info->NameLength);
        SubKeyName[Info->NameLength / sizeof(WCHAR)] = UNICODE_NULL;

        if (!NT_SUCCESS(BasepOpenKey(&ZoneKey, SubKeyName, ZonesKey)))
            continue;

        if (BasepQueryValue(ZoneKey, L"Std", REG_SZ, Std, sizeof(Std) - sizeof(WCHAR)) &&
            _wcsicmp(Std, StandardName) == 0 &&
            wcslen(SubKeyName) < Count)
        {
            wcscpy(KeyName, SubKeyName);
            NtClose(ZoneKey);
            break;
        }
        NtClose(ZoneKey);
    }

    NtClose(ZonesKey);
}

DWORD
WINAPI
GetDynamicTimeZoneInformation(
    _Out_ PDYNAMIC_TIME_ZONE_INFORMATION pTimeZoneInformation)
{
    TIME_ZONE_INFORMATION Tzi;
    HANDLE KeyHandle;
    DWORD Disabled = 0;
    DWORD Result;

    Result = GetTimeZoneInformation(&Tzi);
    if (Result == TIME_ZONE_ID_INVALID)
        return Result;

    RtlZeroMemory(pTimeZoneInformation, sizeof(*pTimeZoneInformation));
    pTimeZoneInformation->Bias = Tzi.Bias;
    RtlCopyMemory(pTimeZoneInformation->StandardName, Tzi.StandardName, sizeof(Tzi.StandardName));
    pTimeZoneInformation->StandardDate = Tzi.StandardDate;
    pTimeZoneInformation->StandardBias = Tzi.StandardBias;
    RtlCopyMemory(pTimeZoneInformation->DaylightName, Tzi.DaylightName, sizeof(Tzi.DaylightName));
    pTimeZoneInformation->DaylightDate = Tzi.DaylightDate;
    pTimeZoneInformation->DaylightBias = Tzi.DaylightBias;

    if (NT_SUCCESS(BasepOpenKey(&KeyHandle,
                                L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\TimeZoneInformation",
                                NULL)))
    {
        BasepQueryValue(KeyHandle, L"TimeZoneKeyName", REG_SZ,
                        pTimeZoneInformation->TimeZoneKeyName,
                        sizeof(pTimeZoneInformation->TimeZoneKeyName) - sizeof(WCHAR));
        if (BasepQueryValue(KeyHandle, L"DynamicDaylightTimeDisabled", REG_DWORD,
                            &Disabled, sizeof(Disabled)))
        {
            pTimeZoneInformation->DynamicDaylightTimeDisabled = (Disabled != 0);
        }
        NtClose(KeyHandle);
    }

    if (!pTimeZoneInformation->TimeZoneKeyName[0])
    {
        BasepFindTimeZoneKeyName(pTimeZoneInformation->StandardName,
                                 pTimeZoneInformation->TimeZoneKeyName,
                                 ARRAYSIZE(pTimeZoneInformation->TimeZoneKeyName));
    }

    return Result;
}
