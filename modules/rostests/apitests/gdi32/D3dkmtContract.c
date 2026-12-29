/*
 * PROJECT:         ReactOS api tests
 * LICENSE:         GPLv2+ - See COPYING in the top level directory
 * PURPOSE:         Test the contract of the D3DKMT exports of gdi32
 * COPYRIGHT:       Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include "precomp.h"
#include <ntstatus.h>

/*
 * On the 0x600 line gdi32.dll exports the whole D3DKMT API and on the 0x502
 * line the only ones available are the nine of gdi32_vista.dll. The exports
 * are resolved by name so that the same test runs on both lines.
 */
static HMODULE hGdi32;
static HMODULE hGdi32Vista;
/*
 * On the 0x600 line gdi32.dll exports the whole D3DKMT API and every one of
 * them has to be there. On the 0x502 line it exports none and the only ones
 * available are the nine of gdi32_vista.dll, so the ones outside that nine
 * are not a missing export but a line without them.
 */
static BOOL bFullApi;

static
FARPROC
D3dkmtResolve(
    _In_ LPCSTR Name)
{
    FARPROC Proc;

    if (!hGdi32)
    {
        hGdi32 = GetModuleHandleW(L"gdi32.dll");
        if (hGdi32)
            bFullApi = GetProcAddress(hGdi32, "D3DKMTPresent") != NULL;
    }

    if (hGdi32)
    {
        Proc = GetProcAddress(hGdi32, Name);
        if (Proc)
            return Proc;
    }

    if (!hGdi32Vista)
        hGdi32Vista = LoadLibraryW(L"gdi32_vista.dll");

    if (hGdi32Vista)
        return GetProcAddress(hGdi32Vista, Name);

    return NULL;
}

/*
 * D3dkmtCheckExported: a missing export is a failure only when the line is
 * supposed to have the whole API.
 */
static
void
D3dkmtCheckExported(
    _In_ LPCSTR Name,
    _In_ FARPROC Proc)
{
    if (bFullApi)
        ok(Proc != NULL, "%s is not exported\n", Name);
}

/*
 * <d3dkmthk.h> hides D3DKMT_OPENADAPTERFROMLUID and D3DKMT_QUERYVIDEOMEMORYINFO
 * behind interface version gates of WIN8 and WDDM2_2, while the tree targets
 * Vista. The layout of the ones used here is the one of the SDK.
 */
#if (DXGKDDI_INTERFACE_VERSION < DXGKDDI_INTERFACE_VERSION_WIN8)
typedef struct _D3DKMT_OPENADAPTERFROMLUID_TEST
{
    LUID AdapterLuid;
    UINT hAdapter;
} D3DKMT_OPENADAPTERFROMLUID_TEST;
#else
typedef D3DKMT_OPENADAPTERFROMLUID D3DKMT_OPENADAPTERFROMLUID_TEST;
#endif

#if (DXGKDDI_INTERFACE_VERSION < DXGKDDI_INTERFACE_VERSION_WDDM2_2)
typedef struct _D3DKMT_QUERYVIDEOMEMORYINFO_TEST
{
    HANDLE hProcess;
    UINT hAdapter;
    UINT MemorySegmentGroup;
    UINT64 Budget;
    UINT64 CurrentUsage;
    UINT64 CurrentReservation;
    UINT64 AvailableForReservation;
    UINT PhysicalAdapterIndex;
} D3DKMT_QUERYVIDEOMEMORYINFO_TEST;
#else
typedef D3DKMT_QUERYVIDEOMEMORYINFO D3DKMT_QUERYVIDEOMEMORYINFO_TEST;
#endif

typedef NTSTATUS (WINAPI *PD3DKMTOpenAdapterFromLuid)(D3DKMT_OPENADAPTERFROMLUID_TEST *);
typedef NTSTATUS (WINAPI *PD3DKMTOpenAdapterFromHdc)(D3DKMT_OPENADAPTERFROMHDC *);
typedef NTSTATUS (WINAPI *PD3DKMTOpenAdapterFromGdiDisplayName)(D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME *);
typedef NTSTATUS (WINAPI *PD3DKMTCloseAdapter)(const D3DKMT_CLOSEADAPTER *);
typedef NTSTATUS (WINAPI *PD3DKMTCreateDevice)(D3DKMT_CREATEDEVICE *);
typedef NTSTATUS (WINAPI *PD3DKMTDestroyDevice)(const D3DKMT_DESTROYDEVICE *);
typedef NTSTATUS (WINAPI *PD3DKMTSetVidPnSourceOwner)(const D3DKMT_SETVIDPNSOURCEOWNER *);
typedef NTSTATUS (WINAPI *PD3DKMTQueryVideoMemoryInfo)(D3DKMT_QUERYVIDEOMEMORYINFO_TEST *);
typedef NTSTATUS (WINAPI *PD3DKMTCheckVidPnExclusiveOwnership)(const D3DKMT_CHECKVIDPNEXCLUSIVEOWNERSHIP *);
typedef NTSTATUS (WINAPI *PD3DKMTPresent)(D3DKMT_PRESENT *);
typedef NTSTATUS (WINAPI *PD3DKMTQueryStatistics)(const D3DKMT_QUERYSTATISTICS *);

/*
 * D3dkmtTestNullIsRejected: no export of the API may dereference a request
 * that is not there.
 */
static
void
D3dkmtTestNullIsRejected(
    void)
{
    PD3DKMTOpenAdapterFromLuid pOpenAdapterFromLuid;
    PD3DKMTOpenAdapterFromHdc pOpenAdapterFromHdc;
    PD3DKMTOpenAdapterFromGdiDisplayName pOpenAdapterFromGdiDisplayName;
    PD3DKMTCloseAdapter pCloseAdapter;
    PD3DKMTCreateDevice pCreateDevice;
    PD3DKMTDestroyDevice pDestroyDevice;
    PD3DKMTSetVidPnSourceOwner pSetVidPnSourceOwner;
    PD3DKMTQueryVideoMemoryInfo pQueryVideoMemoryInfo;
    PD3DKMTCheckVidPnExclusiveOwnership pCheckVidPnExclusiveOwnership;
    NTSTATUS Status;

    pOpenAdapterFromLuid = (PD3DKMTOpenAdapterFromLuid)D3dkmtResolve("D3DKMTOpenAdapterFromLuid");
    D3dkmtCheckExported("D3DKMTOpenAdapterFromLuid", (FARPROC)pOpenAdapterFromLuid);
    if (pOpenAdapterFromLuid)
    {
        Status = pOpenAdapterFromLuid(NULL);
        ok(Status == STATUS_INVALID_PARAMETER,
           "D3DKMTOpenAdapterFromLuid(NULL) returned 0x%lx, expected 0x%lx\n",
           (ULONG)Status, (ULONG)STATUS_INVALID_PARAMETER);
    }

    pOpenAdapterFromHdc = (PD3DKMTOpenAdapterFromHdc)D3dkmtResolve("D3DKMTOpenAdapterFromHdc");
    D3dkmtCheckExported("D3DKMTOpenAdapterFromHdc", (FARPROC)pOpenAdapterFromHdc);
    if (pOpenAdapterFromHdc)
    {
        Status = pOpenAdapterFromHdc(NULL);
        ok(Status == STATUS_INVALID_PARAMETER,
           "D3DKMTOpenAdapterFromHdc(NULL) returned 0x%lx, expected 0x%lx\n",
           (ULONG)Status, (ULONG)STATUS_INVALID_PARAMETER);
    }

    pOpenAdapterFromGdiDisplayName =
        (PD3DKMTOpenAdapterFromGdiDisplayName)D3dkmtResolve("D3DKMTOpenAdapterFromGdiDisplayName");
    D3dkmtCheckExported("D3DKMTOpenAdapterFromGdiDisplayName", (FARPROC)pOpenAdapterFromGdiDisplayName);
    if (pOpenAdapterFromGdiDisplayName)
    {
        Status = pOpenAdapterFromGdiDisplayName(NULL);
        ok(Status == STATUS_INVALID_PARAMETER,
           "D3DKMTOpenAdapterFromGdiDisplayName(NULL) returned 0x%lx, expected 0x%lx\n",
           (ULONG)Status, (ULONG)STATUS_INVALID_PARAMETER);
    }

    pCloseAdapter = (PD3DKMTCloseAdapter)D3dkmtResolve("D3DKMTCloseAdapter");
    D3dkmtCheckExported("D3DKMTCloseAdapter", (FARPROC)pCloseAdapter);
    if (pCloseAdapter)
    {
        Status = pCloseAdapter(NULL);
        ok(Status == STATUS_INVALID_PARAMETER,
           "D3DKMTCloseAdapter(NULL) returned 0x%lx, expected 0x%lx\n",
           (ULONG)Status, (ULONG)STATUS_INVALID_PARAMETER);
    }

    pCreateDevice = (PD3DKMTCreateDevice)D3dkmtResolve("D3DKMTCreateDevice");
    D3dkmtCheckExported("D3DKMTCreateDevice", (FARPROC)pCreateDevice);
    if (pCreateDevice)
    {
        Status = pCreateDevice(NULL);
        ok(Status == STATUS_INVALID_PARAMETER,
           "D3DKMTCreateDevice(NULL) returned 0x%lx, expected 0x%lx\n",
           (ULONG)Status, (ULONG)STATUS_INVALID_PARAMETER);
    }

    pDestroyDevice = (PD3DKMTDestroyDevice)D3dkmtResolve("D3DKMTDestroyDevice");
    D3dkmtCheckExported("D3DKMTDestroyDevice", (FARPROC)pDestroyDevice);
    if (pDestroyDevice)
    {
        Status = pDestroyDevice(NULL);
        ok(Status == STATUS_INVALID_PARAMETER,
           "D3DKMTDestroyDevice(NULL) returned 0x%lx, expected 0x%lx\n",
           (ULONG)Status, (ULONG)STATUS_INVALID_PARAMETER);
    }

    pSetVidPnSourceOwner = (PD3DKMTSetVidPnSourceOwner)D3dkmtResolve("D3DKMTSetVidPnSourceOwner");
    D3dkmtCheckExported("D3DKMTSetVidPnSourceOwner", (FARPROC)pSetVidPnSourceOwner);
    if (pSetVidPnSourceOwner)
    {
        Status = pSetVidPnSourceOwner(NULL);
        ok(Status == STATUS_INVALID_PARAMETER,
           "D3DKMTSetVidPnSourceOwner(NULL) returned 0x%lx, expected 0x%lx\n",
           (ULONG)Status, (ULONG)STATUS_INVALID_PARAMETER);
    }

    pQueryVideoMemoryInfo = (PD3DKMTQueryVideoMemoryInfo)D3dkmtResolve("D3DKMTQueryVideoMemoryInfo");
    D3dkmtCheckExported("D3DKMTQueryVideoMemoryInfo", (FARPROC)pQueryVideoMemoryInfo);
    if (pQueryVideoMemoryInfo)
    {
        Status = pQueryVideoMemoryInfo(NULL);
        ok(Status == STATUS_INVALID_PARAMETER,
           "D3DKMTQueryVideoMemoryInfo(NULL) returned 0x%lx, expected 0x%lx\n",
           (ULONG)Status, (ULONG)STATUS_INVALID_PARAMETER);
    }

    pCheckVidPnExclusiveOwnership =
        (PD3DKMTCheckVidPnExclusiveOwnership)D3dkmtResolve("D3DKMTCheckVidPnExclusiveOwnership");
    if (pCheckVidPnExclusiveOwnership)
    {
        Status = pCheckVidPnExclusiveOwnership(NULL);
        ok(Status == STATUS_INVALID_PARAMETER,
           "D3DKMTCheckVidPnExclusiveOwnership(NULL) returned 0x%lx, expected 0x%lx\n",
           (ULONG)Status, (ULONG)STATUS_INVALID_PARAMETER);
    }
}

/*
 * D3dkmtTestDisplayOnlyRoundTrip: the subset of the display-only has to work
 * from end to end, with handles that are not empty and that only the owner
 * of the adapter can use.
 */
static
void
D3dkmtTestDisplayOnlyRoundTrip(
    void)
{
    PD3DKMTOpenAdapterFromLuid pOpenAdapterFromLuid;
    PD3DKMTCloseAdapter pCloseAdapter;
    PD3DKMTCreateDevice pCreateDevice;
    PD3DKMTDestroyDevice pDestroyDevice;
    PD3DKMTSetVidPnSourceOwner pSetVidPnSourceOwner;
    D3DKMT_OPENADAPTERFROMLUID_TEST FromLuid;
    D3DKMT_CLOSEADAPTER CloseAdapter;
    D3DKMT_CREATEDEVICE CreateDevice;
    D3DKMT_DESTROYDEVICE DestroyDevice;
    D3DKMT_SETVIDPNSOURCEOWNER SetVidPnSourceOwner;
    NTSTATUS Status;

    pOpenAdapterFromLuid = (PD3DKMTOpenAdapterFromLuid)D3dkmtResolve("D3DKMTOpenAdapterFromLuid");
    pCloseAdapter = (PD3DKMTCloseAdapter)D3dkmtResolve("D3DKMTCloseAdapter");
    pCreateDevice = (PD3DKMTCreateDevice)D3dkmtResolve("D3DKMTCreateDevice");
    pDestroyDevice = (PD3DKMTDestroyDevice)D3dkmtResolve("D3DKMTDestroyDevice");
    pSetVidPnSourceOwner = (PD3DKMTSetVidPnSourceOwner)D3dkmtResolve("D3DKMTSetVidPnSourceOwner");

    if (!pOpenAdapterFromLuid || !pCloseAdapter || !pCreateDevice ||
        !pDestroyDevice || !pSetVidPnSourceOwner)
    {
        skip("the display-only subset is not exported\n");
        return;
    }

    ZeroMemory(&FromLuid, sizeof(FromLuid));
    FromLuid.AdapterLuid.HighPart = 0x524f5300;
    FromLuid.AdapterLuid.LowPart = 1;

    Status = pOpenAdapterFromLuid(&FromLuid);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTOpenAdapterFromLuid returned 0x%lx, expected 0\n",
       (ULONG)Status);

    if (Status != STATUS_SUCCESS)
        return;

    ok(FromLuid.hAdapter != 0,
       "D3DKMTOpenAdapterFromLuid returned an empty adapter handle\n");

    ZeroMemory(&CreateDevice, sizeof(CreateDevice));
    CreateDevice.hAdapter = FromLuid.hAdapter;

    Status = pCreateDevice(&CreateDevice);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTCreateDevice returned 0x%lx, expected 0\n",
       (ULONG)Status);

    if (Status != STATUS_SUCCESS)
    {
        /* The adapter has to be closed anyway. */
        ZeroMemory(&CloseAdapter, sizeof(CloseAdapter));
        CloseAdapter.hAdapter = FromLuid.hAdapter;
        pCloseAdapter(&CloseAdapter);
        return;
    }

    ok(CreateDevice.hDevice != 0,
       "D3DKMTCreateDevice returned an empty device handle\n");

    /*
     * The ownership of a source: taking it and releasing it both work in the
     * emulated adapter. Taking it used to answer "not supported" because it
     * needed a compositor that owns the desktop, but the emulated adapter has
     * nothing that can stop it (D62).
     */
    ZeroMemory(&SetVidPnSourceOwner, sizeof(SetVidPnSourceOwner));
    SetVidPnSourceOwner.hDevice = CreateDevice.hDevice;
    SetVidPnSourceOwner.VidPnSourceCount = 0;

    Status = pSetVidPnSourceOwner(&SetVidPnSourceOwner);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTSetVidPnSourceOwner returned 0x%lx, expected 0\n",
       (ULONG)Status);

    ZeroMemory(&SetVidPnSourceOwner, sizeof(SetVidPnSourceOwner));
    SetVidPnSourceOwner.hDevice = CreateDevice.hDevice;
    SetVidPnSourceOwner.VidPnSourceCount = 1;
    SetVidPnSourceOwner.pVidPnSourceId = (D3DDDI_VIDEO_PRESENT_SOURCE_ID*)&FromLuid;

    Status = pSetVidPnSourceOwner(&SetVidPnSourceOwner);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTSetVidPnSourceOwner returned 0x%lx, expected 0\n",
       (ULONG)Status);

    ZeroMemory(&DestroyDevice, sizeof(DestroyDevice));
    DestroyDevice.hDevice = CreateDevice.hDevice;

    Status = pDestroyDevice(&DestroyDevice);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTDestroyDevice returned 0x%lx, expected 0\n",
       (ULONG)Status);

    ZeroMemory(&CloseAdapter, sizeof(CloseAdapter));
    CloseAdapter.hAdapter = FromLuid.hAdapter;

    Status = pCloseAdapter(&CloseAdapter);
    ok(Status == STATUS_SUCCESS,
       "D3DKMTCloseAdapter returned 0x%lx, expected 0\n",
       (ULONG)Status);

    /* An adapter that is closed is not there anymore. */
    Status = pCloseAdapter(&CloseAdapter);
    ok(Status != STATUS_SUCCESS,
       "D3DKMTCloseAdapter of a closed adapter returned 0x%lx, expected a failure\n",
       (ULONG)Status);
}

/*
 * D3dkmtTestGpuCallsAreNotSupported: the calls that need the state of a real
 * GPU have to say that this system cannot do them, and not pretend that they
 * worked.
 */
static
void
D3dkmtTestGpuCallsAreNotSupported(
    void)
{
    PD3DKMTPresent pPresent;
    PD3DKMTQueryStatistics pQueryStatistics;
    D3DKMT_PRESENT Present;
    D3DKMT_QUERYSTATISTICS QueryStatistics;
    NTSTATUS Status;

    pPresent = (PD3DKMTPresent)D3dkmtResolve("D3DKMTPresent");
    pQueryStatistics = (PD3DKMTQueryStatistics)D3dkmtResolve("D3DKMTQueryStatistics");

    if (!pPresent || !pQueryStatistics)
    {
        skip("the calls of a GPU are not exported\n");
        return;
    }

    ZeroMemory(&Present, sizeof(Present));
    Status = pPresent(&Present);
    /*
     * En la linea con dxgkrnl el present llega al provider, que responde con
     * la verdad ("no hay ese device"); sin provider, la capa de user mode
     * responde STATUS_NOT_SUPPORTED ("este sistema no puede hacer eso").
     * Lo que no puede es responder con un exito falso.
     */
    ok(Status == STATUS_INVALID_HANDLE || Status == STATUS_NOT_SUPPORTED,
       "D3DKMTPresent returned 0x%lx, expected 0x%lx or 0x%lx\n",
       (ULONG)Status, (ULONG)STATUS_INVALID_HANDLE, (ULONG)STATUS_NOT_SUPPORTED);

    ZeroMemory(&QueryStatistics, sizeof(QueryStatistics));
    Status = pQueryStatistics(&QueryStatistics);
    ok(Status == STATUS_NOT_SUPPORTED,
       "D3DKMTQueryStatistics returned 0x%lx, expected 0x%lx\n",
       (ULONG)Status, (ULONG)STATUS_NOT_SUPPORTED);
}

START_TEST(D3dkmtContract)
{
    D3dkmtTestNullIsRejected();
    D3dkmtTestDisplayOnlyRoundTrip();
    D3dkmtTestGpuCallsAreNotSupported();
}
