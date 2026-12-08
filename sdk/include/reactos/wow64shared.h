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
#define WOW64_PEB32_LAYOUT_SIZE         0x488
#define WOW64_TEB64_WOWTEBOFFSET_OFFSET 0x180C
#define WOW64_TEB32_WOWTEBOFFSET_OFFSET 0x0FDC

#endif /* _REACTOS_WOW64SHARED_H_ */
