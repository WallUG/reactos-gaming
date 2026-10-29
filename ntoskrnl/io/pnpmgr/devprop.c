/*
 * PROJECT:         ReactOS Kernel
 * COPYRIGHT:       GPL - See COPYING in the top level directory
 * FILE:            ntoskrnl/io/pnpmgr/devprop.c
 * PURPOSE:         Device properties by DEVPKEY
 * PROGRAMMERS:     ReactOS Portable Systems Group
 */

#include <ntoskrnl.h>
#define NDEBUG
#include <debug.h>

/*
 * The property keys are declared by devpkey.h, but that header only provides
 * the declarations. The keys used by the table below are defined here, so that
 * the kernel owns the values they are matched against. The values are the ones
 * of devpkey.h.
 */
static const DEVPROPKEY DEVPKEY_Device_DeviceDesc = { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 2 };
static const DEVPROPKEY DEVPKEY_Device_HardwareIds = { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 3 };
static const DEVPROPKEY DEVPKEY_Device_CompatibleIds = { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 4 };
static const DEVPROPKEY DEVPKEY_Device_Class = { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 9 };
static const DEVPROPKEY DEVPKEY_Device_ClassGuid = { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 10 };
static const DEVPROPKEY DEVPKEY_Device_Driver = { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 11 };
static const DEVPROPKEY DEVPKEY_Device_Manufacturer = { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 13 };
static const DEVPROPKEY DEVPKEY_Device_FriendlyName = { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 14 };
static const DEVPROPKEY DEVPKEY_Device_LocationInfo = { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 15 };
static const DEVPROPKEY DEVPKEY_Device_BusTypeGuid = { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 21 };
static const DEVPROPKEY DEVPKEY_Device_EnumeratorName = { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 24 };
static const DEVPROPKEY DEVPKEY_Device_Address = { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 30 };
static const DEVPROPKEY DEVPKEY_Device_RemovalPolicy = { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 33 };
static const DEVPROPKEY DEVPKEY_Device_InstallState = { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 36 };

typedef struct _DEVPROPERTY_ENTRY
{
    const DEVPROPKEY *PropertyKey;
    DEVICE_REGISTRY_PROPERTY DeviceProperty;
    PCWSTR ValueName;
    ULONG RegType;
    DEVPROPTYPE PropertyType;
} DEVPROPERTY_ENTRY, *PDEVPROPERTY_ENTRY;

/*
 * The properties that ReactOS knows, with the old property they come from.
 * A property with no ValueName is not stored in the registry, so it cannot
 * be written.
 */
static const DEVPROPERTY_ENTRY DevPropertyTable[] =
{
    { &DEVPKEY_Device_DeviceDesc,      DevicePropertyDeviceDescription,   REGSTR_VAL_DEVDESC,             REG_SZ,       DEVPROP_TYPE_STRING },
    { &DEVPKEY_Device_HardwareIds,     DevicePropertyHardwareID,          REGSTR_VAL_HARDWAREID,          REG_MULTI_SZ, DEVPROP_TYPE_STRING_LIST },
    { &DEVPKEY_Device_CompatibleIds,   DevicePropertyCompatibleIDs,       REGSTR_VAL_COMPATIBLEIDS,       REG_MULTI_SZ, DEVPROP_TYPE_STRING_LIST },
    { &DEVPKEY_Device_Class,           DevicePropertyClassName,           REGSTR_VAL_CLASS,               REG_SZ,       DEVPROP_TYPE_STRING },
    { &DEVPKEY_Device_ClassGuid,       DevicePropertyClassGuid,           REGSTR_VAL_CLASSGUID,           REG_SZ,       DEVPROP_TYPE_STRING },
    { &DEVPKEY_Device_Driver,          DevicePropertyDriverKeyName,       REGSTR_VAL_DRIVER,              REG_SZ,       DEVPROP_TYPE_STRING },
    { &DEVPKEY_Device_Manufacturer,    DevicePropertyManufacturer,        REGSTR_VAL_MFG,                 REG_SZ,       DEVPROP_TYPE_STRING },
    { &DEVPKEY_Device_FriendlyName,    DevicePropertyFriendlyName,        REGSTR_VAL_FRIENDLYNAME,        REG_SZ,       DEVPROP_TYPE_STRING },
    { &DEVPKEY_Device_LocationInfo,    DevicePropertyLocationInformation, REGSTR_VAL_LOCATION_INFORMATION, REG_SZ,       DEVPROP_TYPE_STRING },
    { &DEVPKEY_Device_BusTypeGuid,     DevicePropertyBusTypeGuid,         NULL,                            REG_BINARY,   DEVPROP_TYPE_GUID },
    { &DEVPKEY_Device_EnumeratorName,  DevicePropertyEnumeratorName,      NULL,                            REG_SZ,       DEVPROP_TYPE_STRING },
    { &DEVPKEY_Device_Address,         DevicePropertyAddress,             NULL,                            REG_DWORD,    DEVPROP_TYPE_UINT32 },
    { &DEVPKEY_Device_RemovalPolicy,   DevicePropertyRemovalPolicy,       NULL,                            REG_DWORD,    DEVPROP_TYPE_UINT32 },
    { &DEVPKEY_Device_InstallState,    DevicePropertyInstallState,        NULL,                            REG_DWORD,    DEVPROP_TYPE_UINT32 },
};

static
CONST DEVPROPERTY_ENTRY *
IopFindDevicePropertyEntry(
    _In_ CONST DEVPROPKEY *PropertyKey)
{
    ULONG EntryIndex;

    if (!PropertyKey)
    {
        return NULL;
    }

    for (EntryIndex = 0; EntryIndex < RTL_NUMBER_OF(DevPropertyTable); EntryIndex++)
    {
        if (IsEqualDevPropKey(*PropertyKey, *DevPropertyTable[EntryIndex].PropertyKey))
        {
            return &DevPropertyTable[EntryIndex];
        }
    }

    return NULL;
}

/*
 * Checks that a string is terminated and that its size matches the data.
 */
static
BOOLEAN
IopIsStringTerminated(
    _In_ PVOID Data,
    _In_ ULONG Size)
{
    WCHAR LastChar;

    if (!Data || (Size == 0) || (Size % sizeof(WCHAR) != 0))
    {
        return FALSE;
    }

    /* The last character is read with a copy, the buffer may not be aligned */
    RtlCopyMemory(&LastChar,
                  (PVOID)((ULONG_PTR)Data + Size - sizeof(WCHAR)),
                  sizeof(WCHAR));

    return (LastChar == UNICODE_NULL);
}

/*
 * Checks that the data is a valid list of strings, that is, that every entry
 * is terminated and that the list ends with an empty entry.
 */
static
BOOLEAN
IopIsMultiSzValid(
    _In_ PVOID Data,
    _In_ ULONG Size)
{
    PWCHAR Strings;
    ULONG CharCount;
    ULONG Index;

    if (!IopIsStringTerminated(Data, Size))
    {
        return FALSE;
    }

    CharCount = Size / sizeof(WCHAR);
    if (CharCount < 2)
    {
        /* An empty list is not a valid list */
        return FALSE;
    }

    Strings = (PWCHAR)Data;

    /* The list has to end with an empty string, that is, with two nulls */
    if ((Strings[CharCount - 1] != UNICODE_NULL) || (Strings[CharCount - 2] != UNICODE_NULL))
    {
        return FALSE;
    }

    /* Every entry has to be terminated before the last null */
    Index = 0;
    while (Index < (CharCount - 1))
    {
        if (Strings[Index] == UNICODE_NULL)
        {
            Index++;
            continue;
        }

        while ((Index < (CharCount - 1)) && (Strings[Index] != UNICODE_NULL))
        {
            Index++;
        }

        if (Index >= (CharCount - 1))
        {
            /* The entry is not terminated */
            return FALSE;
        }
    }

    return TRUE;
}

static
BOOLEAN
IopIsPropertyDataValid(
    _In_ CONST DEVPROPERTY_ENTRY *Entry,
    _In_ DEVPROPTYPE Type,
    _In_ ULONG Size,
    _In_opt_ PVOID Data)
{
    if (Type != Entry->PropertyType)
    {
        return FALSE;
    }

    switch (Entry->RegType)
    {
        case REG_SZ:
            return IopIsStringTerminated(Data, Size);

        case REG_MULTI_SZ:
            return IopIsMultiSzValid(Data, Size);

        case REG_DWORD:
            return (Data != NULL) && (Size == sizeof(ULONG));

        case REG_BINARY:
            return (Data != NULL) && (Size > 0);

        default:
            return FALSE;
    }
}

/*
 * @implemented
 * Gets a device property addressed by its DEVPKEY.
 */
NTSTATUS
NTAPI
IoGetDevicePropertyData(
    _In_ PDEVICE_OBJECT Pdo,
    _In_ CONST DEVPROPKEY *PropertyKey,
    _In_ LCID Lcid,
    _Reserved_ ULONG Flags,
    _In_ ULONG Size,
    _Out_ PVOID Data,
    _Out_ PULONG RequiredSize,
    _Out_ PDEVPROPTYPE Type)
{
    CONST DEVPROPERTY_ENTRY *Entry;
    NTSTATUS Status;
    ULONG Length;
    UCHAR ScratchByte;

    UNREFERENCED_PARAMETER(Lcid);
    UNREFERENCED_PARAMETER(Flags);

    if (!Pdo || !PropertyKey || !RequiredSize || !Type)
    {
        return STATUS_INVALID_PARAMETER;
    }

    Entry = IopFindDevicePropertyEntry(PropertyKey);
    if (!Entry)
    {
        /* The property is not one of the ones this kernel knows */
        *RequiredSize = 0;
        *Type = DEVPROP_TYPE_EMPTY;
        return STATUS_NOT_SUPPORTED;
    }

    /* The type comes from the table, it does not depend on the data */
    *Type = Entry->PropertyType;
    *RequiredSize = 0;

    if (!Data)
    {
        if (Size != 0)
        {
            /* A buffer is needed to hold the data that was asked for */
            return STATUS_INVALID_PARAMETER;
        }

        /* Only the size of the property is wanted */
        Data = &ScratchByte;
    }

    Length = 0;
    Status = IoGetDeviceProperty(Pdo,
                                 Entry->DeviceProperty,
                                 Size,
                                 Data,
                                 &Length);

    if (NT_SUCCESS(Status) || (Status == STATUS_BUFFER_TOO_SMALL))
    {
        *RequiredSize = Length;
    }

    return Status;
}

/*
 * @implemented
 * Sets a device property addressed by its DEVPKEY.
 */
NTSTATUS
NTAPI
IoSetDevicePropertyData(
    _In_ PDEVICE_OBJECT Pdo,
    _In_ CONST DEVPROPKEY *PropertyKey,
    _In_ LCID Lcid,
    _In_ ULONG Flags,
    _In_ DEVPROPTYPE Type,
    _In_ ULONG Size,
    _In_opt_ PVOID Data)
{
    CONST DEVPROPERTY_ENTRY *Entry;
    NTSTATUS Status;
    HANDLE KeyHandle;
    UNICODE_STRING ValueName;

    UNREFERENCED_PARAMETER(Lcid);

    if (!Pdo || !PropertyKey)
    {
        return STATUS_INVALID_PARAMETER;
    }

    if (Flags != 0)
    {
        /* There are no device property flags in this kernel */
        return STATUS_INVALID_PARAMETER;
    }

    Entry = IopFindDevicePropertyEntry(PropertyKey);
    if (!Entry)
    {
        return STATUS_NOT_SUPPORTED;
    }

    if (!Entry->ValueName)
    {
        /* The property does not live in the registry, so it cannot be written */
        return STATUS_NOT_SUPPORTED;
    }

    if (!IopIsPropertyDataValid(Entry, Type, Size, Data))
    {
        return STATUS_INVALID_PARAMETER;
    }

    Status = PnpDeviceObjectToDeviceInstance(Pdo, &KeyHandle, KEY_SET_VALUE);
    if (!NT_SUCCESS(Status))
    {
        return Status;
    }

    RtlInitUnicodeString(&ValueName, Entry->ValueName);
    Status = ZwSetValueKey(KeyHandle,
                           &ValueName,
                           0,
                           Entry->RegType,
                           Data,
                           Size);

    ZwClose(KeyHandle);

    return Status;
}
