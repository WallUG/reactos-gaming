/*
 * PROJECT:     ReactOS Gaming (NT6)
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Definitions the WoW64 sources expect from newer Wine/SDK headers
 *
 * The WoW64 layer comes from LiberNT, which builds it against newer Wine and
 * SDK headers than this tree has. What it needs from them is collected here,
 * for this module only, so the shared headers keep their current layouts.
 * Sources: Wine's winnt.h and winternl.h as LiberNT carries them
 * (sdk/include/wine/winnt.h, sdk/include/libernt/alpc.h) and the Windows SDK
 * values recorded in LiberNT's sdk/include/xdk.
 */

#pragma once

#ifndef NT_SUCCESS
#define NT_SUCCESS(Status) (((NTSTATUS)(Status)) >= 0)
#endif

#ifndef RTL_CONSTANT_STRING
#define RTL_CONSTANT_STRING(string) \
    { sizeof(string) - sizeof((string)[0]), sizeof(string), (WCHAR *)(string) }
#endif

#ifndef IMAGE_FILE_MACHINE_TARGET_HOST
#define IMAGE_FILE_MACHINE_TARGET_HOST 0x0001
#endif
#ifndef IMAGE_FILE_MACHINE_RISCV64
#define IMAGE_FILE_MACHINE_RISCV64     0x5064
#endif

/* The 32-bit ARM context: the runtime knows both 32-bit guests */
#ifndef CONTEXT_ARM_FULL
#ifndef CONTEXT_ARM
#define CONTEXT_ARM                 0x0200000
#endif
#define CONTEXT_ARM_CONTROL         (CONTEXT_ARM | 0x00000001)
#define CONTEXT_ARM_INTEGER         (CONTEXT_ARM | 0x00000002)
#define CONTEXT_ARM_FLOATING_POINT  (CONTEXT_ARM | 0x00000004)
#define CONTEXT_ARM_DEBUG_REGISTERS (CONTEXT_ARM | 0x00000008)
#define CONTEXT_ARM_FULL            (CONTEXT_ARM_CONTROL | CONTEXT_ARM_INTEGER)
#define CONTEXT_ARM_ALL             (CONTEXT_ARM_FULL | CONTEXT_ARM_FLOATING_POINT | CONTEXT_ARM_DEBUG_REGISTERS)

#define ARM_MAX_BREAKPOINTS 8
#define ARM_MAX_WATCHPOINTS 1

typedef struct _ARM_NEON128
{
    ULONGLONG Low;
    LONGLONG High;
} ARM_NEON128;

typedef struct _ARM_CONTEXT
{
    ULONG ContextFlags;
    ULONG R0;
    ULONG R1;
    ULONG R2;
    ULONG R3;
    ULONG R4;
    ULONG R5;
    ULONG R6;
    ULONG R7;
    ULONG R8;
    ULONG R9;
    ULONG R10;
    ULONG R11;
    ULONG R12;
    ULONG Sp;
    ULONG Lr;
    ULONG Pc;
    ULONG Cpsr;
    ULONG Fpscr;
    ULONG Padding;
    union
    {
        ARM_NEON128 Q[16];
        ULONGLONG D[32];
        ULONG S[32];
    } DUMMYUNIONNAME;
    ULONG Bvr[ARM_MAX_BREAKPOINTS];
    ULONG Bcr[ARM_MAX_BREAKPOINTS];
    ULONG Wvr[ARM_MAX_WATCHPOINTS];
    ULONG Wcr[ARM_MAX_WATCHPOINTS];
    ULONG Padding2[2];
} ARM_CONTEXT;
#endif /* CONTEXT_ARM_FULL */

typedef struct _MEMORY_BASIC_INFORMATION32
{
    DWORD BaseAddress;
    DWORD AllocationBase;
    DWORD AllocationProtect;
    DWORD RegionSize;
    DWORD State;
    DWORD Protect;
    DWORD Type;
} MEMORY_BASIC_INFORMATION32, *PMEMORY_BASIC_INFORMATION32;

/* TOKEN_INFORMATION_CLASS: TokenBnoIsolation follows TokenIsRestricted (40),
   TokenProcessTrustLevel, TokenPrivateNameSpace and TokenSingletonAttributes */
#define TokenBnoIsolation ((TOKEN_INFORMATION_CLASS)44)

typedef struct _TOKEN_BNO_ISOLATION_INFORMATION
{
    PWSTR IsolationPrefix;
    BOOLEAN IsolationEnabled;
} TOKEN_BNO_ISOLATION_INFORMATION, *PTOKEN_BNO_ISOLATION_INFORMATION;

#ifndef POWER_REQUEST_CONTEXT_SIMPLE_STRING
#define POWER_REQUEST_CONTEXT_SIMPLE_STRING   0x00000001
#define POWER_REQUEST_CONTEXT_DETAILED_STRING 0x00000002
#endif

/* ALPC, as Wine declares it */
#include "wine_alpc.h"

/*
 * Native services that this tree's winternl.h does not declare. Without a
 * prototype the compiler takes an int as the result, which cuts the pointers
 * of AlpcGetMessageAttribute to 32 bits, and passes integer arguments without
 * extending them to 64 bits. They are not NTSYSAPI: unavailable.c defines the
 * ones that this kernel does not have.
 */
ULONG WINAPI AlpcGetHeaderSize(ULONG);
void * WINAPI AlpcGetMessageAttribute(ALPC_MESSAGE_ATTRIBUTES *, ULONG);

NTSTATUS WINAPI NtAlpcAcceptConnectPort(HANDLE *, HANDLE, ULONG, OBJECT_ATTRIBUTES *, ALPC_PORT_ATTRIBUTES *, void *, ALPC_PORT_MESSAGE *, ALPC_MESSAGE_ATTRIBUTES *, BOOLEAN);
NTSTATUS WINAPI NtAlpcCancelMessage(HANDLE, ULONG, ALPC_CONTEXT_ATTR *);
NTSTATUS WINAPI NtAlpcConnectPort(HANDLE *, UNICODE_STRING *, OBJECT_ATTRIBUTES *, ALPC_PORT_ATTRIBUTES *, ULONG, PSID, ALPC_PORT_MESSAGE *, SIZE_T *, ALPC_MESSAGE_ATTRIBUTES *, ALPC_MESSAGE_ATTRIBUTES *, LARGE_INTEGER *);
NTSTATUS WINAPI NtAlpcConnectPortEx(HANDLE *, OBJECT_ATTRIBUTES *, OBJECT_ATTRIBUTES *, ALPC_PORT_ATTRIBUTES *, ULONG, SECURITY_DESCRIPTOR *, ALPC_PORT_MESSAGE *, SIZE_T *, ALPC_MESSAGE_ATTRIBUTES *, ALPC_MESSAGE_ATTRIBUTES *, LARGE_INTEGER *);
NTSTATUS WINAPI NtAlpcCreatePort(HANDLE *, OBJECT_ATTRIBUTES *, ALPC_PORT_ATTRIBUTES *);
NTSTATUS WINAPI NtAlpcCreatePortSection(HANDLE, ULONG, HANDLE, SIZE_T, ALPC_HANDLE *, SIZE_T *);
NTSTATUS WINAPI NtAlpcCreateResourceReserve(HANDLE, ULONG, SIZE_T, ALPC_HANDLE *);
NTSTATUS WINAPI NtAlpcCreateSectionView(HANDLE, ULONG, ALPC_DATA_VIEW_ATTR *);
NTSTATUS WINAPI NtAlpcCreateSecurityContext(HANDLE, ULONG, ALPC_SECURITY_ATTR *);
NTSTATUS WINAPI NtAlpcDeletePortSection(HANDLE, ULONG, ALPC_HANDLE);
NTSTATUS WINAPI NtAlpcDeleteResourceReserve(HANDLE, ULONG, ALPC_HANDLE);
NTSTATUS WINAPI NtAlpcDeleteSectionView(HANDLE, ULONG, void *);
NTSTATUS WINAPI NtAlpcDeleteSecurityContext(HANDLE, ULONG, ALPC_HANDLE);
NTSTATUS WINAPI NtAlpcDisconnectPort(HANDLE, ULONG);
NTSTATUS WINAPI NtAlpcImpersonateClientContainerOfPort(HANDLE, ALPC_PORT_MESSAGE *, ULONG);
NTSTATUS WINAPI NtAlpcImpersonateClientOfPort(HANDLE, ALPC_PORT_MESSAGE *, void *);
NTSTATUS WINAPI NtAlpcOpenSenderProcess(HANDLE *, HANDLE, ALPC_PORT_MESSAGE *, ULONG, ACCESS_MASK, OBJECT_ATTRIBUTES *);
NTSTATUS WINAPI NtAlpcOpenSenderThread(HANDLE *, HANDLE, ALPC_PORT_MESSAGE *, ULONG, ACCESS_MASK, OBJECT_ATTRIBUTES *);
NTSTATUS WINAPI NtAlpcQueryInformation(HANDLE, ALPC_PORT_INFORMATION_CLASS, void *, ULONG, ULONG *);
NTSTATUS WINAPI NtAlpcQueryInformationMessage(HANDLE, ALPC_PORT_MESSAGE *, ALPC_MESSAGE_INFORMATION_CLASS, void *, ULONG, ULONG *);
NTSTATUS WINAPI NtAlpcRevokeSecurityContext(HANDLE, ULONG, ALPC_HANDLE);
NTSTATUS WINAPI NtAlpcSendWaitReceivePort(HANDLE, ULONG, ALPC_PORT_MESSAGE *, ALPC_MESSAGE_ATTRIBUTES *, ALPC_PORT_MESSAGE *, SIZE_T *, ALPC_MESSAGE_ATTRIBUTES *, LARGE_INTEGER *);
NTSTATUS WINAPI NtAlpcSetInformation(HANDLE, ALPC_PORT_INFORMATION_CLASS, void *, ULONG);

NTSTATUS WINAPI NtAccessCheckByTypeAndAuditAlarm(UNICODE_STRING *, HANDLE, UNICODE_STRING *, UNICODE_STRING *, PSECURITY_DESCRIPTOR, PSID, ACCESS_MASK, AUDIT_EVENT_TYPE, ULONG, OBJECT_TYPE_LIST *, ULONG, GENERIC_MAPPING *, BOOLEAN, ACCESS_MASK *, NTSTATUS *, BOOLEAN *);
NTSTATUS WINAPI NtAlertMultipleThreadByThreadId(HANDLE *, ULONG, void *, void *);
NTSTATUS WINAPI NtConvertBetweenAuxiliaryCounterAndPerformanceCounter(ULONG, ULONGLONG *, ULONGLONG *, ULONGLONG *);
NTSTATUS WINAPI NtCreateSectionEx(HANDLE *, ACCESS_MASK, const OBJECT_ATTRIBUTES *, const LARGE_INTEGER *, ULONG, ULONG, HANDLE, MEM_EXTENDED_PARAMETER *, ULONG);
NTSTATUS WINAPI NtDrawText(UNICODE_STRING *);
NTSTATUS WINAPI NtGetNextProcess(HANDLE, ACCESS_MASK, ULONG, ULONG, HANDLE *);
NTSTATUS WINAPI NtQueueApcThreadEx2(HANDLE, HANDLE, ULONG, PNTAPCFUNC, ULONG_PTR, ULONG_PTR, ULONG_PTR);
NTSTATUS WINAPI NtSetEventBoostPriority(HANDLE);
NTSTATUS WINAPI NtWorkerFactoryWorkerReady(HANDLE);
