/*
 * PROJECT:         ReactOS api tests
 * LICENSE:         GPLv2+ - See COPYING in the top level directory
 * PURPOSE:         Test the exclusive ownership of the VidPn source and the
 *                  handover of the screen with the compositor
 * COPYRIGHT:       Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <apitest.h>
#include <windows.h>
#include <ntstatus.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

/*
 * The structures of the D3DKMT interface come from the SDK (the same ones
 * that gdi32.dll uses), so that the layout of what crosses the syscall
 * boundary is the real and not a copy of it.
 */
#include <ddk/d3dkmthk.h>

/*
 * The contract of the handover: the same header that the kernel and the
 * compositor use, so that there is no copy of the layout in the test.
 */
#include <reactos/rddm/dxgcompositor.h>

/*
 * The compositor itself: the test runs it in a child process, which is the
 * role that the DWM has in the real world (another process).
 */
#include "dwmcompositor.h"

/*
 * The private data of the display-only miniport: it says how many commits and
 * presents it has done, que es lo que hace el path de presentacion, y como
 * ha llegado la ultima superficie. It has to match WDDM_DOD_PRIVATE_DATA in
 * win32ss/drivers/displays/wddm_dod/wddm_dod.h.
 */
#define WDDM_DOD_PRIVATE_DATA_SIGNATURE 0x4d446457 /* 'WdDM' */

typedef struct _WDDM_DOD_PRIVATE_DATA_TEST
{
    ULONG Signature;
    ULONG Size;
    ULONG CommitVidPnCount;
    ULONG PresentCount;
    ULONG PresentBytes;
    ULONG PresentFailures;
    ULONG FrameBufferChecksum;
    ULONG FrameBufferWidth;
    ULONG FrameBufferHeight;
    ULONG FrameBufferBpp;
    ULONG SourceOwnerCount;
    ULONG LastSourceId;
    /* La presentacion con modelo de buffers. */
    ULONG PresentSurfaceCount;
    ULONG_PTR LastSurface;
    ULONG LastSurfaceWidth;
    ULONG LastSurfaceHeight;
    ULONG LastSurfaceBytesPerPixel;
    LONG LastSurfacePitch;
    RECT LastSourceRect;
    RECT LastTargetRect;
    D3DDDI_VIDEO_PRESENT_SOURCE_ID LastPresentSourceId;
} WDDM_DOD_PRIVATE_DATA_TEST;

/* The mode that the display-only miniport publishes. */
#define WDDM_DOD_TEST_WIDTH  640
#define WDDM_DOD_TEST_HEIGHT 480
#define WDDM_DOD_TEST_BPP    32

/* The names of the objects que comparten el compositor y el cliente. El de la
 * seccion no se elige: es el que abre el kernel (dxgcompositor.c). */
#define OWNERSHIP_SECTION_NAME L"DxgKrnlCompositorSurface"
#define OWNERSHIP_READY_NAME   L"DxgKrnlOwnershipReady"
#define OWNERSHIP_STOP_NAME    L"DxgKrnlOwnershipStop"

/* The marker in the command line that says that this process is the compositor. */
#define OWNERSHIP_CHILD_MARKER L"--ownership-child"

/* El patron que se compone: el rectangulo de origen se copia al de destino. */
#define OWNERSHIP_PATTERN 0x33445566

/* Los rectangulos de la presentacion. */
#define OWNERSHIP_SOURCE_LEFT   10
#define OWNERSHIP_SOURCE_TOP    20
#define OWNERSHIP_SOURCE_RIGHT  110
#define OWNERSHIP_SOURCE_BOTTOM 120
#define OWNERSHIP_TARGET_LEFT   0
#define OWNERSHIP_TARGET_TOP    0
#define OWNERSHIP_TARGET_RIGHT  100
#define OWNERSHIP_TARGET_BOTTOM 100

/* Cuanto espera el cliente a que el compositor cuente un cambio de pantalla. */
#define OWNERSHIP_WAIT_MS 15000

typedef NTSTATUS (WINAPI *PD3DKMTOpenAdapterFromHdc)(D3DKMT_OPENADAPTERFROMHDC *);
typedef NTSTATUS (WINAPI *PD3DKMTCreateDevice)(D3DKMT_CREATEDEVICE *);
typedef NTSTATUS (WINAPI *PD3DKMTCreateAllocation)(D3DKMT_CREATEALLOCATION *);
typedef NTSTATUS (WINAPI *PD3DKMTDestroyAllocation)(const D3DKMT_DESTROYALLOCATION *);
typedef NTSTATUS (WINAPI *PD3DKMTDestroyDevice)(const D3DKMT_DESTROYDEVICE *);
typedef NTSTATUS (WINAPI *PD3DKMTSetVidPnSourceOwner)(const D3DKMT_SETVIDPNSOURCEOWNER *);
typedef NTSTATUS (WINAPI *PD3DKMTQueryAdapterInfo)(const D3DKMT_QUERYADAPTERINFO *);
typedef NTSTATUS (WINAPI *PDDKMTCloseAdapter)(const D3DKMT_CLOSEADAPTER *);
typedef NTSTATUS (WINAPI *PD3DKMTPresent)(D3DKMT_PRESENT *);
typedef BOOLEAN (WINAPI *PD3DKMTCheckExclusiveOwnership)(VOID);

static
NTSTATUS
QueryMiniportData(
    PD3DKMTQueryAdapterInfo pQueryAdapterInfo,
    UINT hAdapter,
    WDDM_DOD_PRIVATE_DATA_TEST *Data)
{
    D3DKMT_QUERYADAPTERINFO Query;

    ZeroMemory(&Query, sizeof(Query));
    Query.hAdapter = hAdapter;
    Query.Type = KMTQAITYPE_UMDRIVERPRIVATE;
    Query.pPrivateDriverData = Data;
    Query.PrivateDriverDataSize = sizeof(*Data);

    return pQueryAdapterInfo(&Query);
}

/* Los nombres que el proceso del compositor recibe en la linea de ordenes. */
#define OWNERSHIP_NAME_LENGTH 64

/*
 * OwnershipTrace: un mensaje que va directo a la consola (sin el buffer de
 * la libreria de C, que se perderia si el proceso se estrella).
 */
static
VOID
OwnershipTrace(
    const char *Format,
    ...)
{
    char Buffer[512];
    va_list Arguments;
    HANDLE Console;
    DWORD Written;
    int Length;

    va_start(Arguments, Format);
    Length = vsprintf(Buffer, Format, Arguments);
    va_end(Arguments);

    if (Length < 0)
        return;

    Console = GetStdHandle(STD_OUTPUT_HANDLE);
    if (Console && Console != INVALID_HANDLE_VALUE)
    {
        WriteFile(Console, Buffer, (DWORD)strlen(Buffer), &Written, NULL);
    }
}

typedef struct _OWNERSHIP_CHILD_ARGUMENTS
{
    WCHAR ReadyName[OWNERSHIP_NAME_LENGTH];
    WCHAR StopName[OWNERSHIP_NAME_LENGTH];
    WCHAR SectionName[OWNERSHIP_NAME_LENGTH];
} OWNERSHIP_CHILD_ARGUMENTS;

/*
 * GetNextArgument: el siguiente argumento de la linea de ordenes, que es lo
 * que el proceso compositor recibe (los nombres de los objetos). El argumento
 * se **copia** a un buffer terminado en cero: en la linea de ordenes los
 * argumentos van separados por espacios y no hay ningun terminador, asi que
 * un puntero al principio del argumento seria el resto de la linea.
 * El puntero se queda despues del argumento, para poder pedir el siguiente.
 */
static
BOOLEAN
GetNextArgument(
    LPCWSTR *Argument,
    LPWSTR Buffer,
    SIZE_T BufferSize)
{
    LPCWSTR Start = *Argument;
    LPCWSTR End;
    SIZE_T Length;

    while (*Start == L' ')
        Start++;

    End = Start;
    while (*End && *End != L' ')
        End++;

    Length = (SIZE_T)(End - Start);
    if (Length >= BufferSize)
        Length = BufferSize - 1;

    memcpy(Buffer, Start, Length * sizeof(WCHAR));
    Buffer[Length] = L'\0';

    *Argument = End;

    return Length != 0;
}

/*
 * IsCompositorChild: este proceso es el compositor (el hijo que lanza la
 * prueba), no el cliente.
 */
static
BOOLEAN
IsCompositorChild(
    OWNERSHIP_CHILD_ARGUMENTS *Arguments)
{
    LPCWSTR Marker = wcsstr(GetCommandLineW(), OWNERSHIP_CHILD_MARKER);
    LPCWSTR Pointer;

    if (!Marker)
        return FALSE;

    /* Los argumentos van **detras** del marcador. */
    Pointer = Marker + wcslen(OWNERSHIP_CHILD_MARKER);

    if (!GetNextArgument(&Pointer, Arguments->ReadyName, OWNERSHIP_NAME_LENGTH))
        return FALSE;

    if (!GetNextArgument(&Pointer, Arguments->StopName, OWNERSHIP_NAME_LENGTH))
        return FALSE;

    if (!GetNextArgument(&Pointer, Arguments->SectionName, OWNERSHIP_NAME_LENGTH))
        return FALSE;

    return TRUE;
}

/*
 * RunCompositor: el proceso del compositor.
 *
 * Crea la superficie de redireccion, se registra en el kernel, avisa de que
 * esta listo y espera a que el cliente diga que no hay mas frames.
 */
static
VOID
RunCompositor(
    LPCWSTR ReadyName,
    LPCWSTR StopName,
    LPCWSTR SectionName)
{
    MILCORE_COMPOSITOR_CONFIG Config;
    HANDLE Ready;
    HANDLE Stop;
    DWORD Error;

    Ready = OpenEventW(SYNCHRONIZE | EVENT_MODIFY_STATE, FALSE, ReadyName);
    Error = GetLastError();
    Stop = OpenEventW(SYNCHRONIZE, FALSE, StopName);

    if (!Ready || !Stop)
    {
        wprintf(L"ownership-child: no se pudieron abrir los eventos "
                L"'%ls' (error %lu) y '%ls' (error %lu)\n",
                ReadyName, Error, StopName, GetLastError());
        ExitProcess(3);
    }

    ZeroMemory(&Config, sizeof(Config));
    Config.SectionName = SectionName;
    Config.Width = WDDM_DOD_TEST_WIDTH;
    Config.Height = WDDM_DOD_TEST_HEIGHT;
    Config.BytesPerPixel = WDDM_DOD_TEST_BPP / 8;

    if (!MilCoreCompositor_Start(&Config))
    {
        /* El compositor no se pudo registrar en el kernel. */
        ExitProcess(2);
    }

    /* La composicion nace apagada: sin esto el kernel presenta sin nosotros. */
    if (!MilCoreCompositor_SetEnabled(TRUE))
        ExitProcess(4);

    /* El compositor esta listo: el cliente puede empezar. */
    SetEvent(Ready);

    /* El cliente dice que ya no hay mas frames. */
    WaitForSingleObject(Stop, 120000);

    MilCoreCompositor_Stop();

    ExitProcess(0);
}

/*
 * WaitForCounter: espera a que el compositor cuente un cambio de la pantalla.
 *
 * El compositor es otro proceso: lo unico que el cliente puede mirar son los
 * contadores que el compositor escribe en la superficie compartida.
 */
static
BOOLEAN
WaitForCounter(
    _In_ volatile PULONG Counter,
    _In_ ULONG Expected,
    _In_ DWORD TimeoutMs)
{
    DWORD Start = GetTickCount();

    while (*Counter < Expected)
    {
        if ((GetTickCount() - Start) >= TimeoutMs)
            return FALSE;

        Sleep(10);
    }

    return TRUE;
}

/*
 * FillSourceRect: el patron en el rectangulo de origen. El resto de la
 * superficie se queda a cero, para que se vea si el compositor copia algo
 * donde no debe.
 */
static
VOID
FillSourceRect(
    BYTE *Surface)
{
    LONG Pitch = WDDM_DOD_TEST_WIDTH * (WDDM_DOD_TEST_BPP / 8);
    LONG x, y;

    memset(Surface, 0, (SIZE_T)Pitch * WDDM_DOD_TEST_HEIGHT);

    for (y = OWNERSHIP_SOURCE_TOP; y < OWNERSHIP_SOURCE_BOTTOM; y++)
    {
        ULONG *Line = (ULONG *)(Surface + y * Pitch);

        for (x = OWNERSHIP_SOURCE_LEFT; x < OWNERSHIP_SOURCE_RIGHT; x++)
            Line[x] = OWNERSHIP_PATTERN;
    }
}

/*
 * TargetHasPattern: el rectangulo de destino tiene el patron (lo que quiere
 * decir que el compositor compuso el frame).
 */
static
BOOLEAN
TargetHasPattern(
    BYTE *Surface)
{
    LONG Pitch = WDDM_DOD_TEST_WIDTH * (WDDM_DOD_TEST_BPP / 8);
    LONG x, y;

    for (y = OWNERSHIP_TARGET_TOP; y < OWNERSHIP_TARGET_BOTTOM; y++)
    {
        ULONG *Line = (ULONG *)(Surface + y * Pitch);

        for (x = OWNERSHIP_TARGET_LEFT; x < OWNERSHIP_TARGET_RIGHT; x++)
        {
            if (Line[x] != OWNERSHIP_PATTERN)
                return FALSE;
        }
    }

    return TRUE;
}

START_TEST(DxgkrnlOwnership)
{
    HMODULE hGdi32;
    WCHAR ModulePath[MAX_PATH];
    WCHAR CommandLine[MAX_PATH * 2];
    OWNERSHIP_CHILD_ARGUMENTS ChildArguments;
    HANDLE Ready;
    HANDLE Stop;
    HANDLE Section;
    STARTUPINFOW Startup;
    PROCESS_INFORMATION ChildInfo;
    HANDLE WaitHandles[2];
    DWORD Wait;
    DWORD ExitCode;
    PD3DKMTOpenAdapterFromHdc pOpenAdapterFromHdc;
    PD3DKMTCreateDevice pCreateDevice;
    PD3DKMTCreateAllocation pCreateAllocation;
    PD3DKMTDestroyAllocation pDestroyAllocation;
    PD3DKMTDestroyDevice pDestroyDevice;
    PD3DKMTSetVidPnSourceOwner pSetVidPnSourceOwner;
    PD3DKMTQueryAdapterInfo pQueryAdapterInfo;
    PDDKMTCloseAdapter pCloseAdapter;
    PD3DKMTPresent pPresent;
    PD3DKMTCheckExclusiveOwnership pCheckExclusiveOwnership;
    D3DKMT_OPENADAPTERFROMHDC FromHdc;
    D3DKMT_CREATEDEVICE CreateDevice;
    D3DKMT_DESTROYDEVICE DestroyDevice;
    D3DKMT_CLOSEADAPTER CloseAdapter;
    D3DKMT_CREATEALLOCATION CreateAllocation;
    D3DKMT_CREATESTANDARDALLOCATION StandardAllocation;
    D3DDDI_ALLOCATIONINFO AllocationInfo;
    D3DKMT_DESTROYALLOCATION DestroyAllocation;
    D3DKMT_SETVIDPNSOURCEOWNER SetVidPnSourceOwner;
    D3DKMT_VIDPNSOURCEOWNER_TYPE OwnerTypes[1];
    D3DDDI_VIDEO_PRESENT_SOURCE_ID SourceIds[1];
    D3DKMT_PRESENT Present;
    WDDM_DOD_PRIVATE_DATA_TEST Before;
    WDDM_DOD_PRIVATE_DATA_TEST After;
    PDXGKRNL_REDIRECTION_HEADER Header;
    PVOID View;
    BYTE *Pixels;
    HDC hDc;
    NTSTATUS Status;
    BOOLEAN Exclusive;

    /* El proceso del compositor: otro proceso, como el DWM de verdad. */
    if (IsCompositorChild(&ChildArguments))
    {
        RunCompositor(ChildArguments.ReadyName,
                      ChildArguments.StopName,
                      ChildArguments.SectionName);
        return;
    }

    hGdi32 = GetModuleHandleW(L"gdi32.dll");
    ok(hGdi32 != NULL, "GetModuleHandleW(gdi32.dll) failed\n");
    if (!hGdi32)
        return;

    pOpenAdapterFromHdc =
        (PD3DKMTOpenAdapterFromHdc)GetProcAddress(hGdi32, "D3DKMTOpenAdapterFromHdc");
    pCreateDevice =
        (PD3DKMTCreateDevice)GetProcAddress(hGdi32, "D3DKMTCreateDevice");
    pCreateAllocation =
        (PD3DKMTCreateAllocation)GetProcAddress(hGdi32, "D3DKMTCreateAllocation");
    pDestroyAllocation =
        (PD3DKMTDestroyAllocation)GetProcAddress(hGdi32, "D3DKMTDestroyAllocation");
    pDestroyDevice =
        (PD3DKMTDestroyDevice)GetProcAddress(hGdi32, "D3DKMTDestroyDevice");
    pSetVidPnSourceOwner =
        (PD3DKMTSetVidPnSourceOwner)GetProcAddress(hGdi32, "D3DKMTSetVidPnSourceOwner");
    pQueryAdapterInfo =
        (PD3DKMTQueryAdapterInfo)GetProcAddress(hGdi32, "D3DKMTQueryAdapterInfo");
    pCloseAdapter =
        (PDDKMTCloseAdapter)GetProcAddress(hGdi32, "D3DKMTCloseAdapter");
    pPresent =
        (PD3DKMTPresent)GetProcAddress(hGdi32, "D3DKMTPresent");
    /* La consulta del ownership exclusivo: la hace el kernel. */
    pCheckExclusiveOwnership =
        (PD3DKMTCheckExclusiveOwnership)GetProcAddress(hGdi32, "D3DKMTCheckExclusiveOwnership");

    ok(pOpenAdapterFromHdc && pCreateDevice && pCreateAllocation &&
       pDestroyAllocation && pDestroyDevice && pSetVidPnSourceOwner &&
       pQueryAdapterInfo && pCloseAdapter && pPresent &&
       pCheckExclusiveOwnership,
       "gdi32.dll does not export the D3DKMT calls of the ownership path\n");
    if (!pOpenAdapterFromHdc || !pCreateDevice || !pCreateAllocation ||
        !pDestroyAllocation || !pDestroyDevice || !pSetVidPnSourceOwner ||
        !pQueryAdapterInfo || !pCloseAdapter || !pPresent ||
        !pCheckExclusiveOwnership)
    {
        return;
    }

    hDc = GetDC(NULL);
    ok(hDc != NULL, "GetDC(NULL) failed with error %lu\n", GetLastError());
    if (!hDc)
        return;

    /* The adapter: with the miniport cargado this goes through dxgkrnl. */
    ZeroMemory(&FromHdc, sizeof(FromHdc));
    FromHdc.hDc = hDc;

    Status = pOpenAdapterFromHdc(&FromHdc);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTOpenAdapterFromHdc returned 0x%lx, expected 0\n",
       (ULONG)Status);
    if (Status != STATUS_SUCCESS)
    {
        ReleaseDC(NULL, hDc);
        return;
    }

    /* El estado del miniport: sin esto no hay path de presentacion. */
    ZeroMemory(&Before, sizeof(Before));
    Status = QueryMiniportData(pQueryAdapterInfo, FromHdc.hAdapter, &Before);
    if (Status == STATUS_NOT_SUPPORTED ||
        Status == STATUS_PROCEDURE_NOT_FOUND ||
        Status == STATUS_DEVICE_NOT_CONNECTED)
    {
        /* Sin dxgkrnl no hay path de presentacion. */
        skip("The present path of dxgkrnl is not available on this system\n");
        ZeroMemory(&CloseAdapter, sizeof(CloseAdapter));
        CloseAdapter.hAdapter = FromHdc.hAdapter;
        pCloseAdapter(&CloseAdapter);
        ReleaseDC(NULL, hDc);
        return;
    }
    ok(Status == STATUS_SUCCESS,
       "D3DKMTQueryAdapterInfo returned 0x%lx, expected 0\n",
       (ULONG)Status);
    ok(Before.Signature == WDDM_DOD_PRIVATE_DATA_SIGNATURE,
       "The miniport returned a private data with the signature 0x%lx\n",
       Before.Signature);
    if (Before.Signature != WDDM_DOD_PRIVATE_DATA_SIGNATURE)
    {
        ZeroMemory(&CloseAdapter, sizeof(CloseAdapter));
        CloseAdapter.hAdapter = FromHdc.hAdapter;
        pCloseAdapter(&CloseAdapter);
        ReleaseDC(NULL, hDc);
        return;
    }

    /* Un device del adaptador: el VidPn cuelga de el. */
    ZeroMemory(&CreateDevice, sizeof(CreateDevice));
    CreateDevice.hAdapter = FromHdc.hAdapter;

    Status = pCreateDevice(&CreateDevice);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTCreateDevice returned 0x%lx, expected 0\n",
       (ULONG)Status);
    if (Status != STATUS_SUCCESS)
    {
        ZeroMemory(&CloseAdapter, sizeof(CloseAdapter));
        CloseAdapter.hAdapter = FromHdc.hAdapter;
        pCloseAdapter(&CloseAdapter);
        ReleaseDC(NULL, hDc);
        return;
    }

    /*
     * Los eventos del proceso del compositor: "listo" y "para". Los dos se
     * crean aqui y el hijo los abre por su nombre.
     */
    Ready = CreateEventW(NULL, TRUE, FALSE, OWNERSHIP_READY_NAME);
    Stop = CreateEventW(NULL, TRUE, FALSE, OWNERSHIP_STOP_NAME);
    ok(Ready != NULL && Stop != NULL,
       "The events of the compositor could not be created with error %lu\n",
       GetLastError());
    if (!Ready || !Stop)
        goto CleanupDevice;

    /* El proceso del compositor: el mismo ejecutable, en otro papel. */
    if (!GetModuleFileNameW(NULL, ModulePath, MAX_PATH))
    {
        ok(FALSE, "GetModuleFileNameW failed with error %lu\n", GetLastError());
        goto CleanupEvents;
    }

    lstrcpyW(CommandLine, L"\"");
    lstrcatW(CommandLine, ModulePath);
    lstrcatW(CommandLine, L"\" DxgkrnlOwnership ");
    lstrcatW(CommandLine, OWNERSHIP_CHILD_MARKER);
    lstrcatW(CommandLine, L" ");
    lstrcatW(CommandLine, OWNERSHIP_READY_NAME);
    lstrcatW(CommandLine, L" ");
    lstrcatW(CommandLine, OWNERSHIP_STOP_NAME);
    lstrcatW(CommandLine, L" ");
    lstrcatW(CommandLine, OWNERSHIP_SECTION_NAME);

    ZeroMemory(&Startup, sizeof(Startup));
    Startup.cb = sizeof(Startup);
    ZeroMemory(&ChildInfo, sizeof(ChildInfo));

    ok(CreateProcessW(ModulePath, CommandLine, NULL, NULL, FALSE, 0, NULL, NULL,
                      &Startup, &ChildInfo),
       "CreateProcessW of the compositor failed with error %lu\n",
       GetLastError());
    if (!ChildInfo.hProcess)
        goto CleanupEvents;

    /* El compositor tiene que registrarse en el kernel antes del handover. */
    WaitHandles[0] = Ready;
    WaitHandles[1] = ChildInfo.hProcess;

    Wait = WaitForMultipleObjects(2, WaitHandles, FALSE, 60000);
    if (Wait != WAIT_OBJECT_0)
    {
        ExitCode = 0;
        GetExitCodeProcess(ChildInfo.hProcess, &ExitCode);
        ok(FALSE,
           "The compositor did not register with the kernel (wait 0x%lx, exit code %lu)\n",
           Wait, ExitCode);
        goto CleanupChild;
    }

    /* La superficie de redireccion: el compositor la creo y el cliente la
     * abre por su cuenta (son dos vistas de la misma seccion). */
    Section = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, OWNERSHIP_SECTION_NAME);
    ok(Section != NULL,
       "The redirection surface could not be opened with error %lu\n",
       GetLastError());
    if (!Section)
        goto CleanupChild;

    View = MapViewOfFile(Section, FILE_MAP_ALL_ACCESS, 0, 0, 0);
    ok(View != NULL,
       "The redirection surface could not be mapped with error %lu\n",
       GetLastError());
    if (!View)
    {
        CloseHandle(Section);
        goto CleanupChild;
    }

    Header = (PDXGKRNL_REDIRECTION_HEADER)View;
    Pixels = (BYTE *)View + DXGKRNL_REDIRECTION_PIXEL_OFFSET;

    OwnershipTrace("ownership: vista del cliente %p\n", View);

    /*
     * El handover del ownership (R5).
     *
     * El cliente es el papel del D3D9 minimo: el mismo camino de D3DKMT que
     * usa wined3d (abrir el adaptador, crear el device, tomar la propiedad
     * de la fuente y presentar).
     */

    /* 1. Nadie tiene la propiedad de la fuente. */
    Exclusive = pCheckExclusiveOwnership();
    ok(!Exclusive,
       "The process owns the screen exclusively before taking it\n");

    /* 2. El cliente toma la propiedad en exclusiva de la fuente 0. */
    OwnerTypes[0] = D3DKMT_VIDPNSOURCEOWNER_EXCLUSIVE;
    SourceIds[0] = 0;

    ZeroMemory(&SetVidPnSourceOwner, sizeof(SetVidPnSourceOwner));
    SetVidPnSourceOwner.hDevice = CreateDevice.hDevice;
    SetVidPnSourceOwner.pType = OwnerTypes;
    SetVidPnSourceOwner.pVidPnSourceId = SourceIds;
    SetVidPnSourceOwner.VidPnSourceCount = 1;

    Status = pSetVidPnSourceOwner(&SetVidPnSourceOwner);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTSetVidPnSourceOwner returned 0x%lx, expected 0\n",
       (ULONG)Status);

    Exclusive = pCheckExclusiveOwnership();
    ok(Exclusive,
       "The process does not own the screen exclusively after taking it\n");

    /* 3. El cliente suelta la propiedad: la pantalla vuelve al compositor. */
    ZeroMemory(&SetVidPnSourceOwner, sizeof(SetVidPnSourceOwner));
    SetVidPnSourceOwner.hDevice = CreateDevice.hDevice;
    SetVidPnSourceOwner.pType = NULL;
    SetVidPnSourceOwner.pVidPnSourceId = NULL;
    SetVidPnSourceOwner.VidPnSourceCount = 0;

    Status = pSetVidPnSourceOwner(&SetVidPnSourceOwner);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTSetVidPnSourceOwner (release) returned 0x%lx, expected 0\n",
       (ULONG)Status);

    Exclusive = pCheckExclusiveOwnership();
    ok(!Exclusive,
       "The process still owns the screen exclusively after releasing it\n");

    ok(WaitForCounter(&Header->ScreenGainedCount, 1, OWNERSHIP_WAIT_MS),
       "The compositor did not get the screen back (count %lu)\n",
       Header->ScreenGainedCount);

    /* 4. El cliente vuelve a tomar la propiedad: el handover con el
     * compositor, que cede la pantalla. */
    ZeroMemory(&SetVidPnSourceOwner, sizeof(SetVidPnSourceOwner));
    SetVidPnSourceOwner.hDevice = CreateDevice.hDevice;
    SetVidPnSourceOwner.pType = OwnerTypes;
    SetVidPnSourceOwner.pVidPnSourceId = SourceIds;
    SetVidPnSourceOwner.VidPnSourceCount = 1;

    Status = pSetVidPnSourceOwner(&SetVidPnSourceOwner);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTSetVidPnSourceOwner (handover) returned 0x%lx, expected 0\n",
       (ULONG)Status);

    Exclusive = pCheckExclusiveOwnership();
    ok(Exclusive,
       "The process does not own the screen exclusively after the handover\n");

    ok(WaitForCounter(&Header->ScreenLostCount, 1, OWNERSHIP_WAIT_MS),
       "The compositor did not lose the screen (count %lu)\n",
       Header->ScreenLostCount);

    /*
     * 5. El cliente sobrevive al cambio de ownership: presenta.
     *
     * La superficie es la vista del cliente de la seccion compartida (la
     * misma que ve el compositor), sobre la que se compone.
     */
    ZeroMemory(&StandardAllocation, sizeof(StandardAllocation));
    StandardAllocation.Type = D3DKMT_STANDARDALLOCATIONTYPE_EXISTINGHEAP;
    StandardAllocation.ExistingHeapData.Size =
        WDDM_DOD_TEST_WIDTH * WDDM_DOD_TEST_HEIGHT * (WDDM_DOD_TEST_BPP / 8);

    ZeroMemory(&AllocationInfo, sizeof(AllocationInfo));
    AllocationInfo.pSystemMem = Pixels;
    AllocationInfo.VidPnSourceId = 0;

    ZeroMemory(&CreateAllocation, sizeof(CreateAllocation));
    CreateAllocation.hDevice = CreateDevice.hDevice;
    CreateAllocation.hResource = 0;
    CreateAllocation.pStandardAllocation = &StandardAllocation;
    CreateAllocation.NumAllocations = 1;
    CreateAllocation.pAllocationInfo = &AllocationInfo;
    CreateAllocation.Flags.CreateResource = 1;

    Status = pCreateAllocation(&CreateAllocation);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTCreateAllocation returned 0x%lx, expected 0\n",
       (ULONG)Status);
    if (Status != STATUS_SUCCESS)
    {
        UnmapViewOfFile(View);
        CloseHandle(Section);
        goto CleanupChild;
    }

    /* El frame: el patron en el rectangulo de origen y el descriptor. */
    FillSourceRect(Pixels);

    /*
     * El descriptor se escribe sin vaciar la cabecera entera: los contadores
     * del compositor (los del handover de la pantalla) viven ahi.
     */
    Header->Magic = DXGKRNL_REDIRECTION_MAGIC;
    Header->Size = sizeof(*Header);
    Header->Sequence = 1;
    Header->Width = WDDM_DOD_TEST_WIDTH;
    Header->Height = WDDM_DOD_TEST_HEIGHT;
    Header->BytesPerPixel = WDDM_DOD_TEST_BPP / 8;
    Header->Pitch = WDDM_DOD_TEST_WIDTH * (WDDM_DOD_TEST_BPP / 8);
    Header->SourceRect.Left = OWNERSHIP_SOURCE_LEFT;
    Header->SourceRect.Top = OWNERSHIP_SOURCE_TOP;
    Header->SourceRect.Right = OWNERSHIP_SOURCE_RIGHT;
    Header->SourceRect.Bottom = OWNERSHIP_SOURCE_BOTTOM;
    Header->TargetRect.Left = OWNERSHIP_TARGET_LEFT;
    Header->TargetRect.Top = OWNERSHIP_TARGET_TOP;
    Header->TargetRect.Right = OWNERSHIP_TARGET_RIGHT;
    Header->TargetRect.Bottom = OWNERSHIP_TARGET_BOTTOM;

    ZeroMemory(&Before, sizeof(Before));
    QueryMiniportData(pQueryAdapterInfo, FromHdc.hAdapter, &Before);

    ZeroMemory(&Present, sizeof(Present));
    Present.hDevice = CreateDevice.hDevice;
    Present.VidPnSourceId = 0;
    Present.hSource = AllocationInfo.hAllocation;
    Present.SrcRect.left = OWNERSHIP_SOURCE_LEFT;
    Present.SrcRect.top = OWNERSHIP_SOURCE_TOP;
    Present.SrcRect.right = OWNERSHIP_SOURCE_RIGHT;
    Present.SrcRect.bottom = OWNERSHIP_SOURCE_BOTTOM;
    Present.DstRect.left = OWNERSHIP_TARGET_LEFT;
    Present.DstRect.top = OWNERSHIP_TARGET_TOP;
    Present.DstRect.right = OWNERSHIP_TARGET_RIGHT;
    Present.DstRect.bottom = OWNERSHIP_TARGET_BOTTOM;
    Present.Flags.SrcRectValid = 1;
    Present.Flags.DstRectValid = 1;

    Status = pPresent(&Present);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTPresent returned 0x%lx, expected 0\n",
       (ULONG)Status);

    ZeroMemory(&After, sizeof(After));
    QueryMiniportData(pQueryAdapterInfo, FromHdc.hAdapter, &After);

    ok(After.PresentSurfaceCount == Before.PresentSurfaceCount + 1,
       "The miniport received %lu surfaces, expected %lu\n",
       After.PresentSurfaceCount, Before.PresentSurfaceCount + 1);

    ok(Header->ComposedSequence == Header->Sequence,
       "The compositor composed the sequence %lu, expected %lu\n",
       Header->ComposedSequence, Header->Sequence);

    ok(TargetHasPattern(Pixels),
       "The compositor did not compose the frame after the handover\n");

    /* Los contadores del handover siguen ahi (el cliente no los toco). */
    ok(Header->ScreenGainedCount >= 1,
       "The screen gained count is %lu, expected at least 1\n",
       Header->ScreenGainedCount);

    ok(Header->ScreenLostCount >= 1,
       "The screen lost count is %lu, expected at least 1\n",
       Header->ScreenLostCount);

    UnmapViewOfFile(View);
    CloseHandle(Section);

    /* La allocation. */
    ZeroMemory(&DestroyAllocation, sizeof(DestroyAllocation));
    DestroyAllocation.hDevice = CreateDevice.hDevice;
    DestroyAllocation.hResource = CreateAllocation.hResource;
    DestroyAllocation.phAllocationList = &AllocationInfo.hAllocation;
    DestroyAllocation.AllocationCount = 1;

    pDestroyAllocation(&DestroyAllocation);

    /* El compositor se va. */
    SetEvent(Stop);
    WaitForSingleObject(ChildInfo.hProcess, 30000);
    CloseHandle(ChildInfo.hProcess);
    ChildInfo.hProcess = NULL;

CleanupEvents:

    CloseHandle(Ready);
    CloseHandle(Stop);

CleanupDevice:

    ZeroMemory(&DestroyDevice, sizeof(DestroyDevice));
    DestroyDevice.hDevice = CreateDevice.hDevice;

    pDestroyDevice(&DestroyDevice);

    ZeroMemory(&CloseAdapter, sizeof(CloseAdapter));
    CloseAdapter.hAdapter = FromHdc.hAdapter;

    pCloseAdapter(&CloseAdapter);

    ReleaseDC(NULL, hDc);
    return;

CleanupChild:

    if (ChildInfo.hProcess)
    {
        SetEvent(Stop);
        WaitForSingleObject(ChildInfo.hProcess, 10000);
        CloseHandle(ChildInfo.hProcess);
    }

    goto CleanupEvents;
}
