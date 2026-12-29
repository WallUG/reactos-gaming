/*
 * PROJECT:         ReactOS api tests
 * LICENSE:         GPLv2+ - See COPYING in the top level directory
 * PURPOSE:         Test that the present path of dxgkrnl delivers the surface
 * COPYRIGHT:       Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <apitest.h>
#include <windows.h>
#include <ntstatus.h>

/*
 * The structures of the D3DKMT interface come from the SDK (the same ones
 * that gdi32.dll uses), so that the layout of what crosses the syscall
 * boundary is the real and not a copy of it.
 */
#include <ddk/d3dkmthk.h>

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

typedef NTSTATUS (WINAPI *PD3DKMTOpenAdapterFromHdc)(D3DKMT_OPENADAPTERFROMHDC *);
typedef NTSTATUS (WINAPI *PD3DKMTCreateDevice)(D3DKMT_CREATEDEVICE *);
typedef NTSTATUS (WINAPI *PD3DKMTCreateAllocation)(D3DKMT_CREATEALLOCATION *);
typedef NTSTATUS (WINAPI *PD3DKMTDestroyAllocation)(const D3DKMT_DESTROYALLOCATION *);
typedef NTSTATUS (WINAPI *PD3DKMTDestroyDevice)(const D3DKMT_DESTROYDEVICE *);
typedef NTSTATUS (WINAPI *PD3DKMTSetVidPnSourceOwner)(const D3DKMT_SETVIDPNSOURCEOWNER *);
typedef NTSTATUS (WINAPI *PD3DKMTQueryAdapterInfo)(const D3DKMT_QUERYADAPTERINFO *);
typedef NTSTATUS (WINAPI *PD3DKMTInvalidateActiveVidPn)(const D3DKMT_INVALIDATEACTIVEVIDPN *);
typedef NTSTATUS (WINAPI *PD3DKMTPollDisplayChildren)(const D3DKMT_POLLDISPLAYCHILDREN *);
typedef NTSTATUS (WINAPI *PD3DKMTGetPresentHistory)(D3DKMT_GETPRESENTHISTORY *);
typedef NTSTATUS (WINAPI *PD3DKMTFlipOverlay)(const D3DKMT_FLIPOVERLAY *);
typedef NTSTATUS (WINAPI *PDDKMTCloseAdapter)(const D3DKMT_CLOSEADAPTER *);
typedef NTSTATUS (WINAPI *PD3DKMTPresent)(D3DKMT_PRESENT *);

/*
 * The surface that the test presents: it is the memory of the test, que es
 * lo que el compositor entregaria. It is not on the stack: it is bigger than
 * the stack of a thread.
 */
static BYTE UserSurface[WDDM_DOD_TEST_WIDTH * WDDM_DOD_TEST_HEIGHT * (WDDM_DOD_TEST_BPP / 8)];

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

static
BOOLEAN
RectIsEqual(
    const RECT *Rect,
    LONG Left,
    LONG Top,
    LONG Right,
    LONG Bottom)
{
    return (Rect->left == Left) && (Rect->top == Top) &&
           (Rect->right == Right) && (Rect->bottom == Bottom);
}

START_TEST(DxgkrnlPresentSurface)
{
    HMODULE hGdi32;
    D3DKMT_PRESENT Present;
    PD3DKMTOpenAdapterFromHdc pOpenAdapterFromHdc;
    PD3DKMTCreateDevice pCreateDevice;
    PD3DKMTCreateAllocation pCreateAllocation;
    PD3DKMTDestroyAllocation pDestroyAllocation;
    PD3DKMTDestroyDevice pDestroyDevice;
    PD3DKMTSetVidPnSourceOwner pSetVidPnSourceOwner;
    PD3DKMTQueryAdapterInfo pQueryAdapterInfo;
    PD3DKMTInvalidateActiveVidPn pInvalidateActiveVidPn;
    PD3DKMTPollDisplayChildren pPollDisplayChildren;
    PD3DKMTGetPresentHistory pGetPresentHistory;
    PD3DKMTFlipOverlay pFlipOverlay;
    PDDKMTCloseAdapter pCloseAdapter;
    PD3DKMTPresent pPresent;
    D3DKMT_OPENADAPTERFROMHDC FromHdc;
    D3DKMT_CREATEDEVICE CreateDevice;
    D3DKMT_DESTROYDEVICE DestroyDevice;
    D3DKMT_CLOSEADAPTER CloseAdapter;
    D3DKMT_CREATEALLOCATION CreateAllocation;
    D3DKMT_CREATESTANDARDALLOCATION StandardAllocation;
    D3DDDI_ALLOCATIONINFO AllocationInfo;
    D3DKMT_DESTROYALLOCATION DestroyAllocation;
    D3DKMT_SETVIDPNSOURCEOWNER SetVidPnSourceOwner;
    D3DKMT_INVALIDATEACTIVEVIDPN InvalidateActiveVidPn;
    D3DKMT_POLLDISPLAYCHILDREN PollDisplayChildren;
    D3DKMT_GETPRESENTHISTORY GetPresentHistory;
    D3DKMT_FLIPOVERLAY FlipOverlay;
    D3DKMT_VIDPNSOURCEOWNER_TYPE OwnerTypes[1];
    D3DDDI_VIDEO_PRESENT_SOURCE_ID SourceIds[1];
    WDDM_DOD_PRIVATE_DATA_TEST Before;
    WDDM_DOD_PRIVATE_DATA_TEST After;
    HDC hDc;
    NTSTATUS Status;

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
    pInvalidateActiveVidPn =
        (PD3DKMTInvalidateActiveVidPn)GetProcAddress(hGdi32, "D3DKMTInvalidateActiveVidPn");
    pPollDisplayChildren =
        (PD3DKMTPollDisplayChildren)GetProcAddress(hGdi32, "D3DKMTPollDisplayChildren");
    pGetPresentHistory =
        (PD3DKMTGetPresentHistory)GetProcAddress(hGdi32, "D3DKMTGetPresentHistory");
    pFlipOverlay =
        (PD3DKMTFlipOverlay)GetProcAddress(hGdi32, "D3DKMTFlipOverlay");
    pCloseAdapter =
        (PDDKMTCloseAdapter)GetProcAddress(hGdi32, "D3DKMTCloseAdapter");
    pPresent =
        (PD3DKMTPresent)GetProcAddress(hGdi32, "D3DKMTPresent");

    ok(pOpenAdapterFromHdc && pCreateDevice && pCreateAllocation &&
       pDestroyAllocation && pDestroyDevice && pSetVidPnSourceOwner &&
       pQueryAdapterInfo && pInvalidateActiveVidPn && pPollDisplayChildren &&
       pGetPresentHistory && pFlipOverlay && pCloseAdapter && pPresent,
       "gdi32.dll does not export the D3DKMT calls of the present path\n");
    if (!pOpenAdapterFromHdc || !pCreateDevice || !pCreateAllocation ||
        !pDestroyAllocation || !pDestroyDevice || !pSetVidPnSourceOwner ||
        !pQueryAdapterInfo || !pInvalidateActiveVidPn || !pPollDisplayChildren ||
        !pGetPresentHistory || !pFlipOverlay || !pCloseAdapter || !pPresent)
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

    /* The state of the miniport before doing anything. */
    ZeroMemory(&Before, sizeof(Before));
    Status = QueryMiniportData(pQueryAdapterInfo, FromHdc.hAdapter, &Before);
    if (Status == STATUS_NOT_SUPPORTED ||
        Status == STATUS_PROCEDURE_NOT_FOUND ||
        Status == STATUS_DEVICE_NOT_CONNECTED)
    {
        /* Sin dxgkrnl no hay path de presentacion: la emulacion de user mode
         * no tiene display que presentar. */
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

    /* A device of the adapter: el VidPn cuelga de el. */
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
     * The surface: an allocation with the memory of the test, of the size of
     * the mode that the miniport publishes.
     */
    ZeroMemory(&StandardAllocation, sizeof(StandardAllocation));
    StandardAllocation.Type = D3DKMT_STANDARDALLOCATIONTYPE_EXISTINGHEAP;
    StandardAllocation.ExistingHeapData.Size = sizeof(UserSurface);

    ZeroMemory(&AllocationInfo, sizeof(AllocationInfo));
    AllocationInfo.pSystemMem = UserSurface;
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
        ZeroMemory(&DestroyDevice, sizeof(DestroyDevice));
        DestroyDevice.hDevice = CreateDevice.hDevice;
        pDestroyDevice(&DestroyDevice);
        ZeroMemory(&CloseAdapter, sizeof(CloseAdapter));
        CloseAdapter.hAdapter = FromHdc.hAdapter;
        pCloseAdapter(&CloseAdapter);
        ReleaseDC(NULL, hDc);
        return;
    }

    ok(AllocationInfo.hAllocation != 0,
       "D3DKMTCreateAllocation returned an empty allocation handle\n");

    /* Tomar la propiedad de la fuente: el kernel commitea el VidPn. */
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
    if (Status != STATUS_SUCCESS)
        goto CleanupAllocation;

    /* The state of the miniport before the present of the surface. */
    ZeroMemory(&Before, sizeof(Before));
    Status = QueryMiniportData(pQueryAdapterInfo, FromHdc.hAdapter, &Before);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTQueryAdapterInfo returned 0x%lx, expected 0\n",
       (ULONG)Status);

    /*
     * The present of the surface: the kernel entrega la superficie al
     * miniport con su geometria y los rectangulos, sin copiar los pixeles.
     */
    ZeroMemory(&Present, sizeof(Present));
    Present.hDevice = CreateDevice.hDevice;
    Present.VidPnSourceId = 0;
    Present.hSource = AllocationInfo.hAllocation;
    Present.SrcRect.left = 10;
    Present.SrcRect.top = 20;
    Present.SrcRect.right = 110;
    Present.SrcRect.bottom = 120;
    Present.DstRect.left = 0;
    Present.DstRect.top = 0;
    Present.DstRect.right = 100;
    Present.DstRect.bottom = 100;
    Present.Flags.SrcRectValid = 1;
    Present.Flags.DstRectValid = 1;

    Status = pPresent(&Present);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTPresent returned 0x%lx, expected 0\n",
       (ULONG)Status);

    ZeroMemory(&After, sizeof(After));
    Status = QueryMiniportData(pQueryAdapterInfo, FromHdc.hAdapter, &After);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTQueryAdapterInfo returned 0x%lx, expected 0\n",
       (ULONG)Status);

    /* The DDI has to have been called: this is what fails if it is not. */
    ok(After.PresentSurfaceCount == Before.PresentSurfaceCount + 1,
       "The miniport received %lu surfaces, expected %lu\n",
       After.PresentSurfaceCount, Before.PresentSurfaceCount + 1);

    /* The surface that the miniport received is the one of the test. */
    ok(After.LastSurface == (ULONG_PTR)UserSurface,
       "The miniport received the surface 0x%lx, expected 0x%lx\n",
       (ULONG)After.LastSurface, (ULONG)(ULONG_PTR)UserSurface);

    /* And with the geometry of the mode. */
    ok(After.LastSurfaceWidth == WDDM_DOD_TEST_WIDTH &&
       After.LastSurfaceHeight == WDDM_DOD_TEST_HEIGHT &&
       After.LastSurfaceBytesPerPixel == WDDM_DOD_TEST_BPP / 8 &&
       After.LastSurfacePitch == WDDM_DOD_TEST_WIDTH * (WDDM_DOD_TEST_BPP / 8),
       "The miniport received a surface of %lux%lu at %lu bytes por pixel con un pitch de %ld\n",
       After.LastSurfaceWidth, After.LastSurfaceHeight,
       After.LastSurfaceBytesPerPixel, After.LastSurfacePitch);

    /* And with the rectangles that were asked for. */
    ok(RectIsEqual(&After.LastSourceRect, 10, 20, 110, 120),
       "The miniport received the source rect (%ld,%ld)-(%ld,%ld), expected (10,20)-(110,120)\n",
       After.LastSourceRect.left, After.LastSourceRect.top,
       After.LastSourceRect.right, After.LastSourceRect.bottom);

    ok(RectIsEqual(&After.LastTargetRect, 0, 0, 100, 100),
       "The miniport received the target rect (%ld,%ld)-(%ld,%ld), expected (0,0)-(100,100)\n",
       After.LastTargetRect.left, After.LastTargetRect.top,
       After.LastTargetRect.right, After.LastTargetRect.bottom);

    ok(After.LastPresentSourceId == 0,
       "The miniport received the surface of the source %lu, expected 0\n",
       (ULONG)After.LastPresentSourceId);

    /* El camino nuevo no es el de la copia a pantalla. */
    ok(After.PresentCount == Before.PresentCount,
       "The miniport did %lu presents, expected %lu\n",
       After.PresentCount, Before.PresentCount);

    /* Una superficie que no es una allocation se rechaza. */
    ZeroMemory(&Present, sizeof(Present));
    Present.hDevice = CreateDevice.hDevice;
    Present.VidPnSourceId = 0;
    Present.hSource = 0xdeadbeef;
    Present.Flags.SrcRectValid = 1;
    Present.Flags.DstRectValid = 1;

    Status = pPresent(&Present);
    ok(Status == STATUS_INVALID_HANDLE,
       "D3DKMTPresent with an invalid surface returned 0x%lx, expected 0x%lx\n",
       (ULONG)Status, (ULONG)STATUS_INVALID_HANDLE);

    /* Un rectangulo que se sale de la superficie se rechaza. */
    ZeroMemory(&Present, sizeof(Present));
    Present.hDevice = CreateDevice.hDevice;
    Present.VidPnSourceId = 0;
    Present.hSource = AllocationInfo.hAllocation;
    Present.SrcRect.left = 0;
    Present.SrcRect.top = 0;
    Present.SrcRect.right = WDDM_DOD_TEST_WIDTH + 1;
    Present.SrcRect.bottom = WDDM_DOD_TEST_HEIGHT;
    Present.Flags.SrcRectValid = 1;
    Present.Flags.DstRectValid = 1;

    Status = pPresent(&Present);
    ok(Status == STATUS_INVALID_PARAMETER,
       "D3DKMTPresent with a source rect out of the surface returned 0x%lx, expected 0x%lx\n",
       (ULONG)Status, (ULONG)STATUS_INVALID_PARAMETER);

    /* Y un rectangulo de destino que se sale del target tambien. */
    ZeroMemory(&Present, sizeof(Present));
    Present.hDevice = CreateDevice.hDevice;
    Present.VidPnSourceId = 0;
    Present.hSource = AllocationInfo.hAllocation;
    Present.DstRect.left = 0;
    Present.DstRect.top = 0;
    Present.DstRect.right = WDDM_DOD_TEST_WIDTH + 1;
    Present.DstRect.bottom = WDDM_DOD_TEST_HEIGHT;
    Present.Flags.SrcRectValid = 1;
    Present.Flags.DstRectValid = 1;

    Status = pPresent(&Present);
    ok(Status == STATUS_INVALID_PARAMETER,
       "D3DKMTPresent with a target rect out of the target returned 0x%lx, expected 0x%lx\n",
       (ULONG)Status, (ULONG)STATUS_INVALID_PARAMETER);

    /* El camino legacy: sin superficie se presenta el contenido de la fuente. */
    ZeroMemory(&Before, sizeof(Before));
    QueryMiniportData(pQueryAdapterInfo, FromHdc.hAdapter, &Before);

    ZeroMemory(&Present, sizeof(Present));
    Present.hDevice = CreateDevice.hDevice;
    Present.VidPnSourceId = 0;

    Status = pPresent(&Present);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTPresent without a surface returned 0x%lx, expected 0\n",
       (ULONG)Status);

    ZeroMemory(&After, sizeof(After));
    QueryMiniportData(pQueryAdapterInfo, FromHdc.hAdapter, &After);

    ok(After.PresentCount == Before.PresentCount + 1,
       "The miniport did %lu presents, expected %lu\n",
       After.PresentCount, Before.PresentCount + 1);

    ok(After.PresentSurfaceCount == Before.PresentSurfaceCount,
       "The miniport received %lu surfaces, expected %lu\n",
       After.PresentSurfaceCount, Before.PresentSurfaceCount);

    /* El VidPn activo se invalida: el kernel lo vuelve a commitear. */
    ZeroMemory(&Before, sizeof(Before));
    QueryMiniportData(pQueryAdapterInfo, FromHdc.hAdapter, &Before);

    ZeroMemory(&InvalidateActiveVidPn, sizeof(InvalidateActiveVidPn));
    InvalidateActiveVidPn.hAdapter = FromHdc.hAdapter;
    InvalidateActiveVidPn.pPrivateDriverData = NULL;
    InvalidateActiveVidPn.PrivateDriverDataSize = 0;

    Status = pInvalidateActiveVidPn(&InvalidateActiveVidPn);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTInvalidateActiveVidPn returned 0x%lx, expected 0\n",
       (ULONG)Status);

    ZeroMemory(&After, sizeof(After));
    QueryMiniportData(pQueryAdapterInfo, FromHdc.hAdapter, &After);

    ok(After.CommitVidPnCount == Before.CommitVidPnCount + 1,
       "The miniport committed %lu VidPns, expected %lu\n",
       After.CommitVidPnCount, Before.CommitVidPnCount + 1);

    /* El sondeo de los display children: este adaptador no tiene ninguno. */
    ZeroMemory(&PollDisplayChildren, sizeof(PollDisplayChildren));
    PollDisplayChildren.hAdapter = FromHdc.hAdapter;

    Status = pPollDisplayChildren(&PollDisplayChildren);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTPollDisplayChildren returned 0x%lx, expected 0\n",
       (ULONG)Status);

    /*
     * No hay overlays: la llamada lo dice.
     *
     * E6.27 cambio la respuesta: antes el kernel contestaba STATUS_NOT_SUPPORTED
     * sin mirar nada (que hacia que gdi32 se llevara la llamada a su emulacion
     * de user mode), ahora el camino de overlays existe y el kernel responde
     * por el handle: uno que no esta en la tabla da STATUS_INVALID_HANDLE. El
     * volteo de verdad (crear, voltear y destruir) lo comprueba la suite
     * WddmNvAdapter, que ve como el miniport cuenta el volteo.
     */
    ZeroMemory(&FlipOverlay, sizeof(FlipOverlay));
    FlipOverlay.hDevice = CreateDevice.hDevice;

    Status = pFlipOverlay(&FlipOverlay);
    ok(Status == STATUS_INVALID_HANDLE,
       "D3DKMTFlipOverlay of an unknown overlay returned 0x%lx, expected 0x%lx\n",
       (ULONG)Status, (ULONG)STATUS_INVALID_HANDLE);

    /* No hay modelo de flip: no hay historico que dar. */
    ZeroMemory(&GetPresentHistory, sizeof(GetPresentHistory));
    GetPresentHistory.hAdapter = FromHdc.hAdapter;
    GetPresentHistory.ProvidedSize = 0;
    GetPresentHistory.pTokens = NULL;

    Status = pGetPresentHistory(&GetPresentHistory);
    ok(Status == STATUS_NOT_SUPPORTED,
       "D3DKMTGetPresentHistory returned 0x%lx, expected 0x%lx\n",
       (ULONG)Status, (ULONG)STATUS_NOT_SUPPORTED);

    /* The allocations go back. */
    ZeroMemory(&DestroyAllocation, sizeof(DestroyAllocation));
    DestroyAllocation.hDevice = CreateDevice.hDevice;
    DestroyAllocation.hResource = CreateAllocation.hResource;
    DestroyAllocation.phAllocationList = &AllocationInfo.hAllocation;
    DestroyAllocation.AllocationCount = 1;

    Status = pDestroyAllocation(&DestroyAllocation);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTDestroyAllocation returned 0x%lx, expected 0\n",
       (ULONG)Status);

    /* The device and the adapter go back. */
    ZeroMemory(&DestroyDevice, sizeof(DestroyDevice));
    DestroyDevice.hDevice = CreateDevice.hDevice;

    Status = pDestroyDevice(&DestroyDevice);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTDestroyDevice returned 0x%lx, expected 0\n",
       (ULONG)Status);

    ZeroMemory(&CloseAdapter, sizeof(CloseAdapter));
    CloseAdapter.hAdapter = FromHdc.hAdapter;

    Status = pCloseAdapter(&CloseAdapter);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTCloseAdapter returned 0x%lx, expected 0\n",
       (ULONG)Status);

    ReleaseDC(NULL, hDc);
    return;

CleanupAllocation:

    ZeroMemory(&DestroyAllocation, sizeof(DestroyAllocation));
    DestroyAllocation.hDevice = CreateDevice.hDevice;
    DestroyAllocation.hResource = CreateAllocation.hResource;
    DestroyAllocation.phAllocationList = &AllocationInfo.hAllocation;
    DestroyAllocation.AllocationCount = 1;
    pDestroyAllocation(&DestroyAllocation);

    ZeroMemory(&DestroyDevice, sizeof(DestroyDevice));
    DestroyDevice.hDevice = CreateDevice.hDevice;
    pDestroyDevice(&DestroyDevice);

    ZeroMemory(&CloseAdapter, sizeof(CloseAdapter));
    CloseAdapter.hAdapter = FromHdc.hAdapter;
    pCloseAdapter(&CloseAdapter);

    ReleaseDC(NULL, hDc);
}
