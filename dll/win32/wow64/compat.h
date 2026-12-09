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
