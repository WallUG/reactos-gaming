/*
 * PROJECT:     ReactOS Gaming tools
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     VirtualProtect and VirtualQuery on the views of a section
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * x86_64-w64-mingw32-gcc -O2 -Wall -o viewprot64.exe viewprot.c (and i686 for x86)
 */

#define __USE_MINGW_ANSI_STDIO 1
#define _WIN32_WINNT 0x0600
#include <windows.h>
#include <stdio.h>
#include <string.h>

#ifndef STATUS_GUARD_PAGE_VIOLATION
#define STATUS_GUARD_PAGE_VIOLATION ((DWORD)0x80000001)
#endif

static int Tests, Failures;

#define ok(c, ...) do { Tests++; if (!(c)) { Failures++; printf("FALLO %d: ", __LINE__); printf(__VA_ARGS__); } } while (0)

/* Un acceso que puede fallar: 0 si va bien, o el codigo de la excepcion */
DWORD __cdecl RawRead(volatile char *Address);
DWORD __cdecl RawWrite(volatile char *Address, char Value);
extern char RawReadAt[], RawWriteAt[], RawReturn[];

#ifdef _WIN64
asm(".text\n"
    ".globl RawRead\nRawRead:\n"
    ".globl RawReadAt\nRawReadAt: movb (%rcx), %al\n"
    "    xorl %eax, %eax\n    ret\n"
    ".globl RawWrite\nRawWrite:\n"
    ".globl RawWriteAt\nRawWriteAt: movb %dl, (%rcx)\n"
    "    xorl %eax, %eax\n"
    ".globl RawReturn\nRawReturn: ret\n");
#define PC Rip
#define RESULT Rax
#else
asm(".text\n"
    ".globl _RawRead\n_RawRead: movl 4(%esp), %ecx\n"
    ".globl _RawReadAt\n_RawReadAt: movb (%ecx), %al\n"
    "    xorl %eax, %eax\n    ret\n"
    ".globl _RawWrite\n_RawWrite: movl 4(%esp), %ecx\n    movb 8(%esp), %al\n"
    ".globl _RawWriteAt\n_RawWriteAt: movb %al, (%ecx)\n"
    "    xorl %eax, %eax\n"
    ".globl _RawReturn\n_RawReturn: ret\n");
#define PC Eip
#define RESULT Eax
#endif

static LONG CALLBACK Handler(EXCEPTION_POINTERS *Info)
{
    CONTEXT *Context = Info->ContextRecord;
    if (Context->PC != (ULONG_PTR)RawReadAt && Context->PC != (ULONG_PTR)RawWriteAt) return EXCEPTION_CONTINUE_SEARCH;
    Context->PC = (ULONG_PTR)RawReturn;
    Context->RESULT = Info->ExceptionRecord->ExceptionCode;
    return EXCEPTION_CONTINUE_EXECUTION;
}

static DWORD Caught;
#define Read(Address) (Caught = RawRead(Address))
#define Write(Address, Value) (Caught = RawWrite(Address, Value))

static DWORD Query(void *Address)
{
    MEMORY_BASIC_INFORMATION Info;
    if (!VirtualQuery(Address, &Info, sizeof(Info))) return ~0u;
    return Info.State == MEM_COMMIT ? Info.Protect : 0;
}

/* Cambia una pagina y comprueba la proteccion anterior y la nueva */
#define CHANGE(Address, New, Expected) do { \
    DWORD Old_ = 0; \
    ok(VirtualProtect(Address, 0x1000, New, &Old_), "VirtualProtect(%#x): error %lu\n", New, GetLastError()); \
    ok(Old_ == (Expected), "proteccion anterior %#lx, se esperaba %#x\n", Old_, Expected); \
    ok(Query(Address) == (New), "VirtualQuery %#lx tras pedir %#x\n", Query(Address), New); } while (0)

#define REFUSE(Address, New) do { \
    DWORD Old_, Error_; BOOL Ret_; \
    SetLastError(0); \
    Ret_ = VirtualProtect(Address, 0x1000, New, &Old_); Error_ = GetLastError(); \
    ok(!Ret_ && Error_ == ERROR_INVALID_PARAMETER, "VirtualProtect(%#x) da %d, error %lu\n", New, Ret_, Error_); } while (0)

int main(void);

static char Path[MAX_PATH];

static char FileByte(DWORD Offset)
{
    HANDLE File = CreateFileA(Path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    DWORD Size;
    char Value = '?';
    SetFilePointer(File, Offset, NULL, FILE_BEGIN);
    if (!ReadFile(File, &Value, 1, &Size, NULL)) Value = '!';
    CloseHandle(File);
    return Value;
}

static void MakeFile(void)
{
    static char Data[0x4000];
    HANDLE File;
    DWORD Size;
    memset(Data, 'a', sizeof(Data));
    File = CreateFileA(Path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    ok(File != INVALID_HANDLE_VALUE, "CreateFile: error %lu\n", GetLastError());
    WriteFile(File, Data, sizeof(Data), &Size, NULL);
    CloseHandle(File);
}

static void TestFile(void)
{
    HANDLE File, Section, Second;
    char *View, *Other;

    /* Un fichero abierto para leer no se puede acabar escribiendo */
    MakeFile();
    File = CreateFileA(Path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    Section = CreateFileMappingA(File, NULL, PAGE_READONLY, 0, 0, NULL);
    View = MapViewOfFile(Section, FILE_MAP_READ, 0, 0, 0);
    ok(View != NULL, "MapViewOfFile: error %lu\n", GetLastError());
    ok(View[0] == 'a', "vista: %c\n", View[0]);
    REFUSE(View, PAGE_READWRITE);
    REFUSE(View, PAGE_EXECUTE_READ);
    ok(Write(View, 'b') == STATUS_ACCESS_VIOLATION, "se escribe en una vista de lectura: %#lx\n", Caught);
    CHANGE(View, PAGE_NOACCESS, PAGE_READONLY);
    ok(Read(View) == STATUS_ACCESS_VIOLATION, "se lee una pagina sin acceso: %#lx\n", Caught);
    CHANGE(View, PAGE_READONLY, PAGE_NOACCESS);
    ok(!Read(View), "no se lee: %#lx\n", Caught);
    UnmapViewOfFile(View);
    CloseHandle(Section);
    CloseHandle(File);
    ok(FileByte(0) == 'a', "el fichero ha cambiado: %c\n", FileByte(0));

    /* Copia al escribir */
    MakeFile();
    File = CreateFileA(Path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    Section = CreateFileMappingA(File, NULL, PAGE_READWRITE, 0, 0, NULL);
    View = MapViewOfFile(Section, FILE_MAP_COPY, 0, 0, 0);
    Other = MapViewOfFile(Section, FILE_MAP_WRITE, 0, 0, 0);
    ok(View && Other, "MapViewOfFile: error %lu\n", GetLastError());
    ok(Query(View) == PAGE_WRITECOPY, "vista de copia: %#lx\n", Query(View));
    REFUSE(View, PAGE_READWRITE);
    ok(!Write(View, 'b') && View[0] == 'b', "no se escribe en la copia: %#lx\n", Caught);
    ok(Other[0] == 'a', "la copia no es privada\n");
    ok(!Write(Other + 0x1000, 'c') && View[0x1000] == 'c', "una pagina sin copiar no es la del fichero\n");
    UnmapViewOfFile(View);
    UnmapViewOfFile(Other);
    CloseHandle(Section);
    CloseHandle(File);
    ok(FileByte(0) == 'a' && FileByte(0x1000) == 'c', "fichero: %c %c\n", FileByte(0), FileByte(0x1000));

    /* La primera seccion del fichero es de copia, la segunda no */
    MakeFile();
    File = CreateFileA(Path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    Section = CreateFileMappingA(File, NULL, PAGE_WRITECOPY, 0, 0, NULL);
    View = MapViewOfFile(Section, FILE_MAP_COPY, 0, 0, 0);
    ok(View != NULL, "MapViewOfFile: error %lu\n", GetLastError());
    ok(Query(View) == PAGE_WRITECOPY, "vista de una seccion de copia: %#lx\n", Query(View));
    ok(!Write(View, 'b'), "no se escribe: %#lx\n", Caught);
    ok(Query(View) == PAGE_READWRITE, "pagina ya copiada: %#lx\n", Query(View));
    Second = CreateFileMappingA(File, NULL, PAGE_READWRITE, 0, 0, NULL);
    Other = MapViewOfFile(Second, FILE_MAP_WRITE, 0, 0, 0);
    ok(Other && Other[0] == 'a', "MapViewOfFile: error %lu\n", GetLastError());
    ok(!Write(Other, 'd'), "no se escribe: %#lx\n", Caught);
    ok(View[0] == 'b', "la copia ha cambiado: %c\n", View[0]);
    UnmapViewOfFile(Other);
    CloseHandle(Second);
    UnmapViewOfFile(View);
    CloseHandle(Section);
    CloseHandle(File);
    ok(FileByte(0) == 'd', "la escritura en la segunda seccion se pierde: %c\n", FileByte(0));
    DeleteFileA(Path);
}

static void TestShared(void)
{
    static const char Code[] = { 0x90, 0xb8, 0x2a, 0, 0, 0, 0xc3 };
    MEMORY_BASIC_INFORMATION Info;
    HANDLE Section;
    char *View, *Other;
    int Round, i;
    DWORD Old;

    Section = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 0x8000, NULL);
    View = MapViewOfFile(Section, FILE_MAP_WRITE, 0, 0, 0);
    Other = MapViewOfFile(Section, FILE_MAP_WRITE, 0, 0, 0);
    ok(View && Other, "MapViewOfFile: error %lu\n", GetLastError());
    /* Primero sin haber tocado la pagina, despues con ella en uso */
    for (Round = 0; Round < 2; Round++)
    {
        char *Page = View + 0x1000 + Round * 0x3000, *Twin = Other + (Page - View);

        if (Round) ok(!Write(Page, 'x') && Twin[0] == 'x', "no se comparte\n");
        ok(Query(Page) == PAGE_READWRITE, "pagina compartida: %#lx\n", Query(Page));
        CHANGE(Page, PAGE_READONLY, PAGE_READWRITE);
        ok(Query(Page - 0x1000) == PAGE_READWRITE && Query(Page + 0x1000) == PAGE_READWRITE, "cambian las vecinas\n");
        ok(VirtualQuery(Page - 0x1000, &Info, sizeof(Info)) && Info.RegionSize == 0x1000, "tamano de la region: %#lx\n", (DWORD)Info.RegionSize);
        ok(Info.Type == MEM_MAPPED, "tipo: %#lx\n", Info.Type);
        ok(!Read(Page), "no se lee: %#lx\n", Caught);
        ok(Write(Page, 'z') == STATUS_ACCESS_VIOLATION, "se escribe en una pagina de lectura: %#lx\n", Caught);
        ok(Query(Page) == PAGE_READONLY, "tras leer: %#lx\n", Query(Page));
        ok(!Write(Twin, 'y') && Page[0] == 'y', "la otra vista tambien cambia\n");
        CHANGE(Page, PAGE_NOACCESS, PAGE_READONLY);
        ok(Read(Page) == STATUS_ACCESS_VIOLATION, "se lee una pagina sin acceso: %#lx\n", Caught);
        ok(!Write(Twin, 'w'), "la otra vista no se escribe: %#lx\n", Caught);
        CHANGE(Page, PAGE_READWRITE, PAGE_NOACCESS);
        ok(Page[0] == 'w', "se pierde el contenido: %c\n", Page[0]);
        ok(!Write(Page, 'v') && Twin[0] == 'v', "no se escribe: %#lx\n", Caught);
        CHANGE(Page, PAGE_READWRITE | PAGE_GUARD, PAGE_READWRITE);
        ok(Read(Page) == STATUS_GUARD_PAGE_VIOLATION, "guarda: %#lx\n", Caught);
        ok(Query(Page) == PAGE_READWRITE, "tras la guarda: %#lx\n", Query(Page));
        ok(!Read(Page) && Page[0] == 'v', "tras la guarda no se lee: %#lx\n", Caught);
        REFUSE(Page, PAGE_EXECUTE_READ);
        REFUSE(Page, PAGE_EXECUTE_READWRITE);
        CHANGE(Page, PAGE_WRITECOPY, PAGE_READWRITE);
        ok(!Write(Page, 'u') && Page[0] == 'u' && Twin[0] == 'v', "copia al escribir: %#lx %c\n", Caught, Twin[0]);
    }
    UnmapViewOfFile(View);
    UnmapViewOfFile(Other);

    /* Una vista de copia, con la pagina ya copiada */
    View = MapViewOfFile(Section, FILE_MAP_COPY, 0, 0, 0);
    Other = MapViewOfFile(Section, FILE_MAP_WRITE, 0, 0, 0);
    Other[0] = 'a';
    ok(Query(View) == PAGE_WRITECOPY, "vista de copia: %#lx\n", Query(View));
    ok(View[0] == 'a', "vista de copia: %c\n", View[0]);
    ok(Query(View) == PAGE_WRITECOPY, "vista de copia leida: %#lx\n", Query(View));
    REFUSE(View, PAGE_READWRITE);
    ok(!Write(View, 'b') && Other[0] == 'a', "copia: %#lx\n", Caught);
    ok(Query(View) == PAGE_READWRITE, "pagina ya copiada: %#lx\n", Query(View));
    CHANGE(View, PAGE_READONLY, PAGE_READWRITE);
    ok(Write(View, 'c') == STATUS_ACCESS_VIOLATION, "se escribe: %#lx\n", Caught);
    CHANGE(View, PAGE_NOACCESS, PAGE_READONLY);
    ok(Read(View) == STATUS_ACCESS_VIOLATION, "se lee: %#lx\n", Caught);
    ok(VirtualProtect(View, 0x1000, PAGE_WRITECOPY, &Old) && Old == PAGE_NOACCESS, "de vuelta a copia: %#lx\n", Old);
    ok(View[0] == 'b', "se pierde la copia: %c\n", View[0]);
    ok(!Write(View, 'd') && View[0] == 'd' && Other[0] == 'a', "copia: %#lx\n", Caught);
    UnmapViewOfFile(View);
    UnmapViewOfFile(Other);
    CloseHandle(Section);

    /* Solo reservada */
    Section = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE | SEC_RESERVE, 0, 0x10000, NULL);
    View = MapViewOfFile(Section, FILE_MAP_WRITE, 0, 0, 0);
    ok(View != NULL, "MapViewOfFile: error %lu\n", GetLastError());
    SetLastError(0);
    ok(!VirtualProtect(View, 0x1000, PAGE_READONLY, &Old) && GetLastError() == ERROR_INVALID_ADDRESS,
       "VirtualProtect en memoria reservada: error %lu\n", GetLastError());
    ok(Query(View) == 0, "estado: %#lx\n", Query(View));
    ok(VirtualAlloc(View, 0x2000, MEM_COMMIT, PAGE_READWRITE) == View, "VirtualAlloc: error %lu\n", GetLastError());
    CHANGE(View, PAGE_READONLY, PAGE_READWRITE);
    ok(!Read(View) && Write(View, 1) == STATUS_ACCESS_VIOLATION, "se escribe: %#lx\n", Caught);
    ok(!Write(View + 0x1000, 1), "no se escribe: %#lx\n", Caught);
    ok(VirtualAlloc(View, 0x1000, MEM_COMMIT, PAGE_READWRITE) == View, "VirtualAlloc: error %lu\n", GetLastError());
    ok(Query(View) == PAGE_READWRITE && !Write(View, 1), "VirtualAlloc no cambia la proteccion: %#lx\n", Query(View));
    ok(VirtualAlloc(View, 0x1000, MEM_COMMIT, PAGE_READONLY) == View, "VirtualAlloc: error %lu\n", GetLastError());
    ok(Query(View) == PAGE_READONLY, "VirtualAlloc no cambia la proteccion: %#lx\n", Query(View));
    ok(!VirtualProtect(View, 0x3000, PAGE_READWRITE, &Old), "VirtualProtect con una pagina reservada\n");
    ok(Query(View) == PAGE_READONLY, "ha cambiado a medias: %#lx\n", Query(View));
    UnmapViewOfFile(View);
    CloseHandle(Section);

    /* Codigo generado en memoria compartida */
    Section = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_EXECUTE_READWRITE, 0, 0x4000, NULL);
    View = MapViewOfFile(Section, FILE_MAP_WRITE | FILE_MAP_EXECUTE, 0, 0, 0);
    ok(View != NULL, "MapViewOfFile: error %lu\n", GetLastError());
    ok(Query(View) == PAGE_EXECUTE_READWRITE, "vista ejecutable: %#lx\n", Query(View));
    for (i = 0; i < 2; i++)
    {
        memcpy(View, Code, sizeof(Code));
        View[2] = 42 + i;
        CHANGE(View, PAGE_EXECUTE_READ, PAGE_EXECUTE_READWRITE);
        FlushInstructionCache(GetCurrentProcess(), View, 0x1000);
        ok(((int (*)(void))(ULONG_PTR)View)() == 42 + i, "el codigo no devuelve lo suyo\n");
        ok(Write(View, 0) == STATUS_ACCESS_VIOLATION, "se escribe en el codigo: %#lx\n", Caught);
        CHANGE(View, PAGE_EXECUTE_READWRITE, PAGE_EXECUTE_READ);
    }
    UnmapViewOfFile(View);
    CloseHandle(Section);
}

/* Cada hilo cambia sus paginas mientras los demas usan las suyas */
#define THREADS 4
#define PAGES 16
static char *Common;
static HANDLE CommonSection;

static DWORD WINAPI Stress(void *Parameter)
{
    int Id = (int)(INT_PTR)Parameter, i, Bad = 0;
    char *Mine = Common + Id * PAGES * 0x1000, *Twin;
    DWORD Old, End = GetTickCount() + 4000, Seed = Id + 1;

    Twin = MapViewOfFile(CommonSection, FILE_MAP_WRITE, 0, 0, 0);
    if (!Twin) return 1000;
    for (i = 1; GetTickCount() < End; i++)
    {
        char *Page, *Same;
        Seed = Seed * 1103515245 + 12345;
        Page = Mine + ((Seed >> 16) % PAGES) * 0x1000;
        Same = Twin + (Page - Common);
        if (RawWrite(Page, (char)i)) Bad++;
        if (*(volatile char *)Same != (char)i) Bad++;
        if (!VirtualProtect(Page, 0x1000, (Seed & 0x100000) ? PAGE_READONLY : PAGE_NOACCESS, &Old) || Old != PAGE_READWRITE) Bad++;
        if (RawWrite(Page, 0) != STATUS_ACCESS_VIOLATION) Bad++;
        *(volatile char *)Same = (char)(i + 1);
        if (!VirtualProtect(Page, 0x1000, PAGE_READWRITE, &Old) || Old == PAGE_READWRITE) Bad++;
        if (*(volatile char *)Page != (char)(i + 1)) Bad++;
        if (!(i & 63)) { UnmapViewOfFile(Twin); Twin = MapViewOfFile(CommonSection, FILE_MAP_WRITE, 0, 0, 0); if (!Twin) return 1000; }
    }
    UnmapViewOfFile(Twin);
    return Bad;
}

static void TestThreads(void)
{
    LARGE_INTEGER Start, End, Frequency;
    HANDLE Threads[THREADS];
    DWORD Bad = 0, Code, Old;
    int i, Count = 200, Kind;
    char *Memory;

    CommonSection = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, THREADS * PAGES * 0x1000, NULL);
    Common = MapViewOfFile(CommonSection, FILE_MAP_WRITE, 0, 0, 0);
    for (i = 0; i < THREADS; i++) Threads[i] = CreateThread(NULL, 0, Stress, (void *)(INT_PTR)i, 0, NULL);
    for (i = 0; i < THREADS; i++)
    {
        WaitForSingleObject(Threads[i], INFINITE);
        GetExitCodeThread(Threads[i], &Code);
        CloseHandle(Threads[i]);
        Bad += Code;
    }
    ok(!Bad, "%lu errores con %d hilos\n", Bad, THREADS);
    UnmapViewOfFile(Common);
    CloseHandle(CommonSection);

    QueryPerformanceFrequency(&Frequency);
    for (Kind = 0; Kind < 2; Kind++)
    {
        SIZE_T Size = 256 * 0x1000;
        CommonSection = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, Size, NULL);
        Memory = Kind ? MapViewOfFile(CommonSection, FILE_MAP_WRITE, 0, 0, 0) : VirtualAlloc(NULL, Size, MEM_COMMIT, PAGE_READWRITE);
        memset(Memory, 1, Size);
        QueryPerformanceCounter(&Start);
        for (i = 0; i < Count; i++) VirtualProtect(Memory, Size, (i & 1) ? PAGE_READWRITE : PAGE_READONLY, &Old);
        QueryPerformanceCounter(&End);
        printf("  cambiar 256 paginas de memoria %s: %.1f us\n", Kind ? "compartida" : "privada",
               (End.QuadPart - Start.QuadPart) * 1e6 / Frequency.QuadPart / Count);
        if (Kind) UnmapViewOfFile(Memory); else VirtualFree(Memory, 0, MEM_RELEASE);
        CloseHandle(CommonSection);
    }
}

static void TestImage(void)
{
    MEMORY_BASIC_INFORMATION Info;
    static int Data = 5;
    DWORD Old, Same;

    ok(VirtualQuery(main, &Info, sizeof(Info)) && Info.Type == MEM_IMAGE && Info.AllocationProtect == PAGE_EXECUTE_WRITECOPY,
       "imagen: tipo %#lx, %#lx\n", Info.Type, Info.AllocationProtect);
    ok(VirtualProtect(RawRead, 1, PAGE_EXECUTE_READWRITE, &Old), "VirtualProtect: error %lu\n", GetLastError());
    ok(!Write((char *)RawRead, *(char *)RawRead), "no se escribe en el codigo: %#lx\n", Caught);
    ok(VirtualProtect(RawRead, 1, Old, &Same), "VirtualProtect: error %lu\n", GetLastError());
    ok(!Write((char *)&Data, 6) && Data == 6, "no se escriben los datos: %#lx\n", Caught);
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS);
    AddVectoredExceptionHandler(1, Handler);
    GetTempPathA(sizeof(Path) - 16, Path);
    strcat(Path, "viewprot.bin");
    TestFile();
    TestImage();
    TestShared();
    TestThreads();
    printf("proteccion de vistas: %d pruebas, %d fallos\n", Tests, Failures);
    return Failures != 0;
}
