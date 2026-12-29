/*
 * PROJECT:     ReactOS Gaming tools
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     D3DKMTPresent of one process on the window of another one
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * An OpenGL driver refuses the pixel format of a window of another process, so
 * the GPU process of a browser draws on a hidden window of its own and names
 * the real one with a property. win32k has to place the frame on that window.
 *
 * The display only miniport (WddmDod) is the witness: it remembers the last
 * rectangle that reached it. The LiveCD has it as a manual service.
 *
 * i686-w64-mingw32-gcc -O1 -Wall -D_WIN32_WINNT=0x600 -DDXGKDDI_INTERFACE_VERSION=0x4002
 *     -DD3D_UMD_INTERFACE_VERSION=0x4002 -D__LIBERNT__ -I <arbol>/sdk/include/wddm
 *     -o xpr32.exe xpresent.c -lgdi32
 */

#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <winternl.h>

#ifndef _IRQL_requires_max_
#define _IRQL_requires_max_(Irql)
#endif
#ifndef _IRQL_requires_
#define _IRQL_requires_(Irql)
#endif
#ifndef _IRQL_requires_same_
#define _IRQL_requires_same_
#endif

#include <d3dkmthk.h>

#define PROP_TARGET L"ReactOSPresentTarget"
#define PROP_DONE   L"ReactOSPresentDone"

#define MODE_WIDTH  640
#define MODE_HEIGHT 480

#define WM_TEST_HIDE  (WM_APP + 1)
#define WM_TEST_SHOW  (WM_APP + 2)
#define WM_TEST_CLOSE (WM_APP + 3)

static unsigned Tests, Failures;
static HMODULE Gdi;
static HWND Second;

#define ok(Condition, ...) \
    do { Tests++; if (!(Condition)) { Failures++; printf("FALLO %d: ", __LINE__); printf(__VA_ARGS__); } fflush(stdout); } while (0)

/* The private data that WddmDod answers to KMTQAITYPE_UMDRIVERPRIVATE */
typedef struct
{
    ULONG Signature, Size, CommitVidPnCount, PresentCount, PresentBytes, PresentFailures;
    ULONG FrameBufferChecksum, FrameBufferWidth, FrameBufferHeight, FrameBufferBpp;
    ULONG SourceOwnerCount, LastSourceId, PresentSurfaceCount;
    ULONG_PTR LastSurface;
    ULONG LastSurfaceWidth, LastSurfaceHeight, LastSurfaceBytesPerPixel;
    LONG LastSurfacePitch;
    RECT LastSourceRect, LastTargetRect;
    UINT LastPresentSourceId;
} DOD_DATA;

typedef NTSTATUS (WINAPI *KMT)(void *);

static NTSTATUS Kmt(const char *Name, void *Data)
{
    KMT Function = (KMT)GetProcAddress(Gdi, Name);

    return Function ? Function(Data) : (NTSTATUS)0xC0000139;
}

static D3DKMT_HANDLE Adapter, Device, Surface;

static void Query(DOD_DATA *Data)
{
    D3DKMT_QUERYADAPTERINFO Info = {0};

    ZeroMemory(Data, sizeof(*Data));
    Info.hAdapter = Adapter;
    Info.Type = KMTQAITYPE_UMDRIVERPRIVATE;
    Info.pPrivateDriverData = Data;
    Info.PrivateDriverDataSize = sizeof(*Data);
    Kmt("D3DKMTQueryAdapterInfo", &Info);
}

/* Presents and returns where the frame ended, or an empty rectangle */
static NTSTATUS Present(HWND Window, LONG Left, LONG Top, LONG Width, LONG Height, RECT *Where)
{
    union { D3DKMT_PRESENT Present; BYTE Room[2048]; } Arg;
    DOD_DATA Before, After;
    NTSTATUS Status;

    ZeroMemory(&Arg, sizeof(Arg));
    Arg.Present.hDevice = Device;
    Arg.Present.hWindow = Window;
    Arg.Present.hSource = Surface;
    SetRect(&Arg.Present.SrcRect, 0, 0, Width, Height);
    SetRect(&Arg.Present.DstRect, Left, Top, Left + Width, Top + Height);
    Arg.Present.Flags.Blt = 1;
    Arg.Present.Flags.SrcRectValid = 1;
    Arg.Present.Flags.DstRectValid = 1;

    Query(&Before);
    Status = Kmt("D3DKMTPresent", &Arg);
    Query(&After);

    SetRectEmpty(Where);
    if (After.PresentSurfaceCount == Before.PresentSurfaceCount + 1)
        *Where = After.LastTargetRect;
    return Status;
}

static BOOL Connect(void)
{
    D3DKMT_OPENADAPTERFROMHDC Open = {0};
    D3DKMT_CREATEDEVICE Create = {0};
    D3DKMT_CREATESTANDARDALLOCATION Standard = {0};
    D3DDDI_ALLOCATIONINFO Info = {0};
    D3DKMT_CREATEALLOCATION Allocate = {0};
    D3DKMT_SETVIDPNSOURCEOWNER Owner = {0};
    D3DKMT_VIDPNSOURCEOWNER_TYPE Type = D3DKMT_VIDPNSOURCEOWNER_EXCLUSIVE;
    D3DDDI_VIDEO_PRESENT_SOURCE_ID Source = 0;
    NTSTATUS Status;
    HDC Dc = GetDC(NULL);

    Open.hDc = Dc;
    Status = Kmt("D3DKMTOpenAdapterFromHdc", &Open);
    ReleaseDC(NULL, Dc);
    ok(Status == 0, "D3DKMTOpenAdapterFromHdc %#lx\n", (ULONG)Status);
    if (Status)
        return FALSE;
    Adapter = Open.hAdapter;

    Create.hAdapter = Adapter;
    Status = Kmt("D3DKMTCreateDevice", &Create);
    ok(Status == 0, "D3DKMTCreateDevice %#lx\n", (ULONG)Status);
    if (Status)
        return FALSE;
    Device = Create.hDevice;

    Standard.Type = D3DKMT_STANDARDALLOCATIONTYPE_EXISTINGHEAP;
    Standard.ExistingHeapData.Size = MODE_WIDTH * MODE_HEIGHT * 4;
    Info.pSystemMem = VirtualAlloc(NULL, MODE_WIDTH * MODE_HEIGHT * 4, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Allocate.hDevice = Device;
    Allocate.pStandardAllocation = &Standard;
    Allocate.NumAllocations = 1;
    Allocate.pAllocationInfo = &Info;
    Allocate.Flags.CreateResource = 1;
    Status = Kmt("D3DKMTCreateAllocation", &Allocate);
    ok(Status == 0, "D3DKMTCreateAllocation %#lx\n", (ULONG)Status);
    if (Status)
        return FALSE;
    Surface = Info.hAllocation;

    Owner.hDevice = Device;
    Owner.pType = &Type;
    Owner.pVidPnSourceId = &Source;
    Owner.VidPnSourceCount = 1;
    Status = Kmt("D3DKMTSetVidPnSourceOwner", &Owner);
    ok(Status == 0, "D3DKMTSetVidPnSourceOwner %#lx\n", (ULONG)Status);
    return Status == 0;
}

static LRESULT CALLBACK Proc(HWND Window, UINT Message, WPARAM WParam, LPARAM LParam)
{
    switch (Message)
    {
        case WM_TEST_HIDE:
            return ShowWindow(Window, SW_HIDE);
        case WM_TEST_SHOW:
            return ShowWindow(Window, SW_SHOWNOACTIVATE);
        case WM_TEST_CLOSE:
            return DestroyWindow(Second);
        case WM_DESTROY:
            if (Window != Second)
                PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(Window, Message, WParam, LParam);
}

static HWND Make(LONG Left, LONG Top, LONG Width, LONG Height, BOOL Visible)
{
    return CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"xpresent", L"xpresent",
                           WS_POPUP | (Visible ? WS_VISIBLE : 0),
                           Left, Top, Width, Height, NULL, NULL, GetModuleHandleW(NULL), NULL);
}

#define where(R, L, T, W, H, What) \
    ok((R).left == (L) && (R).top == (T) && (R).right == (L) + (W) && (R).bottom == (T) + (H), \
       What ": (%ld,%ld)-(%ld,%ld), se esperaba (%d,%d)-(%d,%d)\n", \
       (R).left, (R).top, (R).right, (R).bottom, (int)(L), (int)(T), (int)((L) + (W)), (int)((T) + (H)))

static int Child(HWND Target, HWND Other)
{
    HWND Own, Hidden, Stranger;
    NTSTATUS Status;
    RECT R;

    if (!Connect())
        return 1;

    Own = Make(10, 20, 200, 100, TRUE);
    Hidden = Make(0, 0, 320, 200, FALSE);
    ok(Own && Hidden, "ventanas %p %p\n", Own, Hidden);

    /* The window of the process itself: as always */
    Status = Present(Own, 0, 0, 200, 100, &R);
    ok(Status == 0, "propia %#lx\n", (ULONG)Status);
    where(R, 10, 20, 200, 100, "ventana propia");
    ok(!GetPropW(Own, PROP_DONE), "la ventana propia no lleva marca\n");

    /* The hidden one without a target is its own place */
    Status = Present(Hidden, 0, 0, 320, 200, &R);
    ok(Status == 0, "oculta %#lx\n", (ULONG)Status);
    ok(!GetPropW(Hidden, PROP_DONE), "la oculta sin destino no lleva marca\n");

    /* The hidden one names the window of the other process */
    ok(SetPropW(Hidden, PROP_TARGET, Target), "SetProp %lu\n", GetLastError());
    ok(!GetPropW(Hidden, PROP_DONE), "sin presentar todavia no hay marca\n");
    Status = Present(Hidden, 0, 0, 320, 200, &R);
    ok(Status == 0, "ajena %#lx\n", (ULONG)Status);
    where(R, 100, 60, 320, 200, "ventana ajena");
    ok(GetPropW(Hidden, PROP_DONE) != NULL, "win32k no marca que ha presentado\n");

    /* A part of the client area */
    Status = Present(Hidden, 16, 8, 64, 32, &R);
    ok(Status == 0, "parte %#lx\n", (ULONG)Status);
    where(R, 116, 68, 64, 32, "parte de la ajena");

    /* The other window moves: the frame follows it */
    ok(SetWindowPos(Target, NULL, 200, 120, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE),
       "SetWindowPos %lu\n", GetLastError());
    Status = Present(Hidden, 0, 0, 320, 200, &R);
    ok(Status == 0, "movida %#lx\n", (ULONG)Status);
    where(R, 200, 120, 320, 200, "ventana ajena movida");

    /* Hidden and shown again by its owner */
    SendMessageW(Target, WM_TEST_HIDE, 0, 0);
    Status = Present(Hidden, 0, 0, 320, 200, &R);
    ok(Status == 0, "destino oculto %#lx\n", (ULONG)Status);
    SendMessageW(Target, WM_TEST_SHOW, 0, 0);
    Status = Present(Hidden, 0, 0, 320, 200, &R);
    ok(Status == 0, "destino visible %#lx\n", (ULONG)Status);
    where(R, 200, 120, 320, 200, "ventana ajena mostrada de nuevo");

    /* Another target; the mark does not depend on it */
    ok(SetPropW(Hidden, PROP_TARGET, Other), "SetProp %lu\n", GetLastError());
    Status = Present(Hidden, 0, 0, 100, 50, &R);
    ok(Status == 0, "segundo destino %#lx\n", (ULONG)Status);
    where(R, 400, 300, 100, 50, "segunda ventana ajena");

    /* Only the owner of a window chooses where its frames go */
    Stranger = Target;
    ok(SetPropW(Stranger, PROP_TARGET, Own), "SetProp ajena %lu\n", GetLastError());
    Status = Present(Stranger, 0, 0, 320, 200, &R);
    ok(Status == 0, "propiedad en ventana ajena %#lx\n", (ULONG)Status);
    where(R, 200, 120, 320, 200, "propiedad en ventana ajena");
    RemovePropW(Stranger, PROP_TARGET);

    /* The target goes away and the frame has nowhere to go */
    SendMessageW(Target, WM_TEST_CLOSE, 0, 0);
    ok(!IsWindow(Other), "la segunda ventana sigue viva\n");
    Status = Present(Hidden, 0, 0, 100, 50, &R);
    ok(Status == 0, "destino destruido %#lx\n", (ULONG)Status);

    /* And without the property it is an ordinary window again */
    RemovePropW(Hidden, PROP_TARGET);
    Status = Present(Own, 0, 0, 200, 100, &R);
    ok(Status == 0, "propia al final %#lx\n", (ULONG)Status);
    where(R, 10, 20, 200, 100, "ventana propia al final");
    return Failures != 0;
}

static BOOL StartDod(void)
{
    SC_HANDLE Manager = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    SC_HANDLE Service = Manager ? OpenServiceW(Manager, L"WddmDod", SERVICE_START | SERVICE_QUERY_STATUS) : NULL;
    BOOL Result = Service && (StartServiceW(Service, 0, NULL) || GetLastError() == ERROR_SERVICE_ALREADY_RUNNING);

    if (!Result)
        printf("WddmDod: error %lu\n", GetLastError());
    if (Service)
        CloseServiceHandle(Service);
    if (Manager)
        CloseServiceHandle(Manager);
    return Result;
}

int main(int argc, char **argv)
{
    WNDCLASSW Class = {0};
    PROCESS_INFORMATION Process;
    STARTUPINFOA Startup = {sizeof(Startup)};
    char Path[MAX_PATH], Line[MAX_PATH + 64];
    HWND Target;
    DWORD Code = 1, Start, Status = 0;
    unsigned Idle = 0;
    BOOL Read, Spin = FALSE;
    MSG Message;
    int Result;

    Gdi = LoadLibraryA("gdi32.dll");
    Class.lpfnWndProc = Proc;
    Class.hInstance = GetModuleHandleW(NULL);
    Class.lpszClassName = L"xpresent";
    RegisterClassW(&Class);

    if (argc == 3)
    {
        Result = Child((HWND)(LONG_PTR)strtol(argv[1], NULL, 0), (HWND)(LONG_PTR)strtol(argv[2], NULL, 0));
        printf("presentar en ventana ajena: %u pruebas, %u fallos\n", Tests, Failures);
        return Result;
    }

    if (!StartDod())
    {
        printf("sin WddmDod no hay testigo: prueba omitida\n");
        return 0;
    }

    Target = Make(100, 60, 320, 200, TRUE);
    Second = Make(400, 300, 100, 50, TRUE);
    GetModuleFileNameA(NULL, Path, sizeof(Path));
    sprintf(Line, "\"%s\" 0x%lx 0x%lx", Path, (ULONG)(ULONG_PTR)Target, (ULONG)(ULONG_PTR)Second);
    if (!CreateProcessA(NULL, Line, NULL, NULL, TRUE, 0, NULL, NULL, &Startup, &Process))
    {
        printf("FALLO CreateProcess %lu\n", GetLastError());
        return 1;
    }

    /* A wait that returns without a message to read is a message bit that nobody clears */
    Start = GetTickCount();
    while (GetTickCount() - Start < 60000)
    {
        DWORD Wait = MsgWaitForMultipleObjects(1, &Process.hProcess, FALSE, 5000, QS_ALLINPUT);

        if (Wait == WAIT_OBJECT_0)
            break;
        if (Wait != WAIT_OBJECT_0 + 1)
            continue;
        for (Read = FALSE; PeekMessageW(&Message, NULL, 0, 0, PM_REMOVE); Read = TRUE)
            DispatchMessageW(&Message);
        Idle = Read ? 0 : Idle + 1;
        if (Idle > 1000)
        {
            Status = GetQueueStatus(QS_ALLINPUT);
            Spin = TRUE;
            Idle = 0;
        }
    }
    ok(!Spin, "la espera de mensajes gira en vacio, estado %#lx\n", Status);
    if (WaitForSingleObject(Process.hProcess, 0) != WAIT_OBJECT_0)
    {
        ok(FALSE, "el otro proceso no termina\n");
        TerminateProcess(Process.hProcess, 1);
    }
    GetExitCodeProcess(Process.hProcess, &Code);
    return Code || Failures;
}
