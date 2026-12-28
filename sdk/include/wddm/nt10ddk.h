/*
 * PROJECT:     ReactOS Gaming DDK
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Kernel declarations newer than NT 6.0 for the WDDM 3.2 stack
 * COPYRIGHT:   Copyright 2026 LiberNT and ReactOS contributors
 *
 * To be included after ntifs.h by a module that calls use_wddm_headers(). The
 * kernel exports these when it is built with NT6_WDDM_LIBERNT (ntoskrnl/nt10).
 */

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* KERNEL *********************************************************************/

/* This kernel has no pool without execution: the type of NT 6.2 is an alias */
#define NonPagedPoolNx NonPagedPool

#ifndef PROCESS_QUERY_LIMITED_INFORMATION
#define PROCESS_QUERY_LIMITED_INFORMATION 0x1000
#endif

typedef struct _KPROCESS *PRKPROCESS;

NTKERNELAPI
VOID
FASTCALL
KeInvalidateRangeAllCaches(
    _In_ PVOID BaseAddress,
    _In_ ULONG Length);

/* Bits of the page priority: this kernel ignores them */
#ifndef MdlMappingNoWrite
#define MdlMappingNoWrite   0x80000000
#define MdlMappingNoExecute 0x40000000
#endif

NTKERNELAPI
NTSTATUS
NTAPI
PsGetProcessExitStatus(
    _In_ PEPROCESS Process);

NTKERNELAPI
NTSTATUS
NTAPI
MmMapViewInSystemSpaceEx(
    _In_ PVOID Section,
    _Outptr_result_bytebuffer_(*ViewSize) PVOID *MappedBase,
    _Inout_ PSIZE_T ViewSize,
    _Inout_ PLARGE_INTEGER SectionOffset,
    _In_ ULONG_PTR Flags);

/* RED-BLACK TREES ************************************************************/

#ifndef RTL_BALANCED_NODE_RESERVED_PARENT_MASK
#define RTL_BALANCED_NODE_RESERVED_PARENT_MASK 3
#endif

/* ndk/ketypes.h also has it, for the kernel structures of NT 6.2 */
#ifndef _RTL_RB_TREE_DEFINED
#define _RTL_RB_TREE_DEFINED
typedef struct _RTL_RB_TREE
{
    PRTL_BALANCED_NODE Root;
    _ANONYMOUS_UNION union
    {
        UCHAR Encoded : 1;
        PRTL_BALANCED_NODE Min;
    } DUMMYUNIONNAME;
} RTL_RB_TREE, *PRTL_RB_TREE;
#endif

NTSYSAPI
VOID
NTAPI
RtlRbInsertNodeEx(
    _Inout_ PRTL_RB_TREE Tree,
    _In_opt_ PRTL_BALANCED_NODE Parent,
    _In_ BOOLEAN Right,
    _Out_ PRTL_BALANCED_NODE Node);

NTSYSAPI
VOID
NTAPI
RtlRbRemoveNode(
    _Inout_ PRTL_RB_TREE Tree,
    _Inout_ PRTL_BALANCED_NODE Node);

/* POWER FRAMEWORK ************************************************************/

typedef enum _PO_FX_PERF_STATE_UNIT {
  PoFxPerfStateUnitOther,
  PoFxPerfStateUnitFrequency,
  PoFxPerfStateUnitBandwidth,
  PoFxPerfStateUnitMaximum
} PO_FX_PERF_STATE_UNIT, *PPO_FX_PERF_STATE_UNIT;

typedef enum _PO_FX_PERF_STATE_TYPE {
  PoFxPerfStateTypeDiscrete,
  PoFxPerfStateTypeRange,
  PoFxPerfStateTypeMaximum
} PO_FX_PERF_STATE_TYPE, *PPO_FX_PERF_STATE_TYPE;

typedef struct _PO_FX_PERF_STATE {
  ULONGLONG Value;
  PVOID Context;
} PO_FX_PERF_STATE, *PPO_FX_PERF_STATE;

typedef struct _PO_FX_COMPONENT_PERF_SET {
  UNICODE_STRING Name;
  ULONGLONG Flags;
  PO_FX_PERF_STATE_UNIT Unit;
  PO_FX_PERF_STATE_TYPE Type;
  _ANONYMOUS_UNION union {
    struct {
      ULONG Count;
      _Field_size_full_(Count) PPO_FX_PERF_STATE States;
    } Discrete;
    struct {
      ULONGLONG Minimum;
      ULONGLONG Maximum;
    } Range;
  } DUMMYUNIONNAME;
} PO_FX_COMPONENT_PERF_SET, *PPO_FX_COMPONENT_PERF_SET;

typedef struct _PO_FX_COMPONENT_PERF_INFO {
  ULONG PerfStateSetsCount;
  PO_FX_COMPONENT_PERF_SET PerfStateSets[ANYSIZE_ARRAY];
} PO_FX_COMPONENT_PERF_INFO, *PPO_FX_COMPONENT_PERF_INFO;

typedef struct _PO_FX_PERF_STATE_CHANGE {
  ULONG Set;
  _ANONYMOUS_UNION union {
    ULONG StateIndex;
    ULONGLONG StateValue;
  } DUMMYUNIONNAME;
} PO_FX_PERF_STATE_CHANGE, *PPO_FX_PERF_STATE_CHANGE;

typedef
_Function_class_(PO_FX_COMPONENT_PERF_STATE_CALLBACK)
VOID
NTAPI
PO_FX_COMPONENT_PERF_STATE_CALLBACK(
  _In_ PVOID Context,
  _In_ ULONG Component,
  _In_ BOOLEAN Succeeded,
  _In_ PVOID RequestContext);

typedef PO_FX_COMPONENT_PERF_STATE_CALLBACK *PPO_FX_COMPONENT_PERF_STATE_CALLBACK;

#define PO_FX_UNKNOWN_TIME                          0xFFFFFFFFFFFFFFFFULL
#define PO_FX_FLAG_BLOCKING                         0x01
#define PO_FX_FLAG_ASYNC_ONLY                       0x02

#define PO_FX_FLAG_PERF_PEP_OPTIONAL                0x01
#define PO_FX_FLAG_PERF_QUERY_ON_F0                 0x02
#define PO_FX_FLAG_PERF_QUERY_ON_ALL_IDLE_STATES    0x04

_IRQL_requires_max_(DISPATCH_LEVEL)
NTKERNELAPI
VOID
NTAPI
PoFxSetComponentLatency(
    _In_ POHANDLE Handle,
    _In_ ULONG Component,
    _In_ ULONGLONG Latency);

_IRQL_requires_max_(DISPATCH_LEVEL)
NTKERNELAPI
VOID
NTAPI
PoFxSetComponentResidency(
    _In_ POHANDLE Handle,
    _In_ ULONG Component,
    _In_ ULONGLONG Residency);

_IRQL_requires_max_(APC_LEVEL)
NTKERNELAPI
NTSTATUS
NTAPI
PoFxRegisterComponentPerfStates(
    _In_ POHANDLE Handle,
    _In_ ULONG Component,
    _In_ ULONGLONG Flags,
    _In_ PPO_FX_COMPONENT_PERF_STATE_CALLBACK ComponentPerfStateCallback,
    _In_opt_ PPO_FX_COMPONENT_PERF_INFO InputStateInfo,
    _Out_opt_ PPO_FX_COMPONENT_PERF_INFO *OutputStateInfo);

_IRQL_requires_max_(DISPATCH_LEVEL)
NTKERNELAPI
VOID
NTAPI
PoFxIssueComponentPerfStateChange(
    _In_ POHANDLE Handle,
    _In_ ULONG Flags,
    _In_ ULONG Component,
    _In_ PPO_FX_PERF_STATE_CHANGE PerfChange,
    _In_opt_ PVOID Context);

_IRQL_requires_max_(DISPATCH_LEVEL)
NTKERNELAPI
NTSTATUS
NTAPI
PoFxQueryCurrentComponentPerfState(
    _In_ POHANDLE Handle,
    _In_ ULONG Flags,
    _In_ ULONG Component,
    _In_ ULONG SetIndex,
    _Out_ PULONGLONG CurrentPerf);

_IRQL_requires_max_(PASSIVE_LEVEL)
NTKERNELAPI
NTSTATUS
NTAPI
PoFxRegisterCrashdumpDevice(
    _In_ POHANDLE Handle);

_IRQL_requires_max_(HIGH_LEVEL)
NTKERNELAPI
NTSTATUS
NTAPI
PoFxPowerOnCrashdumpDevice(
    _In_ POHANDLE Handle,
    _In_opt_ PVOID Context);

_IRQL_requires_max_(DISPATCH_LEVEL)
NTKERNELAPI
NTSTATUS
NTAPI
PoFxPowerControl(
    _In_ POHANDLE Handle,
    _In_ LPCGUID PowerControlCode,
    _In_opt_ PVOID InBuffer,
    _In_ SIZE_T InBufferSize,
    _Out_opt_ PVOID OutBuffer,
    _In_ SIZE_T OutBufferSize,
    _Out_opt_ PSIZE_T BytesReturned);

/* SLEEP STATES ***************************************************************/

#ifndef PO_REASON_STATE_S1
#define PO_REASON_STATE_S1                0x00000001
#define PO_REASON_STATE_S2                0x00000002
#define PO_REASON_STATE_S3                0x00000004
#define PO_REASON_STATE_S4                0x00000008
#define PO_REASON_STATE_S4FIRM            0x00000010
#define PO_REASON_STATE_S0IDLE            0x00000020

#define PO_REASON_STATE_STANDBY           (PO_REASON_STATE_S1 | \
                                           PO_REASON_STATE_S2 | \
                                           PO_REASON_STATE_S3)

#define PO_REASON_STATE_ALL               (PO_REASON_STATE_STANDBY | \
                                           PO_REASON_STATE_S4 | \
                                           PO_REASON_STATE_S4FIRM)

typedef enum _PO_SLEEP_DISABLE_REASON {
  PoSleepDisableReasonVideo = 0,
  PoSleepDisableReasonHypervisor,
  PoSleepDisableReasonVhdBoot,
  PoSleepDisableReasonPortableWorkspace,
  PoSleepDisableReasonPolicy,
  PoSleepDisableReasonGuardedHost,
  PoSleepDisableReasonMax
} PO_SLEEP_DISABLE_REASON, *PPO_SLEEP_DISABLE_REASON;
#endif

NTKERNELAPI
NTSTATUS
NTAPI
PoDisableSleepStates(
    _In_ PO_SLEEP_DISABLE_REASON Reason,
    _In_ ULONG SleepMask,
    _Outptr_ PVOID *Token);

NTKERNELAPI
VOID
NTAPI
PoReenableSleepStates(
    _In_ PVOID Token);

/* I/O MANAGER ****************************************************************/

NTKERNELAPI
NTSTATUS
NTAPI
IoQueryFullDriverPath(
    _In_ PDRIVER_OBJECT DriverObject,
    _Out_ PUNICODE_STRING FullPath);

NTKERNELAPI
NTSTATUS
NTAPI
IoUnregisterPlugPlayNotificationEx(
    _In_ PVOID NotificationEntry);

#ifdef __cplusplus
}
#endif
