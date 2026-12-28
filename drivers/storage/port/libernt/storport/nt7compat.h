/*
 * PROJECT:     ReactOS Gaming (NT6)
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Kernel routines later than NT 6.0 that storport uses, over the
 *              ones that NT 6.0 has. They stay private to the driver.
 */

#pragma once

#define NonPagedPoolNx NonPagedPool

#ifndef MAXLONG64
#define MAXLONG64 0x7fffffffffffffffLL
#endif

/* Values of enumerations that end sooner in the headers of this tree */
#define BusTypeNvme ((STORAGE_BUS_TYPE)0x11)
#define ACPIBus ((INTERFACE_TYPE)17)

NTSYSAPI
NTSTATUS
NTAPI
RtlInitAnsiStringEx(
    _Out_ PANSI_STRING DestinationString,
    _In_opt_z_ PCSZ SourceString);

/* Negative with an exclusive owner, else the number of shared ones. A reader
 * enters whatever is waiting, so that HwStartIo can come back here. */
typedef volatile LONG EX_SPIN_LOCK, *PEX_SPIN_LOCK;

FORCEINLINE
VOID
ExAcquireSpinLockSharedAtDpcLevel(
    _Inout_ PEX_SPIN_LOCK SpinLock)
{
    LONG Value;

    for (;;)
    {
        Value = *SpinLock;
        if (Value >= 0 && InterlockedCompareExchange(SpinLock, Value + 1, Value) == Value)
            break;
        YieldProcessor();
    }
}

FORCEINLINE
VOID
ExReleaseSpinLockSharedFromDpcLevel(
    _Inout_ PEX_SPIN_LOCK SpinLock)
{
    InterlockedDecrement(SpinLock);
}

FORCEINLINE
VOID
ExAcquireSpinLockExclusiveAtDpcLevel(
    _Inout_ PEX_SPIN_LOCK SpinLock)
{
    while (InterlockedCompareExchange(SpinLock, -1, 0) != 0)
        YieldProcessor();
}

FORCEINLINE
VOID
ExReleaseSpinLockExclusiveFromDpcLevel(
    _Inout_ PEX_SPIN_LOCK SpinLock)
{
    InterlockedExchange(SpinLock, 0);
}

/* A tolerance only lets the kernel group the timers */
#define KeSetCoalescableTimer(Timer, DueTime, Period, TolerableDelay, Dpc) \
    KeSetTimerEx(Timer, DueTime, Period, Dpc)

/* The Parameters key of the service of a driver */
NTSTATUS
PortOpenDriverParametersKey(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ ACCESS_MASK DesiredAccess,
    _Out_ PHANDLE Key);
