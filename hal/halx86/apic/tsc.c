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
#define NDEBUG
#include <debug.h>

LARGE_INTEGER HalpCpuClockFrequency = {{INITIAL_STALL_COUNT * 1000000}};
static volatile LONGLONG HalpLastPerformanceCounter = 0;
static LONGLONG HalpTscDelta[MAXIMUM_PROCESSORS];

UCHAR TscCalibrationPhase;
ULONG64 TscCalibrationArray[NUM_SAMPLES];

#define RTC_MODE 6 /* Mode 6 is 1024 Hz */
#define SAMPLE_FREQUENCY ((32768 << 1) >> RTC_MODE)

/* PRIVATE FUNCTIONS *********************************************************/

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

    /* Check if the CPU supports RDTSC */
    if (!(KeGetCurrentPrcb()->FeatureBits & KF_RDTSC))
    {
        KeBugCheck(HAL_INITIALIZATION_FAILED);
    }

     /* Save flags and disable interrupts */
    Flags = __readeflags();
    _disable();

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

    /* Reset TSC value to 0 */
    __writemsr(MSR_RDTSC, 0);
    HalpLastPerformanceCounter = 0;
    RtlZeroMemory(HalpTscDelta, sizeof(HalpTscDelta));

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

#ifndef _M_AMD64
    ((PKPCR)__readfsdword(FIELD_OFFSET(KPCR, SelfPcr)))->StallScaleFactor =
        (ULONG)(HalpCpuClockFrequency.QuadPart / 1000000);
#else
    KeGetPcr()->StallScaleFactor = (ULONG)(HalpCpuClockFrequency.QuadPart / 1000000);
#endif
}

/* PUBLIC FUNCTIONS ***********************************************************/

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
    EndTime = StartTime + KeGetPcr()->StallScaleFactor * MicroSeconds;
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
}

