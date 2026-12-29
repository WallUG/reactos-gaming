/*
 * PROJECT:     ReactOS Gaming (NT6)
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     WoW64 definitions shared by the kernel and the WoW64 runtime
 *
 * Sources: the TLS slot numbers and WOW64INFO come from Wine's WoW64 runtime
 * (include/winternl.h, Copyright Alexandre Julliard), as imported in LiberNT
 * (sdk/include/libernt/wow64shared.h). The layout offsets come from Windows
 * public symbols, recorded in sdk/include/ndk/tests/win10_x64.c of this tree
 * (TEB 0x180C, TEB32 0xFDC) and in LiberNT's sdk/include/ndk/tests/win11_x64.c
 * (sizeof(PEB32) == 0x488).
 */

#ifndef _REACTOS_WOW64SHARED_H_
#define _REACTOS_WOW64SHARED_H_

/* A 64-bit system runs 32-bit x86 code */
#ifdef _WIN64
#define WOW64_SUPPORTED
#endif

/* TLS slots of the native TEB that the WoW64 runtime reserves for itself */
#define WOW64_TLS_CPURESERVED      1
#define WOW64_TLS_TEMPLIST         3
#define WOW64_TLS_USERCALLBACKDATA 5
#define WOW64_TLS_APCLIST          7
#define WOW64_TLS_FILESYSREDIR     8
#define WOW64_TLS_WOW64INFO        10
#define WOW64_TLS_MAX_NUMBER       19

/* Process-wide WoW64 information. It follows the PEB32 in the same page. */
typedef struct _WOW64INFO
{
    ULONG     NativeSystemPageSize;
    ULONG     CpuFlags;
    ULONG     Wow64ExecuteFlags;
    ULONG     unknown;
    ULONGLONG SectionHandle;
    ULONGLONG CrossProcessWorkList;
    USHORT    NativeMachineType;
    USHORT    EmulatedMachineType;
} WOW64INFO, *PWOW64INFO;

C_ASSERT(sizeof(WOW64INFO) == 40);

#define WOW64_CPUFLAGS_MSFT64   0x01
#define WOW64_CPUFLAGS_SOFTWARE 0x02

/*
 * The CPU area of a WoW64 thread, which TlsSlots[WOW64_TLS_CPURESERVED] of its
 * native TEB points to: these two fields, then the 32-bit context.
 */
typedef struct _WOW64_CPURESERVED
{
    USHORT Flags;
    USHORT Machine;
    /* CONTEXT context */
    /* CONTEXT_EX *context_ex */
} WOW64_CPURESERVED, *PWOW64_CPURESERVED;

#define WOW64_CPURESERVED_FLAG_RESET_STATE 1
/* Ours: ExtendedRegisters of the context has the x87 and SSE registers to go back to 32-bit code with */
#define WOW64_CPURESERVED_FLAG_RESET_FLOATING 2

/*
 * The i386 CONTEXT (WOW64_CONTEXT of the SDK, which the kernel headers do not
 * carry), as the kernel writes it into the CPU area of a WoW64 thread and as
 * ThreadWow64Context passes it.
 */
#define WOW64_I386_CONTEXT_i386               0x00010000
#define WOW64_I386_CONTEXT_CONTROL            (WOW64_I386_CONTEXT_i386 | 0x00000001)
#define WOW64_I386_CONTEXT_INTEGER            (WOW64_I386_CONTEXT_i386 | 0x00000002)
#define WOW64_I386_CONTEXT_SEGMENTS           (WOW64_I386_CONTEXT_i386 | 0x00000004)
#define WOW64_I386_CONTEXT_FLOATING_POINT     (WOW64_I386_CONTEXT_i386 | 0x00000008)
#define WOW64_I386_CONTEXT_DEBUG_REGISTERS    (WOW64_I386_CONTEXT_i386 | 0x00000010)
#define WOW64_I386_CONTEXT_EXTENDED_REGISTERS (WOW64_I386_CONTEXT_i386 | 0x00000020)
#define WOW64_I386_CONTEXT_XSTATE             (WOW64_I386_CONTEXT_i386 | 0x00000040)
#define WOW64_I386_CONTEXT_FULL (WOW64_I386_CONTEXT_CONTROL | WOW64_I386_CONTEXT_INTEGER | WOW64_I386_CONTEXT_SEGMENTS)
#define WOW64_I386_CONTEXT_ALL  (WOW64_I386_CONTEXT_FULL | WOW64_I386_CONTEXT_FLOATING_POINT | \
                                 WOW64_I386_CONTEXT_DEBUG_REGISTERS | WOW64_I386_CONTEXT_EXTENDED_REGISTERS)

#include <pshpack4.h>
typedef struct _WOW64_I386_FLOATING_SAVE_AREA
{
    ULONG ControlWord;
    ULONG StatusWord;
    ULONG TagWord;
    ULONG ErrorOffset;
    ULONG ErrorSelector;
    ULONG DataOffset;
    ULONG DataSelector;
    UCHAR RegisterArea[80];
    ULONG Cr0NpxState;
} WOW64_I386_FLOATING_SAVE_AREA;

typedef struct _WOW64_I386_CONTEXT
{
    ULONG ContextFlags;
    ULONG Dr0;
    ULONG Dr1;
    ULONG Dr2;
    ULONG Dr3;
    ULONG Dr6;
    ULONG Dr7;
    WOW64_I386_FLOATING_SAVE_AREA FloatSave;
    ULONG SegGs;
    ULONG SegFs;
    ULONG SegEs;
    ULONG SegDs;
    ULONG Edi;
    ULONG Esi;
    ULONG Ebx;
    ULONG Edx;
    ULONG Ecx;
    ULONG Eax;
    ULONG Ebp;
    ULONG Eip;
    ULONG SegCs;
    ULONG EFlags;
    ULONG Esp;
    ULONG SegSs;
    UCHAR ExtendedRegisters[512];
} WOW64_I386_CONTEXT, *PWOW64_I386_CONTEXT;
#include <poppack.h>

C_ASSERT(FIELD_OFFSET(WOW64_I386_CONTEXT, Eip) == 0xB8);
C_ASSERT(FIELD_OFFSET(WOW64_I386_CONTEXT, ExtendedRegisters) == 0xCC);
C_ASSERT(sizeof(WOW64_I386_CONTEXT) == 0x2CC);

/*
 * What the kernel writes at the top of the native stack of a new WoW64
 * thread: the CPU area (TlsSlots[WOW64_TLS_CPURESERVED] points to it) with
 * the i386 context the thread starts in. As in LiberNT (WOW64_CPU_INIT).
 */
typedef struct _WOW64_CPU_INIT
{
    WOW64_CPURESERVED Cpu;
    WOW64_I386_CONTEXT Context;
    PVOID ContextEx;
} WOW64_CPU_INIT, *PWOW64_CPU_INIT;

C_ASSERT(FIELD_OFFSET(WOW64_CPU_INIT, Context) == sizeof(WOW64_CPURESERVED));

typedef struct _WOW64_CPU_AREA_INFO
{
    void              *Context;
    void              *ContextEx;
    void              *ContextFlagsLocation;
    WOW64_CPURESERVED *CpuReserved;
    ULONG              ContextFlag;
    USHORT             Machine;
    USHORT             Reserved;
    ULONG64            Unknown;
} WOW64_CPU_AREA_INFO, *PWOW64_CPU_AREA_INFO;

/* Undocumented layout of WOW64INFO.CrossProcessWorkList */
typedef struct
{
    ULONG     next;
    ULONG     id;
    ULONGLONG addr;
    ULONGLONG size;
    ULONG     args[4];
} CROSS_PROCESS_WORK_ENTRY, *PCROSS_PROCESS_WORK_ENTRY;

typedef union
{
    struct
    {
        ULONG first;
        ULONG counter;
    };
    volatile LONGLONG hdr;
} CROSS_PROCESS_WORK_HDR, *PCROSS_PROCESS_WORK_HDR;

typedef struct
{
    CROSS_PROCESS_WORK_HDR   free_list;
    CROSS_PROCESS_WORK_HDR   work_list;
    ULONGLONG                unknown[4];
    CROSS_PROCESS_WORK_ENTRY entries[1];
} CROSS_PROCESS_WORK_LIST, *PCROSS_PROCESS_WORK_LIST;

typedef enum
{
    CrossProcessPreVirtualAlloc    = 0,
    CrossProcessPostVirtualAlloc   = 1,
    CrossProcessPreVirtualFree     = 2,
    CrossProcessPostVirtualFree    = 3,
    CrossProcessPreVirtualProtect  = 4,
    CrossProcessPostVirtualProtect = 5,
    CrossProcessFlushCache         = 6,
    CrossProcessFlushCacheHeavy    = 7,
    CrossProcessMemoryWrite        = 8,
} CROSS_PROCESS_NOTIFICATION;

#define CROSS_PROCESS_LIST_FLUSH 0x80000000
#define CROSS_PROCESS_LIST_ENTRY(list,pos) \
    ((CROSS_PROCESS_WORK_ENTRY *)((char *)(list) + ((pos) & ~CROSS_PROCESS_LIST_FLUSH)))

/*
 * LdrSystemDllInitBlock, exported by the native ntdll. The kernel fills the
 * place of the 32-bit ntdll in it; the native loader fills the 32-bit entry
 * points the WoW64 runtime starts 32-bit code at. Layout of Windows 10 2004
 * and later, as in LiberNT (sdk/include/libernt/wow64shared.h) and Wine
 * (include/winternl.h).
 */
typedef struct _SYSTEM_DLL_INIT_BLOCK
{
    ULONG Size;
    ULONG64 SystemDllWowRelocation;
    ULONG64 SystemDllNativeRelocation;
    union
    {
        ULONG64 Wow64SharedInformation[16];
        struct
        {
            ULONG64 pLdrInitializeThunk;
            ULONG64 pKiUserExceptionDispatcher;
            ULONG64 pKiUserApcDispatcher;
            ULONG64 pKiUserCallbackDispatcher;
            ULONG64 pRtlUserThreadStart;
            ULONG64 pRtlpQueryProcessDebugInformationRemote;
            ULONG64 ntdll_handle;
            ULONG64 pLdrSystemDllInitBlock;
            ULONG64 pRtlpFreezeTimeBias;
        };
    };
    ULONG RngData;
    union
    {
        ULONG Flags;
        struct
        {
            ULONG CfgOverride : 1;
            ULONG Reserved : 31;
        };
    };
    struct { ULONG64 Map[3]; } MitigationOptionsMap;
    ULONG64 CfgBitMap;
    ULONG64 CfgBitMapSize;
    ULONG64 Wow64CfgBitMap;
    ULONG64 Wow64CfgBitMapSize;
    struct { ULONG64 Map[3]; } MitigationAuditOptionsMap;
    ULONG64 ScpCfgCheckFunction;
    ULONG64 ScpCfgCheckESFunction;
    ULONG64 ScpCfgDispatchFunction;
    ULONG64 ScpCfgDispatchESFunction;
    ULONG64 ScpArm64EcCallCheck;
    ULONG64 ScpArm64EcCfgCheckFunction;
    ULONG64 ScpArm64EcCfgCheckESFunction;
} SYSTEM_DLL_INIT_BLOCK, *PSYSTEM_DLL_INIT_BLOCK;

C_ASSERT(FIELD_OFFSET(SYSTEM_DLL_INIT_BLOCK, Wow64SharedInformation) == 0x18);
C_ASSERT(FIELD_OFFSET(SYSTEM_DLL_INIT_BLOCK, ntdll_handle) == 0x48);
C_ASSERT(sizeof(SYSTEM_DLL_INIT_BLOCK) == 0x128);

/* The 32-bit RTL_USER_PROCESS_PARAMETERS a WoW64 process keeps in its PEB32 */
typedef struct _WOW64_UNICODE_STRING
{
    USHORT Length;
    USHORT MaximumLength;
    ULONG Buffer;
} WOW64_UNICODE_STRING, *PWOW64_UNICODE_STRING;

typedef struct _WOW64_CURDIR
{
    WOW64_UNICODE_STRING DosPath;
    ULONG Handle;
} WOW64_CURDIR;

typedef struct _WOW64_DRIVE_LETTER_CURDIR
{
    USHORT Flags;
    USHORT Length;
    ULONG TimeStamp;
    WOW64_UNICODE_STRING DosPath;
} WOW64_DRIVE_LETTER_CURDIR;

#define WOW64_MAX_DRIVE_LETTERS 32

typedef struct _WOW64_USER_PROCESS_PARAMETERS
{
    ULONG MaximumLength;
    ULONG Length;
    ULONG Flags;
    ULONG DebugFlags;
    ULONG ConsoleHandle;
    ULONG ConsoleFlags;
    ULONG StandardInput;
    ULONG StandardOutput;
    ULONG StandardError;
    WOW64_CURDIR CurrentDirectory;
    WOW64_UNICODE_STRING DllPath;
    WOW64_UNICODE_STRING ImagePathName;
    WOW64_UNICODE_STRING CommandLine;
    ULONG Environment;
    ULONG StartingX;
    ULONG StartingY;
    ULONG CountX;
    ULONG CountY;
    ULONG CountCharsX;
    ULONG CountCharsY;
    ULONG FillAttribute;
    ULONG WindowFlags;
    ULONG ShowWindowFlags;
    WOW64_UNICODE_STRING WindowTitle;
    WOW64_UNICODE_STRING DesktopInfo;
    WOW64_UNICODE_STRING ShellInfo;
    WOW64_UNICODE_STRING RuntimeData;
    WOW64_DRIVE_LETTER_CURDIR CurrentDirectories[WOW64_MAX_DRIVE_LETTERS];
} WOW64_USER_PROCESS_PARAMETERS, *PWOW64_USER_PROCESS_PARAMETERS;

/* The NT 5.2 32-bit block ends with CurrentDirectories */
C_ASSERT(sizeof(WOW64_USER_PROCESS_PARAMETERS) == 0x290);

/*
 * The NDK headers of this tree describe the NT 5.2 PEB/TEB when the build
 * targets NTDDI_WS03, but the WoW64 runtime is written against the Windows
 * 10/11 layout. These are the places of that layout the kernel has to fill
 * so that the runtime finds them:
 * - the runtime looks for WOW64INFO right after a Windows 11 PEB32
 *   ("(WOW64INFO *)(peb32 + 1)");
 * - it finds the TEB32 through the WowTebOffset field of the native TEB, and
 *   the TEB32 points back to the native TEB the same way.
 */
/* The top of the 32-bit user space of a WoW64 process (2 GB, as for an image
   that is not large address aware); MM_HIGHEST_USER_ADDRESS_WOW64 in the kernel */
#define WOW64_HIGHEST_USER_ADDRESS      0x7FFEFFFFUL

#define WOW64_PEB32_LAYOUT_SIZE         0x488
#define WOW64_TEB64_WOWTEBOFFSET_OFFSET 0x180C
#define WOW64_TEB32_WOWTEBOFFSET_OFFSET 0x0FDC

#ifdef _WIN64
/*
 * WowTebOffset of a native TEB: from it to the TEB32, 0 for a native thread.
 * The NDK view of the TEB ends before this field; the TEB block is two pages,
 * so the place exists, zeroed, in every TEB.
 */
#define WOW64_TEB_WOWTEBOFFSET(Teb) \
    (*(volatile LONG *)((PUCHAR)(Teb) + WOW64_TEB64_WOWTEBOFFSET_OFFSET))
#endif

/* The IO_STATUS_BLOCK32 of a WoW64 caller (asynchronous file I/O) */
#include "wow64iosb.h"

#endif /* _REACTOS_WOW64SHARED_H_ */
