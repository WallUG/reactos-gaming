/*
 * Static TLS of the DLLs that LoadLibrary brings: every thread of the process
 * needs its block, whoever loads the DLL, and the threads that ended through
 * TerminateThread do not have one any more.
 * GetProcAddress loads a DLL too, when what it finds is a forwarder.
 *   gcc -o tls.exe tls.c      (with its four DLL, see tlsdll.c)
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>

#ifdef _WIN64
#define SUFFIX "64.dll"
#else
#define SUFFIX "32.dll"
#endif

typedef BYTE *(*TLS_BLOCK)(DWORD *zeros);

static int Tests, Failures;
static TLS_BLOCK Block;
static HANDLE Loaded;

#define check(ok, ...) do { int ok_ = !!(ok); Tests++; if (!ok_) Failures++; \
    printf("%s ", ok_ ? "ok   " : "FALLO"); printf(__VA_ARGS__); printf("\n"); fflush(stdout); } while (0)

/* 0 if the block of this thread is a new one, or what is wrong. It is left dirty. */
static DWORD test_block(void)
{
    static const DWORD Template[4] = { 0x11111111, 0x22222222, 0x33333333, 0x44444444 };
    DWORD zeros = 0, i;
    BYTE *block = Block(&zeros);

    if (!block) return 1;
    if (IsBadWritePtr(block, sizeof(Template) + zeros)) return 2;
    if (memcmp(block, Template, sizeof(Template))) return 3;
    for (i = 0; i < zeros; i++)
        if (block[sizeof(Template) + i]) return 4;
    memset(block, 0xCC, sizeof(Template) + zeros);
    return 0;
}

static DWORD WINAPI wait_thread(void *arg)
{
    WaitForSingleObject(Loaded, INFINITE);
    return test_block();
}

static DWORD WINAPI load_thread(void *arg)
{
    HMODULE module = LoadLibraryA("tlsa" SUFFIX);

    if (!module) return 100;
    Block = (TLS_BLOCK)GetProcAddress(module, "TlsBlock");
    return test_block();
}

static DWORD WINAPI new_thread(void *arg)
{
    return test_block();
}

static DWORD WINAPI sleep_thread(void *arg)
{
    Sleep(INFINITE);
    return 0;
}

static DWORD join(HANDLE thread)
{
    DWORD code = 99;

    WaitForSingleObject(thread, 20000);
    GetExitCodeThread(thread, &code);
    CloseHandle(thread);
    return code;
}

int main(void)
{
    HANDLE old[8], thread;
    HMODULE module;
    DWORD code, bad = 0;
    void *dirty[64];
    int i;

    /* Something for the heap to give back */
    for (i = 0; i < 64; i++) memset(dirty[i] = HeapAlloc(GetProcessHeap(), 0, 20016), 0xAA, 20016);
    for (i = 0; i < 64; i++) HeapFree(GetProcessHeap(), 0, dirty[i]);

    Loaded = CreateEventA(NULL, TRUE, FALSE, NULL);
    for (i = 0; i < 8; i++) old[i] = CreateThread(NULL, 0, wait_thread, NULL, 0, NULL);
    Sleep(100);

    code = join(CreateThread(NULL, 0, load_thread, NULL, 0, NULL));
    check(code == 0, "el hilo que carga la DLL (%lu)", code);
    check(Block && (code = test_block()) == 0, "el hilo principal, que no la carga (%lu)", code);
    SetEvent(Loaded);
    for (i = 0; i < 8; i++) if ((code = join(old[i]))) bad = code;
    check(!bad, "los hilos de antes (%lu)", bad);
    for (bad = i = 0; i < 100; i++) if ((code = join(CreateThread(NULL, 0, new_thread, NULL, 0, NULL)))) bad = code;
    check(!bad, "los hilos de despues (%lu)", bad);

    for (i = 0; i < 8; i++)
    {
        thread = CreateThread(NULL, 0, sleep_thread, NULL, 0, NULL);
        Sleep(20);
        TerminateThread(thread, 0);
        WaitForSingleObject(thread, 5000);
        CloseHandle(thread);
    }
    module = LoadLibraryA("tlsb" SUFFIX);
    check(module != NULL, "otra DLL con TLS despues de TerminateThread (error %lu)", module ? 0 : GetLastError());
    if (module)
    {
        Block = (TLS_BLOCK)GetProcAddress(module, "TlsBlock");
        code = test_block();
        check(code == 0, "su bloque (%lu)", code);
        code = join(CreateThread(NULL, 0, new_thread, NULL, 0, NULL));
        check(code == 0, "su bloque en un hilo nuevo (%lu)", code);
    }

    module = LoadLibraryA("tlsf" SUFFIX);
    check(module != NULL, "DLL de reenvios (error %lu)", module ? 0 : GetLastError());
    check(!GetModuleHandleA("tlsc" SUFFIX), "su destino no esta cargado todavia");
    Block = module ? (TLS_BLOCK)GetProcAddress(module, "TlsBlock") : NULL;
    check(Block != NULL, "GetProcAddress de un reenvio (error %lu)", Block ? 0 : GetLastError());
    if (Block)
    {
        code = test_block();
        check(code == 0, "el bloque de la DLL que carga GetProcAddress (%lu)", code);
        code = join(CreateThread(NULL, 0, new_thread, NULL, 0, NULL));
        check(code == 0, "ese bloque en un hilo nuevo (%lu)", code);
    }

    printf("tls: %d pruebas, %d fallos\n", Tests, Failures);
    return Failures != 0;
}
