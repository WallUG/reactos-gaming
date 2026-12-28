/*
 * Seguridad de las claves del registro: que se guarde el descriptor, que lo
 * hereden las subclaves y que se respete al abrir y al crear.
 *
 * Uso: keysec [segundos de la prueba con varios hilos]
 */
#define _WIN32_WINNT 0x0600
#include <windows.h>
#include <sddl.h>
#include <aclapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ROOT   "SOFTWARE\\nt6keysec"
#define FULL   "D:(A;CI;KA;;;SY)(A;CI;KA;;;BA)(A;CI;KA;;;WD)"
#define CLOSED "D:(A;CI;KA;;;SY)(A;CI;KA;;;BA)"

static int Tests, Failures;
static HANDLE Limited;
static BOOL IsSystem;

static void Check(BOOL Ok, const char *What, long Value)
{
    Tests++;
    if (!Ok) Failures++;
    if (!Ok || getenv("TODO")) printf("%s %s (%ld)\n", Ok ? "ok   " : "FALLO", What, Value);
}

static PSECURITY_DESCRIPTOR Sddl(const char *Text)
{
    PSECURITY_DESCRIPTOR Descriptor = NULL;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorA(Text, SDDL_REVISION_1, &Descriptor, NULL))
        printf("SDDL %s: %lu\n", Text, GetLastError());
    return Descriptor;
}

static BOOL IsWellKnown(PSID Sid, WELL_KNOWN_SID_TYPE Type)
{
    return Sid && IsWellKnownSid(Sid, Type);
}

/* Lo que concede la DACL a un SID, sin contar los permisos denegados */
static ACCESS_MASK MaskFor(PSECURITY_DESCRIPTOR Descriptor, WELL_KNOWN_SID_TYPE Type, BYTE *Flags)
{
    ACCESS_ALLOWED_ACE *Ace;
    BOOL Present, Defaulted;
    ACCESS_MASK Mask = 0;
    PACL Dacl = NULL;
    DWORD i;

    if (Flags) *Flags = 0;
    if (!GetSecurityDescriptorDacl(Descriptor, &Present, &Dacl, &Defaulted) || !Present || !Dacl) return 0;
    for (i = 0; i < Dacl->AceCount; i++)
    {
        if (!GetAce(Dacl, i, (void **)&Ace)) break;
        if (Ace->Header.AceType != ACCESS_ALLOWED_ACE_TYPE) continue;
        if (!IsWellKnownSid((PSID)&Ace->SidStart, Type)) continue;
        Mask |= Ace->Mask;
        if (Flags) *Flags |= Ace->Header.AceFlags;
    }
    return Mask;
}

/* Los hives de Setup nombran a Usuarios, como los de Windows, y el descriptor por defecto a Todos */
static ACCESS_MASK OthersMask(PSECURITY_DESCRIPTOR Descriptor)
{
    return MaskFor(Descriptor, WinWorldSid, NULL) | MaskFor(Descriptor, WinBuiltinUsersSid, NULL);
}

static PSECURITY_DESCRIPTOR Query(HKEY Key, SECURITY_INFORMATION What, LONG *Error)
{
    static BYTE Buffers[4][4096];
    static int Next;
    BYTE *Buffer = Buffers[Next++ & 3];
    DWORD Size = sizeof(Buffers[0]);

    memset(Buffer, 0, Size);
    *Error = RegGetKeySecurity(Key, What, Buffer, &Size);
    return (PSECURITY_DESCRIPTOR)Buffer;
}

static LONG Create(HKEY Parent, const char *Name, const char *Text, DWORD Options, HKEY *Key)
{
    SECURITY_ATTRIBUTES Attributes = { sizeof(Attributes), NULL, FALSE };
    LONG Error;

    if (Text) Attributes.lpSecurityDescriptor = Sddl(Text);
    Error = RegCreateKeyExA(Parent, Name, 0, NULL, Options, KEY_ALL_ACCESS, Text ? &Attributes : NULL, Key, NULL);
    if (Text) LocalFree(Attributes.lpSecurityDescriptor);
    return Error;
}

/* Un token como el actual pero sin administradores ni SYSTEM ni privilegios */
static HANDLE MakeLimited(void)
{
    BYTE Admins[SECURITY_MAX_SID_SIZE], System[SECURITY_MAX_SID_SIZE];
    SID_AND_ATTRIBUTES Off[2] = { { Admins, 0 }, { System, 0 } };
    HANDLE Token, Restricted = NULL, Copy = NULL;
    DWORD Size = sizeof(Admins);
    BYTE User[256];

    CreateWellKnownSid(WinBuiltinAdministratorsSid, NULL, Admins, &Size);
    Size = sizeof(System);
    CreateWellKnownSid(WinLocalSystemSid, NULL, System, &Size);
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ALL_ACCESS, &Token)) return NULL;
    if (GetTokenInformation(Token, TokenUser, User, sizeof(User), &Size))
        IsSystem = IsWellKnown(((TOKEN_USER *)User)->User.Sid, WinLocalSystemSid);
    if (!CreateRestrictedToken(Token, DISABLE_MAX_PRIVILEGE, IsSystem ? 2 : 1, Off, 0, NULL, 0, NULL, &Restricted))
        printf("CreateRestrictedToken: %lu\n", GetLastError());
    if (Restricted && !DuplicateTokenEx(Restricted, TOKEN_ALL_ACCESS, NULL, SecurityImpersonation, TokenImpersonation, &Copy))
        printf("DuplicateTokenEx: %lu\n", GetLastError());
    CloseHandle(Token);
    if (Restricted) CloseHandle(Restricted);
    return Copy;
}

static LONG OpenLimited(HKEY Parent, const char *Name, REGSAM Access, HKEY *Key)
{
    LONG Error;
    *Key = NULL;
    if (!ImpersonateLoggedOnUser(Limited)) return -1;
    Error = RegOpenKeyExA(Parent, Name, 0, Access, Key);
    RevertToSelf();
    return Error;
}

static LONG CreateLimited(HKEY Parent, const char *Name)
{
    HKEY Key;
    LONG Error;
    if (!ImpersonateLoggedOnUser(Limited)) return -1;
    Error = RegCreateKeyExA(Parent, Name, 0, NULL, 0, KEY_READ, NULL, &Key, NULL);
    RevertToSelf();
    if (!Error) RegCloseKey(Key);
    return Error;
}

static BOOL Enable(const char *Name)
{
    TOKEN_PRIVILEGES New = { 1, { { { 0, 0 }, SE_PRIVILEGE_ENABLED } } };
    HANDLE Token;
    BOOL Ok;
    OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES, &Token);
    LookupPrivilegeValueA(NULL, Name, &New.Privileges[0].Luid);
    Ok = AdjustTokenPrivileges(Token, FALSE, &New, 0, NULL, NULL) && !GetLastError();
    CloseHandle(Token);
    return Ok;
}

static void Basic(void)
{
    PSECURITY_DESCRIPTOR Descriptor;
    BOOL Defaulted;
    PSID Owner = NULL, Group = NULL;
    HKEY Key, Child, Other;
    DWORD Size, Value = 1;
    BYTE Flags;
    LONG Error, Expected;

    /* Lo que hay de fabrica */
    Error = RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE", 0, KEY_ALL_ACCESS, &Key);
    Check(!Error, "abrir SOFTWARE", Error);
    Descriptor = Query(Key, OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &Error);
    Check(!Error && IsValidSecurityDescriptor(Descriptor), "descriptor de SOFTWARE", Error);
    GetSecurityDescriptorOwner(Descriptor, &Owner, &Defaulted);
    GetSecurityDescriptorGroup(Descriptor, &Group, &Defaulted);
    Check(IsWellKnown(Owner, WinBuiltinAdministratorsSid) || IsWellKnown(Owner, WinLocalSystemSid), "SOFTWARE es de los administradores o SYSTEM", 0);
    Check(Group != NULL, "SOFTWARE tiene grupo", 0);
    Check(MaskFor(Descriptor, WinBuiltinAdministratorsSid, &Flags) == KEY_ALL_ACCESS, "SOFTWARE: todo para los administradores", MaskFor(Descriptor, WinBuiltinAdministratorsSid, NULL));
    Check(Flags & CONTAINER_INHERIT_ACE, "SOFTWARE: lo heredan las subclaves", Flags);
    Check(OthersMask(Descriptor) == KEY_READ, "SOFTWARE: los demas solo leen", OthersMask(Descriptor));

    Size = 4;
    Error = RegGetKeySecurity(Key, DACL_SECURITY_INFORMATION, &Value, &Size);
    Check(Error == ERROR_INSUFFICIENT_BUFFER && Size > 20, "tamano que hace falta", Error);
    RegCloseKey(Key);

    /* Un usuario sin permisos. SYSTEM no pertenece a Usuarios, asi que sin sus dos SID puede no quedarle ni leer */
    RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE", 0, KEY_READ, &Key);
    Descriptor = Query(Key, DACL_SECURITY_INFORMATION, &Error);
    Expected = (IsSystem && !MaskFor(Descriptor, WinWorldSid, NULL)) ? ERROR_ACCESS_DENIED : ERROR_SUCCESS;
    RegCloseKey(Key);
    Error = OpenLimited(HKEY_LOCAL_MACHINE, "SOFTWARE", KEY_READ, &Key);
    Check(Error == Expected, "limitado: leer SOFTWARE", Error);
    if (Key) RegCloseKey(Key);
    Error = OpenLimited(HKEY_LOCAL_MACHINE, "SOFTWARE", KEY_SET_VALUE, &Key);
    Check(Error == ERROR_ACCESS_DENIED, "limitado: no escribe en SOFTWARE", Error);
    if (Key) RegCloseKey(Key);
    Error = CreateLimited(HKEY_LOCAL_MACHINE, "SOFTWARE\\nt6keysec_limitado");
    Check(Error == ERROR_ACCESS_DENIED, "limitado: no crea en SOFTWARE", Error);
    RegDeleteKeyA(HKEY_LOCAL_MACHINE, "SOFTWARE\\nt6keysec_limitado");
    Error = OpenLimited(HKEY_LOCAL_MACHINE, "SOFTWARE", MAXIMUM_ALLOWED, &Key);
    Check(Error == Expected, "limitado: MAXIMUM_ALLOWED abre", Error);
    if (Key)
    {
        Error = RegSetValueExA(Key, "nt6keysec", 0, REG_DWORD, (BYTE *)&Value, 4);
        Check(Error == ERROR_ACCESS_DENIED, "limitado: MAXIMUM_ALLOWED no deja escribir", Error);
        Error = RegEnumKeyA(Key, 0, (char *)&Size, 0);
        Check(Error == ERROR_MORE_DATA, "limitado: MAXIMUM_ALLOWED deja leer", Error);
        RegCloseKey(Key);
    }
    RegDeleteKeyValueA(HKEY_LOCAL_MACHINE, "SOFTWARE", "nt6keysec");
    if (!IsSystem)
    {
        Error = OpenLimited(HKEY_CURRENT_USER, "Software", KEY_ALL_ACCESS, &Key);
        Check(!Error, "limitado: el usuario manda en HKCU", Error);
        if (Key) RegCloseKey(Key);
    }

    /* Una clave sin descriptor hereda el de arriba */
    Error = Create(HKEY_LOCAL_MACHINE, ROOT, NULL, 0, &Key);
    Check(!Error, "crear sin descriptor", Error);
    Descriptor = Query(Key, DACL_SECURITY_INFORMATION, &Error);
    Check(!Error && OthersMask(Descriptor) == KEY_READ, "sin descriptor: hereda", OthersMask(Descriptor));

    /* Con descriptor, lo guarda y lo heredan sus subclaves */
    Error = Create(Key, "abierta", "O:BAG:SY" FULL, 0, &Child);
    Check(!Error, "crear con descriptor", Error);
    Descriptor = Query(Child, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &Error);
    GetSecurityDescriptorOwner(Descriptor, &Owner, &Defaulted);
    Check(IsWellKnown(Owner, WinBuiltinAdministratorsSid), "con descriptor: dueno", 0);
    Check(MaskFor(Descriptor, WinWorldSid, NULL) == KEY_ALL_ACCESS, "con descriptor: permisos", MaskFor(Descriptor, WinWorldSid, NULL));
    Error = CreateLimited(Child, "hija");
    Check(!Error, "limitado: crea donde le dejan", Error);
    Error = OpenLimited(Child, "hija", KEY_SET_VALUE, &Other);
    Check(!Error, "limitado: escribe en la subclave", Error);
    if (Other) RegCloseKey(Other);
    RegOpenKeyExA(Child, "hija", 0, KEY_READ, &Other);
    Descriptor = Query(Other, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &Error);
    Check(!Error && MaskFor(Descriptor, WinWorldSid, &Flags) == KEY_ALL_ACCESS && (Flags & CONTAINER_INHERIT_ACE), "la subclave hereda los permisos", MaskFor(Descriptor, WinWorldSid, NULL));
    RegCloseKey(Other);

    /* Cambiarlo */
    Descriptor = Sddl(CLOSED);
    Error = RegSetKeySecurity(Child, DACL_SECURITY_INFORMATION, Descriptor);
    Check(!Error, "cambiar la DACL", Error);
    LocalFree(Descriptor);
    Descriptor = Query(Child, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &Error);
    Check(MaskFor(Descriptor, WinWorldSid, NULL) == 0, "cambiada: ya no esta Todos", MaskFor(Descriptor, WinWorldSid, NULL));
    GetSecurityDescriptorOwner(Descriptor, &Owner, &Defaulted);
    Check(IsWellKnown(Owner, WinBuiltinAdministratorsSid), "cambiada: conserva el dueno", 0);
    Error = OpenLimited(Key, "abierta", KEY_READ, &Other);
    Check(Error == ERROR_ACCESS_DENIED, "limitado: ya no puede abrirla", Error);
    if (Other) RegCloseKey(Other);
    Error = OpenLimited(Key, "abierta\\hija", KEY_READ, &Other);
    Check(!Error, "limitado: la subclave conserva sus permisos", Error);
    if (Other) RegCloseKey(Other);

    /* El permiso para mirar o cambiar el descriptor va en el identificador */
    RegOpenKeyExA(Key, "abierta", 0, KEY_QUERY_VALUE, &Other);
    Query(Other, DACL_SECURITY_INFORMATION, &Error);
    Check(Error == ERROR_ACCESS_DENIED, "sin READ_CONTROL no se consulta", Error);
    Descriptor = Sddl(FULL);
    Error = RegSetKeySecurity(Other, DACL_SECURITY_INFORMATION, Descriptor);
    Check(Error == ERROR_ACCESS_DENIED, "sin WRITE_DAC no se cambia", Error);
    LocalFree(Descriptor);
    RegCloseKey(Other);

    /* Denegar */
    Descriptor = Sddl("D:(D;;KR;;;WD)(A;CI;KA;;;SY)(A;CI;KA;;;BA)");
    RegSetKeySecurity(Child, DACL_SECURITY_INFORMATION, Descriptor);
    LocalFree(Descriptor);
    Error = RegOpenKeyExA(Key, "abierta", 0, KEY_READ, &Other);
    Check(Error == ERROR_ACCESS_DENIED, "denegar tambien vale para el administrador", Error);
    if (!Error) RegCloseKey(Other);
    Error = RegOpenKeyExA(Key, "abierta", 0, WRITE_DAC, &Other);
    Check(!Error, "el dueno siempre puede cambiar la DACL", Error);
    if (!Error) RegCloseKey(Other);
    RegDeleteKeyA(Child, "hija");
    RegCloseKey(Child);
    Error = RegDeleteKeyA(Key, "abierta");
    Check(!Error, "borrar la clave", Error);

    /* Volatil */
    Error = Create(Key, "volatil", FULL, REG_OPTION_VOLATILE, &Child);
    Check(!Error, "crear volatil con descriptor", Error);
    Descriptor = Query(Child, DACL_SECURITY_INFORMATION, &Error);
    Check(MaskFor(Descriptor, WinWorldSid, NULL) == KEY_ALL_ACCESS, "volatil: permisos", MaskFor(Descriptor, WinWorldSid, NULL));
    RegCloseKey(Child);
    RegDeleteKeyA(Key, "volatil");
    RegCloseKey(Key);
}

static void Shared(void)
{
    HKEY Key, Child[8];
    PSECURITY_DESCRIPTOR Descriptor;
    char Name[16];
    LONG Error;
    int i;

    /* Claves con el mismo descriptor: comparten celda, y borrar una no afecta a las demas */
    Create(HKEY_LOCAL_MACHINE, ROOT, NULL, 0, &Key);
    for (i = 0; i < 8; i++)
    {
        sprintf(Name, "c%d", i);
        Create(Key, Name, FULL, 0, &Child[i]);
    }
    for (i = 0; i < 8; i += 2)
    {
        RegCloseKey(Child[i]);
        sprintf(Name, "c%d", i);
        Error = RegDeleteKeyA(Key, Name);
        Check(!Error, "borrar una de las que comparten", Error);
    }
    Descriptor = Sddl(CLOSED);
    RegSetKeySecurity(Child[1], DACL_SECURITY_INFORMATION, Descriptor);
    LocalFree(Descriptor);
    Descriptor = Query(Child[1], DACL_SECURITY_INFORMATION, &Error);
    Check(!Error && MaskFor(Descriptor, WinWorldSid, NULL) == 0, "cambia solo la suya", i);
    for (i = 3; i < 8; i += 2)
    {
        Descriptor = Query(Child[i], DACL_SECURITY_INFORMATION, &Error);
        Check(!Error && MaskFor(Descriptor, WinWorldSid, NULL) == KEY_ALL_ACCESS, "las demas siguen igual", i);
    }
    for (i = 1; i < 8; i += 2)
    {
        RegCloseKey(Child[i]);
        sprintf(Name, "c%d", i);
        RegDeleteKeyA(Key, Name);
    }
    RegCloseKey(Key);
}

static void Saved(void)
{
    HKEY Key, Child;
    PSECURITY_DESCRIPTOR Descriptor;
    char File[MAX_PATH];
    LONG Error;
    int Pass;

    /* A un fichero y de vuelta */
    if (!Enable("SeBackupPrivilege") || !Enable("SeRestorePrivilege")) { printf("sin privilegios para guardar\n"); return; }
    GetTempPathA(sizeof(File), File);
    strcat(File, "nt6keysec.hiv");
    DeleteFileA(File);
    Create(HKEY_LOCAL_MACHINE, ROOT, NULL, 0, &Key);
    Create(Key, "a", FULL, 0, &Child);
    RegCloseKey(Child);
    Create(Key, "b", FULL, 0, &Child);
    RegCloseKey(Child);
    Create(Key, "c", CLOSED, 0, &Child);
    RegCloseKey(Child);
    Error = RegSaveKeyA(Key, File, NULL);
    Check(!Error, "RegSaveKey", Error);
    RegCloseKey(Key);

    for (Pass = 0; Pass < 2 && !Error; Pass++)
    {
        Error = RegLoadKeyA(HKEY_LOCAL_MACHINE, "nt6keysec_hive", File);
        Check(!Error, "RegLoadKey", Error);
        if (Error) break;

        RegOpenKeyExA(HKEY_LOCAL_MACHINE, "nt6keysec_hive\\a", 0, KEY_READ, &Child);
        Descriptor = Query(Child, DACL_SECURITY_INFORMATION, &Error);
        Check(!Error && MaskFor(Descriptor, WinWorldSid, NULL) == KEY_ALL_ACCESS, "cargada: permisos de a", Pass);
        RegCloseKey(Child);
        RegOpenKeyExA(HKEY_LOCAL_MACHINE, "nt6keysec_hive\\c", 0, KEY_READ, &Child);
        Descriptor = Query(Child, DACL_SECURITY_INFORMATION, &Error);
        Check(!Error && MaskFor(Descriptor, WinWorldSid, NULL) == 0 && MaskFor(Descriptor, WinBuiltinAdministratorsSid, NULL) == KEY_ALL_ACCESS, "cargada: permisos de c", Pass);
        RegCloseKey(Child);
        Error = OpenLimited(HKEY_LOCAL_MACHINE, "nt6keysec_hive\\c", KEY_READ, &Child);
        Check(Error == ERROR_ACCESS_DENIED, "cargada: limitado no abre c", Error);
        if (Child) RegCloseKey(Child);

        /* La segunda vuelta comprueba lo que se cambio en el hive cargado */
        if (Pass == 0)
        {
            RegDeleteKeyA(HKEY_LOCAL_MACHINE, "nt6keysec_hive\\b");
            RegOpenKeyExA(HKEY_LOCAL_MACHINE, "nt6keysec_hive", 0, KEY_ALL_ACCESS, &Child);
            Create(Child, "d", "D:(A;CI;KA;;;SY)(A;CI;KA;;;BA)(A;CI;KR;;;AU)", 0, &Key);
            RegCloseKey(Key);
            RegCloseKey(Child);
        }
        else
        {
            Error = RegOpenKeyExA(HKEY_LOCAL_MACHINE, "nt6keysec_hive\\d", 0, KEY_READ, &Child);
            Descriptor = Query(Child, DACL_SECURITY_INFORMATION, &Error);
            Check(!Error && MaskFor(Descriptor, WinAuthenticatedUserSid, NULL) == KEY_READ, "cargada: permisos de d", Error);
            RegCloseKey(Child);
        }
        Error = RegUnLoadKeyA(HKEY_LOCAL_MACHINE, "nt6keysec_hive");
        Check(!Error, "RegUnLoadKey", Error);
    }
    DeleteFileA(File);
    RegDeleteKeyA(HKEY_LOCAL_MACHINE, ROOT "\\a");
    RegDeleteKeyA(HKEY_LOCAL_MACHINE, ROOT "\\b");
    RegDeleteKeyA(HKEY_LOCAL_MACHINE, ROOT "\\c");
}

static void Notify(void)
{
    HANDLE Event = CreateEventA(NULL, FALSE, FALSE, NULL);
    PSECURITY_DESCRIPTOR Descriptor = Sddl(FULL);
    HKEY Key, Child;
    LONG Error;

    Create(HKEY_LOCAL_MACHINE, ROOT, NULL, 0, &Key);
    Create(Key, "n", NULL, 0, &Child);
    Error = RegNotifyChangeKeyValue(Key, TRUE, REG_NOTIFY_CHANGE_SECURITY, Event, TRUE);
    Check(!Error, "pedir aviso de seguridad", Error);
    RegSetKeySecurity(Child, DACL_SECURITY_INFORMATION, Descriptor);
    Check(WaitForSingleObject(Event, 2000) == WAIT_OBJECT_0, "avisa al cambiar la seguridad", 0);
    RegCloseKey(Child);
    RegDeleteKeyA(Key, "n");
    RegCloseKey(Key);
    LocalFree(Descriptor);
    CloseHandle(Event);
}

static const char * const Texts[] = { FULL, CLOSED, "D:(A;CI;KA;;;SY)(A;CI;KA;;;BA)(A;CI;KR;;;WD)", "D:(A;;KA;;;SY)(A;;KA;;;BA)(A;;KW;;;WD)" };
static const ACCESS_MASK Expected[] = { KEY_ALL_ACCESS, 0, KEY_READ, KEY_WRITE };
static volatile LONG Stop, Bad, Rounds;

static DWORD WINAPI Worker(void *Context)
{
    ULONG Seed = (ULONG)(ULONG_PTR)Context * 7919 + 1;
    BYTE Buffer[2048];
    char Name[64];
    DWORD Size;
    HKEY Key;
    int i;

    while (!Stop)
    {
        Seed = Seed * 1103515245 + 12345;
        i = (Seed >> 16) & 3;
        sprintf(Name, ROOT "\\h%d_%d", (int)(ULONG_PTR)Context, (int)((Seed >> 20) & 3));
        if (Create(HKEY_LOCAL_MACHINE, Name, Texts[i], 0, &Key)) { InterlockedIncrement(&Bad); continue; }
        {
            /* La clave podia existir: se le pone este descriptor y se mira que es el suyo */
            PSECURITY_DESCRIPTOR Descriptor = Sddl(Texts[i]);
            if (RegSetKeySecurity(Key, DACL_SECURITY_INFORMATION, Descriptor)) InterlockedIncrement(&Bad);
            LocalFree(Descriptor);
        }
        Size = sizeof(Buffer);
        if (RegGetKeySecurity(Key, DACL_SECURITY_INFORMATION, Buffer, &Size) ||
            MaskFor(Buffer, WinWorldSid, NULL) != Expected[i]) InterlockedIncrement(&Bad);
        RegCloseKey(Key);
        if (Seed & 0x1000000) RegDeleteKeyA(HKEY_LOCAL_MACHINE, Name);
        InterlockedIncrement(&Rounds);
    }
    return 0;
}

static void Threads(DWORD Seconds)
{
    HANDLE Thread[8];
    char Name[64];
    HKEY Key;
    int i, j;

    Create(HKEY_LOCAL_MACHINE, ROOT, NULL, 0, &Key);
    RegCloseKey(Key);
    for (i = 0; i < 8; i++) Thread[i] = CreateThread(NULL, 0, Worker, (void *)(ULONG_PTR)i, 0, NULL);
    Sleep(Seconds * 1000);
    Stop = 1;
    WaitForMultipleObjects(8, Thread, TRUE, 30000);
    for (i = 0; i < 8; i++)
        for (j = 0; j < 4; j++)
        {
            sprintf(Name, ROOT "\\h%d_%d", i, j);
            RegDeleteKeyA(HKEY_LOCAL_MACHINE, Name);
        }
    Check(Bad == 0, "ocho hilos cambiando descriptores", Bad);
    printf("  %ld vueltas con ocho hilos\n", Rounds);
}

int main(int argc, char **argv)
{
    LARGE_INTEGER Start, End, Frequency;
    HKEY Key;
    int i;

    setvbuf(stdout, NULL, _IONBF, 0);
    SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS);
    Limited = MakeLimited();
    Check(Limited != NULL, "token limitado", GetLastError());

    Basic();
    Shared();
    Saved();
    Notify();
    Threads(argc > 1 ? atoi(argv[1]) : 5);
    RegDeleteKeyA(HKEY_LOCAL_MACHINE, ROOT);

    QueryPerformanceFrequency(&Frequency);
    QueryPerformanceCounter(&Start);
    for (i = 0; i < 20000; i++)
        if (!RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", 0, KEY_READ, &Key)) RegCloseKey(Key);
    QueryPerformanceCounter(&End);
    printf("  abrir y cerrar una clave: %.2f us\n", (End.QuadPart - Start.QuadPart) * 1e6 / Frequency.QuadPart / 20000);

    printf("seguridad del registro: %d pruebas, %d fallos\n", Tests, Failures);
    return Failures != 0;
}
