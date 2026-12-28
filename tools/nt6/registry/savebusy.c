/*
 * PROJECT:     ReactOS NT6 tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Guardar una clave mientras otros hilos escriben en su hive
 *
 * x86_64-w64-mingw32-gcc -O2 -Wall -o savebusy64.exe savebusy.c -ladvapi32
 */

#include <windows.h>
#include <stdio.h>

#define ROOT "SOFTWARE\\nt6busy"
#define WRITERS 4

static volatile LONG Stop, Rounds, Bad;

/* Claves y valores de todos los tamanos, que se crean y se borran sin parar */
static DWORD WINAPI Writer(PVOID Parameter)
{
    int Me = (int)(INT_PTR)Parameter, i;
    static BYTE Data[8192];
    char Name[64];
    HKEY Mine, Key;

    sprintf(Name, ROOT "\\w%d", Me);
    if (RegCreateKeyA(HKEY_LOCAL_MACHINE, Name, &Mine)) { InterlockedIncrement(&Bad); return 0; }
    for (i = 0; !Stop; i++)
    {
        sprintf(Name, "k%d", i % 40);
        if (RegCreateKeyA(Mine, Name, &Key)) { InterlockedIncrement(&Bad); continue; }
        if (RegSetValueExA(Key, "a", 0, REG_BINARY, Data, 8 + (i * 37) % 3000)) InterlockedIncrement(&Bad);
        if (RegSetValueExA(Key, "b", 0, REG_BINARY, Data, 5 + (i * 11) % 200)) InterlockedIncrement(&Bad);
        if (i % 3 == 0) RegDeleteValueA(Key, "a");
        RegCloseKey(Key);
        if (i % 2)
        {
            sprintf(Name, "k%d", (i * 7) % 40);
            RegDeleteKeyA(Mine, Name);
        }
        InterlockedIncrement(&Rounds);
    }
    RegCloseKey(Mine);
    return 0;
}

static void Enable(PCSTR Name)
{
    TOKEN_PRIVILEGES Privileges = { 1 };
    HANDLE Token;

    OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES, &Token);
    LookupPrivilegeValueA(NULL, Name, &Privileges.Privileges[0].Luid);
    Privileges.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    AdjustTokenPrivileges(Token, FALSE, &Privileges, 0, NULL, NULL);
    CloseHandle(Token);
}

/* Lo guardado se puede cargar y tiene las cuatro claves de los hilos */
static int Load(PCSTR File)
{
    static int Told;
    DWORD Keys = 0;
    LONG Error;
    HKEY Key;
    int Ok;

    Error = RegLoadKeyA(HKEY_LOCAL_MACHINE, "nt6busy_hive", File);
    if (Error)
    {
        if (Told++ < 3) printf("RegLoadKey: %ld\n", Error);
        return 0;
    }
    Ok = !RegOpenKeyExA(HKEY_LOCAL_MACHINE, "nt6busy_hive", 0, KEY_READ, &Key);
    if (Ok)
    {
        Ok = !RegQueryInfoKeyA(Key, NULL, NULL, NULL, &Keys, NULL, NULL, NULL, NULL, NULL, NULL, NULL) && Keys == WRITERS;
        RegCloseKey(Key);
    }
    Error = RegUnLoadKeyA(HKEY_LOCAL_MACHINE, "nt6busy_hive");
    if ((Error || !Ok) && Told++ < 3) printf("%lu claves, RegUnLoadKey: %ld\n", Keys, Error);
    return !Error && Ok;
}

int main(int argc, char **argv)
{
    DWORD End = GetTickCount() + 1000 * (argc > 1 ? atoi(argv[1]) : 20);
    int Saves = 0, SaveErrors = 0, LoadErrors = 0, i;
    HANDLE Threads[WRITERS];
    char File[MAX_PATH];
    HKEY Key, Other;

    setvbuf(stdout, NULL, _IONBF, 0);
    SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS);
    Enable("SeBackupPrivilege");
    Enable("SeRestorePrivilege");
    GetTempPathA(sizeof(File), File);
    strcat(File, "nt6busy.hiv");
    if (RegCreateKeyA(HKEY_LOCAL_MACHINE, ROOT, &Key)) { printf("sin clave\n"); return 1; }
    for (i = 0; i < WRITERS; i++)
    {
        char Name[8];

        sprintf(Name, "w%d", i);
        RegCreateKeyA(Key, Name, &Other);
        RegCloseKey(Other);
    }

    for (i = 0; i < WRITERS; i++) Threads[i] = CreateThread(NULL, 0, Writer, (PVOID)(INT_PTR)i, 0, NULL);
    while ((LONG)(End - GetTickCount()) > 0)
    {
        DeleteFileA(File);
        Saves++;
        if (RegSaveKeyA(Key, File, NULL)) SaveErrors++;
        else if (!Load(File)) LoadErrors++;
    }
    Stop = 1;
    WaitForMultipleObjects(WRITERS, Threads, TRUE, 60000);
    DeleteFileA(File);

    for (i = 0; i < WRITERS * 40; i++)
    {
        char Name[32];

        sprintf(Name, "w%d\\k%d", i / 40, i % 40);
        RegDeleteKeyA(Key, Name);
        if (i % 40 == 39) { sprintf(Name, "w%d", i / 40); RegDeleteKeyA(Key, Name); }
    }
    RegCloseKey(Key);
    RegDeleteKeyA(HKEY_LOCAL_MACHINE, ROOT);

    printf("guardar con escritores: %d veces, %ld escrituras, %d no se guardan, %d no se cargan, %ld errores al escribir: %d fallos\n",
           Saves, Rounds, SaveErrors, LoadErrors, Bad, SaveErrors + LoadErrors + (int)Bad);
    return SaveErrors || LoadErrors || Bad;
}
