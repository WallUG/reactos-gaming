/*
 * PROJECT:     ReactOS NT6 regression tools
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Redireccion de System32 en WoW64: apagarla, encenderla y cargar DLL sin ella
 *
 * Compilar: i686-w64-mingw32-gcc -O2 -Wall wow64redir.c -o wow64redir.exe
 */
#define _WIN32_WINNT 0x0600
#include <windows.h>
#include <winternl.h>
#include <stdio.h>
#include <string.h>

static BOOL (WINAPI *pDisable)(PVOID *);
static BOOL (WINAPI *pRevert)(PVOID);
static BOOLEAN (WINAPI *pEnable)(BOOLEAN);
static BOOL (WINAPI *pIsWow64)(HANDLE, PBOOL);
static NTSTATUS (NTAPI *pRtlEnable)(BOOLEAN);
static NTSTATUS (NTAPI *pRtlEnableEx)(PVOID, PVOID *);
static char Windows[MAX_PATH];
static int Tests, Failures;

#define check(c, ...) do { Tests++; if (!(c)) { Failures++; \
    printf("FALLO linea %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* La maquina de un modulo tal y como la ve este hilo, 0 si no esta */
static unsigned Machine(const char *Name)
{
    char Path[MAX_PATH];
    BYTE Data[1024];
    DWORD Size = 0;
    HANDLE File;

    snprintf(Path, sizeof(Path), "%s\\%s", Windows, Name);
    File = CreateFileA(Path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (File == INVALID_HANDLE_VALUE) return 0;
    if (!ReadFile(File, Data, sizeof(Data), &Size, NULL)) Size = 0;
    CloseHandle(File);
    if (Size != sizeof(Data) || *(DWORD *)(Data + 0x3c) > sizeof(Data) - 8) return 1;
    return *(WORD *)(Data + *(DWORD *)(Data + 0x3c) + 4);
}

static DWORD WINAPI Other(PVOID Parameter)
{
    return Machine("System32\\kernel32.dll");
}

static unsigned Process(const char *Name)
{
    char Command[MAX_PATH + 32];
    STARTUPINFOA Startup = { sizeof(Startup) };
    PROCESS_INFORMATION Information;
    BOOL Wow64 = FALSE;

    snprintf(Command, sizeof(Command), "\"%s\\%s\" /c exit", Windows, Name);
    if (!CreateProcessA(NULL, Command, NULL, NULL, FALSE, CREATE_SUSPENDED, NULL, NULL, &Startup, &Information)) return 0;
    if (pIsWow64) pIsWow64(Information.hProcess, &Wow64);
    TerminateProcess(Information.hProcess, 0);
    CloseHandle(Information.hThread);
    CloseHandle(Information.hProcess);
    return Wow64 ? 0x14c : 0x8664;
}

int main(void)
{
    HMODULE Kernel32 = GetModuleHandleA("kernel32"), Ntdll = GetModuleHandleA("ntdll"), Module;
    PVOID Old = (PVOID)0x55, Older = (PVOID)0x55;
    BOOL Wow64 = FALSE;
    static const char * const Modules[] = { "ntdll.dll", "kernel32.dll", "user32.dll", "mpr.dll", "cabinet.dll" };
    char Path[MAX_PATH + 64], Name[MAX_PATH] = "";
    DWORD Code = 0, i;
    HANDLE Thread;

    pDisable = (void *)GetProcAddress(Kernel32, "Wow64DisableWow64FsRedirection");
    pRevert = (void *)GetProcAddress(Kernel32, "Wow64RevertWow64FsRedirection");
    pEnable = (void *)GetProcAddress(Kernel32, "Wow64EnableWow64FsRedirection");
    pIsWow64 = (void *)GetProcAddress(Kernel32, "IsWow64Process");
    pRtlEnable = (void *)GetProcAddress(Ntdll, "RtlWow64EnableFsRedirection");
    pRtlEnableEx = (void *)GetProcAddress(Ntdll, "RtlWow64EnableFsRedirectionEx");
    GetWindowsDirectoryA(Windows, sizeof(Windows));
    if (pIsWow64) pIsWow64(GetCurrentProcess(), &Wow64);

    if (!Wow64)
    {
        /* Donde no hay WoW64 no hay nada que apagar */
        if (pDisable) check(!pDisable(&Old) && GetLastError() == ERROR_INVALID_FUNCTION, "Disable nativo: %lu", GetLastError());
        if (pRtlEnable) check(pRtlEnable(FALSE) == (NTSTATUS)0xC0000002L, "RtlWow64EnableFsRedirection nativo");
        printf("redireccion (nativo): %d pruebas, %d fallos\n", Tests, Failures);
        return Failures != 0;
    }

    check(Machine("System32\\kernel32.dll") == 0x14c, "System32 con redireccion");
    check(Machine("SysWOW64\\kernel32.dll") == 0x14c, "SysWOW64 con redireccion");
    check(Machine("Sysnative\\kernel32.dll") == 0x8664, "Sysnative con redireccion");
    check(!Machine("System32\\drivers\\null.sys"), "drivers con redireccion");
    check(Machine("Sysnative\\drivers\\null.sys") == 0x8664, "drivers por Sysnative");

    /* Apagarla */
    check(pDisable(&Old), "Disable: %lu", GetLastError());
    check(!Old, "valor anterior %p", Old);
    check(Machine("System32\\kernel32.dll") == 0x8664, "System32 sin redireccion");
    check(Machine("SysWOW64\\kernel32.dll") == 0x14c, "SysWOW64 sin redireccion");
    check(Machine("Sysnative\\kernel32.dll") == 0x8664, "Sysnative sin redireccion");
    check(Machine("System32\\drivers\\null.sys") == 0x8664, "drivers sin redireccion");
    check(Process("System32\\cmd.exe") == 0x8664, "cmd de 64 bits sin redireccion");
    check(Process("SysWOW64\\cmd.exe") == 0x14c, "cmd de 32 bits sin redireccion");

    /* Es de cada hilo */
    Thread = CreateThread(NULL, 0, Other, NULL, 0, NULL);
    WaitForSingleObject(Thread, INFINITE);
    GetExitCodeThread(Thread, &Code);
    CloseHandle(Thread);
    check(Code == 0x14c, "otro hilo: %lx", Code);

    /* Las DLL se cargan como siempre */
    check(!GetModuleHandleA("wtsapi32") && !GetModuleHandleA("mpr") , "ya estaban cargadas");
    Module = LoadLibraryA("wtsapi32.dll");
    check(Module != NULL, "LoadLibrary sin redireccion: %lu", GetLastError());
    snprintf(Path, sizeof(Path), "%s\\System32\\mpr.dll", Windows);
    Module = LoadLibraryA(Path);
    check(Module != NULL, "LoadLibrary con ruta sin redireccion: %lu", GetLastError());
    check(Machine("System32\\kernel32.dll") == 0x8664, "sigue apagada tras cargar DLL");

    /* Anidada */
    check(pDisable(&Older) && Older, "Disable dos veces: %p", Older);
    check(pRevert(Older), "Revert interior: %lu", GetLastError());
    check(Machine("System32\\kernel32.dll") == 0x8664, "sigue apagada tras el Revert interior");
    check(pRevert(Old), "Revert: %lu", GetLastError());
    check(Machine("System32\\kernel32.dll") == 0x14c, "encendida tras el Revert");
    check(Process("System32\\cmd.exe") == 0x14c, "cmd de 32 bits con redireccion");

    /* La forma antigua */
    check(pEnable(FALSE), "Enable(FALSE): %lu", GetLastError());
    check(Machine("System32\\kernel32.dll") == 0x8664, "Enable(FALSE)");
    check(pEnable(TRUE), "Enable(TRUE): %lu", GetLastError());
    check(Machine("System32\\kernel32.dll") == 0x14c, "Enable(TRUE)");

    /* Un puntero malo no cambia nada */
    check(pRtlEnableEx((PVOID)TRUE, (PVOID *)(ULONG_PTR)4) == (NTSTATUS)0xC0000005L, "puntero malo");
    check(Machine("System32\\kernel32.dll") == 0x14c, "un puntero malo la ha apagado");
    check(!pDisable((PVOID *)(ULONG_PTR)4) && GetLastError() == ERROR_NOACCESS, "Disable con puntero malo: %lu", GetLastError());

    /* Un programa de 32 bits ve los directorios de siempre, y la redireccion hace el resto */
    snprintf(Path, sizeof(Path), "%s\\System32", Windows);
    check(GetSystemDirectoryA(Name, sizeof(Name)) && !_stricmp(Name, Path), "GetSystemDirectory: %s", Name);
    snprintf(Path, sizeof(Path), "%s\\SysWOW64", Windows);
    check(GetSystemWow64DirectoryA(Name, sizeof(Name)) && !_stricmp(Name, Path), "GetSystemWow64Directory: %s", Name);
    check(GetFileAttributesA(strcat(strcpy(Path, Windows), "\\System32\\drivers\\etc\\hosts")) != INVALID_FILE_ATTRIBUTES,
          "%s: %lu", Path, GetLastError());
    for (i = 0; i < sizeof(Modules) / sizeof(Modules[0]); i++)
    {
        /* Las tres formas de nombrar una DLL del sistema son la misma */
        Module = LoadLibraryA(Modules[i]);
        snprintf(Path, sizeof(Path), "%s\\System32\\%s", Windows, Modules[i]);
        check(Module && GetModuleFileNameA(Module, Name, sizeof(Name)) && !_stricmp(Name, Path), "%s se llama %s", Modules[i], Name);
        check(Module == GetModuleHandleA(Path) && Module == LoadLibraryA(Path), "%s por System32", Modules[i]);
        snprintf(Path, sizeof(Path), "%s\\SysWOW64\\%s", Windows, Modules[i]);
        check(Module == GetModuleHandleA(Path) && Module == LoadLibraryA(Path), "%s por SysWOW64", Modules[i]);
    }

    printf("redireccion (WoW64): %d pruebas, %d fallos\n", Tests, Failures);
    return Failures != 0;
}
