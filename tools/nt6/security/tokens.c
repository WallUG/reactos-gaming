/*
 * PROJECT:     ReactOS NT6 tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tokens restringidos y ajuste de grupos
 *
 * x86_64-w64-mingw32-gcc -O2 -Wall -o tokens64.exe tokens.c -ladvapi32
 */

#include <windows.h>
#include <sddl.h>
#include <stdio.h>

static int Tests, Failures;

#define Check(Ok, Text, Value) do { \
    Tests++; \
    if (Ok) printf("ok    %s\n", Text); \
    else { Failures++; printf("FALLO %s (%lu)\n", Text, (ULONG)(Value)); } \
} while (0)

/* Las cabeceras de MinGW no traen estos */
#ifndef ERROR_CANT_ENABLE_DENY_ONLY
#define ERROR_CANT_ENABLE_DENY_ONLY 629L
#endif
typedef LONG (NTAPI *CREATE_TOKEN)(PHANDLE, ACCESS_MASK, PVOID, TOKEN_TYPE, PLUID, PLARGE_INTEGER,
                                   PTOKEN_USER, PTOKEN_GROUPS, PTOKEN_PRIVILEGES, PTOKEN_OWNER,
                                   PTOKEN_PRIMARY_GROUP, PTOKEN_DEFAULT_DACL, PTOKEN_SOURCE);

static PVOID Query(HANDLE Token, TOKEN_INFORMATION_CLASS Class)
{
    DWORD Size = 0;
    PVOID Data;

    GetTokenInformation(Token, Class, NULL, 0, &Size);
    Data = calloc(1, Size + 16);
    if (GetTokenInformation(Token, Class, Data, Size, &Size)) return Data;
    free(Data);
    return NULL;
}

static PSID Known(WELL_KNOWN_SID_TYPE Type)
{
    static BYTE Sids[16][SECURITY_MAX_SID_SIZE];
    static int Next;
    DWORD Size = SECURITY_MAX_SID_SIZE;
    PSID Sid = Sids[Next++ % 16];

    CreateWellKnownSid(Type, NULL, Sid, &Size);
    return Sid;
}

/* Atributos de un grupo del token, o -1 si no lo lleva */
static ULONG Group(HANDLE Token, TOKEN_INFORMATION_CLASS Class, PSID Sid)
{
    PTOKEN_GROUPS Groups = Query(Token, Class);
    ULONG Attributes = ~0u;
    DWORD i;

    if (!Groups) return ~0u;
    for (i = 0; i < Groups->GroupCount; i++)
        if (EqualSid(Groups->Groups[i].Sid, Sid)) { Attributes = Groups->Groups[i].Attributes; break; }
    free(Groups);
    return Attributes;
}

static ULONG Count(HANDLE Token, TOKEN_INFORMATION_CLASS Class)
{
    PTOKEN_GROUPS Groups = Query(Token, Class);
    ULONG Number = Groups ? Groups->GroupCount : 0;

    free(Groups);
    return Number;
}

/* Lo que un token puede hacer con un descriptor */
static ACCESS_MASK Allowed(HANDLE Token, PCSTR Text)
{
    GENERIC_MAPPING Mapping = { KEY_READ, KEY_WRITE, KEY_EXECUTE, KEY_ALL_ACCESS };
    PSECURITY_DESCRIPTOR Descriptor;
    PRIVILEGE_SET Privileges;
    DWORD Size = sizeof(Privileges), Granted = 0;
    BOOL Status = FALSE;
    HANDLE Copy;

    if (!DuplicateToken(Token, SecurityImpersonation, &Copy)) return ~0u;
    ConvertStringSecurityDescriptorToSecurityDescriptorA(Text, SDDL_REVISION_1, &Descriptor, NULL);
    if (!AccessCheck(Descriptor, Copy, MAXIMUM_ALLOWED, &Mapping, &Privileges, &Size, &Granted, &Status)) Granted = ~0u;
    else if (!Status) Granted = 0;
    LocalFree(Descriptor);
    CloseHandle(Copy);
    return Granted;
}

static void Restricted(HANDLE Token)
{
    SID_AND_ATTRIBUTES Disable, Restrict[2];
    PSID Admins = Known(WinBuiltinAdministratorsSid), World = Known(WinWorldSid);
    HANDLE Limited, Narrow, Other;
    PTOKEN_OWNER Owner;
    ULONG Before = Count(Token, TokenGroups), Attributes;
    LUID_AND_ATTRIBUTES *Privileges;
    PTOKEN_PRIVILEGES List;
    BOOL Ok, Member;
    HANDLE Copy;

    Check((Group(Token, TokenGroups, Admins) & (SE_GROUP_ENABLED | SE_GROUP_USE_FOR_DENY_ONLY)) == SE_GROUP_ENABLED,
          "el programa es administrador", Group(Token, TokenGroups, Admins));

    /* Sin un grupo */
    Disable.Sid = Admins;
    Disable.Attributes = 0;
    Ok = CreateRestrictedToken(Token, 0, 1, &Disable, 0, NULL, 0, NULL, &Limited);
    Check(Ok, "quitar Administradores", GetLastError());
    if (!Ok) return;
    /* Dueno Servicio de red: el usuario puede ser SYSTEM y al dueno siempre se le deja leer y cambiar la DACL */
    Attributes = Group(Limited, TokenGroups, Admins);
    Check(Attributes == SE_GROUP_USE_FOR_DENY_ONLY, "Administradores solo sirve para denegar", Attributes);
    Check(Count(Limited, TokenGroups) == Before, "sigue en la lista", Count(Limited, TokenGroups));
    Attributes = Group(Limited, TokenGroups, World);
    Check(Attributes != ~0u && (Attributes & SE_GROUP_ENABLED), "los demas grupos no cambian", Attributes);
    Check(!IsTokenRestricted(Limited), "no tiene SID restrictivos", 0);
    Check(Allowed(Token, "O:SYG:SYD:(A;;KA;;;BA)") == KEY_ALL_ACCESS, "el original puede todo", 0);
    Check(Allowed(Limited, "O:NSG:SYD:(A;;KA;;;BA)") == 0, "el filtrado no puede nada", Allowed(Limited, "O:NSG:SYD:(A;;KA;;;BA)"));
    Check(Allowed(Limited, "O:NSG:SYD:(A;;KR;;;WD)(A;;KA;;;BA)") == KEY_READ, "solo lo de Todos", Allowed(Limited, "O:NSG:SYD:(A;;KR;;;WD)(A;;KA;;;BA)"));
    Check(Allowed(Limited, "O:NSG:SYD:(D;;KW;;;BA)(A;;KA;;;WD)") == (KEY_ALL_ACCESS & ~KEY_WRITE), "y le siguen denegando por el",
          Allowed(Limited, "O:NSG:SYD:(D;;KW;;;BA)(A;;KA;;;WD)"));
    Check(Allowed(Limited, "O:BAG:SYD:(A;;KR;;;SY)") == 0 || Group(Token, TokenGroups, Known(WinLocalSystemSid)) != ~0u ||
          Allowed(Limited, "O:SYG:SYD:(A;;KR;;;SY)") != 0, "no es dueno de lo de Administradores", 0);
    Owner = Query(Limited, TokenOwner);
    Check(Owner && !EqualSid(Owner->Owner, Admins), "ni lo que crea es de Administradores", 0);
    free(Owner);
    DuplicateToken(Limited, SecurityImpersonation, &Copy);
    Check(CheckTokenMembership(Copy, Admins, &Member) && !Member, "CheckTokenMembership: no", GetLastError());
    CloseHandle(Copy);

    /* No se puede volver atras */
    {
        TOKEN_GROUPS Groups = { 1 };

        Groups.Groups[0].Sid = Admins;
        Groups.Groups[0].Attributes = SE_GROUP_ENABLED;
        Ok = AdjustTokenGroups(Limited, FALSE, &Groups, 0, NULL, NULL);
        Check(!Ok, "no se puede volver a activar", 0);
        Check(GetLastError() == ERROR_CANT_ENABLE_DENY_ONLY, "ERROR_CANT_ENABLE_DENY_ONLY", GetLastError());
    }

    /* Con SID restrictivos: hace falta el permiso por los dos lados */
    Restrict[0].Sid = World;
    Restrict[0].Attributes = 0;
    Restrict[1].Sid = Known(WinRestrictedCodeSid);
    Restrict[1].Attributes = 0;
    Ok = CreateRestrictedToken(Token, 0, 0, NULL, 0, NULL, 2, Restrict, &Narrow);
    Check(Ok, "con SID restrictivos", GetLastError());
    if (Ok)
    {
        Check(IsTokenRestricted(Narrow), "IsTokenRestricted", 0);
        Check(Count(Narrow, TokenRestrictedSids) == 2, "dos SID restrictivos", Count(Narrow, TokenRestrictedSids));
        Check(Allowed(Narrow, "O:SYG:SYD:(A;;KA;;;BA)") == 0, "no basta con ser administrador", Allowed(Narrow, "O:SYG:SYD:(A;;KA;;;BA)"));
        Check(Allowed(Narrow, "O:SYG:SYD:(A;;KA;;;BA)(A;;KR;;;RC)") == KEY_READ, "ni con lo restrictivo se pasa",
              Allowed(Narrow, "O:SYG:SYD:(A;;KA;;;BA)(A;;KR;;;RC)"));
        Check(Allowed(Narrow, "O:SYG:SYD:(A;;KA;;;RC)") == 0, "ni lo restrictivo solo", Allowed(Narrow, "O:SYG:SYD:(A;;KA;;;RC)"));

        /* Solo puede estrecharse */
        Ok = CreateRestrictedToken(Narrow, 0, 0, NULL, 0, NULL, 0, NULL, &Other);
        Check(Ok && Count(Other, TokenRestrictedSids) == 2, "filtrarlo otra vez los conserva", GetLastError());
        if (Ok) CloseHandle(Other);
        Restrict[0].Sid = Known(WinRestrictedCodeSid);
        Restrict[1].Sid = Admins;
        Ok = CreateRestrictedToken(Narrow, 0, 0, NULL, 0, NULL, 2, Restrict, &Other);
        Check(Ok, "estrecharlo", GetLastError());
        if (Ok)
        {
            Check(Count(Other, TokenRestrictedSids) == 1, "queda lo que esta en las dos listas", Count(Other, TokenRestrictedSids));
            Check(Group(Other, TokenRestrictedSids, Known(WinRestrictedCodeSid)) != ~0u, "que es Restringido", 0);
            Check(Allowed(Other, "O:SYG:SYD:(A;;KA;;;BA)") == 0, "no recupera a Administradores", 0);
            CloseHandle(Other);
        }
        Restrict[0].Sid = Admins;
        Ok = CreateRestrictedToken(Narrow, 0, 0, NULL, 0, NULL, 1, Restrict, &Other);
        Check(!Ok && GetLastError() == ERROR_INVALID_PARAMETER, "no se le puede cambiar por otra", GetLastError());
        if (Ok) CloseHandle(Other);
        CloseHandle(Narrow);
    }
    Restrict[0].Sid = World;
    Restrict[0].Attributes = SE_GROUP_ENABLED;
    Ok = CreateRestrictedToken(Token, 0, 0, NULL, 0, NULL, 1, Restrict, &Other);
    Check(!Ok && GetLastError() == ERROR_INVALID_PARAMETER, "los SID restrictivos van sin atributos", GetLastError());

    /* Privilegios */
    Ok = CreateRestrictedToken(Token, DISABLE_MAX_PRIVILEGE, 0, NULL, 0, NULL, 0, NULL, &Other);
    Check(Ok, "sin privilegios", GetLastError());
    if (Ok)
    {
        List = Query(Other, TokenPrivileges);
        Check(List && List->PrivilegeCount == 1, "solo queda pasar por los directorios", List ? List->PrivilegeCount : 0);
        free(List);
        CloseHandle(Other);
    }
    List = Query(Token, TokenPrivileges);
    Privileges = List->Privileges;
    Ok = CreateRestrictedToken(Token, 0, 0, NULL, 2, Privileges, 0, NULL, &Other);
    Check(Ok, "quitar dos privilegios", GetLastError());
    if (Ok)
    {
        PTOKEN_PRIVILEGES Left = Query(Other, TokenPrivileges);

        Check(Left && Left->PrivilegeCount == List->PrivilegeCount - 2, "quedan los demas", Left ? Left->PrivilegeCount : 0);
        free(Left);
        CloseHandle(Other);
    }
    free(List);

    /* Un proceso con el token filtrado */
    {
        STARTUPINFOA Startup = { sizeof(Startup) };
        PROCESS_INFORMATION Process;
        char Line[MAX_PATH + 16];
        DWORD Code = ~0u;

        GetModuleFileNameA(NULL, Line, MAX_PATH);
        strcat(Line, " limitado");
        fflush(stdout);
        Ok = CreateProcessAsUserA(Limited, NULL, Line, NULL, NULL, TRUE, 0, NULL, NULL, &Startup, &Process);
        Check(Ok, "CreateProcessAsUser", GetLastError());
        if (Ok)
        {
            WaitForSingleObject(Process.hProcess, 60000);
            GetExitCodeProcess(Process.hProcess, &Code);
            Check(Code == 0, "el proceso filtrado no es administrador", Code);
            CloseHandle(Process.hThread);
            CloseHandle(Process.hProcess);
        }
    }
    CloseHandle(Limited);
}

static void Mandatory(HANDLE Token)
{
    TOKEN_GROUPS Groups = { 1 };
    BOOL Ok;

    Groups.Groups[0].Sid = Known(WinWorldSid);
    Groups.Groups[0].Attributes = 0;
    Ok = AdjustTokenGroups(Token, FALSE, &Groups, 0, NULL, NULL);
    Check(!Ok, "Todos es obligatorio", 0);
    Check(GetLastError() == ERROR_CANT_DISABLE_MANDATORY, "ERROR_CANT_DISABLE_MANDATORY", GetLastError());

    Groups.Groups[0].Attributes = SE_GROUP_ENABLED;
    SetLastError(1234);
    Ok = AdjustTokenGroups(Token, FALSE, &Groups, 0, NULL, NULL);
    Check(Ok && GetLastError() == ERROR_SUCCESS, "activar uno activo", GetLastError());

    Groups.Groups[0].Sid = Known(WinBuiltinGuestsSid);
    Ok = AdjustTokenGroups(Token, FALSE, &Groups, 0, NULL, NULL);
    Check(Ok && GetLastError() == ERROR_NOT_ALL_ASSIGNED, "uno que no lleva: ERROR_NOT_ALL_ASSIGNED", GetLastError());
}

/* Con un token hecho a mano, porque los normales solo llevan grupos obligatorios */
static void Optional(HANDLE Token)
{
    CREATE_TOKEN NtCreateToken = (CREATE_TOKEN)(PVOID)GetProcAddress(GetModuleHandleA("ntdll"), "NtCreateToken");
    struct { DWORD Count; SID_AND_ATTRIBUTES List[3]; } Groups;
    struct { ULONG Length; HANDLE Root; PVOID Name; ULONG Attributes; PVOID Security; PVOID Quality; } Object = { sizeof(Object) };
    SECURITY_QUALITY_OF_SERVICE Quality = { sizeof(Quality), SecurityImpersonation, 0, FALSE };
    LUID Authentication = { 0x3e7, 0 };
    LARGE_INTEGER Expiration;
    TOKEN_USER User;
    TOKEN_PRIVILEGES Privileges = { 0 };
    TOKEN_PRIMARY_GROUP Primary;
    TOKEN_SOURCE Source = { "nt6test" };
    TOKEN_PRIVILEGES Enable = { 1 };
    PSID Guests = Known(WinBuiltinGuestsSid), Users = Known(WinBuiltinUsersSid), World = Known(WinWorldSid);
    BYTE Buffer[512];
    PTOKEN_GROUPS Previous = (PTOKEN_GROUPS)Buffer;
    TOKEN_GROUPS One = { 1 };
    DWORD Size;
    HANDLE New;
    LONG Status;
    BOOL Ok;

    LookupPrivilegeValueA(NULL, "SeCreateTokenPrivilege", &Enable.Privileges[0].Luid);
    Enable.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    if (!AdjustTokenPrivileges(Token, FALSE, &Enable, 0, NULL, NULL) || GetLastError())
    {
        printf("      sin SeCreateTokenPrivilege: no se prueban los grupos opcionales\n");
        return;
    }

    Groups.Count = 3;
    Groups.List[0].Sid = World;
    Groups.List[0].Attributes = SE_GROUP_MANDATORY | SE_GROUP_ENABLED_BY_DEFAULT | SE_GROUP_ENABLED;
    Groups.List[1].Sid = Users;
    Groups.List[1].Attributes = SE_GROUP_ENABLED_BY_DEFAULT | SE_GROUP_ENABLED;
    Groups.List[2].Sid = Guests;
    Groups.List[2].Attributes = 0;
    User.User.Sid = Known(WinLocalServiceSid);
    User.User.Attributes = 0;
    Primary.PrimaryGroup = World;
    Expiration.QuadPart = 0x7fffffffffffffffLL;
    Object.Quality = &Quality;
    Status = NtCreateToken(&New, TOKEN_ALL_ACCESS, &Object, TokenImpersonation, &Authentication, &Expiration,
                           &User, (PTOKEN_GROUPS)&Groups, &Privileges, NULL, &Primary, NULL, &Source);
    Check(Status >= 0, "NtCreateToken", Status);
    if (Status < 0) return;

    One.Groups[0].Sid = Guests;
    One.Groups[0].Attributes = SE_GROUP_ENABLED;
    memset(Buffer, 0x55, sizeof(Buffer));
    Size = 0;
    Ok = AdjustTokenGroups(New, FALSE, &One, 4, Previous, &Size);
    Check(!Ok && GetLastError() == ERROR_INSUFFICIENT_BUFFER, "sin sitio para lo anterior", GetLastError());
    Check(Size > sizeof(TOKEN_GROUPS) && Size <= sizeof(Buffer), "dice cuanto falta", Size);
    Check(Group(New, TokenGroups, Guests) == 0, "y no cambia nada", Group(New, TokenGroups, Guests));
    Ok = AdjustTokenGroups(New, FALSE, &One, sizeof(Buffer), Previous, &Size);
    Check(Ok && !GetLastError(), "activar un grupo", GetLastError());
    Check(Group(New, TokenGroups, Guests) == SE_GROUP_ENABLED, "queda activo", Group(New, TokenGroups, Guests));
    Check(Previous->GroupCount == 1, "lo anterior: un grupo", Previous->GroupCount);
    Check((PBYTE)Previous->Groups[0].Sid > Buffer && (PBYTE)Previous->Groups[0].Sid < Buffer + Size, "con su SID en el bufer", 0);
    if ((PBYTE)Previous->Groups[0].Sid > Buffer && (PBYTE)Previous->Groups[0].Sid < Buffer + Size)
    {
        Check(EqualSid(Previous->Groups[0].Sid, Guests) && Previous->Groups[0].Attributes == 0, "y como estaba", Previous->Groups[0].Attributes);
        Ok = AdjustTokenGroups(New, FALSE, Previous, 0, NULL, NULL);
        Check(Ok && Group(New, TokenGroups, Guests) == 0, "dejarlo como estaba", GetLastError());
    }

    One.Groups[0].Sid = Users;
    One.Groups[0].Attributes = 0;
    Ok = AdjustTokenGroups(New, FALSE, &One, 0, NULL, NULL);
    Check(Ok && Group(New, TokenGroups, Users) == SE_GROUP_ENABLED_BY_DEFAULT, "desactivar uno opcional", Group(New, TokenGroups, Users));
    Check(Allowed(New, "O:SYG:SYD:(A;;KA;;;BU)") == 0, "ya no cuenta", Allowed(New, "O:SYG:SYD:(A;;KA;;;BU)"));
    One.Groups[0].Sid = Guests;
    One.Groups[0].Attributes = SE_GROUP_ENABLED;
    AdjustTokenGroups(New, FALSE, &One, 0, NULL, NULL);
    Check(Allowed(New, "O:SYG:SYD:(A;;KA;;;BG)") == KEY_ALL_ACCESS, "y el activado si", Allowed(New, "O:SYG:SYD:(A;;KA;;;BG)"));

    Ok = AdjustTokenGroups(New, TRUE, NULL, 0, NULL, NULL);
    Check(Ok, "volver a los de fabrica", GetLastError());
    Check(Group(New, TokenGroups, Users) == (SE_GROUP_ENABLED_BY_DEFAULT | SE_GROUP_ENABLED), "Usuarios activo", Group(New, TokenGroups, Users));
    Check(Group(New, TokenGroups, Guests) == 0, "Invitados no", Group(New, TokenGroups, Guests));
    CloseHandle(New);
}

static DWORD WINAPI Nothing(PVOID Context)
{
    return 5;
}

/* Lo que ve de si mismo un proceso con el token restringido: 0 si todo va bien */
static int Child(HANDLE Token)
{
    ULONG Attributes = Group(Token, TokenGroups, Known(WinBuiltinAdministratorsSid));
    int Wrong = 0, i;
    DWORD Code;

    /* Con SID restrictivos ni siquiera puede abrir su token */
    if (Attributes != ~0u && (Attributes & SE_GROUP_ENABLED)) Wrong |= 1;

    /* Aunque su descriptor no le deje abrirse, a si mismo se lo puede hacer casi todo */
    for (i = 0; i < 3; i++)
    {
        HANDLE Thread = CreateThread(NULL, 0, Nothing, NULL, 0, NULL);

        if (!Thread) { Wrong |= 2 << i; continue; }
        WaitForSingleObject(Thread, 10000);
        if (!GetExitCodeThread(Thread, &Code) || Code != 5) Wrong |= 16;
        CloseHandle(Thread);
    }
    if (!VirtualAllocEx(GetCurrentProcess(), NULL, 4096, MEM_COMMIT, PAGE_READWRITE)) Wrong |= 32;
    if (!SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL)) Wrong |= 64;
    return Wrong;
}

static void Run(HANDLE Token, const char *Text)
{
    STARTUPINFOA Startup = { sizeof(Startup) };
    PROCESS_INFORMATION Process;
    char Line[MAX_PATH + 16];
    DWORD Code = ~0u;
    BOOL Ok;

    GetModuleFileNameA(NULL, Line, MAX_PATH);
    strcat(Line, " limitado");
    fflush(stdout);
    Ok = CreateProcessAsUserA(Token, NULL, Line, NULL, NULL, TRUE, 0, NULL, NULL, &Startup, &Process);
    if (Ok)
    {
        WaitForSingleObject(Process.hProcess, 60000);
        GetExitCodeProcess(Process.hProcess, &Code);
        CloseHandle(Process.hThread);
        CloseHandle(Process.hProcess);
    }
    Check(Ok && Code == 0, Text, Ok ? Code : GetLastError());
}

/* Como los de la caja de arena de Chrome: solo pasa lo que tambien se les da a los SID restrictivos */
static void Sandboxed(HANDLE Token)
{
    SID_AND_ATTRIBUTES Disable = { Known(WinBuiltinAdministratorsSid) };
    SID_AND_ATTRIBUTES Restrict[3] = { { Known(WinWorldSid) }, { Known(WinBuiltinUsersSid) }, { Known(WinRestrictedCodeSid) } };
    HANDLE Limited;

    if (!CreateRestrictedToken(Token, DISABLE_MAX_PRIVILEGE, 1, &Disable, 0, NULL, 3, Restrict, &Limited))
    {
        Check(FALSE, "token de caja de arena", GetLastError());
        return;
    }
    Run(Limited, "un proceso restringido crea hilos");
    CloseHandle(Limited);
}

int main(int argc, char **argv)
{
    HANDLE Token = NULL;

    setvbuf(stdout, NULL, _IONBF, 0);
    SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS);
    OpenProcessToken(GetCurrentProcess(), TOKEN_ALL_ACCESS, &Token);

    if (argc > 1) return Child(Token);

    Restricted(Token);
    Mandatory(Token);
    Optional(Token);
    Sandboxed(Token);
    printf("tokens: %d pruebas, %d fallos\n", Tests, Failures);
    return Failures != 0;
}
