/*
 * PROJECT:     ReactOS kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the NT 6.0 layout contract of ETHREAD and EPROCESS
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <kmt_test.h>
#include <ndk/ntndk.h>

#define NDEBUG
#include <debug.h>

NTSTATUS
TestEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PCUNICODE_STRING RegistryPath,
    _Out_ PCWSTR *DeviceName,
    _Inout_ INT *Flags)
{
    PAGED_CODE();

    UNREFERENCED_PARAMETER(DriverObject);
    UNREFERENCED_PARAMETER(RegistryPath);
    UNREFERENCED_PARAMETER(Flags);

    *DeviceName = L"PsProcessLayout";

    /* The executive thread and process objects have to have the Windows NT
       6.0 sizes: the cycle time lives in the KTHREAD and in the KPROCESS,
       not in the ETHREAD and in the EPROCESS. The ETHREAD is bigger than the
       one of Windows, because ReactOS keeps the thread name and the state of
       LPC, which NT 6.0 does not have, after the Windows members. */
    ok_eq_int((INT)sizeof(ETHREAD), 0x2B8);
    ok_eq_int((INT)sizeof(EPROCESS), 0x270);
    ok_eq_int((INT)sizeof(KTHREAD), 0x1E0);
    ok_eq_int((INT)sizeof(KPROCESS), 0x80);

    /* The cycle time is where Windows NT 6.0 keeps it. */
    ok_eq_int((INT)FIELD_OFFSET(KTHREAD, CycleTime), 0x10);
#ifndef _WIN64
    ok_eq_int((INT)FIELD_OFFSET(KTHREAD, HighCycleTime), 0x18);
#endif
    ok_eq_int((INT)FIELD_OFFSET(KPROCESS, CycleTime), 0x78);

    /* The ETHREAD members that the NT 6.0 contract pins down. */
    ok_eq_int((INT)FIELD_OFFSET(ETHREAD, KeyedWaitSemaphore), 0x214);
    ok_eq_int((INT)FIELD_OFFSET(ETHREAD, ImpersonationInfo), 0x228);
    ok_eq_int((INT)FIELD_OFFSET(ETHREAD, RateControlApc), 0x23C);
    ok_eq_int((INT)FIELD_OFFSET(ETHREAD, SpareUlong0), 0x25C);
    ok_eq_int((INT)FIELD_OFFSET(ETHREAD, GrantedAccess), 0x25C);
    ok_eq_int((INT)FIELD_OFFSET(ETHREAD, AlpcWaitSemaphore), 0x280);
    ok_eq_int((INT)FIELD_OFFSET(ETHREAD, ThreadName), 0x298);
    ok_eq_int((INT)FIELD_OFFSET(ETHREAD, LpcReplySemaphore), 0x29C);

    /* The EPROCESS members that the NT 6.0 contract pins down. */
    ok_eq_int((INT)FIELD_OFFSET(EPROCESS, UniqueProcessId), 0x9C);
    ok_eq_int((INT)FIELD_OFFSET(EPROCESS, ActiveProcessLinks), 0xA0);
    ok_eq_int((INT)FIELD_OFFSET(EPROCESS, ExceptionPort), 0xD8);
    ok_eq_int((INT)FIELD_OFFSET(EPROCESS, ObjectTable), 0xDC);
    ok_eq_int((INT)FIELD_OFFSET(EPROCESS, Token), 0xE0);
    ok_eq_int((INT)FIELD_OFFSET(EPROCESS, RotateInProgress), 0xEC);
    ok_eq_int((INT)FIELD_OFFSET(EPROCESS, HyperSpaceLock), 0xEC);
    ok_eq_int((INT)FIELD_OFFSET(EPROCESS, ImageFileName), 0x14C);
    ok_eq_int((INT)FIELD_OFFSET(EPROCESS, Peb), 0x188);
    ok_eq_int((INT)FIELD_OFFSET(EPROCESS, Cookie), 0x258);

    return STATUS_SUCCESS;
}

VOID
TestUnload(
    _In_ PDRIVER_OBJECT DriverObject)
{
    PAGED_CODE();

    UNREFERENCED_PARAMETER(DriverObject);
}
