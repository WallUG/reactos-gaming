/*
 * PROJECT:     ReactOS Gaming NT6
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Exceptions of the processor and debug prints in a 32-bit process under
 *              WoW64 and in a native one
 *
 * The same source is built for i386 (the test) and for amd64 (the reference):
 *   i686-w64-mingw32-gcc -O1 -Wall -D_WIN32_WINNT=0x600 -o wow64exc.exe wow64exc.c
 *   x86_64-w64-mingw32-gcc -O1 -Wall -D_WIN32_WINNT=0x600 -o wow64exc64.exe wow64exc.c
 * The serial port of the VM must show "wow64exc print <32|64> 1234 text" for DbgPrint and
 * for OutputDebugStringA.
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>

#define BITS ((int)sizeof(void *) * 8)

static int failures;

#define check(cond, ...) do { \
    printf("%s ", (cond) ? "ok  " : "FAIL"); printf(__VA_ARGS__); printf("\n"); \
    if (!(cond)) failures++; } while (0)

typedef ULONG (__cdecl *DBGPRINT)(const char *, ...);

static DWORD seen_code, seen_thread;
static ULONG_PTR seen_params[2];
static ULONG seen_count;
static void *seen_address, *resume;
static BOOL armed;

static LONG CALLBACK veh(EXCEPTION_POINTERS *ep)
{
    if (!armed) return EXCEPTION_CONTINUE_SEARCH;
    armed = FALSE;
    seen_thread = GetCurrentThreadId();
    seen_code = ep->ExceptionRecord->ExceptionCode;
    seen_address = ep->ExceptionRecord->ExceptionAddress;
    seen_count = ep->ExceptionRecord->NumberParameters;
    seen_params[0] = seen_count > 0 ? ep->ExceptionRecord->ExceptionInformation[0] : 0;
    seen_params[1] = seen_count > 1 ? ep->ExceptionRecord->ExceptionInformation[1] : 0;
    if (!resume) ExitThread(1234);
#ifdef _WIN64
    ep->ContextRecord->Rip = (ULONG_PTR)resume;
#else
    ep->ContextRecord->Eip = (ULONG_PTR)resume;
#endif
    return EXCEPTION_CONTINUE_EXECUTION;
}

static const struct
{
    const char *name;
    BYTE code[12];
    BYTE size;
    BYTE bits;
    DWORD status;
} tests[] =
{
    { "hlt", { 0xf4 }, 1, 0, STATUS_PRIVILEGED_INSTRUCTION },
    { "cli", { 0xfa }, 1, 0, STATUS_PRIVILEGED_INSTRUCTION },
    { "sti", { 0xfb }, 1, 0, STATUS_PRIVILEGED_INSTRUCTION },
    { "cs hlt", { 0x2e, 0xf4 }, 2, 0, STATUS_PRIVILEGED_INSTRUCTION },
    { "rex hlt", { 0x48, 0xf4 }, 2, 64, STATUS_PRIVILEGED_INSTRUCTION },
    { "in al, 11h", { 0xe4, 0x11 }, 2, 0, STATUS_PRIVILEGED_INSTRUCTION },
    { "in eax, 11h", { 0xe5, 0x11 }, 2, 0, STATUS_PRIVILEGED_INSTRUCTION },
    { "out 11h, al", { 0xe6, 0x11 }, 2, 0, STATUS_PRIVILEGED_INSTRUCTION },
    { "in al, dx", { 0xec }, 1, 0, STATUS_PRIVILEGED_INSTRUCTION },
    { "in eax, dx", { 0xed }, 1, 0, STATUS_PRIVILEGED_INSTRUCTION },
    { "out dx, al", { 0xee }, 1, 0, STATUS_PRIVILEGED_INSTRUCTION },
    { "insb", { 0x6c }, 1, 0, STATUS_PRIVILEGED_INSTRUCTION },
    { "outsd", { 0x6f }, 1, 0, STATUS_PRIVILEGED_INSTRUCTION },
    { "wbinvd", { 0x0f, 0x09 }, 2, 0, STATUS_PRIVILEGED_INSTRUCTION },
    { "mov eax, cr0", { 0x0f, 0x20, 0xc0 }, 3, 0, STATUS_PRIVILEGED_INSTRUCTION },
    { "mov eax, dr0", { 0x0f, 0x21, 0xc0 }, 3, 0, STATUS_PRIVILEGED_INSTRUCTION },
    { "rdmsr", { 0x0f, 0x32 }, 2, 0, STATUS_PRIVILEGED_INSTRUCTION },
    { "mov ax, 1234h; mov es, ax", { 0x66, 0xb8, 0x34, 0x12, 0x8e, 0xc0 }, 6, 32, STATUS_ACCESS_VIOLATION },
    { "mov rax, 8000000000000000h; mov eax, [rax]", { 0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0x80, 0x8b, 0x00 }, 12, 64, STATUS_ACCESS_VIOLATION },
    { "int 3Bh", { 0xcd, 0x3b }, 2, 0, STATUS_ACCESS_VIOLATION },
    { "ud2", { 0x0f, 0x0b }, 2, 0, STATUS_ILLEGAL_INSTRUCTION },
};

static void test_instructions(void)
{
    BYTE *code = VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    unsigned int i;

    for (i = 0; i < sizeof(tests) / sizeof(tests[0]); i++)
    {
        if (tests[i].bits && tests[i].bits != BITS) continue;
        memset(code, 0xc3, 64);
        memcpy(code, tests[i].code, tests[i].size);
        resume = code + 32;
        seen_code = seen_count = 0;
        armed = TRUE;
        ((void (*)(void))code)();
        armed = FALSE;
        if (tests[i].status == STATUS_ACCESS_VIOLATION)
            check(seen_code == tests[i].status && seen_count == 2 && !seen_params[0] && seen_params[1] == ~(ULONG_PTR)0,
                  "%s: %08lx, %lu parameters %p %p", tests[i].name, seen_code, seen_count, (void *)seen_params[0], (void *)seen_params[1]);
        else
            check(seen_code == tests[i].status && seen_count == 0 && seen_address == code,
                  "%s: %08lx at +%d, %lu parameters", tests[i].name, seen_code, (int)((BYTE *)seen_address - code), seen_count);
    }
}

static void test_prints(void)
{
    DBGPRINT print = (DBGPRINT)(ULONG_PTR)GetProcAddress(GetModuleHandleA("ntdll.dll"), "DbgPrint");
    char text[64];
    ULONG status;

    status = print("wow64exc print %d %d %s\n", BITS, 1234, "text");
    check(status == 0, "DbgPrint %08lx", status);
    sprintf(text, "wow64exc print %d %d %s\n", BITS, 1234, "text");
    OutputDebugStringA(text);
    check(1, "OutputDebugStringA");
}

static DWORD WINAPI idle(void *param)
{
    for (;;) Sleep(1000);
}

/* The return to user mode faults: the thread gets the exception, and not the kernel */
static void test_context(void)
{
    static const ULONG_PTR targets[] =
    {
#ifdef _WIN64
        0x8000000000000000ull, 0x0000800000000000ull,
#endif
        0x10, 0x7fff0000
    };
    unsigned int i;

    for (i = 0; i < sizeof(targets) / sizeof(targets[0]); i++)
    {
        CONTEXT *context = VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        DWORD id, code = 0;
        BOOL set;
        HANDLE thread = CreateThread(NULL, 0, idle, NULL, 0, &id);

        Sleep(100);
        SuspendThread(thread);
        context->ContextFlags = CONTEXT_FULL;
        GetThreadContext(thread, context);
#ifdef _WIN64
        context->Rip = targets[i];
#else
        context->Eip = targets[i];
#endif
        resume = NULL;
        seen_code = seen_thread = 0;
        armed = TRUE;
        SetLastError(0);
        set = SetThreadContext(thread, context);
        if (!set)
        {
            armed = FALSE;
            check(0, "SetThreadContext to %p: error %lu", (void *)targets[i], GetLastError());
            TerminateThread(thread, 0);
        }
        ResumeThread(thread);
        if (set)
        {
            DWORD wait = WaitForSingleObject(thread, 5000);

            GetExitCodeThread(thread, &code);
            check(wait == WAIT_OBJECT_0 && code == 1234 && seen_thread == id && seen_code == STATUS_ACCESS_VIOLATION,
                  "thread sent to %p: exit code %lu, exception %08lx", (void *)targets[i], code, seen_code);
            armed = FALSE;
        }
        CloseHandle(thread);
        VirtualFree(context, 0, MEM_RELEASE);
    }
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    printf("wow64exc: start (sizeof(void*)=%u)\n", (unsigned)sizeof(void *));
    AddVectoredExceptionHandler(1, veh);
    test_instructions();
    test_prints();
    test_context();
    printf("wow64exc: done, %d failure(s)\n", failures);
    return failures != 0;
}
