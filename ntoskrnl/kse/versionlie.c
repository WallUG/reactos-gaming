/*
 * PROJECT:     ReactOS Kernel
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     KSE 'VersionLie' shim implementation
 * COPYRIGHT:   Copyright 2020 Herve Poussineau <hpoussin@reactos.org>
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <ntoskrnl.h>
#include <initguid.h>

//#define NDEBUG
#include <debug.h>

extern KSE_SHIM KmVlShim;

/* Generic version info to use with the shims */
typedef struct VersionLieInfo
{
    DWORD FullVersion;
    WORD dwMajorVersion;
    WORD dwMinorVersion;
    DWORD dwBuildNumber;
    WORD dwPlatformId;
    WORD wServicePackMajor;
    WORD wServicePackMinor;
} VersionLieInfo;

VersionLieInfo g_Win95 = { 0xC3B60004, 4, 0, 950, VER_PLATFORM_WIN32_WINDOWS, 0, 0 };
VersionLieInfo g_WinNT4SP5 = { 0x05650004, 4, 0, 1381, VER_PLATFORM_WIN32_NT, 5, 0 };
VersionLieInfo g_Win98 = { 0xC0000A04, 4, 10, 0x040A08AE, VER_PLATFORM_WIN32_WINDOWS, 0, 0 };

VersionLieInfo g_Win2000 = { 0x08930005, 5, 0, 2195, VER_PLATFORM_WIN32_NT, 0, 0 };
VersionLieInfo g_Win2000SP1 = { 0x08930005, 5, 0, 2195, VER_PLATFORM_WIN32_NT, 1, 0 };
VersionLieInfo g_Win2000SP2 = { 0x08930005, 5, 0, 2195, VER_PLATFORM_WIN32_NT, 2, 0 };
VersionLieInfo g_Win2000SP3 = { 0x08930005, 5, 0, 2195, VER_PLATFORM_WIN32_NT, 3, 0 };

VersionLieInfo g_WinXP = { 0x0a280105, 5, 1, 2600, VER_PLATFORM_WIN32_NT, 0, 0 };
VersionLieInfo g_WinXPSP1 = { 0x0a280105, 5, 1, 2600, VER_PLATFORM_WIN32_NT, 1, 0 };
VersionLieInfo g_WinXPSP2 = { 0x0a280105, 5, 1, 2600, VER_PLATFORM_WIN32_NT, 2, 0 };
VersionLieInfo g_WinXPSP3 = { 0x0a280105, 5, 1, 2600, VER_PLATFORM_WIN32_NT, 3, 0 };

VersionLieInfo g_Win2k3RTM = { 0x0ece0205, 5, 2, 3790, VER_PLATFORM_WIN32_NT, 0, 0 };
VersionLieInfo g_Win2k3SP1 = { 0x0ece0205, 5, 2, 3790, VER_PLATFORM_WIN32_NT, 1, 0 };
VersionLieInfo g_Win2k3SP2 = { 0x0ece0205, 5, 2, 3790, VER_PLATFORM_WIN32_NT, 2, 0 };

VersionLieInfo g_WinVistaRTM = { 0x17700006, 6, 0, 6000, VER_PLATFORM_WIN32_NT, 0, 0 };
VersionLieInfo g_WinVistaSP1 = { 0x17710006, 6, 0, 6001, VER_PLATFORM_WIN32_NT, 1, 0 };
VersionLieInfo g_WinVistaSP2 = { 0x17720006, 6, 0, 6002, VER_PLATFORM_WIN32_NT, 2, 0 };

VersionLieInfo g_Win7RTM = { 0x1db00106, 6, 1, 7600, VER_PLATFORM_WIN32_NT, 0, 0 };
VersionLieInfo g_Win7SP1 = { 0x1db10106, 6, 1, 7601, VER_PLATFORM_WIN32_NT, 1, 0 };

VersionLieInfo g_Win8RTM = { 0x23f00206, 6, 2, 9200, VER_PLATFORM_WIN32_NT, 0, 0 };
VersionLieInfo g_Win81RTM = { 0x25800306, 6, 3, 9600, VER_PLATFORM_WIN32_NT, 0, 0 };

VersionLieInfo g_Win10RTM = { 0x47ba000a, 10, 0, 18362, VER_PLATFORM_WIN32_NT, 0, 0 };

VersionLieInfo g_Win2k16RTM = { 0x3fab000a, 10, 0, 16299, VER_PLATFORM_WIN32_NT, 0, 0 };
VersionLieInfo g_Win2k19RTM = { 0x4563000a, 10, 0, 17763, VER_PLATFORM_WIN32_NT, 0, 0 };

static BOOLEAN FakeVersion(PRTL_OSVERSIONINFOEXW pResult, VersionLieInfo* pFake)
{
    if (pResult->dwOSVersionInfoSize == sizeof(PRTL_OSVERSIONINFOW) || pResult->dwOSVersionInfoSize == sizeof(RTL_OSVERSIONINFOEXW))
    {
        RtlGetVersion((PRTL_OSVERSIONINFOW)pResult);

        pResult->dwMajorVersion = pFake->dwMajorVersion;
        pResult->dwMinorVersion = pFake->dwMinorVersion;
        pResult->dwBuildNumber = pFake->dwBuildNumber;
        pResult->dwPlatformId = pFake->dwPlatformId;
        if (pResult->dwOSVersionInfoSize == sizeof(RTL_OSVERSIONINFOEXW))
        {
            pResult->wServicePackMajor = pFake->wServicePackMajor;
            pResult->wServicePackMinor = pFake->wServicePackMinor;

        }
        return TRUE;
    }
    return FALSE;
}

static BOOLEAN NTAPI
ShimPsGetVersion(OUT PULONG MajorVersion OPTIONAL,
             OUT PULONG MinorVersion OPTIONAL,
             OUT PULONG BuildNumber  OPTIONAL,
             OUT PUNICODE_STRING CSDVersion OPTIONAL)
{
    if (MajorVersion) *MajorVersion = g_Win2k3SP2.dwMajorVersion;
    if (MinorVersion) *MinorVersion = g_Win2k3SP2.dwMinorVersion;
    if (BuildNumber ) *BuildNumber  = g_Win2k3SP2.dwBuildNumber;

    return PsGetVersion(NULL, NULL, NULL, CSDVersion);
}

static NTSTATUS NTAPI
ShimRtlGetVersion(
    OUT PRTL_OSVERSIONINFOW lpVersionInformation)
{
    FakeVersion((PRTL_OSVERSIONINFOEXW)lpVersionInformation, &g_Win2k3SP2);
    return STATUS_SUCCESS;
}

static KSE_HOOK KmVlShimHooksNT[] = {
    { KseHookFunction, { "PsGetVersion" }, (PVOID)(ULONG_PTR)ShimPsGetVersion },
    { KseHookFunction, { "RtlGetVersion" }, (PVOID)(ULONG_PTR)ShimRtlGetVersion },
    //{ KseHookFunction, { "RtlVerifyVersionInfo" }, (PVOID)(ULONG_PTR)ShimRtlVerifyVersionInfo },
    { KseHookInvalid },
};
static KSE_HOOK_COLLECTION KmVlShimCollections[] = {
    { KseCollectionNtExport, NULL, KmVlShimHooksNT },
    { KseCollectionInvalid },
};

DEFINE_GUID(KmVlShimGuid, 0x4923cb7f, 0x461f, 0x42cd, 0xbb, 0x37, 0xc7, 0x74, 0xb1, 0x81, 0x0b, 0x20);

KSE_SHIM KmVlShim = { sizeof(KSE_SHIM), &KmVlShimGuid, L"VersionLie", NULL, NULL, NULL, KmVlShimCollections };

NTSTATUS
NTAPI
KseVersionLieInitialize(VOID)
{
    NTSTATUS Status;

    Status = KseRegisterShim(&KmVlShim, NULL, 0);
    if (NT_SUCCESS(Status))
        DPRINT("KSE: version lie shim registered.\n");

    KseVersionLieInitializeDrivers();

    return Status;
}

/*
 * Driver scoped version lie.
 *
 * The shim engine of this tree does not patch export tables (the export
 * collections are never applied), so the version lie cannot be installed in
 * ntdll. Instead, the decision is taken from the module the caller belongs
 * to: the drivers listed here are told that the system is Windows NT 5.2,
 * whatever the system itself reports.
 *
 * The list contains by default the driver that the shim database maps to
 * this shim (media/sdb/drvmain.xml maps nv4_mini.sys to KmVlShim). It can be
 * extended at runtime with KseAddVersionLieDriver() (which only accepts the
 * caller's own module) and at boot time with the registry value
 *
 *   HKLM\SYSTEM\CurrentControlSet\Control\Kse\VersionLieDrivers
 *
 * (REG_MULTI_SZ, one driver base name per entry).
 *
 * Limit: a driver that reads SharedUserData or the PEB directly instead of
 * calling PsGetVersion()/RtlGetVersion() is not covered.
 */

#define KSE_VERSION_LIE_MAX_DRIVERS 16
#define KSE_VERSION_LIE_NAME_LENGTH 64
#define KSE_VERSION_LIE_REG_BUFFER 512

typedef struct _KSE_VERSION_LIE_DRIVER
{
    WCHAR Name[KSE_VERSION_LIE_NAME_LENGTH];
} KSE_VERSION_LIE_DRIVER, *PKSE_VERSION_LIE_DRIVER;

static PLDR_DATA_TABLE_ENTRY KsepFindModuleByAddress(
    _In_ PVOID Address);

static KSE_VERSION_LIE_DRIVER KsepVersionLieDrivers[KSE_VERSION_LIE_MAX_DRIVERS];
static ULONG KsepVersionLieDriverCount;
static KSPIN_LOCK KsepVersionLieLock;
static BOOLEAN KsepVersionLieInitialized;

/*
 * The comparison runs with the spin lock held, so it cannot use
 * RtlUpcaseUnicodeChar: that one is paged code. Driver module names are
 * ASCII, so a local upcase is enough.
 */
static WCHAR
KsepUpcaseAsciiChar(
    _In_ WCHAR Char)
{
    if (Char >= L'a' && Char <= L'z')
        return (WCHAR)(Char - (L'a' - L'A'));

    return Char;
}

static BOOLEAN
KsepVersionLieNameEquals(
    _In_ PCWSTR Entry,
    _In_ PCWSTR Name,
    _In_ SIZE_T NameLength)
{
    SIZE_T i;

    for (i = 0; i < NameLength; i++)
    {
        if (Entry[i] == 0 || KsepUpcaseAsciiChar(Entry[i]) != KsepUpcaseAsciiChar(Name[i]))
            return FALSE;
    }

    return Entry[NameLength] == 0;
}

static BOOLEAN
KsepAddVersionLieDriverLocked(
    _In_ PCWSTR Name,
    _In_ SIZE_T NameLength)
{
    ULONG i;
    SIZE_T j;

    if (NameLength == 0 || NameLength >= KSE_VERSION_LIE_NAME_LENGTH)
        return FALSE;

    for (i = 0; i < KsepVersionLieDriverCount; i++)
    {
        if (KsepVersionLieNameEquals(KsepVersionLieDrivers[i].Name, Name, NameLength))
            return FALSE;
    }

    if (KsepVersionLieDriverCount >= KSE_VERSION_LIE_MAX_DRIVERS)
        return FALSE;

    for (j = 0; j < NameLength; j++)
    {
        KsepVersionLieDrivers[KsepVersionLieDriverCount].Name[j] = Name[j];
    }
    KsepVersionLieDrivers[KsepVersionLieDriverCount].Name[NameLength] = 0;
    KsepVersionLieDriverCount++;
    return TRUE;
}

static NTSTATUS
KsepAddVersionLieDriverName(
    _In_ PCWSTR Name,
    _In_ SIZE_T NameLength)
{
    KIRQL OldIrql;
    BOOLEAN Added;
    NTSTATUS Status = STATUS_SUCCESS;

    KeAcquireSpinLock(&KsepVersionLieLock, &OldIrql);
    Added = KsepAddVersionLieDriverLocked(Name, NameLength);
    KeReleaseSpinLock(&KsepVersionLieLock, OldIrql);

    if (!Added)
    {
        if (NameLength == 0 || NameLength >= KSE_VERSION_LIE_NAME_LENGTH)
            Status = STATUS_NAME_TOO_LONG;
        else
            Status = STATUS_OBJECT_NAME_COLLISION;
    }
    else
    {
        /* The debug output is done outside the critical section: the string
         * handling of the debugger is paged code and cannot run at the IRQL
         * of the spin lock. */
        DPRINT1("KSE: version lie enabled for '%S'\n", Name);
    }

    return Status;
}

static VOID
KsepReadVersionLieDriversFromRegistry(VOID)
{
    UNICODE_STRING KeyPath =
        RTL_CONSTANT_STRING(L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\Kse");
    UNICODE_STRING ValueName = RTL_CONSTANT_STRING(L"VersionLieDrivers");
    OBJECT_ATTRIBUTES ObjectAttributes;
    HANDLE KeyHandle;
    NTSTATUS Status;
    BYTE Buffer[KSE_VERSION_LIE_REG_BUFFER];
    PKEY_VALUE_PARTIAL_INFORMATION Info = (PKEY_VALUE_PARTIAL_INFORMATION)Buffer;
    PWSTR Strings;
    ULONG Length;
    ULONG Offset;

    InitializeObjectAttributes(&ObjectAttributes, &KeyPath,
                                OBJ_CASE_INSENSITIVE, NULL, NULL);

    Status = NtOpenKey(&KeyHandle, KEY_READ, &ObjectAttributes);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("KSE: no version lie driver list in the registry (0x%08x)\n", Status);
        return;
    }

    Status = NtQueryValueKey(KeyHandle, &ValueName, KeyValuePartialInformation,
                             Info, sizeof(Buffer), &Length);
    NtClose(KeyHandle);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("KSE: cannot read the version lie driver list (0x%08x)\n", Status);
        return;
    }
    if (Info->Type != REG_MULTI_SZ && Info->Type != REG_SZ)
    {
        DPRINT1("KSE: the version lie driver list has an unexpected type (%lu)\n",
                Info->Type);
        return;
    }
    if (Info->DataLength > sizeof(Buffer) - FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data))
    {
        DPRINT1("KSE: the version lie driver list is too big (%lu bytes)\n",
                Info->DataLength);
        return;
    }

    Strings = (PWSTR)Info->Data;
    Length = Info->DataLength / sizeof(WCHAR);

    for (Offset = 0; Offset < Length; Offset++)
    {
        SIZE_T StringLength = 0;

        while (Offset + StringLength < Length && Strings[Offset + StringLength] != 0)
            StringLength++;

        if (StringLength == 0)
            break;

        KsepAddVersionLieDriverName(&Strings[Offset], StringLength);
        Offset += StringLength;
    }
}

VOID
KseVersionLieInitializeDrivers(VOID)
{
    KIRQL OldIrql;
    ULONG DriverCount;

    if (KsepVersionLieInitialized)
        return;

    KsepVersionLieInitialized = TRUE;
    KeInitializeSpinLock(&KsepVersionLieLock);

    /* Default: the driver that the shim database maps to this shim */
    KsepAddVersionLieDriverName(L"nv4_mini.sys", 12);

    KsepReadVersionLieDriversFromRegistry();

    KeAcquireSpinLock(&KsepVersionLieLock, &OldIrql);
    DriverCount = KsepVersionLieDriverCount;
    KeReleaseSpinLock(&KsepVersionLieLock, OldIrql);

    DPRINT1("KSE: version lie driver count %lu\n", DriverCount);
}

NTSTATUS
NTAPI
KseAddVersionLieDriver(
    IN PCUNICODE_STRING DriverName)
{
    PLDR_DATA_TABLE_ENTRY LdrEntry;
    KIRQL OldIrql;
    NTSTATUS Status;
    WCHAR Name[KSE_VERSION_LIE_NAME_LENGTH];

    if (DriverName == NULL || DriverName->Buffer == NULL)
        return STATUS_INVALID_PARAMETER;

    if (DriverName->Length == 0)
        return STATUS_INVALID_PARAMETER;

    if (DriverName->Length / sizeof(WCHAR) >= KSE_VERSION_LIE_NAME_LENGTH)
        return STATUS_NAME_TOO_LONG;

    /* Only the module of the caller can be registered: a driver must not be
     * able to change what another module is told about the system. */
    KeAcquireSpinLock(&PsLoadedModuleSpinLock, &OldIrql);
    LdrEntry = KsepFindModuleByAddress(_ReturnAddress());
    if (LdrEntry == NULL)
    {
        KeReleaseSpinLock(&PsLoadedModuleSpinLock, OldIrql);
        return STATUS_ACCESS_DENIED;
    }

    if (LdrEntry->BaseDllName.Length / sizeof(WCHAR) != DriverName->Length / sizeof(WCHAR) ||
        !KsepVersionLieNameEquals(LdrEntry->BaseDllName.Buffer, DriverName->Buffer,
                                   DriverName->Length / sizeof(WCHAR)))
    {
        KeReleaseSpinLock(&PsLoadedModuleSpinLock, OldIrql);
        return STATUS_ACCESS_DENIED;
    }

    RtlCopyMemory(Name, DriverName->Buffer, DriverName->Length);
    Name[DriverName->Length / sizeof(WCHAR)] = 0;
    KeReleaseSpinLock(&PsLoadedModuleSpinLock, OldIrql);

    Status = KsepAddVersionLieDriverName(Name, DriverName->Length / sizeof(WCHAR));

    return Status;
}

/*
 * Finds the kernel module that contains an address. The caller has to hold
 * PsLoadedModuleSpinLock, because the loader removes and frees the entries
 * while holding it.
 */
static PLDR_DATA_TABLE_ENTRY
KsepFindModuleByAddress(
    _In_ PVOID Address)
{
    PLIST_ENTRY Entry;
    PLDR_DATA_TABLE_ENTRY LdrEntry;

    for (Entry = PsLoadedModuleList.Flink;
         Entry != &PsLoadedModuleList;
         Entry = Entry->Flink)
    {
        LdrEntry = CONTAINING_RECORD(Entry, LDR_DATA_TABLE_ENTRY, InLoadOrderLinks);

        if ((ULONG_PTR)Address >= (ULONG_PTR)LdrEntry->DllBase &&
            (ULONG_PTR)Address < (ULONG_PTR)LdrEntry->DllBase + LdrEntry->SizeOfImage)
        {
            return LdrEntry;
        }
    }

    return NULL;
}

BOOLEAN
NTAPI
KseShouldLieToCaller(
    _In_ PVOID CallerAddress)
{
    PLDR_DATA_TABLE_ENTRY LdrEntry;
    BOOLEAN Lie = FALSE;
    KIRQL OldIrql;
    KIRQL OldIrql2;
    ULONG i;

    /* User mode callers are never covered: the list only holds the names of
     * kernel modules. */
    if ((ULONG_PTR)CallerAddress <= (ULONG_PTR)MmHighestUserAddress)
        return FALSE;

    /* The loader frees the module entries while removing them from the list,
     * so the lookup and the comparison have to be done with the lock held. */
    KeAcquireSpinLock(&PsLoadedModuleSpinLock, &OldIrql);

    LdrEntry = KsepFindModuleByAddress(CallerAddress);
    if (LdrEntry != NULL)
    {
        KeAcquireSpinLock(&KsepVersionLieLock, &OldIrql2);
        for (i = 0; i < KsepVersionLieDriverCount; i++)
        {
            if (KsepVersionLieNameEquals(KsepVersionLieDrivers[i].Name,
                                         LdrEntry->BaseDllName.Buffer,
                                         LdrEntry->BaseDllName.Length / sizeof(WCHAR)))
            {
                Lie = TRUE;
                break;
            }
        }
        KeReleaseSpinLock(&KsepVersionLieLock, OldIrql2);
    }

    KeReleaseSpinLock(&PsLoadedModuleSpinLock, OldIrql);

    return Lie;
}
