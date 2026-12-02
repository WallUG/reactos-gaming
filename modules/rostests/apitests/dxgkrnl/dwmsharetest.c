/*
 * Prueba de objetos compartidos reales de dwmapi (P3).
 */
#include <windows.h>
#include <dwmapi.h>
#include <reactos/rddm/dxgcompositor.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

#define TEST_FORMAT_B8G8R8A8_UNORM 87
#define TEST_CLASS_NAME L"DwmShareTestWindow"

typedef HRESULT (WINAPI *PFN_DWMENABLECOMPOSITION)(UINT);
typedef HRESULT (WINAPI *PFN_DWMISCOMPOSITIONENABLED)(BOOL *);
typedef HRESULT (WINAPI *PFN_DWMPDXGETWINDOWSHAREDSURFACE)(
    HWND, LUID, HMONITOR, DWORD, ULONG *, HANDLE *, UINT64 *);
typedef HRESULT (WINAPI *PFN_DWMPDXUPDATEWINDOWSHAREDSURFACE)(
    HWND, UINT64, DWORD, HMONITOR, RECT *);

static PFN_DWMENABLECOMPOSITION pDwmEnableComposition;
static PFN_DWMISCOMPOSITIONENABLED pDwmIsCompositionEnabled;
static PFN_DWMPDXGETWINDOWSHAREDSURFACE pDwmpDxGetWindowSharedSurface;
static PFN_DWMPDXUPDATEWINDOWSHAREDSURFACE pDwmpDxUpdateWindowSharedSurface;

static
DWORD
RunChild(
    _In_ int argc,
    _In_reads_(argc) char **argv)
{
    WCHAR SectionName[96];
    HANDLE Section;
    PDXGKRNL_REDIRECTION_HEADER Header;
    PULONG Pixels;
    ULONG UpdateId;
    ULONG HwndValue;
    ULONG Pid;
    ULONG ExpectedWidth = 16;
    ULONG ExpectedHeight = 16;

    if (argc != 5 && argc != 7)
        return 90;
    if (argc == 7)
    {
        ExpectedWidth = (ULONG)strtoul(argv[5], NULL, 10);
        ExpectedHeight = (ULONG)strtoul(argv[6], NULL, 10);
    }

    Pid = (ULONG)strtoul(argv[2], NULL, 16);
    HwndValue = (ULONG)strtoul(argv[3], NULL, 16);
    UpdateId = (ULONG)strtoul(argv[4], NULL, 10);
    wsprintfW(SectionName, L"DxgKrnlWindowSurface_%08lx_%08x", Pid, HwndValue);

    Section = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, SectionName);
    if (!Section)
        return 91;
    Header = MapViewOfFile(Section, FILE_MAP_ALL_ACCESS, 0, 0, 0);
    if (!Header)
    {
        CloseHandle(Section);
        return 92;
    }

    Pixels = (PULONG)((PUCHAR)Header + DXGKRNL_REDIRECTION_PIXEL_OFFSET);
    if (Header->Magic != DXGKRNL_REDIRECTION_MAGIC ||
        Header->Sequence != UpdateId ||
        Header->ComposedSequence != UpdateId || Header->ComposedCount < 1 ||
        Header->SourceRect.Left != 0 || Header->SourceRect.Top != 0 ||
        Header->SourceRect.Right != (LONG)ExpectedWidth ||
        Header->SourceRect.Bottom != (LONG)ExpectedHeight ||
        Pixels[0] != 0x11223344 || Pixels[1] != 0x55667788 ||
        Pixels[2] != 0x99aabbcc || Pixels[3] != 0xddeeff00)
    {
        wprintf(L"dwmsharetest child: contenido incorrecto seq=%lu rect=%ld,%ld-%ld,%ld pix=%08lx\n",
                Header->Sequence,
                Header->SourceRect.Left, Header->SourceRect.Top,
                Header->SourceRect.Right, Header->SourceRect.Bottom,
                Pixels[0]);
        UnmapViewOfFile(Header);
        CloseHandle(Section);
        return 93;
    }

    UnmapViewOfFile(Header);
    CloseHandle(Section);
    wprintf(L"dwmsharetest child: contenido y lifetime OK\n");
    return 0;
}

typedef struct _TEST_UPDATE
{
    HWND Window;
    HANDLE Section;
    UINT64 UpdateId;
    HRESULT Status;
    BOOL Resize;
    ULONG NewWidth;
    ULONG NewHeight;
} TEST_UPDATE, *PTEST_UPDATE;

static
DWORD WINAPI
UpdateWorker(
    _Inout_ LPVOID Parameter)
{
    PTEST_UPDATE Update = Parameter;
    ULONG Format = TEST_FORMAT_B8G8R8A8_UNORM;
    PDXGKRNL_REDIRECTION_HEADER Header;
    PULONG Pixels;
    RECT Rect = {0, 0, 16, 16};

    if (Update->Resize)
    {
        RECT Client;

        if (!SetWindowPos(Update->Window, NULL, 0, 0,
                          Update->NewWidth, Update->NewHeight,
                          SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE))
            return 4;
        if (!GetClientRect(Update->Window, &Client))
            return 5;
        Rect = Client;
        Update->NewWidth = Client.right - Client.left;
        Update->NewHeight = Client.bottom - Client.top;
    }

    Update->Section = NULL;
    Update->UpdateId = 0;
    Update->Status = pDwmpDxGetWindowSharedSurface(Update->Window, (LUID){0}, NULL, 0,
                                                   &Format, &Update->Section,
                                                   &Update->UpdateId);
    if (FAILED(Update->Status))
        return 1;

    Header = MapViewOfFile(Update->Section, FILE_MAP_ALL_ACCESS, 0, 0, 0);
    if (!Header)
        return 2;
    Pixels = (PULONG)((PUCHAR)Header + DXGKRNL_REDIRECTION_PIXEL_OFFSET);
    Pixels[0] = 0x11223344;
    Pixels[1] = 0x55667788;
    Pixels[2] = 0x99aabbcc;
    Pixels[3] = 0xddeeff00;
    UnmapViewOfFile(Header);

    Update->Status = pDwmpDxUpdateWindowSharedSurface(Update->Window,
                                                       Update->UpdateId,
                                                       0, NULL, &Rect);
    CloseHandle(Update->Section);
    Update->Section = NULL;
    return FAILED(Update->Status) ? 3 : 0;
}

static
DWORD
RunChildProcess(
    _In_ HWND Window,
    _In_ ULONG UpdateId,
    _In_ PCSTR Executable,
    _In_ ULONG ExpectedWidth,
    _In_ ULONG ExpectedHeight)
{
    STARTUPINFOA Startup;
    PROCESS_INFORMATION Process;
    CHAR Command[256];
    DWORD ExitCode = 1;

    ZeroMemory(&Startup, sizeof(Startup));
    Startup.cb = sizeof(Startup);
    ZeroMemory(&Process, sizeof(Process));
    _snprintf(Command, sizeof(Command),
              "\"%s\" --child %lx %lx %lu %lu %lu", Executable,
              GetCurrentProcessId(), (ULONG)(ULONG_PTR)Window, UpdateId,
              ExpectedWidth, ExpectedHeight);
    if (!CreateProcessA(NULL, Command, NULL, NULL, FALSE, 0, NULL, NULL,
                        &Startup, &Process))
        return 100;
    WaitForSingleObject(Process.hProcess, 10000);
    GetExitCodeProcess(Process.hProcess, &ExitCode);
    CloseHandle(Process.hThread);
    CloseHandle(Process.hProcess);
    return ExitCode;
}

static
HWND
CreateTestWindow(VOID)
{
    static BOOL ClassRegistered = FALSE;
    WNDCLASSEXW Class;
    HWND Window;

    if (!ClassRegistered)
    {
        ZeroMemory(&Class, sizeof(Class));
        Class.cbSize = sizeof(Class);
        Class.lpfnWndProc = DefWindowProcW;
        Class.hInstance = GetModuleHandleW(NULL);
        Class.lpszClassName = TEST_CLASS_NAME;
        if (!RegisterClassExW(&Class) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            return NULL;
        ClassRegistered = TRUE;
    }

    Window = CreateWindowExW(0, TEST_CLASS_NAME, L"dwmsharetest",
                             WS_OVERLAPPEDWINDOW,
                             80, 80, 420, 300,
                             NULL, NULL, Class.hInstance, NULL);
    if (Window)
    {
        ShowWindow(Window, SW_SHOW);
        UpdateWindow(Window);
    }
    return Window;
}

static
DWORD
RunAbandon(VOID)
{
    HANDLE InfoSection;
    HANDLE Ready;
    PULONG Info;
    HWND Window;
    HANDLE Section = NULL;
    UINT64 UpdateId = 0;
    ULONG Format = TEST_FORMAT_B8G8R8A8_UNORM;
    HRESULT Status;

    if (FAILED(pDwmEnableComposition(DWM_EC_ENABLECOMPOSITION)))
        return 30;
    InfoSection = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, L"DxgKrnlAbandonInfo");
    Ready = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"DxgKrnlAbandonReady");
    if (!InfoSection || !Ready)
        return 31;
    Info = MapViewOfFile(InfoSection, FILE_MAP_ALL_ACCESS, 0, 0, 0);
    if (!Info)
        return 32;

    Window = CreateTestWindow();
    if (!Window)
        return 33;
    Status = pDwmpDxGetWindowSharedSurface(Window, (LUID){0}, NULL, 0,
                                          &Format, &Section, &UpdateId);
    if (FAILED(Status) || !Section)
        return 34;

    Info[0] = GetCurrentProcessId();
    Info[1] = (ULONG)(ULONG_PTR)Window;
    MemoryBarrier();
    SetEvent(Ready);

    /* El padre terminara este proceso sin CloseHandle ni DwmEnableComposition. */
    for (;;)
        Sleep(INFINITE);
}

static
DWORD
RunAbandonTest(
    _In_ HWND ExistingWindow,
    _In_ PCSTR Executable)
{
    HANDLE InfoSection;
    HANDLE Ready;
    HANDLE OldSection;
    PULONG Info;
    STARTUPINFOA Startup;
    PROCESS_INFORMATION Process;
    CHAR Command[256];
    WCHAR SectionName[96];
    DWORD ExitCode = 0;
    TEST_UPDATE After;

    InfoSection = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE,
                                     0, 4096, L"DxgKrnlAbandonInfo");
    Ready = CreateEventW(NULL, TRUE, FALSE, L"DxgKrnlAbandonReady");
    if (!InfoSection || !Ready)
        return 40;
    Info = MapViewOfFile(InfoSection, FILE_MAP_ALL_ACCESS, 0, 0, 0);
    if (!Info)
        return 41;
    Info[0] = 0;
    Info[1] = 0;

    ZeroMemory(&Startup, sizeof(Startup));
    Startup.cb = sizeof(Startup);
    ZeroMemory(&Process, sizeof(Process));
    _snprintf(Command, sizeof(Command), "\"%s\" --abandon", Executable);
    if (!CreateProcessA(NULL, Command, NULL, NULL, FALSE, 0, NULL, NULL,
                        &Startup, &Process))
    {
        return 42;
    }
    if (WaitForSingleObject(Ready, 10000) != WAIT_OBJECT_0)
        return 43;

    TerminateProcess(Process.hProcess, 42);
    WaitForSingleObject(Process.hProcess, 5000);
    CloseHandle(Process.hThread);
    CloseHandle(Process.hProcess);
    CloseHandle(Ready);

    if (!Info[0] || !Info[1])
        return 44;

    wsprintfW(SectionName, L"DxgKrnlWindowSurface_%08lx_%08x", Info[0], Info[1]);
    OldSection = OpenFileMappingW(FILE_MAP_READ, FALSE, SectionName);
    if (OldSection)
    {
        CloseHandle(OldSection);
        return 45;
    }
    if (GetLastError() != ERROR_FILE_NOT_FOUND)
        return 46;

    UnmapViewOfFile(Info);
    CloseHandle(InfoSection);

    ZeroMemory(&After, sizeof(After));
    After.Window = ExistingWindow;
    ExitCode = UpdateWorker(&After);
    if (ExitCode || FAILED(After.Status))
        return 47;
    ExitCode = RunChildProcess(ExistingWindow, (ULONG)After.UpdateId,
                               Executable, 16, 16);
    if (ExitCode)
        return 48;
    return 0;
}

int
main(
    _In_ int argc,
    _In_reads_(argc) char **argv)
{
    HWND Window;
    HANDLE Section = NULL;
    PDXGKRNL_REDIRECTION_HEADER Header;
    PULONG Pixels;
    ULONG Format = TEST_FORMAT_B8G8R8A8_UNORM;
    UINT64 UpdateId = 0, SecondUpdateId;
    HRESULT Status;
    TEST_UPDATE Workers[2];
    HANDLE Threads[2];
    DWORD ExitCode;
    ULONG Index;
    BOOL Enabled = FALSE;
    HMODULE DwmModule;

    if (argc > 1 && !strcmp(argv[1], "--child"))
        return (int)RunChild(argc, argv);

    DwmModule = LoadLibraryW(L"dwmapi.dll");
    if (!DwmModule)
        return 20;
    pDwmEnableComposition = (PFN_DWMENABLECOMPOSITION)
        GetProcAddress(DwmModule, "DwmEnableComposition");
    pDwmIsCompositionEnabled = (PFN_DWMISCOMPOSITIONENABLED)
        GetProcAddress(DwmModule, "DwmIsCompositionEnabled");
    pDwmpDxGetWindowSharedSurface = (PFN_DWMPDXGETWINDOWSHAREDSURFACE)
        GetProcAddress(DwmModule, (LPCSTR)100);
    pDwmpDxUpdateWindowSharedSurface = (PFN_DWMPDXUPDATEWINDOWSHAREDSURFACE)
        GetProcAddress(DwmModule, (LPCSTR)101);
    if (!pDwmEnableComposition || !pDwmIsCompositionEnabled ||
        !pDwmpDxGetWindowSharedSurface || !pDwmpDxUpdateWindowSharedSurface)
    {
        return 21;
    }
    if (argc > 1 && !strcmp(argv[1], "--abandon"))
        return (int)RunAbandon();

    if (FAILED(pDwmEnableComposition(DWM_EC_ENABLECOMPOSITION)))
    {
        wprintf(L"dwmsharetest: inicie dwmtest antes de esta prueba\n");
        return 2;
    }
    if (FAILED(pDwmIsCompositionEnabled(&Enabled)) || !Enabled)
        return 3;

    Window = CreateTestWindow();
    if (!Window)
        return 4;

    Status = pDwmpDxGetWindowSharedSurface(Window, (LUID){0}, NULL, 0,
                                          &Format, &Section, &UpdateId);
    if (FAILED(Status) || !Section || !UpdateId)
    {
        wprintf(L"dwmsharetest: Get fallo 0x%08lx\n", Status);
        DestroyWindow(Window);
        return 5;
    }

    Header = MapViewOfFile(Section, FILE_MAP_ALL_ACCESS, 0, 0, 0);
    if (!Header)
        return 6;
    Pixels = (PULONG)((PUCHAR)Header + DXGKRNL_REDIRECTION_PIXEL_OFFSET);
    Pixels[0] = 0x11223344;
    Pixels[1] = 0x55667788;
    Pixels[2] = 0x99aabbcc;
    Pixels[3] = 0xddeeff00;
    UnmapViewOfFile(Header);

    {
        RECT Rect = {0, 0, 16, 16};
        Status = pDwmpDxUpdateWindowSharedSurface(Window, UpdateId, 0, NULL, &Rect);
    }
    if (FAILED(Status))
        return 7;

    ExitCode = RunChildProcess(Window, (ULONG)UpdateId, argv[0], 16, 16);
    if (ExitCode)
    {
        wprintf(L"dwmsharetest: hijo fallo %lu\n", ExitCode);
        return 9;
    }

    CloseHandle(Section);
    Section = NULL;
    SecondUpdateId = 0;
    Status = pDwmpDxGetWindowSharedSurface(Window, (LUID){0}, NULL, 0,
                                          &Format, &Section, &SecondUpdateId);
    if (FAILED(Status) || !Section || SecondUpdateId == UpdateId)
        return 10;

    Status = pDwmpDxUpdateWindowSharedSurface(Window, UpdateId, 0, NULL, NULL);
    if (Status != E_INVALIDARG)
        return 11;

    CloseHandle(Section);
    Section = NULL;

    ZeroMemory(Workers, sizeof(Workers));
    Workers[0].Window = Window;
    Workers[1].Window = CreateTestWindow();
    if (!Workers[1].Window)
        return 14;

    for (Index = 0; Index < 2; Index++)
    {
        Threads[Index] = CreateThread(NULL, 0, UpdateWorker, &Workers[Index], 0, NULL);
        if (!Threads[Index])
            return 15;
    }
    if (WaitForMultipleObjects(2, Threads, TRUE, 15000) != WAIT_OBJECT_0)
        return 16;
    for (Index = 0; Index < 2; Index++)
    {
        DWORD ThreadExit = 0;

        GetExitCodeThread(Threads[Index], &ThreadExit);
        CloseHandle(Threads[Index]);
        if (ThreadExit || FAILED(Workers[Index].Status))
            return 17;
        ExitCode = RunChildProcess(Workers[Index].Window,
                                   (ULONG)Workers[Index].UpdateId, argv[0], 16, 16);
        if (ExitCode)
            return 18;
    }
    DestroyWindow(Workers[1].Window);

    Workers[0].Resize = TRUE;
    Workers[0].NewWidth = 360;
    Workers[0].NewHeight = 260;
    ExitCode = UpdateWorker(&Workers[0]);
    if (ExitCode || FAILED(Workers[0].Status))
        return 50;
    ExitCode = RunChildProcess(Window, (ULONG)Workers[0].UpdateId,
                               argv[0], Workers[0].NewWidth, Workers[0].NewHeight);
    if (ExitCode)
        return 51;

    ExitCode = RunAbandonTest(Window, argv[0]);
    if (ExitCode)
        return 52;

    if (FAILED(pDwmEnableComposition(DWM_EC_DISABLECOMPOSITION)))
        return 12;

    Section = NULL;
    UpdateId = 0;
    Status = pDwmpDxGetWindowSharedSurface(Window, (LUID){0}, NULL, 0,
                                          &Format, &Section, &UpdateId);
    if (Status != DWM_E_COMPOSITIONDISABLED || Section)
        return 13;

    DestroyWindow(Window);
    UnregisterClassW(TEST_CLASS_NAME, GetModuleHandleW(NULL));
    wprintf(L"dwmsharetest: PASS (objeto real, contenido, handover, dos ventanas, redimensionado, terminacion anormal, UpdateId y fallback)\n");
    return 0;
}
