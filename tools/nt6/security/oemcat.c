/*
 * PROJECT:     ReactOS NT6 regression tools
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     El catalogo de un INF se instala y se quita con el
 *
 * oemcat.exe <catalogo .cat firmado>
 *
 * Compilar: x86_64-w64-mingw32-gcc -O2 -Wall oemcat.c -o oemcat64.exe -lsetupapi
 */
#include <windows.h>
#include <setupapi.h>
#include <stdio.h>

static int Tests, Failures;

#define check(c, ...) do { Tests++; if (!(c)) { Failures++; \
    printf("FALLO linea %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static DWORD Size(const char *Path)
{
    WIN32_FILE_ATTRIBUTE_DATA Data;
    return GetFileAttributesExA(Path, GetFileExInfoStandard, &Data) ? Data.nFileSizeLow : 0;
}

/* El INF nombra un catalogo que solo existe para la clave que tiene que ganar */
static void One(const char *Source, const char *Keys, const char *Wanted, BOOL Exists)
{
    char Directory[MAX_PATH], Inf[MAX_PATH + 16], Catalog[MAX_PATH + 64], Installed[MAX_PATH + 16], Target[2 * MAX_PATH], *Component = NULL;
    static int Number;
    DWORD Done;
    HANDLE File;
    char Text[1024];
    BOOL Ret;

    GetTempPathA(MAX_PATH, Directory);
    sprintf(Inf, "%s\\nt6cat.inf", Directory);
    sprintf(Text, "[Version]\r\nSignature=\"$Windows NT$\"\r\nClass=System\r\nProvider=\"NT6\"\r\nDriverVer=01/01/2026,1.0.0.%d\r\n%s\r\n[Strings]\r\n", ++Number, Keys);
    File = CreateFileA(Inf, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    WriteFile(File, Text, strlen(Text), &Done, NULL);
    CloseHandle(File);
    sprintf(Catalog, "%s\\%s", Directory, Wanted);
    if (Exists) check(CopyFileA(Source, Catalog, FALSE), "copiar %s: %lu", Catalog, GetLastError());

    Ret = SetupCopyOEMInfA(Inf, NULL, SPOST_NONE, 0, Installed, sizeof(Installed), NULL, &Component);
    check(Ret, "SetupCopyOEMInf: %lu", GetLastError());
    if (Ret)
    {
        GetWindowsDirectoryA(Target, MAX_PATH);
        strcat(Target, "\\System32\\CatRoot\\{F750E6C3-38EE-11D1-85E5-00C04FC295EE}\\");
        strcat(Target, Component);
        strcpy(strrchr(Target, '.'), ".cat");
        check(Size(Target) == (Exists ? Size(Source) : 0), "%s: %lu octetos", Target, Size(Target));
        check(SetupUninstallOEMInfA(Component, SUOI_FORCEDELETE, NULL), "SetupUninstallOEMInf: %lu", GetLastError());
        check(!Size(Target), "%s sigue al desinstalar", Target);
        check(!Size(Installed), "%s sigue al desinstalar", Installed);
    }
    DeleteFileA(Inf);
    if (Exists) DeleteFileA(Catalog);
}

int main(int argc, char **argv)
{
    SYSTEM_INFO System;
    char Keys[256];

    if (argc < 2 || !Size(argv[1])) { printf("uso: oemcat <catalogo>\n"); return 2; }
    GetNativeSystemInfo(&System);

    One(argv[1], "CatalogFile=nt6a.cat", "nt6a.cat", TRUE);
    One(argv[1], "CatalogFile=noesta.cat\r\nCatalogFile.NT=nt6b.cat", "nt6b.cat", TRUE);
    sprintf(Keys, "CatalogFile=noesta.cat\r\nCatalogFile.NT=noesta.cat\r\nCatalogFile.%s=nt6c.cat",
            System.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 ? "NTamd64" : "NTx86");
    One(argv[1], Keys, "nt6c.cat", TRUE);

    /* Sin catalogo, o con uno que no esta, el INF se instala igual */
    One(argv[1], "", "", FALSE);
    One(argv[1], "CatalogFile=noesta.cat", "noesta.cat", FALSE);

    printf("catalogos de INF: %d pruebas, %d fallos\n", Tests, Failures);
    return Failures != 0;
}
