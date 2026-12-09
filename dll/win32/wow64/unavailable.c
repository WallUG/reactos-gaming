/*
 * PROJECT:     ReactOS Gaming (NT6)
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Native services the WoW64 thunks call that this kernel lacks
 *
 * The thunks come from Wine through LiberNT, whose kernel has newer services
 * than this one. Each service below is called only from the thunk of the same
 * name; the i386 ntdll of this tree has no system call stub for any of them
 * (ntoskrnl/include/sysfuncs.h), so 32-bit code cannot reach those thunks.
 * They still have to link: they fail with STATUS_NOT_IMPLEMENTED and say so.
 *
 * NtContinueEx is different: wow64_NtContinue, which every 32-bit NtContinue
 * goes through, calls it to resume the native context of a user APC. It is
 * implemented here on top of NtContinue, the form this kernel has.
 */

#include <stdarg.h>
#include <ntstatus.h>
#define WIN32_NO_STATUS
#include <windef.h>
#include <winnt.h>

typedef LONG NTSTATUS;

ULONG __cdecl DbgPrint(PCSTR Format, ...);

/* KCONTINUE_ARGUMENT, as Wine's winternl.h declares it */
typedef struct _WOW64_KCONTINUE_ARGUMENT
{
    ULONG ContinueType;
    ULONG ContinueFlags;
    ULONGLONG Reserved[2];
} WOW64_KCONTINUE_ARGUMENT;

#define WOW64_KCONTINUE_FLAG_TEST_ALERT 0x00000001

__declspec(dllimport) NTSTATUS NTAPI NtContinue(PCONTEXT Context, BOOLEAN TestAlert);

/* The second argument is either a TestAlert BOOLEAN or a KCONTINUE_ARGUMENT */
static NTSTATUS WINAPI wow64_native_NtContinueEx(PCONTEXT Context, WOW64_KCONTINUE_ARGUMENT *Arguments)
{
    BOOLEAN TestAlert;

    if ((ULONG_PTR)Arguments > 0xff)
        TestAlert = (Arguments->ContinueFlags & WOW64_KCONTINUE_FLAG_TEST_ALERT) != 0;
    else
        TestAlert = (BOOLEAN)(ULONG_PTR)Arguments;

    return NtContinue(Context, TestAlert);
}
void *__imp_NtContinueEx = (void *)wow64_native_NtContinueEx;

/* Services called through an import pointer (NTSYSAPI) */
#define WOW64_UNAVAILABLE_IMPORT(name) \
    static NTSTATUS WINAPI wow64_unavailable_##name(void) \
    { \
        DbgPrint("WoW64: %s is not a service of this kernel\n", #name); \
        return STATUS_NOT_IMPLEMENTED; \
    } \
    void *__imp_##name = (void *)wow64_unavailable_##name;

/* Services the thunks declare themselves, without NTSYSAPI */
#define WOW64_UNAVAILABLE_DIRECT(name) \
    NTSTATUS WINAPI name(void) \
    { \
        DbgPrint("WoW64: %s is not a service of this kernel\n", #name); \
        return STATUS_NOT_IMPLEMENTED; \
    }

WOW64_UNAVAILABLE_IMPORT(NtAlertThreadByThreadId)
WOW64_UNAVAILABLE_IMPORT(NtAllocateReserveObject)
WOW64_UNAVAILABLE_IMPORT(NtAllocateVirtualMemoryEx)
WOW64_UNAVAILABLE_IMPORT(NtAssociateWaitCompletionPacket)
WOW64_UNAVAILABLE_IMPORT(NtCancelWaitCompletionPacket)
WOW64_UNAVAILABLE_IMPORT(NtCopyFileChunk)
WOW64_UNAVAILABLE_IMPORT(NtCreateTimer2)
WOW64_UNAVAILABLE_IMPORT(NtCreateWaitCompletionPacket)
WOW64_UNAVAILABLE_IMPORT(NtCreateWnfStateName)
WOW64_UNAVAILABLE_IMPORT(NtDeleteWnfStateData)
WOW64_UNAVAILABLE_IMPORT(NtDeleteWnfStateName)
WOW64_UNAVAILABLE_IMPORT(NtFlushBuffersFileEx)
WOW64_UNAVAILABLE_IMPORT(NtMapViewOfSectionEx)
WOW64_UNAVAILABLE_IMPORT(NtNotifyChangeDirectoryFileEx)
WOW64_UNAVAILABLE_IMPORT(NtOpenKeyTransactedEx)
WOW64_UNAVAILABLE_IMPORT(NtQueryDirectoryFileEx)
WOW64_UNAVAILABLE_IMPORT(NtQueryInformationByName)
WOW64_UNAVAILABLE_IMPORT(NtQuerySecurityAttributesToken)
WOW64_UNAVAILABLE_IMPORT(NtQueryWnfStateNameInformation)
WOW64_UNAVAILABLE_IMPORT(NtSetInformationVirtualMemory)
WOW64_UNAVAILABLE_IMPORT(NtSetIoCompletionEx)
WOW64_UNAVAILABLE_IMPORT(NtSetTimerEx)
WOW64_UNAVAILABLE_IMPORT(NtSubscribeWnfStateChange)
WOW64_UNAVAILABLE_IMPORT(NtUnmapViewOfSectionEx)
WOW64_UNAVAILABLE_IMPORT(NtUnsubscribeWnfStateChange)
WOW64_UNAVAILABLE_IMPORT(NtUpdateWnfStateData)
WOW64_UNAVAILABLE_IMPORT(NtWaitForAlertByThreadId)

WOW64_UNAVAILABLE_DIRECT(NtAlertMultipleThreadByThreadId)
WOW64_UNAVAILABLE_DIRECT(NtAlpcConnectPortEx)
WOW64_UNAVAILABLE_DIRECT(NtAlpcImpersonateClientContainerOfPort)
WOW64_UNAVAILABLE_DIRECT(NtConvertBetweenAuxiliaryCounterAndPerformanceCounter)
WOW64_UNAVAILABLE_DIRECT(NtCreateSectionEx)
WOW64_UNAVAILABLE_DIRECT(NtQueueApcThreadEx2)
