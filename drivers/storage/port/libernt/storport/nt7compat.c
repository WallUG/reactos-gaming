/*
 * PROJECT:     ReactOS Gaming (NT6)
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     What storport uses of the kernels later than NT 6.0
 */

#include "precomp.h"

#define NDEBUG
#include <debug.h>

NTSTATUS
PortOpenDriverParametersKey(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ ACCESS_MASK DesiredAccess,
    _Out_ PHANDLE Key)
{
    static const WCHAR Services[] = L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\";
    static const WCHAR Parameters[] = L"\\Parameters";
    PUNICODE_STRING Service = &DriverObject->DriverExtension->ServiceKeyName;
    OBJECT_ATTRIBUTES ObjectAttributes;
    UNICODE_STRING Path;
    NTSTATUS Status;

    *Key = NULL;
    Path.Length = 0;
    Path.MaximumLength = (USHORT)(sizeof(Services) + Service->Length + sizeof(Parameters));
    Path.Buffer = ExAllocatePoolWithTag(PagedPool, Path.MaximumLength, TAG_REGISTRY_BUFFER);
    if (!Path.Buffer)
        return STATUS_INSUFFICIENT_RESOURCES;

    RtlAppendUnicodeToString(&Path, Services);
    RtlAppendUnicodeStringToString(&Path, Service);
    RtlAppendUnicodeToString(&Path, Parameters);

    InitializeObjectAttributes(&ObjectAttributes, &Path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (DesiredAccess & KEY_WRITE & ~STANDARD_RIGHTS_WRITE)
        Status = ZwCreateKey(Key, DesiredAccess, &ObjectAttributes, 0, NULL, REG_OPTION_NON_VOLATILE, NULL);
    else
        Status = ZwOpenKey(Key, DesiredAccess, &ObjectAttributes);

    ExFreePoolWithTag(Path.Buffer, TAG_REGISTRY_BUFFER);
    return Status;
}
