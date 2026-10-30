/*
 * PROJECT:     ReactOS kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the extended processor state contract of the kernel
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <kmt_test.h>
#include <ndk/ketypes.h>

#define NDEBUG
#include <debug.h>

#if defined(_X86_) || defined(_AMD64_)

/* The tag that the kernel uses for the area where the state of the processor
 * is saved (ntoskrnl/include/internal/tag.h, TAG_XSTATE_SAVE). */
#define KMT_XSTATE_TAG 'sXtS'

/* The tag of the buffer that the test uses to ask for the pool tags. */
#define KMT_POOL_TAG 'tStK'

/* The size of the buffer that the test uses to ask for the pool tags. The
 * pool tracker table of the kernel holds up to 2048 tags, so the buffer has
 * to be big enough for all of them. */
#define KMT_POOL_TAG_BUFFER_SIZE (128 * 1024)

/* The bits of 1.5 and of 1.0 as doubles. The test moves the value of the top
 * of the x87 stack, so the values have to be exact. */
#define KMT_X87_ONE_AND_HALF 0x3FF8000000000000ULL
#define KMT_X87_ONE         0x3FF0000000000000ULL

/**
 * Loads the double that is at the given address into the top of the x87
 * stack.
 *
 * The value is loaded with code in line, so that the compiler does not touch
 * the stack of the FPU: the test has to be sure that the value that it puts
 * there is the one that the kernel saves.
 *
 * @param Value The address of the double.
 */
static __inline__ VOID
KmtLoadX87(
    _In_ PVOID Value)
{
    __asm__ __volatile__ ("fldl (%0)\n\t"
                          : : "r" (Value) : "memory", "st");
}

/**
 * Copies the top of the x87 stack into the given address, as a double.
 *
 * The stack is left as it was: the value is duplicated and the copy is the
 * one that is popped.
 *
 * @param Value The address that receives the double.
 */
static __inline__ VOID
KmtReadX87(
    _Out_ PVOID Value)
{
    __asm__ __volatile__ ("fld %%st(0)\n\t"
                          "fstpl (%0)\n\t"
                          : : "r" (Value) : "memory", "st");
}

/**
 * Replaces the value of the top of the x87 stack with 1.0.
 *
 * The depth of the stack does not change: the new value takes the place of
 * the old one.
 */
static __inline__ VOID
KmtChangeX87(
    VOID)
{
    __asm__ __volatile__ ("fld1\n\t"
                          "fstp %%st(1)\n\t"
                          : : : "memory", "st");
}

/**
 * Removes the value of the top of the x87 stack.
 */
static __inline__ VOID
KmtPopX87(
    VOID)
{
    __asm__ __volatile__ ("fstp %%st(0)\n\t"
                          : : : "memory", "st");
}

/**
 * Tells whether the x87 stack is empty.
 *
 * The test pushes a value in the stack of the FPU and pops it later, so the
 * stack has to have room for it: a stack that is full would raise an
 * exception.
 *
 * @return TRUE if the stack of the FPU is empty.
 */
static __inline__ BOOLEAN
KmtX87StackIsEmpty(
    VOID)
{
    USHORT StatusWord;

    __asm__ __volatile__ ("fnstsw %0"
                          : "=a" (StatusWord));

    /* The three bits of the status word that hold the number of the
     * register on the top of the stack are zero when the stack is empty. */
    return (StatusWord & 0x3800) == 0;
}

/**
 * Counts the allocations of the pool that are still alive with the tag of the
 * area of the extended processor state.
 *
 * @return The number of allocations that are alive, or (ULONG)-1 if the pool
 *         could not tell.
 */
static
ULONG
KmtCountXStateAllocations(
    VOID)
{
    PSYSTEM_POOLTAG_INFORMATION Information;
    PSYSTEM_POOLTAG Tag;
    ULONG Count;
    ULONG Index;
    ULONG ReturnLength;
    NTSTATUS Status;

    Information = ExAllocatePoolWithTag(NonPagedPool,
                                        KMT_POOL_TAG_BUFFER_SIZE,
                                        KMT_POOL_TAG);
    if (Information == NULL)
    {
        return (ULONG)-1;
    }

    ReturnLength = 0;
    Status = ZwQuerySystemInformation(SystemPoolTagInformation,
                                       Information,
                                       KMT_POOL_TAG_BUFFER_SIZE,
                                       &ReturnLength);
    if (!NT_SUCCESS(Status))
    {
        ExFreePoolWithTag(Information, KMT_POOL_TAG);
        return (ULONG)-1;
    }

    /* The tag of the area of the state only appears in the table when there
     * is an allocation with it, so a tag that is not there means that there
     * is nothing alive. */
    Count = 0;
    Tag = Information->TagInfo;

    for (Index = 0; Index < Information->Count; Index++)
    {
        if (Tag->TagUlong == KMT_XSTATE_TAG)
        {
            Count = Tag->NonPagedAllocs - Tag->NonPagedFrees;
            break;
        }

        Tag++;
    }

    ExFreePoolWithTag(Information, KMT_POOL_TAG);

    return Count;
}

/**
 * Checks that a save of the extended state is rejected without an exception.
 *
 * The context that the call receives is a real one, so that the rejection
 * comes from the mask and not from the pointer.
 *
 * @param Mask The mask of the features that the caller asks for.
 * @param ExpectedStatus The status that the kernel has to report.
 */
static
VOID
KmtCheckRejected(
    _In_ ULONG64 Mask,
    _In_ NTSTATUS ExpectedStatus)
{
    XSTATE_SAVE XStateSave;
    NTSTATUS Status;
    NTSTATUS SehStatus;

    RtlZeroMemory(&XStateSave, sizeof(XStateSave));

    Status = STATUS_SUCCESS;
    SehStatus = STATUS_SUCCESS;

    _SEH2_TRY
    {
        Status = KeSaveExtendedProcessorState(Mask, &XStateSave);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        SehStatus = _SEH2_GetExceptionCode();
    }
    _SEH2_END;

    ok_eq_hex(SehStatus, STATUS_SUCCESS);
    ok_eq_hex(Status, ExpectedStatus);

    /* A save that was rejected does not leave anything behind: the context
     * is left in the state that the restore recognizes as "there is nothing
     * to restore". */
    ok_eq_hex64(XStateSave.XStateContext.Mask, 0);
    ok(XStateSave.XStateContext.Area == NULL,
       "The area of a state that was not saved is not null\n");
    ok(XStateSave.XStateContext.Buffer == NULL,
       "The buffer of a state that was not saved is not null\n");
}

/**
 * Checks that a save without a place to save it to is rejected without an
 * exception.
 *
 * The check of the pointer comes before the check of the mask, so a null
 * pointer is rejected even with a mask of zero.
 *
 * @param Mask The mask of the features that the caller asks for.
 */
static
VOID
KmtCheckNullRejected(
    _In_ ULONG64 Mask)
{
    NTSTATUS Status;
    NTSTATUS SehStatus;

    Status = STATUS_SUCCESS;
    SehStatus = STATUS_SUCCESS;

    _SEH2_TRY
    {
        Status = KeSaveExtendedProcessorState(Mask, NULL);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        SehStatus = _SEH2_GetExceptionCode();
    }
    _SEH2_END;

    ok_eq_hex(SehStatus, STATUS_SUCCESS);
    ok_eq_hex(Status, STATUS_INVALID_PARAMETER);
}

NTSTATUS
TestEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PCUNICODE_STRING RegistryPath,
    _Out_ PCWSTR *DeviceName,
    _Inout_ INT *Flags)
{
    XSTATE_SAVE XStateSave;
    volatile ULONG64 Original;
    volatile ULONG64 ReadBack;
    ULONG AllocationsBefore;
    ULONG AllocationsAfter;
    NTSTATUS Status;

    PAGED_CODE();

    UNREFERENCED_PARAMETER(DriverObject);
    UNREFERENCED_PARAMETER(RegistryPath);
    UNREFERENCED_PARAMETER(Flags);

    *DeviceName = L"KeExtendedProcessorState";

    /* A save without a place to save it to is rejected, and the
     * rejection does not raise an exception. The check of the pointer comes
     * before the check of the mask, so a null pointer is rejected even with
     * a mask of zero. */
    KmtCheckNullRejected(XSTATE_MASK_LEGACY);
    KmtCheckNullRejected(0);

    /* The features that are not legacy cannot be saved by this kernel, and
     * the rejection does not raise an exception either. */
    KmtCheckRejected(XSTATE_MASK_AVX, STATUS_NOT_SUPPORTED);
    KmtCheckRejected(XSTATE_MASK_AVX512, STATUS_NOT_SUPPORTED);
    KmtCheckRejected(XSTATE_MASK_LEGACY | XSTATE_MASK_AVX, STATUS_NOT_SUPPORTED);

    /* A mask of zero means that there is no state to save, so the call
     * succeeds and the context is left in a state that the restore
     * recognizes as "there is nothing to restore". */
    RtlZeroMemory(&XStateSave, sizeof(XStateSave));

    Status = KeSaveExtendedProcessorState(0, &XStateSave);
    ok_eq_hex(Status, STATUS_SUCCESS);
    ok_eq_hex64(XStateSave.XStateContext.Mask, 0);
    ok_eq_int((INT)XStateSave.XStateContext.Length, 0);
    ok(XStateSave.XStateContext.Area == NULL,
       "The area of a state that was not saved is not null\n");
    ok(XStateSave.XStateContext.Buffer == NULL,
       "The buffer of a state that was not saved is not null\n");

    /* And restoring that context does nothing at all. */
    KeRestoreExtendedProcessorState(&XStateSave);
    ok_eq_hex64(XStateSave.XStateContext.Mask, 0);
    ok(XStateSave.XStateContext.Area == NULL,
       "The area of a state that was not restored is not null\n");

    /* A restore without a context does nothing, and it does not break
     * anything either. */
    KeRestoreExtendedProcessorState(NULL);
    ok(TRUE, "The restore of a null context did not break anything\n");

    /* A context that this kernel did not save is left alone: there is
     * nothing to restore with FXRSTOR. */
    RtlZeroMemory(&XStateSave, sizeof(XStateSave));
    XStateSave.XStateContext.Mask = XSTATE_MASK_AVX;
    XStateSave.XStateContext.Area = (PXSAVE_AREA)(ULONG_PTR)0x1000;
    XStateSave.XStateContext.Buffer = (PVOID)(ULONG_PTR)0x1000;

    KeRestoreExtendedProcessorState(&XStateSave);
    ok_eq_hex64(XStateSave.XStateContext.Mask, XSTATE_MASK_AVX);
    ok(XStateSave.XStateContext.Area == (PXSAVE_AREA)(ULONG_PTR)0x1000,
        "The area of a context that is not legacy was touched\n");

    /* The number of allocations of the area of the state before anything is
     * saved. */
    AllocationsBefore = KmtCountXStateAllocations();

    /* The legacy state is saved. */
    RtlZeroMemory(&XStateSave, sizeof(XStateSave));

    Status = KeSaveExtendedProcessorState(XSTATE_MASK_LEGACY, &XStateSave);

    if (!skip(Status != STATUS_NOT_SUPPORTED,
              "The processor of this machine has no FPU\n"))
    {
        ok_eq_hex(Status, STATUS_SUCCESS);
        ok_eq_hex64(XStateSave.XStateContext.Mask, XSTATE_MASK_LEGACY);
        ok(XStateSave.XStateContext.Length != 0,
           "The length of the state that was saved is zero\n");
        ok(XStateSave.XStateContext.Area != NULL,
           "The area of the state that was saved is null\n");
        ok(XStateSave.XStateContext.Buffer != NULL,
           "The buffer of the state that was saved is null\n");
        ok(((ULONG_PTR)XStateSave.XStateContext.Area % 16) == 0,
           "The area of the state that was saved is not aligned to 16 bytes\n");
        ok_eq_tag(KmtGetPoolTag(XStateSave.XStateContext.Buffer), KMT_XSTATE_TAG);

        /* The save took an allocation of the pool. */
        AllocationsAfter = KmtCountXStateAllocations();
        if (!skip((AllocationsBefore != (ULONG)-1) && (AllocationsAfter != (ULONG)-1),
                  "The pool did not report the tags of its allocations\n"))
        {
            ok_eq_ulong(AllocationsAfter, AllocationsBefore + 1);
        }

        /* The first area is released before the round trip, so that the
         * round trip can save again into the same context without leaving
         * the first area behind. */
        KeRestoreExtendedProcessorState(&XStateSave);

        AllocationsAfter = KmtCountXStateAllocations();
        if (!skip((AllocationsBefore != (ULONG)-1) && (AllocationsAfter != (ULONG)-1),
                  "The pool did not report the tags of its allocations\n"))
        {
            ok_eq_ulong(AllocationsAfter, AllocationsBefore);
        }

        /* The round trip: the value of the processor comes back. The value
         * of the top of the x87 stack is put there with code in line, so
         * that the compiler does not touch it. */
        if (!skip(KmtX87StackIsEmpty(),
                  "The stack of the FPU is not empty\n"))
        {
            Original = KMT_X87_ONE_AND_HALF;
            ReadBack = 0;

            KmtLoadX87((PVOID)&Original);

            /* The state that is saved has to be the one that is in the
             * processor. */
            Status = KeSaveExtendedProcessorState(XSTATE_MASK_LEGACY, &XStateSave);
            ok_eq_hex(Status, STATUS_SUCCESS);

            /* The value of the processor is changed, and the change has to be
             * visible, so that the round trip is not empty. */
            KmtChangeX87();
            KmtReadX87((PVOID)&ReadBack);
            ok_eq_hex64(ReadBack, KMT_X87_ONE);

            /* And now the state is restored: the original value has to come
             * back. */
            KeRestoreExtendedProcessorState(&XStateSave);
            KmtReadX87((PVOID)&ReadBack);
            ok_eq_hex64(ReadBack, KMT_X87_ONE_AND_HALF);

            /* The x87 stack is left as it was before the test. */
            KmtPopX87();
        }

        /* The restore released the area that the save reserved. */
        AllocationsAfter = KmtCountXStateAllocations();
        if (!skip((AllocationsBefore != (ULONG)-1) && (AllocationsAfter != (ULONG)-1),
                  "The pool did not report the tags of its allocations\n"))
        {
            ok_eq_ulong(AllocationsAfter, AllocationsBefore);
        }

        /* And the context is cleared, so that a second restore does not
         * release the area twice. */
        ok_eq_hex64(XStateSave.XStateContext.Mask, 0);
        ok(XStateSave.XStateContext.Area == NULL,
           "The area of a state that was restored is not null\n");
        ok(XStateSave.XStateContext.Buffer == NULL,
           "The buffer of a state that was restored is not null\n");

        KeRestoreExtendedProcessorState(&XStateSave);

        AllocationsAfter = KmtCountXStateAllocations();
        if (!skip((AllocationsBefore != (ULONG)-1) && (AllocationsAfter != (ULONG)-1),
                  "The pool did not report the tags of its allocations\n"))
        {
            ok_eq_ulong(AllocationsAfter, AllocationsBefore);
        }
    }

    return STATUS_SUCCESS;
}
#else /* defined(_X86_) || defined(_AMD64_) */

/* The architectures that this kernel does not implement yet have no extended
 * state at all, so there is nothing to check. */
NTSTATUS
TestEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PCUNICODE_STRING RegistryPath,
    _Out_ PCWSTR *DeviceName,
    _Inout_ INT *Flags)
{
    UNREFERENCED_PARAMETER(DriverObject);
    UNREFERENCED_PARAMETER(RegistryPath);
    UNREFERENCED_PARAMETER(Flags);

    *DeviceName = L"KeExtendedProcessorState";

    skip(FALSE, "This architecture has no extended processor state\n");

    return STATUS_SUCCESS;
}

#endif /* defined(_X86_) || defined(_AMD64_) */

VOID
TestUnload(
    _In_ PDRIVER_OBJECT DriverObject)
{
    PAGED_CODE();

    UNREFERENCED_PARAMETER(DriverObject);
}
