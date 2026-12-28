/*
 * PROJECT:         ReactOS HAL
 * LICENSE:         GPL - See COPYING in the top level directory
 * FILE:            hal/halx86/apic/tsc.c
 * PURPOSE:         HAL Routines for TSC handling
 * PROGRAMMERS:     Timo Kreuzer (timo.kreuzer@reactos.org)
 */

/* INCLUDES ******************************************************************/

#include <hal.h>
#include "tsc.h"
#include "apicp.h"
#include "halstall.h"
#define NDEBUG
#include <debug.h>

LARGE_INTEGER HalpCpuClockFrequency = {{INITIAL_STALL_COUNT * 1000000}};
#ifndef _M_AMD64
static volatile LONGLONG HalpLastPerformanceCounter = 0;
static LONGLONG HalpTscDelta[MAXIMUM_PROCESSORS];
#endif

UCHAR TscCalibrationPhase;
ULONG64 TscCalibrationArray[NUM_SAMPLES];

#define RTC_MODE 6 /* Mode 6 is 1024 Hz */
#define SAMPLE_FREQUENCY ((32768 << 1) >> RTC_MODE)

#define HALP_PERFORMANCE_FREQUENCY 10000000ULL
#define PM_TIMER_FREQUENCY 3579545UL
#define PM_CALIBRATION_MAX_POLLS 1000000UL

/* PRIVATE FUNCTIONS *********************************************************/

#ifdef _M_AMD64
static
ULONG64
HalpReadOrderedTsc(VOID)
{
    INT CpuInfo[4];

    __cpuid(CpuInfo, 0);
    return __rdtsc();
}

/*
 * Measures the TSC with the ACPI PM timer, three times 50 ms. The interrupts of
 * the RTC below only give 4 ms, and in a virtual machine they do not always
 * arrive on time. Taken from LiberNT.
 */
static
BOOLEAN
HalpCalibrateTscWithPmTimer(
    _Out_ PULONG64 Frequency)
{
    ULONG Port, Mask, Start, Elapsed, Poll, Sample, Attempt;
    ULONG64 StartTsc, DeltaTsc, Samples[3], Swap;

    if (!HalpGetPmTimer(&Port, &Mask))
        return FALSE;

    Sample = 0;
    for (Attempt = 0; Attempt < 9 && Sample < RTL_NUMBER_OF(Samples); ++Attempt)
    {
        Start = READ_PORT_ULONG((PULONG)(ULONG_PTR)Port) & Mask;
        StartTsc = HalpReadOrderedTsc();

        /* A bounded poll also handles a timer that is absent or stopped */
        Elapsed = 0;
        for (Poll = 0; Poll < PM_CALIBRATION_MAX_POLLS; ++Poll)
        {
            Elapsed = (READ_PORT_ULONG((PULONG)(ULONG_PTR)Port) - Start) & Mask;
            if (Elapsed >= PM_TIMER_FREQUENCY / 20)
                break;
        }
        DeltaTsc = HalpReadOrderedTsc() - StartTsc;

        if (Elapsed < PM_TIMER_FREQUENCY / 100)
            return FALSE;

        /* Reject the samples with too long an interruption in the middle */
        if (Elapsed > PM_TIMER_FREQUENCY / 5 || !DeltaTsc || DeltaTsc > MAXULONGLONG / PM_TIMER_FREQUENCY)
            continue;

        Samples[Sample] = DeltaTsc * PM_TIMER_FREQUENCY / Elapsed;
        if (Samples[Sample])
            ++Sample;
    }

    if (Sample != RTL_NUMBER_OF(Samples))
        return FALSE;

    /* The median, so that one bad sample does not decide the frequency */
    for (Sample = 0; Sample < 2; ++Sample)
    {
        for (Poll = Sample + 1; Poll < 3; ++Poll)
        {
            if (Samples[Poll] < Samples[Sample])
            {
                Swap = Samples[Sample];
                Samples[Sample] = Samples[Poll];
                Samples[Poll] = Swap;
            }
        }
    }

    *Frequency = Samples[1];
    return TRUE;
}
#endif

static
ULONG64
DoLinearRegression(
    ULONG XMax,
    ULONG64 *ArrayY)
{
    ULONG X, SumXX;
    ULONG64 SumXY;

    /* Calculate the sum of the squares of X */
    SumXX = (XMax * (XMax + 1) * (2*XMax + 1)) / 6;

    /* Calculate the sum of the differences to the first value
       weighted by x */
    for (SumXY = 0, X = 1; X <= XMax; X++)
    {
         SumXY += X * (ArrayY[X] - ArrayY[0]);
    }

    /* Account for sample frequency */
    SumXY *= SAMPLE_FREQUENCY;

    /* Return the quotient of the sums */
    return (SumXY + (SumXX/2)) / SumXX;
}

VOID
NTAPI
HalpInitializeTsc(VOID)
{
    ULONG_PTR Flags;
    PVOID PreviousHandler;
    UCHAR RegisterA, RegisterB;
#ifdef _M_AMD64
    ULONG64 Frequency;
#endif

    /* Check if the CPU supports RDTSC */
    if (!(KeGetCurrentPrcb()->FeatureBits & KF_RDTSC))
    {
        KeBugCheck(HAL_INITIALIZATION_FAILED);
    }

     /* Save flags and disable interrupts */
    Flags = __readeflags();
    _disable();

#ifdef _M_AMD64
    if (HalpCalibrateTscWithPmTimer(&Frequency))
    {
        HalpCpuClockFrequency.QuadPart = Frequency;
        __writeeflags(Flags);
        return;
    }
#endif

    /* Enable the periodic interrupt in the CMOS */
    RegisterB = HalpReadCmos(RTC_REGISTER_B);
    HalpWriteCmos(RTC_REGISTER_B, RegisterB | RTC_REG_B_PI);

    /* Modify register A to RTC_MODE to get SAMPLE_FREQUENCY */
    RegisterA = HalpReadCmos(RTC_REGISTER_A);
    RegisterA = (RegisterA & 0xF0) | RTC_MODE;
    HalpWriteCmos(RTC_REGISTER_A, RegisterA);

    /* Save old IDT entry */
    PreviousHandler = KeQueryInterruptHandler(APIC_CLOCK_VECTOR);

    /* Set the calibration ISR */
    KeRegisterInterruptHandler(APIC_CLOCK_VECTOR, TscCalibrationISR);

#ifndef _M_AMD64
    /* Reset TSC value to 0. Not in amd64: all the processors start with the same
       value, and KeQueryPerformanceCounter relies on it. */
    __writemsr(MSR_RDTSC, 0);
    HalpLastPerformanceCounter = 0;
    RtlZeroMemory(HalpTscDelta, sizeof(HalpTscDelta));
#endif

    /* Enable the timer interrupt */
    HalEnableSystemInterrupt(APIC_CLOCK_VECTOR, CLOCK_LEVEL, Latched);

    /* Read register C, so that the next interrupt can happen */
    HalpReadCmos(RTC_REGISTER_C);

    /* Wait for completion */
    _enable();
    while (TscCalibrationPhase < NUM_SAMPLES) _ReadWriteBarrier();
    _disable();

    /* Disable the periodic interrupt in the CMOS */
    HalpWriteCmos(RTC_REGISTER_B, RegisterB & ~RTC_REG_B_PI);

    /* Disable the timer interrupt */
    HalDisableSystemInterrupt(APIC_CLOCK_VECTOR, CLOCK_LEVEL);

    /* Restore the previous handler */
    KeRegisterInterruptHandler(APIC_CLOCK_VECTOR, PreviousHandler);

    /* Calculate an average, using simplified linear regression */
    HalpCpuClockFrequency.QuadPart = DoLinearRegression(NUM_SAMPLES - 1,
                                                        TscCalibrationArray);

    /* Restore flags */
    __writeeflags(Flags);

}

CODE_SEG("INIT")
VOID
NTAPI
HalpCalibrateStallExecution(VOID)
{
    // Timer interrupt is now active

    HalpInitializeTsc();
    HalpStallScaleFactor = (ULONG)(HalpCpuClockFrequency.QuadPart / 1000000);

#ifndef _M_AMD64
    ((PKPCR)__readfsdword(FIELD_OFFSET(KPCR, SelfPcr)))->StallScaleFactor = HalpStallScaleFactor;
#else
    KeGetPcr()->StallScaleFactor = HalpStallScaleFactor;
#endif
}

/* PUBLIC FUNCTIONS ***********************************************************/

#ifdef _M_AMD64
/*
 * The TSC of the processors with x64 extensions does not depend on the clock
 * speed, and starts at the same time in all of them. The unit is that of the
 * current Windows, 100 ns.
 */
LARGE_INTEGER
NTAPI
KeQueryPerformanceCounter(
    OUT PLARGE_INTEGER PerformanceFrequency OPTIONAL)
{
    LARGE_INTEGER Result;
    ULONG64 Tsc, Frequency;

    /* Make sure it's calibrated */
    ASSERT(HalpCpuClockFrequency.QuadPart != 0);

    if (PerformanceFrequency)
    {
        PerformanceFrequency->QuadPart = HALP_PERFORMANCE_FREQUENCY;
    }

    Frequency = HalpCpuClockFrequency.QuadPart;
    Tsc = __rdtsc();
    Result.QuadPart = (Tsc / Frequency) * HALP_PERFORMANCE_FREQUENCY +
                      ((Tsc % Frequency) * HALP_PERFORMANCE_FREQUENCY) / Frequency;
    return Result;
}
#else
LARGE_INTEGER
NTAPI
KeQueryPerformanceCounter(
    OUT PLARGE_INTEGER PerformanceFrequency OPTIONAL)
{
    LARGE_INTEGER Result;
    ULONG64 Current;
    ULONG CpuNumber;

    /* Make sure it's calibrated */
    ASSERT(HalpCpuClockFrequency.QuadPart != 0);

    /* Does the caller want the frequency? */
    if (PerformanceFrequency)
    {
        /* Return tsc frequency */
        *PerformanceFrequency = HalpCpuClockFrequency;
    }

    Current = __rdtsc();
    CpuNumber = KeGetCurrentProcessorNumber();
    if (CpuNumber < MAXIMUM_PROCESSORS)
        Current += HalpTscDelta[CpuNumber];

    for (;;)
    {
        LONGLONG Last = HalpLastPerformanceCounter;
        if ((LONGLONG)Current <= Last)
        {
            Current = (ULONG64)Last;
            break;
        }

        if (InterlockedCompareExchange64(&HalpLastPerformanceCounter,
                                         (LONGLONG)Current,
                                         Last) == Last)
        {
            break;
        }
    }

    Result.QuadPart = Current;
    return Result;
}
#endif

VOID
NTAPI
KeStallExecutionProcessor(ULONG MicroSeconds)
{
    ULONG64 StartTime, EndTime;

    /* Get the initial time */
    StartTime = __rdtsc();

    /* Calculate the ending time */
#ifndef _M_AMD64
    {
        ULONG Scale = ((PKPCR)__readfsdword(FIELD_OFFSET(KPCR, SelfPcr)))->StallScaleFactor;
        if (Scale == 0) Scale = (ULONG)(HalpCpuClockFrequency.QuadPart / 1000000);
        EndTime = StartTime + (ULONG64)Scale * MicroSeconds;
    }
#else
    EndTime = HalpComputeStallEndTime(StartTime, KeGetPcr()->StallScaleFactor, MicroSeconds);
#endif

    /* Loop until time is elapsed */
    while (__rdtsc() < EndTime);
}

VOID
NTAPI
HalCalibratePerformanceCounter(
    IN volatile PLONG Count,
    IN ULONGLONG NewCount)
{
#ifdef _M_AMD64
    /* The counters already agree: just wait for all the processors to come */
    if (Count != NULL)
    {
        _InterlockedDecrement(Count);
        while (*Count != 0)
        {
            YieldProcessor();
        }
    }
#else
    ULONG_PTR Flags;
    INT CpuInfo[4];
    LONGLONG Last;

    Flags = __readeflags();
    _disable();

    for (;;)
    {
        Last = HalpLastPerformanceCounter;
        if (InterlockedCompareExchange64(&HalpLastPerformanceCounter,
                                         (LONGLONG)NewCount,
                                         Last) == Last)
        {
            break;
        }
    }

    if (Count != NULL)
    {
        _InterlockedDecrement(Count);
        while (*Count != 0)
        {
            YieldProcessor();
        }
    }

    __cpuid(CpuInfo, 0);

    if (KeGetCurrentPrcb()->FeatureBits & KF_RDTSC)
    {
        ULONG64 AfterTsc;
        ULONG CpuNumber = KeGetCurrentProcessorNumber();

        __writemsr(MSR_RDTSC, NewCount);
        AfterTsc = __rdtsc();

        if (CpuNumber < MAXIMUM_PROCESSORS)
        {
            if (NewCount >= 0x100000000ULL && AfterTsc < 0x100000000ULL)
                HalpTscDelta[CpuNumber] = (LONGLONG)(NewCount - AfterTsc);
            else
                HalpTscDelta[CpuNumber] = 0;
        }
    }

    __writeeflags(Flags);
#endif
}

