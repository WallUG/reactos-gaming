
#pragma once

struct _SEH$$_EXCEPTION_RECORD
{
    unsigned long ExceptionCode;
    unsigned long ExceptionFlags;
    struct _EXCEPTION_RECORD *ExceptionRecord;
    void* ExceptionAddress;
    unsigned long NumberParameters;
    unsigned long long ExceptionInformation[15];
};

struct _SEH$$_EXCEPTION_POINTERS
{
    struct _SEH$$_EXCEPTION_RECORD *ExceptionRecord;
    struct _CONTEXT *ContextRecord;
};

/* Declare our global trampoline function for filter and unwinder */
__asm__(
    ".p2align 4, 0x90\n"
    ".seh_proc __seh2_global_filter_func\n"
    "__seh2_global_filter_func:\n"
    /* r8 is rbp - frame-offset. Calculate the negative frame-offset */
    "\tsub %rbp, %rax\n"
    /* Save all callee-saved registers that the funclet may clobber */
    "\tpush %rbp\n"
    "\t.seh_pushreg %rbp\n"
    "\tpush %rbx\n"
    "\t.seh_pushreg %rbx\n"
    "\tpush %rdi\n"
    "\t.seh_pushreg %rdi\n"
    "\tpush %rsi\n"
    "\t.seh_pushreg %rsi\n"
    "\tpush %r12\n"
    "\t.seh_pushreg %r12\n"
    "\tpush %r13\n"
    "\t.seh_pushreg %r13\n"
    "\tpush %r14\n"
    "\t.seh_pushreg %r14\n"
    "\tpush %r15\n"
    "\t.seh_pushreg %r15\n"
    /* The funclet passes its stack arguments here, room for 32 in total */
    "\tsub $264, %rsp\n"
    "\t.seh_stackalloc 264\n"
    "\t.seh_endprologue\n"
    /* rdx is the original stack pointer, fix it up to be the frame pointer */
    "\tsub %rax, %rdx\n"
    /* Restore frame pointer. */
    "\tmov %rdx, %rbp\n"
    /* Actually execute the filter funclet */
    "\tjmp *%r8\n"
    "__seh2_global_filter_func_exit:\n"
    "\t.p2align 4\n"
    "\tadd $264, %rsp\n"
    "\tpop %r15\n"
    "\tpop %r14\n"
    "\tpop %r13\n"
    "\tpop %r12\n"
    "\tpop %rsi\n"
    "\tpop %rdi\n"
    "\tpop %rbx\n"
    "\tpop %rbp\n"
    "\tret\n"
    "\t.seh_endproc");

#define STRINGIFY(a) #a
#define EMIT_PRAGMA_(params) \
    _Pragma( STRINGIFY(params) )
#define EMIT_PRAGMA(type,line) \
    EMIT_PRAGMA_(REACTOS seh(type,line))

/*
 * What a filter, a handler or a finally funclet cannot rely on when it is
 * entered: every register but the stack and frame pointers. It is the clobber
 * list of the asm goto that leads to them, so that whatever they read is in the
 * frame before the tried code starts, and so that GCC has nothing left to copy
 * on the way to their labels. Such copies would run in the filter before the
 * trampoline loads the frame pointer, over the stack of the dispatcher.
 * The nonvolatile XMM registers are left out: the unwinder restores them, and
 * listing them would make every function with a SEH block save all ten of them.
 */
#ifdef __SSE__
#define _SEH2$_VOLATILE_XMM                                                         \
    , "%xmm0", "%xmm1", "%xmm2", "%xmm3", "%xmm4", "%xmm5"
#else
#define _SEH2$_VOLATILE_XMM
#endif

#define _SEH2$_CLOBBER_ALL                                                          \
    "memory", "%rax", "%rbx", "%rcx", "%rdx", "%rdi", "%rsi",                       \
    "%r8", "%r9", "%r10", "%r11", "%r12", "%r13", "%r14", "%r15"                    \
    _SEH2$_VOLATILE_XMM

/*
 * The unwinder looks up a frame by its return address, which is the one of the
 * instruction that follows the call. The tried code starts and ends with a nop:
 * the range begins after the first one, so that a call right before the tried
 * code is not taken for a part of it, and it includes the second one, so that
 * the last call of the tried code is.
 */
#define _SEH3$_EMIT_DEFS_AND_PRAGMA__(Line, Type)                                   \
    /* Emit assembler constants with line number to be individual */                \
    __asm__ __volatile__ goto ("\n"                                                 \
        "\t__seh2$$begin_try__" #Line "=%l0 + 1\n" /* Begin of tried code */        \
        "\t__seh2$$end_try__" #Line "=%l1 + 1\n" /* End of tried code */            \
        "\t__seh2$$filter__" #Line "=%l2\n" /* Filter function */                   \
        "\t__seh2$$begin_except__" #Line "=%l3\n" /* Called on except */            \
        "\tnop\n" /* The byte that the tried code ends with */                     \
            : /* No output */                                                       \
            : /* No input */                                                        \
            : _SEH2$_CLOBBER_ALL                                                    \
            : __seh2$$begin_try__,                                                  \
              __seh2$$end_try__,                                                    \
              __seh2$$filter__,                                                     \
              __seh2$$begin_except__);                                              \
    /* Call our home-made pragma */                                                 \
    EMIT_PRAGMA(Type,Line)

#define _SEH3$_EMIT_DEFS_AND_PRAGMA_(Line, Type) _SEH3$_EMIT_DEFS_AND_PRAGMA__(Line, Type)
#define _SEH3$_EMIT_DEFS_AND_PRAGMA(Type) _SEH3$_EMIT_DEFS_AND_PRAGMA_(__LINE__, Type)

#define _SEH2_TRY                                                                   \
{                                                                                   \
    __label__ __seh2$$filter__;                                                     \
    __label__ __seh2$$begin_except__;                                               \
    __label__ __seh2$$begin_try__;                                                  \
    __label__ __seh2$$end_try__;                                                    \
    __label__ __seh2$$exits__;                                                      \
    /*                                                                              \
     * We close the current SEH block for this function and install our own.        \
     * At this point GCC emitted its prologue, and if it saves more                 \
     * registers, the relevant instruction will be valid for our scope as well.     \
     * We also count the number of try blocks at assembly level                     \
     * to properly set the handler data when we're done.                            \
     */                                                                             \
    void* __seh2$$stack_pointer__ __MINGW_ATTRIB_UNUSED;                            \
    __asm__ __volatile__("movq %%rsp, %0" : "=m"(__seh2$$stack_pointer__));         \
__seh2$$begin_try__:                                                                \
    {                                                                               \
        __label__ __seh2$$leave_scope__;                                            \
        /*                                                                          \
         * Tell GCC that the end of the tried code can be reached from its start.   \
         * Otherwise it drops the handler when the tried code never returns, and    \
         * it drops the initial value of the variables that the tried code assigns, \
         * even when the handler reads them.                                        \
         * The memory clobber keeps its loads and stores from being moved up.       \
         */                                                                         \
        __asm__ __volatile__ goto("nop" : : : "memory" : __seh2$$leave_scope__);

#define _SEH2_EXCEPT(...)                                                                       \
__seh2$$leave_scope__: __MINGW_ATTRIB_UNUSED;                                                   \
    }                                                                                           \
__seh2$$end_try__:(void)0;                                                                      \
    /* Call our home-made pragma */                                                             \
    _SEH3$_EMIT_DEFS_AND_PRAGMA(__seh$$except);                                                 \
    if (0)                                                                                      \
    {                                                                                           \
        __label__ __seh2$$leave_scope__;                                                        \
        /* Written by the filter and read by the handler: it must stay in the frame */          \
        volatile long __MINGW_ATTRIB_UNUSED __seh2$$exception_code__;                           \
        /* Add our handlers to the list */                                                      \
        if (0)                                                                                  \
        {                                                                                       \
            /* Jump to the global filter. Tell it where the filter funclet lies */              \
            __label__ __seh2$$filter_funclet__;                                                 \
            __seh2$$filter__:                                                                   \
            __asm__ __volatile__ goto(                                                          \
                "\tleaq %l1(%%rip), %%r8\n"                                                     \
                "\tjmp __seh2_global_filter_func\n"                                             \
                : /* No output */                                                               \
                : "a"(__builtin_frame_address(0))                                               \
                : "%r8"                                                                         \
                : __seh2$$filter_funclet__);                                                    \
            /* Actually declare our filter funclet */                                           \
            struct _SEH$$_EXCEPTION_POINTERS* __seh2$$exception_ptr__;                                \
            __seh2$$filter_funclet__:                                                           \
            /* At this point, the compiler can't count on any register being valid */           \
            __asm__ __volatile__(""                                                             \
                : "=c"(__seh2$$exception_ptr__) /* First argument of the filter function */     \
                : /* No input */                                                                \
                : /* Everything */                                                              \
                "%rax", "%rbx","%rdx", "%rdi", "%rsi",                                          \
                "%r8", "%r9", "%r10", "%r11", "%r12", "%r13", "%r14", "%r15");                  \
            /* Save exception code */                                                           \
            __seh2$$exception_code__ = __seh2$$exception_ptr__->ExceptionRecord->ExceptionCode; \
            /* Actually evaluate our filter and return via eax */                               \
            long __seh2$$filter_funclet_ret = ((__VA_ARGS__));                                  \
            /* Go back to the global filter function with result in eax */                      \
            __asm__ __volatile__("jmp __seh2_global_filter_func_exit"                           \
                : /* No output */                                                               \
                : "a"(__seh2$$filter_funclet_ret));                                             \
        }                                                                                       \
        /* Protect us from emitting instructions to jump back to the filter function */         \
        enum                                                                                    \
        {                                                                                       \
            __seh2$$funclet__ = 0,                                                              \
            __seh2$$abnormal_termination__ = 0                                                  \
        };                                                                                      \
        __seh2$$begin_except__:                                                                 \
        /*                                                                                      \
         * A filter or a finally funclet runs below the frame of its function, on the stack     \
         * of the dispatcher. If it raises an exception that this handler takes, the unwinder   \
         * comes here with that stack pointer, and the epilogue would return to garbage.        \
         */                                                                                     \
        __asm__ __volatile__("movq %0, %%rsp" : : "m"(__seh2$$stack_pointer__));

#define _SEH2_FINALLY                                                                       \
__seh2$$leave_scope__: __MINGW_ATTRIB_UNUSED;                                               \
    }                                                                                       \
__seh2$$end_try__:                                                                          \
__seh2$$begin_except__: __MINGW_ATTRIB_UNUSED;                                              \
    /* Call our home-made pragma */                                                         \
    _SEH3$_EMIT_DEFS_AND_PRAGMA(__seh$$finally);                                            \
    if (1)                                                                                  \
    {                                                                                       \
        __label__ __seh2$$finally__;                                                        \
        __label__ __seh2$$begin_finally__;                                                  \
        __label__ __seh2$$leave_scope__;                                                    \
        __asm__ __volatile__ goto("" : : : : __seh2$$finally__);                            \
        int __seh2$$funclet__;                                                              \
        int __seh2$$abnormal_termination__;                                                 \
        if (0)                                                                              \
        {                                                                                   \
            /* Jump to the global trampoline. Tell it where the unwind code really lies */  \
            __seh2$$filter__: __MINGW_ATTRIB_UNUSED;                                        \
            __seh2$$finally__: __MINGW_ATTRIB_UNUSED;                                       \
            __asm__ __volatile__ goto(                                                      \
                "\t\n"                                                                      \
                "\tleaq %l1(%%rip), %%r8\n"                                                 \
                "\tjmp __seh2_global_filter_func\n"                                         \
                : /* No output */                                                           \
                : "a"(__builtin_frame_address(0))                                           \
                : "%r8"                                                                     \
                : __seh2$$begin_finally__);                                                 \
        }                                                                                   \
                                                                                            \
        /* Zero-out rcx to indicate normal termination */                                   \
        __asm__ __volatile__("xor %%rcx, %%rcx"                                             \
            : /* No output */                                                               \
            : /* No input */                                                                \
            : /* Everything - We might come from __C_specific_handler here */               \
            "%rax", "%rbx", "%rcx", "%rdx", "%rdi", "%rsi",                                 \
            "%r8", "%r9", "%r10", "%r11", "%r12", "%r13", "%r14", "%r15");                  \
        /* Actually declare our finally funclet */                                          \
        __seh2$$begin_finally__:                                                            \
        __asm__ __volatile__(""                                                             \
            : "=c" (__seh2$$funclet__));                                                    \
        /* Our plugin adds here whether the tried code was left with a jump */              \
        __seh2$$abnormal_termination__ = __seh2$$funclet__;

#define _SEH2_END                                                                   \
        __seh2$$leave_scope__: __MINGW_ATTRIB_UNUSED;                               \
        if (__seh2$$funclet__)                                                      \
        {                                                                           \
            __asm__("jmp __seh2_global_filter_func_exit");                          \
        }                                                                           \
    }                                                                               \
    /* Our plugin resumes here the jumps that left the tried code */                \
    __seh2$$exits__: __MINGW_ATTRIB_UNUSED;                                         \
}

#define _SEH2_GetExceptionInformation() ((struct _EXCEPTION_POINTERS*)__seh2$$exception_ptr__)
#define _SEH2_GetExceptionCode() __seh2$$exception_code__
#define _SEH2_AbnormalTermination() __seh2$$abnormal_termination__
#define _SEH2_LEAVE goto __seh2$$leave_scope__
#define _SEH2_YIELD(__stmt) __stmt
#define _SEH2_VOLATILE volatile

#undef __try // undef from GCC's stl
#define __try _SEH2_TRY
#define __except _SEH2_EXCEPT
#define __finally _SEH2_FINALLY
#define __endtry _SEH2_END
#define __leave goto __seh2$$leave_scope__
#define _exception_info() ((struct _EXCEPTION_POINTERS*)__seh2$$exception_ptr__)
#define _exception_code() __seh2$$exception_code__
#define _abnormal_termination() __seh2$$abnormal_termination__
