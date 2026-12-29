/*
 * PROJECT:     ReactOS Kernel
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Architecture specific source file to hold multiprocessor functions
 * COPYRIGHT:   Copyright 2023 Justin Miller <justin.miller@reactos.org>
 *              Copyright 2026 Ahmed ARIF <arif.ing@outlook.com> (from LiberNT)
 */

/* INCLUDES *****************************************************************/

#include <ntoskrnl.h>

#define NDEBUG
#include <debug.h>

/* A processor that has not started after 5 s does not start */
#define AP_START_WAIT_TIME (5 * 10000000LL)

typedef struct _APINFO
{
    DECLSPEC_ALIGN(PAGE_SIZE) KIDTENTRY64 Idt[256];
    DECLSPEC_ALIGN(PAGE_SIZE) KGDTENTRY64 Gdt[128];
    DECLSPEC_ALIGN(16) UCHAR DoubleFaultStack[DOUBLE_FAULT_STACK_SIZE];
    DECLSPEC_ALIGN(16) UCHAR NmiStack[DOUBLE_FAULT_STACK_SIZE];
    DECLSPEC_ALIGN(64) KIPCR Pcr;
    DECLSPEC_ALIGN(16) ETHREAD Thread;
    DECLSPEC_ALIGN(16) KTSS64 Tss;
} APINFO, *PAPINFO;

/* FUNCTIONS *****************************************************************/

CODE_SEG("INIT")
VOID
NTAPI
KeStartAllProcessors(VOID)
{
    PVOID KernelStack, DpcStack;
    PAPINFO ApInfo;
    PKPROCESSOR_STATE ProcessorState;
    KDESCRIPTOR Gdtr, Idtr;
    ULONG MaximumProcessors, ProcessorCount;
    ULONGLONG StartTime;

    MaximumProcessors = min(KeMaximumProcessors, MAXIMUM_PROCESSORS);

    /* Limit the number of processors we can start at run-time */
    if (KeNumprocSpecified)
        MaximumProcessors = min(MaximumProcessors, KeNumprocSpecified);

    /* Limit also the number of processors we can start during boot-time */
    if (KeBootprocSpecified)
        MaximumProcessors = min(MaximumProcessors, KeBootprocSpecified);

    /* Start at 1, the boot processor is already running */
    for (ProcessorCount = 1; ProcessorCount < MaximumProcessors; ProcessorCount++)
    {
        KernelStack = NULL;
        DpcStack = NULL;

        /* An allocation of more than one page is page aligned */
        ApInfo = ExAllocatePoolZero(NonPagedPool, sizeof(*ApInfo), TAG_KERNEL);
        if (!ApInfo)
            break;
        ASSERT(ALIGN_DOWN_POINTER_BY(ApInfo, PAGE_SIZE) == ApInfo);

        KernelStack = MmCreateKernelStack(FALSE, 0);
        DpcStack = MmCreateKernelStack(FALSE, 0);
        if (!KernelStack || !DpcStack)
            goto NotStarted;

        /* Clone the descriptor tables of the boot processor */
        __sgdt(&Gdtr.Limit);
        __sidt(&Idtr.Limit);
        ASSERT(Gdtr.Limit < sizeof(ApInfo->Gdt));
        ASSERT(Idtr.Limit < sizeof(ApInfo->Idt));
        RtlCopyMemory(ApInfo->Gdt, Gdtr.Base, Gdtr.Limit + 1);
        RtlCopyMemory(ApInfo->Idt, Idtr.Base, Idtr.Limit + 1);

        /* Initialize the PCR, the TSS and its descriptor */
        KiInitializeProcessorBootStructures(ProcessorCount,
                                            &ApInfo->Pcr,
                                            ApInfo->Gdt,
                                            ApInfo->Idt,
                                            &ApInfo->Tss,
                                            &ApInfo->Thread.Tcb,
                                            KernelStack,
                                            DpcStack,
                                            &ApInfo->DoubleFaultStack[DOUBLE_FAULT_STACK_SIZE],
                                            &ApInfo->NmiStack[DOUBLE_FAULT_STACK_SIZE]);

        /* The state that the processor loads once it is in long mode */
        ProcessorState = &ApInfo->Pcr.Prcb.ProcessorState;
        RtlZeroMemory(ProcessorState, sizeof(*ProcessorState));

        ProcessorState->SpecialRegisters.Cr0 = __readcr0();
        ProcessorState->SpecialRegisters.Cr3 = __readcr3();
        ProcessorState->SpecialRegisters.Cr4 = __readcr4();

        ProcessorState->SpecialRegisters.Gdtr.Base = ApInfo->Gdt;
        ProcessorState->SpecialRegisters.Gdtr.Limit = sizeof(ApInfo->Gdt) - 1;
        ProcessorState->SpecialRegisters.Idtr.Base = ApInfo->Idt;
        ProcessorState->SpecialRegisters.Idtr.Limit = sizeof(ApInfo->Idt) - 1;
        ProcessorState->SpecialRegisters.Tr = KGDT64_SYS_TSS;

        ProcessorState->ContextFrame.SegCs = KGDT64_R0_CODE;
        ProcessorState->ContextFrame.SegDs = KGDT64_R0_DATA;
        ProcessorState->ContextFrame.SegEs = KGDT64_R0_DATA;
        ProcessorState->ContextFrame.SegSs = KGDT64_R0_DATA;

        /* Home space and return address of KiSystemStartup */
        ProcessorState->ContextFrame.Rsp = ALIGN_DOWN_BY((ULONG64)KernelStack, 16) - 5 * sizeof(ULONG64);
        ProcessorState->ContextFrame.Rip = (ULONG64)KiSystemStartup;
        ProcessorState->ContextFrame.Rcx = (ULONG64)KeLoaderBlock;
        ProcessorState->ContextFrame.EFlags = __readeflags() & ~EFLAGS_INTERRUPT_MASK;

        /* The new processor takes its data from the loader block */
        KeLoaderBlock->KernelStack = (ULONG_PTR)KernelStack;
        KeLoaderBlock->Prcb = (ULONG_PTR)&ApInfo->Pcr.Prcb;
        KeLoaderBlock->Thread = (ULONG_PTR)&ApInfo->Thread;
        KeMemoryBarrier();

        DPRINT1("KeStartAllProcessors: starting CPU %lu\n", ProcessorCount);
        if (!HalStartNextProcessor(KeLoaderBlock, ProcessorState))
            goto NotStarted;

        /* Wait until it has finished with the loader block and is active */
        StartTime = KeQueryInterruptTime();
        while (*(volatile ULONG_PTR *)&KeLoaderBlock->Prcb != 0)
        {
            if (KeQueryInterruptTime() - StartTime >= AP_START_WAIT_TIME)
            {
                /* It may still wake up: neither its memory nor the loader
                   block can be used for another one */
                KeBugCheckEx(HAL_INITIALIZATION_FAILED,
                             ProcessorCount,
                             (ULONG_PTR)&ApInfo->Pcr.Prcb,
                             0,
                             0);
            }
            YieldProcessor();
        }
    }

    DPRINT1("KeStartAllProcessors: %lu processors running\n", ProcessorCount);
    return;

NotStarted:
    KeLoaderBlock->Prcb = 0;
    if (DpcStack)
        MmDeleteKernelStack(DpcStack, FALSE);
    if (KernelStack)
        MmDeleteKernelStack(KernelStack, FALSE);
    ExFreePoolWithTag(ApInfo, TAG_KERNEL);
    DPRINT1("KeStartAllProcessors: %lu processors running\n", ProcessorCount);
}
