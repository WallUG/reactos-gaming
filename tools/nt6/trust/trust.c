/*
 * PROJECT:     ReactOS Gaming tools
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Signatures of programs, drivers and catalogs
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * x86_64-w64-mingw32-gcc -O1 -Wall -o trust64.exe trust.c -lwintrust -lcrypt32 -limagehlp
 *
 * trust64.exe <signed files>. Every one has to be good, and bad with one byte
 * changed or without its signature. With the files of catalog.py in the current
 * directory, catalogs too: a file that is not in the catalog has to be refused.
 */

#include <windows.h>
#include <stdio.h>
#include <wintrust.h>
#include <softpub.h>
#include <mscat.h>
#include <imagehlp.h>

static unsigned Tests, Failures;

#define ok(Condition, ...) \
    do { Tests++; if (!(Condition)) { Failures++; printf("FALLO %d: ", __LINE__); printf(__VA_ARGS__); } fflush(stdout); } while (0)

static GUID Generic = WINTRUST_ACTION_GENERIC_VERIFY_V2;
static GUID Driver = DRIVER_ACTION_VERIFY;

static LONG Verify(GUID *Action, WINTRUST_FILE_INFO *File, WINTRUST_CATALOG_INFO *Catalog, char *Signer, DWORD Size)
{
    WINTRUST_DATA Data = { sizeof(Data) };
    LONG Result;

    Data.dwUIChoice = WTD_UI_NONE;
    Data.fdwRevocationChecks = WTD_REVOKE_NONE;
    Data.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL;
    Data.dwStateAction = WTD_STATEACTION_VERIFY;
    if (Catalog) { Data.dwUnionChoice = WTD_CHOICE_CATALOG; Data.pCatalog = Catalog; }
    else { Data.dwUnionChoice = WTD_CHOICE_FILE; Data.pFile = File; }
    Result = WinVerifyTrust(INVALID_HANDLE_VALUE, Action, &Data);
    if (Signer)
    {
        CRYPT_PROVIDER_DATA *Provider = WTHelperProvDataFromStateData(Data.hWVTStateData);
        CRYPT_PROVIDER_SGNR *First = Provider ? WTHelperGetProvSignerFromChain(Provider, 0, FALSE, 0) : NULL;
        CRYPT_PROVIDER_CERT *Certificate = First ? WTHelperGetProvCertFromChain(First, 0) : NULL;

        strcpy(Signer, "?");
        if (Certificate)
            CertGetNameStringA(Certificate->pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, NULL, Signer, Size);
    }
    Data.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(INVALID_HANDLE_VALUE, Action, &Data);
    return Result;
}

static LONG VerifyFile(GUID *Action, const WCHAR *Path, char *Signer, DWORD Size)
{
    WINTRUST_FILE_INFO File = { sizeof(File), Path };

    return Verify(Action, &File, NULL, Signer, Size);
}

static BYTE *Load(const WCHAR *Path, DWORD *Size)
{
    HANDLE File = CreateFileW(Path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    BYTE *Data = NULL;

    if (File == INVALID_HANDLE_VALUE) return NULL;
    *Size = GetFileSize(File, NULL);
    Data = malloc(*Size + 1);
    ReadFile(File, Data, *Size, Size, NULL);
    CloseHandle(File);
    return Data;
}

static void Save(const WCHAR *Path, const BYTE *Data, DWORD Size)
{
    HANDLE File = CreateFileW(Path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);

    WriteFile(File, Data, Size, &Size, NULL);
    CloseHandle(File);
}

static void Signed(const WCHAR *Path)
{
    const WCHAR *Name = wcsrchr(Path, '\\') ? wcsrchr(Path, '\\') + 1 : Path;
    DWORD Size, Time, Count = 0;
    IMAGE_DATA_DIRECTORY *Security;
    IMAGE_NT_HEADERS *Nt;
    char Signer[256];
    BYTE *Data = Load(Path, &Size);
    HANDLE File;
    LONG Result;

    ok(Data != NULL, "%ls no se puede leer\n", Path);
    if (!Data) return;
    Time = GetTickCount();
    Result = VerifyFile(&Generic, Path, Signer, sizeof(Signer));
    Time = GetTickCount() - Time;
    printf("  %ls: %#lx, %s, %lu ms\n", Name, Result, Signer, Time);
    ok(!Result, "%ls: la firma buena da %#lx\n", Name, Result);
    if (wcsstr(Path, L".sys"))
    {
        Result = VerifyFile(&Driver, Path, NULL, 0);
        /* The policy wants a signature of Microsoft, and this one is of the maker of the driver */
        ok(Result == CERT_E_UNTRUSTEDROOT, "%ls: como driver da %#lx\n", Name, Result);
    }
    File = CreateFileW(Path, FILE_READ_DATA, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    ok(ImageEnumerateCertificates(File, CERT_SECTION_TYPE_ANY, &Count, NULL, 0) && Count == 1, "%ls: %lu certificados\n", Name, Count);
    CloseHandle(File);

    Nt = (IMAGE_NT_HEADERS *)(Data + ((IMAGE_DOS_HEADER *)Data)->e_lfanew);
    if (Nt->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC)
        Security = &((IMAGE_NT_HEADERS64 *)Nt)->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_SECURITY];
    else
        Security = &((IMAGE_NT_HEADERS32 *)Nt)->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_SECURITY];
    Data[Security->VirtualAddress / 2] ^= 1;
    Save(L"cambiado.exe", Data, Size);
    Result = VerifyFile(&Generic, L"cambiado.exe", NULL, 0);
    ok(Result == TRUST_E_BAD_DIGEST, "%ls con un byte cambiado da %#lx\n", Name, Result);
    Data[Security->VirtualAddress / 2] ^= 1;
    Size = Security->VirtualAddress;
    memset(Security, 0, sizeof(*Security));
    Save(L"sinfirma.exe", Data, Size);
    Result = VerifyFile(&Generic, L"sinfirma.exe", NULL, 0);
    ok(Result == TRUST_E_NOSIGNATURE, "%ls sin firma da %#lx\n", Name, Result);
    DeleteFileW(L"cambiado.exe");
    DeleteFileW(L"sinfirma.exe");
    free(Data);
}

static void Hex(const BYTE *Hash, DWORD Size, WCHAR *Text)
{
    DWORD i;

    for (i = 0; i < Size; i++) wsprintfW(Text + i * 2, L"%02X", Hash[i]);
}

static LONG VerifyMember(const WCHAR *CatalogPath, const WCHAR *Path, const WCHAR *Tag)
{
    WINTRUST_CATALOG_INFO Catalog = { sizeof(Catalog) };

    Catalog.pcwszCatalogFilePath = CatalogPath;
    Catalog.pcwszMemberFilePath = Path;
    Catalog.pcwszMemberTag = Tag;
    return Verify(&Generic, NULL, &Catalog, NULL, 0);
}

static BOOL Installed(HCATADMIN Admin, BYTE *Hash, DWORD Size, WCHAR *Path)
{
    CATALOG_INFO Info = { sizeof(Info) };
    HCATINFO Catalog = CryptCATAdminEnumCatalogFromHash(Admin, Hash, Size, 0, NULL);

    if (!Catalog) return FALSE;
    CryptCATCatalogInfoFromContext(Catalog, &Info, 0);
    lstrcpyW(Path, Info.wszCatalogFile);
    CryptCATAdminReleaseCatalogContext(Admin, Catalog, 0);
    return TRUE;
}

static void Catalogs(void)
{
    BYTE Hash[64], *Data, *Encoded;
    DWORD Size, EncodedSize, HashSize = sizeof(Hash);
    WCHAR Tag[129], Path[MAX_PATH], Full[MAX_PATH];
    HCERTSTORE Store;
    HCATADMIN Admin = NULL;
    HCATINFO Added;
    HANDLE File;
    LONG Result;

    Encoded = Load(L"root.cer", &EncodedSize);
    Data = Load(L"miembro.exe", &Size);
    if (!Encoded || !Data) { printf("  sin catalogos: falta lo que crea catalog.py\n"); return; }
    Data[Size / 2] ^= 1;
    Save(L"otro.exe", Data, Size);

    File = CreateFileW(L"miembro.exe", GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    ok(CryptCATAdminCalcHashFromFileHandle(File, &HashSize, Hash, 0) && HashSize == 20, "CalcHash: %lu, error %lu\n", HashSize, GetLastError());
    CloseHandle(File);
    Hex(Hash, 20, Tag);

    Result = VerifyMember(L"prueba.cat", L"miembro.exe", Tag);
    ok(Result == CERT_E_UNTRUSTEDROOT, "catalogo de una raiz desconocida: %#lx\n", Result);
    Store = CertOpenStore(CERT_STORE_PROV_SYSTEM_W, 0, 0, CERT_SYSTEM_STORE_LOCAL_MACHINE, L"Root");
    ok(CertAddEncodedCertificateToStore(Store, X509_ASN_ENCODING, Encoded, EncodedSize, CERT_STORE_ADD_REPLACE_EXISTING, NULL),
       "no se puede instalar la raiz: %#lx\n", GetLastError());
    Result = VerifyMember(L"prueba.cat", L"miembro.exe", Tag);
    ok(!Result, "fichero del catalogo: %#lx\n", Result);
    Result = VerifyMember(L"prueba.cat", L"otro.exe", Tag);
    ok(Result == TRUST_E_BAD_DIGEST, "fichero cambiado: %#lx\n", Result);
    Result = VerifyMember(L"prueba.cat", L"miembro.exe", L"0123456789ABCDEF0123456789ABCDEF01234567");
    ok(Result == TRUST_E_NOSIGNATURE, "fichero que no esta en el catalogo: %#lx\n", Result);
    Result = VerifyFile(&Generic, L"prueba.cat", NULL, 0);
    ok(!Result, "el catalogo como fichero: %#lx\n", Result);

    /* The catalogs of the system, the way SetupAPI and the installers look for them */
    ok(CryptCATAdminAcquireContext(&Admin, &Driver, 0), "AcquireContext: %lu\n", GetLastError());
    ok(!Installed(Admin, Hash, 20, Path), "ya hay un catalogo instalado: %ls\n", Path);
    GetFullPathNameW(L"prueba.cat", MAX_PATH, Full, NULL);
    Added = CryptCATAdminAddCatalog(Admin, Full, L"nt6prueba.cat", 0);
    ok(Added != NULL, "AddCatalog: %#lx\n", GetLastError());
    if (Added) CryptCATAdminReleaseCatalogContext(Admin, Added, 0);
    if (Installed(Admin, Hash, 20, Path))
    {
        Result = VerifyMember(Path, L"miembro.exe", Tag);
        ok(!Result, "desde %ls: %#lx\n", Path, Result);
    }
    else ok(FALSE, "el catalogo instalado no se encuentra\n");
    ok(CryptCATAdminRemoveCatalog(Admin, L"nt6prueba.cat", 0), "RemoveCatalog: %lu\n", GetLastError());
    ok(!Installed(Admin, Hash, 20, Path), "el catalogo sigue: %ls\n", Path);
    CryptCATAdminReleaseContext(Admin, 0);

    CertDeleteCertificateFromStore(CertFindCertificateInStore(Store, X509_ASN_ENCODING, 0, CERT_FIND_EXISTING,
        CertCreateCertificateContext(X509_ASN_ENCODING, Encoded, EncodedSize), NULL));
    CertCloseStore(Store, 0);
    Result = VerifyMember(L"prueba.cat", L"miembro.exe", Tag);
    ok(Result == CERT_E_UNTRUSTEDROOT, "despues de quitar la raiz: %#lx\n", Result);
    DeleteFileW(L"otro.exe");
}

/* What WinVerifyTrust needs from below */
static void Provider(void)
{
    static const struct { ALG_ID Id; const char *Name; } Hashes[] =
        { { CALG_SHA1, "SHA-1" }, { CALG_SHA_256, "SHA-256" }, { CALG_SHA_384, "SHA-384" }, { CALG_SHA_512, "SHA-512" } };
    HCRYPTPROV Crypt;
    HCRYPTHASH Hash;
    unsigned i;

    ok(CryptAcquireContextW(&Crypt, NULL, NULL, PROV_RSA_AES, CRYPT_VERIFYCONTEXT), "PROV_RSA_AES: %#lx\n", GetLastError());
    for (i = 0; i < ARRAYSIZE(Hashes); i++)
    {
        BOOL Created = CryptCreateHash(Crypt, Hashes[i].Id, 0, 0, &Hash);

        ok(Created, "%s: %#lx\n", Hashes[i].Name, GetLastError());
        if (Created) CryptDestroyHash(Hash);
    }
    CryptReleaseContext(Crypt, 0);
}

int wmain(int argc, WCHAR **argv)
{
    WCHAR Self[MAX_PATH];
    LONG Result;
    int i;

    SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS);
    Provider();
    GetModuleFileNameW(NULL, Self, MAX_PATH);
    Result = VerifyFile(&Generic, Self, NULL, 0);
    ok(Result == TRUST_E_NOSIGNATURE, "este programa, sin firma: %#lx\n", Result);
    Result = VerifyFile(&Generic, L"no existe.exe", NULL, 0);
    ok(Result == CRYPT_E_FILE_ERROR, "un fichero que no existe: %#lx\n", Result);
    for (i = 1; i < argc; i++) Signed(argv[i]);
    Catalogs();
    printf("firmas: %u pruebas, %u fallos\n", Tests, Failures);
    return Failures != 0;
}
