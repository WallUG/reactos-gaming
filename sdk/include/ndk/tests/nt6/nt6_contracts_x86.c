/*
 * PROJECT:     ReactOS NDK tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     NT 6.0 (Vista) contract probe for x86
 * COPYRIGHT:   Copyright 2026 ReactOS NT6 integration work
 */

#include <ntifs.h>
#include <ndk/ntndk.h>

#if (NTDDI_VERSION < NTDDI_VISTA)
#error nt6_contract_probe requires NTDDI_VERSION >= NTDDI_VISTA
#endif

/*
 * Windows NT 6.0 object manager callbacks. The Vista ABI adds the
 * KPROCESSOR_MODE argument to the open callback, passes the granted access
 * mask by pointer and adds the AccessMode argument to the security
 * callback. ReactOS implements the Vista shapes; the NT 5.2 shapes are
 * kept here as the reference for the kernel migration, in the same spirit
 * as modules/rostests/kmtests/ntos_ob/ObTypes.hpp.
 */

typedef NTSTATUS
(NTAPI *NT6_OB_OPEN_METHOD_WS03)(
    _In_ OB_OPEN_REASON Reason,
    _In_opt_ PEPROCESS Process,
    _In_ PVOID ObjectBody,
    _In_ ACCESS_MASK GrantedAccess,
    _In_ ULONG HandleCount
);

typedef NTSTATUS
(NTAPI *NT6_OB_SECURITY_METHOD_WS03)(
    _In_ PVOID Object,
    _In_ SECURITY_OPERATION_CODE OperationType,
    _In_ PSECURITY_INFORMATION SecurityInformation,
    _In_ PSECURITY_DESCRIPTOR SecurityDescriptor,
    _Inout_ PULONG CapturedLength,
    _Inout_ PSECURITY_DESCRIPTOR *ObjectSecurityDescriptor,
    _In_ POOL_TYPE PoolType,
    _In_ PGENERIC_MAPPING GenericMapping
);

static NTSTATUS NTAPI
Nt6ObOpenProcedure(
    _In_ OB_OPEN_REASON Reason,
    _In_ KPROCESSOR_MODE AccessMode,
    _In_opt_ PEPROCESS Process,
    _In_ PVOID ObjectBody,
    _In_ PACCESS_MASK GrantedAccess,
    _In_ ULONG HandleCount)
{
    UNREFERENCED_PARAMETER(Reason);
    UNREFERENCED_PARAMETER(AccessMode);
    UNREFERENCED_PARAMETER(Process);
    UNREFERENCED_PARAMETER(ObjectBody);
    UNREFERENCED_PARAMETER(GrantedAccess);
    UNREFERENCED_PARAMETER(HandleCount);
    return STATUS_SUCCESS;
}

OB_OPEN_METHOD
Nt6GetObOpenProcedure(VOID)
{
    return Nt6ObOpenProcedure;
}

static NTSTATUS NTAPI
Nt6ObOpenProcedureWs03(
    _In_ OB_OPEN_REASON Reason,
    _In_opt_ PEPROCESS Process,
    _In_ PVOID ObjectBody,
    _In_ ACCESS_MASK GrantedAccess,
    _In_ ULONG HandleCount)
{
    UNREFERENCED_PARAMETER(Reason);
    UNREFERENCED_PARAMETER(Process);
    UNREFERENCED_PARAMETER(ObjectBody);
    UNREFERENCED_PARAMETER(GrantedAccess);
    UNREFERENCED_PARAMETER(HandleCount);
    return STATUS_SUCCESS;
}

NT6_OB_OPEN_METHOD_WS03
Nt6GetObOpenProcedureWs03(VOID)
{
    return Nt6ObOpenProcedureWs03;
}

static NTSTATUS NTAPI
Nt6ObSecurityProcedure(
    _In_ PVOID Object,
    _In_ SECURITY_OPERATION_CODE OperationType,
    _In_ PSECURITY_INFORMATION SecurityInformation,
    _In_ PSECURITY_DESCRIPTOR SecurityDescriptor,
    _Inout_ PULONG CapturedLength,
    _Inout_ PSECURITY_DESCRIPTOR *ObjectSecurityDescriptor,
    _In_ POOL_TYPE PoolType,
    _In_ PGENERIC_MAPPING GenericMapping,
    _In_ KPROCESSOR_MODE AccessMode)
{
    UNREFERENCED_PARAMETER(Object);
    UNREFERENCED_PARAMETER(OperationType);
    UNREFERENCED_PARAMETER(SecurityInformation);
    UNREFERENCED_PARAMETER(SecurityDescriptor);
    UNREFERENCED_PARAMETER(CapturedLength);
    UNREFERENCED_PARAMETER(ObjectSecurityDescriptor);
    UNREFERENCED_PARAMETER(PoolType);
    UNREFERENCED_PARAMETER(GenericMapping);
    UNREFERENCED_PARAMETER(AccessMode);
    return STATUS_SUCCESS;
}

OB_SECURITY_METHOD
Nt6GetObSecurityProcedure(VOID)
{
    return Nt6ObSecurityProcedure;
}

static NTSTATUS NTAPI
Nt6ObSecurityProcedureWs03(
    _In_ PVOID Object,
    _In_ SECURITY_OPERATION_CODE OperationType,
    _In_ PSECURITY_INFORMATION SecurityInformation,
    _In_ PSECURITY_DESCRIPTOR SecurityDescriptor,
    _Inout_ PULONG CapturedLength,
    _Inout_ PSECURITY_DESCRIPTOR *ObjectSecurityDescriptor,
    _In_ POOL_TYPE PoolType,
    _In_ PGENERIC_MAPPING GenericMapping)
{
    UNREFERENCED_PARAMETER(Object);
    UNREFERENCED_PARAMETER(OperationType);
    UNREFERENCED_PARAMETER(SecurityInformation);
    UNREFERENCED_PARAMETER(SecurityDescriptor);
    UNREFERENCED_PARAMETER(CapturedLength);
    UNREFERENCED_PARAMETER(ObjectSecurityDescriptor);
    UNREFERENCED_PARAMETER(PoolType);
    UNREFERENCED_PARAMETER(GenericMapping);
    return STATUS_SUCCESS;
}

NT6_OB_SECURITY_METHOD_WS03
Nt6GetObSecurityProcedureWs03(VOID)
{
    return Nt6ObSecurityProcedureWs03;
}

VOID
Nt6TebContract(
    _Inout_ PTEB Teb)
{
    /* Vista moved these from plain BOOLEAN fields to SameTebFlags bits */
    Teb->DbgInDebugPrint = 0;
    Teb->DbgHasFiberData = 0;
}

/*
 * ReactOS uses the Windows NT 5.1/5.2 x86 layout of the object type
 * initializer (0x4C, the callbacks starting at 0x2C), with the Vista
 * callback prototypes. The Windows NT 6.0 layouts are expressed in the NDK as
 * OBJECT_TYPE_INITIALIZER_VISTA and OBJECT_TYPE_INITIALIZER_VISTASP1, and
 * these assertions pin them down.
 */
C_ASSERT(sizeof(OBJECT_TYPE_INITIALIZER) == 0x4C);
C_ASSERT(FIELD_OFFSET(OBJECT_TYPE_INITIALIZER, DumpProcedure) == 0x2C);
C_ASSERT(FIELD_OFFSET(OBJECT_TYPE_INITIALIZER, OpenProcedure) == 0x30);
C_ASSERT(FIELD_OFFSET(OBJECT_TYPE_INITIALIZER, SecurityProcedure) == 0x40);
C_ASSERT(FIELD_SIZE(OBJECT_TYPE_INITIALIZER, OpenProcedure) == sizeof(PVOID));
C_ASSERT(FIELD_SIZE(OBJECT_TYPE_INITIALIZER, SecurityProcedure) == sizeof(PVOID));

/* Windows NT 6.0 (Vista) layout */
C_ASSERT(sizeof(OBJECT_TYPE_INITIALIZER_VISTA) == 0x4C);
C_ASSERT(FIELD_OFFSET(OBJECT_TYPE_INITIALIZER_VISTA, ObjectTypeCode) == 0x04);
C_ASSERT(FIELD_OFFSET(OBJECT_TYPE_INITIALIZER_VISTA, InvalidAttributes) == 0x08);
C_ASSERT(FIELD_OFFSET(OBJECT_TYPE_INITIALIZER_VISTA, GenericMapping) == 0x0C);
C_ASSERT(FIELD_OFFSET(OBJECT_TYPE_INITIALIZER_VISTA, ValidAccessMask) == 0x1C);
C_ASSERT(FIELD_OFFSET(OBJECT_TYPE_INITIALIZER_VISTA, PoolType) == 0x20);
C_ASSERT(FIELD_OFFSET(OBJECT_TYPE_INITIALIZER_VISTA, DumpProcedure) == 0x2C);
C_ASSERT(FIELD_OFFSET(OBJECT_TYPE_INITIALIZER_VISTA, OpenProcedure) == 0x30);
C_ASSERT(FIELD_OFFSET(OBJECT_TYPE_INITIALIZER_VISTA, CloseProcedure) == 0x34);
C_ASSERT(FIELD_OFFSET(OBJECT_TYPE_INITIALIZER_VISTA, SecurityProcedure) == 0x40);
C_ASSERT(FIELD_OFFSET(OBJECT_TYPE_INITIALIZER_VISTA, OkayToCloseProcedure) == 0x48);

/* Windows NT 6.0 SP1 layout: RetainAccess shifts the callbacks by 4 bytes */
C_ASSERT(sizeof(OBJECT_TYPE_INITIALIZER_VISTASP1) == 0x50);
C_ASSERT(FIELD_OFFSET(OBJECT_TYPE_INITIALIZER_VISTASP1, RetainAccess) == 0x20);
C_ASSERT(FIELD_OFFSET(OBJECT_TYPE_INITIALIZER_VISTASP1, PoolType) == 0x24);
C_ASSERT(FIELD_OFFSET(OBJECT_TYPE_INITIALIZER_VISTASP1, DumpProcedure) == 0x30);
C_ASSERT(FIELD_OFFSET(OBJECT_TYPE_INITIALIZER_VISTASP1, OpenProcedure) == 0x34);
C_ASSERT(FIELD_OFFSET(OBJECT_TYPE_INITIALIZER_VISTASP1, SecurityProcedure) == 0x44);
C_ASSERT(FIELD_OFFSET(OBJECT_TYPE_INITIALIZER_VISTASP1, OkayToCloseProcedure) == 0x4C);

/* PEB: Vista replaces ReadOnlySharedMemoryHeap with HotpatchInformation */
C_ASSERT(FIELD_OFFSET(PEB, HotpatchInformation) == 0x50);
C_ASSERT(FIELD_SIZE(PEB, HotpatchInformation) == sizeof(PVOID));

/*
 * Kernel structures.
 *
 * KTHREAD has the Windows NT 6.0 layout, and the ReactOS names are available
 * in the same slot (Iopl / OtherPlatformFill).
 */
C_ASSERT(sizeof(KTHREAD) == 0x1E0);
C_ASSERT(FIELD_OFFSET(KTHREAD, OtherPlatformFill) == 0x16F);
C_ASSERT(FIELD_OFFSET(KTHREAD, Iopl) == 0x16F);

/*
 * The cycle time lives in the KTHREAD and in the KPROCESS, with the Windows
 * NT 6.0 offsets.
 */
C_ASSERT(FIELD_OFFSET(KTHREAD, CycleTime) == 0x10);
C_ASSERT(FIELD_OFFSET(KTHREAD, HighCycleTime) == 0x18);
C_ASSERT(FIELD_OFFSET(KPROCESS, CycleTime) == 0x78);

/*
 * ETHREAD has the Windows NT 6.0 layout, and the fields that only ReactOS has
 * (the thread name and the state of LPC) follow the Windows ones.
 */
C_ASSERT(sizeof(ETHREAD) == 0x2B8);
C_ASSERT(FIELD_OFFSET(ETHREAD, CreateTime) == 0x1E0);
C_ASSERT(FIELD_OFFSET(ETHREAD, Cid) == 0x20C);
C_ASSERT(FIELD_OFFSET(ETHREAD, CrossThreadFlags) == 0x260);
C_ASSERT(FIELD_OFFSET(ETHREAD, KeyedWaitSemaphore) == 0x214);
C_ASSERT(FIELD_OFFSET(ETHREAD, ImpersonationInfo) == 0x228);
C_ASSERT(FIELD_OFFSET(ETHREAD, RateControlApc) == 0x23C);
C_ASSERT(FIELD_OFFSET(ETHREAD, SpareUlong0) == 0x25C);
C_ASSERT(FIELD_OFFSET(ETHREAD, GrantedAccess) == 0x25C);
C_ASSERT(FIELD_OFFSET(ETHREAD, AlpcWaitSemaphore) == 0x280);
C_ASSERT(FIELD_OFFSET(ETHREAD, ThreadName) == 0x298);
C_ASSERT(FIELD_OFFSET(ETHREAD, LpcReplySemaphore) == 0x29C);

/*
 * EPROCESS has the Windows NT 6.0 layout too: the cycle time moved to the
 * KPROCESS.
 */
C_ASSERT(sizeof(EPROCESS) == 0x270);
C_ASSERT(FIELD_OFFSET(EPROCESS, ActiveProcessLinks) == 0xA0);
C_ASSERT(FIELD_OFFSET(EPROCESS, ExceptionPortData) == 0xD8);
C_ASSERT(FIELD_OFFSET(EPROCESS, ExceptionPort) == 0xD8);
C_ASSERT(FIELD_OFFSET(EPROCESS, Token) == 0xE0);
C_ASSERT(FIELD_OFFSET(EPROCESS, RotateInProgress) == 0xEC);
C_ASSERT(FIELD_OFFSET(EPROCESS, HyperSpaceLock) == 0xEC);
C_ASSERT(FIELD_OFFSET(EPROCESS, ImageFileName) == 0x14C);
C_ASSERT(FIELD_OFFSET(EPROCESS, Peb) == 0x188);
C_ASSERT(FIELD_OFFSET(EPROCESS, Cookie) == 0x258);
C_ASSERT(FIELD_OFFSET(EPROCESS, AlpcContext) == 0x25C);

/*
 * KPROCESS: Windows NT 6.0 uses a scalar DirectoryTableBase plus Unused0,
 * ReactOS keeps the two entry array for the ARM3 memory manager. The union
 * holds both and keeps the size of both variants.
 */
C_ASSERT(sizeof(KPROCESS) == 0x80);
C_ASSERT(FIELD_OFFSET(KPROCESS, DirectoryTableBase) == 0x18);
C_ASSERT(sizeof(((KPROCESS *)0)->DirectoryTableBaseArray) == 2 * sizeof(ULONG_PTR));

/* KDPC_DATA: the NT 6.0 layout uses a KDPC_LIST */
C_ASSERT(sizeof(KDPC_DATA) == 0x18);

/* KUSER_SHARED_DATA: the version fields keep their Vista offsets */
C_ASSERT(FIELD_OFFSET(KUSER_SHARED_DATA, NtMajorVersion) == 0x26C);
C_ASSERT(FIELD_OFFSET(KUSER_SHARED_DATA, NtMinorVersion) == 0x270);
