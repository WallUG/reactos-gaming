/*
 * PROJECT:     ReactOS NT6 regression tools
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Firmas de los drivers: catalogo del nucleo, politica de Control\CI y clase 103
 *
 * drvsig.exe                sus propias comprobaciones, con copias de null.sys
 * drvsig.exe <fichero>...   carga cada uno con la politica de exigir firma y dice que contesta
 *
 * Compilar: x86_64-w64-mingw32-gcc -O2 -Wall drvsig.c -o drvsig64.exe -ladvapi32
 */
#include <windows.h>
#include <winternl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ST_LENGTH_MISMATCH   ((NTSTATUS)0xC0000004L)
#define ST_INVALID_HASH      ((NTSTATUS)0xC0000428L)
#define CLASS_CODEINTEGRITY  103

typedef struct { ULONG Length, Options; } CI_INFORMATION;

static NTSTATUS (NTAPI *pLoad)(PUNICODE_STRING);
static NTSTATUS (NTAPI *pUnload)(PUNICODE_STRING);
static NTSTATUS (NTAPI *pQuery)(ULONG, PVOID, ULONG, PULONG);
static int Tests, Failures;

#define check(c, ...) do { Tests++; if (!(c)) { Failures++; \
    printf("FALLO linea %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void Policy(int Value)
{
    HKEY Key;
    DWORD Data = Value;
    LONG Error = RegCreateKeyExA(HKEY_LOCAL_MACHINE, "SYSTEM\\CurrentControlSet\\Control\\CI",
                                 0, NULL, 0, KEY_SET_VALUE, NULL, &Key, NULL);
    check(!Error, "Control\\CI: %ld", Error);
    if (Error) return;
    if (Value < 0)
        RegDeleteValueA(Key, "DriverSignaturePolicy");
    else
        check(!RegSetValueExA(Key, "DriverSignaturePolicy", 0, REG_DWORD, (BYTE *)&Data, sizeof(Data)), "politica");
    RegCloseKey(Key);
}

static ULONG Options(void)
{
    CI_INFORMATION Information = { sizeof(Information), 0xdeadbeef };
    ULONG Length = 0;
    NTSTATUS Status = pQuery(CLASS_CODEINTEGRITY, &Information, sizeof(Information), &Length);
    check(Status == 0, "clase 103: %08lx", (long)Status);
    check(Length == sizeof(Information), "longitud devuelta %lu", Length);
    return Information.Options;
}

/* Carga el driver con un servicio propio, y lo descarga y borra al terminar */
static NTSTATUS Load(const char *Path)
{
    static int Number;
    char Name[96], Image[MAX_PATH + 32];
    WCHAR Service[128];
    UNICODE_STRING String;
    DWORD Type = 1, Start = 3;
    NTSTATUS Status;
    HKEY Key;

    sprintf(Name, "SYSTEM\\CurrentControlSet\\Services\\nt6sig%lu_%d", GetCurrentProcessId(), ++Number);
    sprintf(Image, "\\??\\%s", Path);
    if (RegCreateKeyExA(HKEY_LOCAL_MACHINE, Name, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &Key, NULL)) return -1;
    RegSetValueExA(Key, "Type", 0, REG_DWORD, (BYTE *)&Type, 4);
    RegSetValueExA(Key, "Start", 0, REG_DWORD, (BYTE *)&Start, 4);
    RegSetValueExA(Key, "ErrorControl", 0, REG_DWORD, (BYTE *)&Type, 4);
    RegSetValueExA(Key, "ImagePath", 0, REG_EXPAND_SZ, (BYTE *)Image, strlen(Image) + 1);
    RegCloseKey(Key);

    sprintf(Name, "\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\nt6sig%lu_%d", GetCurrentProcessId(), Number);
    String.Buffer = Service;
    String.Length = mbstowcs(Service, Name, 128) * sizeof(WCHAR);
    String.MaximumLength = String.Length + sizeof(WCHAR);
    Status = pLoad(&String);
    if (Status >= 0) pUnload(&String);
    RegDeleteKeyA(HKEY_LOCAL_MACHINE, strstr(Name, "SYSTEM"));
    return Status;
}

static DWORD PeChecksum(const BYTE *Data, DWORD Size, DWORD Field)
{
    DWORD Sum = 0, i;
    for (i = 0; i < Size; i += 2)
    {
        if (i == Field || i == Field + 2) continue;
        Sum += Data[i] | (i + 1 < Size ? Data[i + 1] << 8 : 0);
        Sum = (Sum & 0xffff) + (Sum >> 16);
    }
    return Sum + Size;
}

static BOOL Save(const char *Path, const BYTE *Data, DWORD Size)
{
    DWORD Done = 0;
    HANDLE File = CreateFileA(Path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (File == INVALID_HANDLE_VALUE) return FALSE;
    WriteFile(File, Data, Size, &Done, NULL);
    CloseHandle(File);
    return Done == Size;
}

static BYTE *ReadAll(const char *Path, DWORD *Size)
{
    BYTE *Data;
    HANDLE File = CreateFileA(Path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (File == INVALID_HANDLE_VALUE) return NULL;
    *Size = GetFileSize(File, NULL);
    Data = malloc(*Size + 16);
    if (!ReadFile(File, Data, *Size, Size, NULL)) *Size = 0;
    CloseHandle(File);
    return Data;
}

static void Own(void)
{
    static const struct { int Policy; BOOL Refuses; } Cases[] = { { 2, TRUE }, { 1, FALSE }, { 0, FALSE }, { -1, FALSE }, { 7, FALSE } };
    char Source[MAX_PATH], Directory[MAX_PATH], Good[MAX_PATH + 16], Bad[MAX_PATH + 16], Short[MAX_PATH + 16];
    CI_INFORMATION Information = { 4, 0 };
    PVOID OldRedirection = NULL;
    BOOL (WINAPI *pDisable)(PVOID *) = (void *)GetProcAddress(GetModuleHandleA("kernel32"), "Wow64DisableWow64FsRedirection");
    BYTE *Data;
    DWORD Size = 0, Field;
    ULONG Length;
    NTSTATUS Status, First[2];
    unsigned i;

    /* La clase 103 */
    Status = pQuery(CLASS_CODEINTEGRITY, &Information, sizeof(Information), &Length);
    check(Status == ST_LENGTH_MISMATCH, "Length mal: %08lx", (long)Status);
    Information.Length = sizeof(Information);
    Status = pQuery(CLASS_CODEINTEGRITY, &Information, sizeof(Information) - 1, &Length);
    check(Status == ST_LENGTH_MISMATCH, "bufer corto: %08lx", (long)Status);
    Policy(-1);
    check(!(Options() & 1), "sin politica no se exige firma");
    Policy(2);
    check(Options() & 1, "con politica 2 se exige firma");

    if (pDisable) pDisable(&OldRedirection);
    GetWindowsDirectoryA(Source, MAX_PATH - 32);
    strcat(Source, "\\System32\\drivers\\null.sys");
    Data = ReadAll(Source, &Size);
    check(Data && Size > 1024, "%s", Source);
    if (!Data || Size <= 1024) return;

    GetModuleFileNameA(NULL, Directory, MAX_PATH);
    *strrchr(Directory, '\\') = 0;
    sprintf(Good, "%s\\siggood.sys", Directory);
    if (!Save(Good, Data, Size)) GetTempPathA(MAX_PATH, Directory);
    sprintf(Good, "%s\\siggood.sys", Directory);
    sprintf(Bad, "%s\\sigbad.sys", Directory);
    sprintf(Short, "%s\\sigshort.sys", Directory);
    check(Save(Good, Data, Size), "%s: %lu", Good, GetLastError());

    /* Un octeto del texto del programa de DOS: el codigo es el mismo y la suma tambien es correcta */
    Data[0x50] ^= 1;
    Field = *(DWORD *)(Data + 0x3c) + 24 + 64;
    *(DWORD *)(Data + Field) = PeChecksum(Data, Size, Field);
    check(Save(Bad, Data, Size), "%s: %lu", Bad, GetLastError());
    check(Save(Short, Data, 600), "%s: %lu", Short, GetLastError());

    /* Lo que contesta el cargador sin mirar firmas, sea lo que sea */
    Policy(0);
    First[0] = Load(Good);
    First[1] = Load(Bad);
    printf("sin politica: %08lx %08lx\n", (long)First[0], (long)First[1]);
    check(First[0] == First[1] && First[1] != ST_INVALID_HASH, "sin politica: %08lx %08lx", (long)First[0], (long)First[1]);

    for (i = 0; i < sizeof(Cases) / sizeof(Cases[0]); i++)
    {
        Policy(Cases[i].Policy);
        Status = Load(Good);
        check(Status == First[0], "politica %d, driver propio: %08lx", Cases[i].Policy, (long)Status);
        Status = Load(Bad);
        check(Status == (Cases[i].Refuses ? ST_INVALID_HASH : First[1]),
              "politica %d, driver alterado: %08lx", Cases[i].Policy, (long)Status);
        Status = Load(Short);
        check(Status < 0, "politica %d, driver cortado: %08lx", Cases[i].Policy, (long)Status);
    }

    /* Muchas veces seguidas, que el hilo que verifica nazca y muera */
    for (i = 0; i < 60; i++)
    {
        Policy(1 + i % 2);
        Status = Load(i % 3 ? Bad : Good);
        check(Status == (i % 3 && i % 2 ? ST_INVALID_HASH : First[0]), "vuelta %u: %08lx", i, (long)Status);
    }

    /* Al auditar no espera nadie: el fichero tiene que quedar libre enseguida */
    Policy(-1);
    for (i = 0; i < 50 && !(DeleteFileA(Good) && DeleteFileA(Bad) && DeleteFileA(Short)); i++)
    {
        if (GetFileAttributesA(Good) == INVALID_FILE_ATTRIBUTES && GetFileAttributesA(Bad) == INVALID_FILE_ATTRIBUTES &&
            GetFileAttributesA(Short) == INVALID_FILE_ATTRIBUTES) break;
        Sleep(100);
    }
    check(i < 50, "los ficheros siguen abiertos: %lu", GetLastError());
}

int main(int argc, char **argv)
{
    HMODULE Ntdll = GetModuleHandleA("ntdll");
    TOKEN_PRIVILEGES Privileges = { 1 };
    HANDLE Token;
    int i;

    SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS);
    pLoad = (void *)GetProcAddress(Ntdll, "NtLoadDriver");
    pUnload = (void *)GetProcAddress(Ntdll, "NtUnloadDriver");
    pQuery = (void *)GetProcAddress(Ntdll, "NtQuerySystemInformation");
    OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &Token);
    LookupPrivilegeValueA(NULL, "SeLoadDriverPrivilege", &Privileges.Privileges[0].Luid);
    Privileges.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    AdjustTokenPrivileges(Token, FALSE, &Privileges, 0, NULL, NULL);
    check(!GetLastError(), "SeLoadDriverPrivilege: %lu", GetLastError());

    if (argc < 2)
    {
        Own();
        printf("firmas de drivers: %d pruebas, %d fallos\n", Tests, Failures);
        return Failures != 0;
    }

    Policy(2);
    for (i = 1; i < argc; i++)
    {
        DWORD Start = GetTickCount();
        NTSTATUS Status = Load(argv[i]);
        printf("%-40s %08lx %s (%lu ms)\n", argv[i], (long)Status,
               Status == ST_INVALID_HASH ? "SIN FIRMA" : "firma aceptada", GetTickCount() - Start);
    }
    Policy(-1);
    return 0;
}
