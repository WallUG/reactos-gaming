/*
 * PROJECT:     ReactOS Display Driver Model
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     The win32k<->dxgkrnl interface (CORE-20027)
 * COPYRIGHT:   Copyright 2023 Justin Miller <justin.miller@reactos.org>
 */

#include "dxgkrnl.h"
#include <reactos/rddm/rxgkinterface.h>
#include <reactos/rddm/rddm_private.h>
#define NDEBUG
#include <debug.h>

/*
 * win32k asks dxgkrnl for this table with IOCTL_VIDEO_DDI_FUNC_GET_INTERFACE
 * and then calls it for every GdiDdDDI* syscall. The functions here are the
 * provider of those syscalls: with a display-only miniport most of them have
 * nothing to do, but they still answer with a coherent status instead of
 * letting win32k say "I don't know".
 *
 * The calling convention of the table is cdecl (the typedefs in
 * rxgkinterface.h have no NTAPI), unlike the miniport DDI, which is stdcall.
 */

#define DXGKRNL_ADAPTER_DEVICE_NAME L"\\Device\\DxgKrnlAdapter"

/*
 * The tables of adapters and devices live in dxgkrnl.h because the VidPn
 * manager needs them too.
 */
DXGKRNL_ADAPTER_ENTRY DxgAdapters[DXGKRNL_MAX_ADAPTERS];
DXGKRNL_DEVICE_ENTRY DxgDevices[DXGKRNL_MAX_DEVICES];

/*
 * Display-only has a single adapter, so it has a single LUID. The value is
 * the same one that the user mode emulation of gdi32 mints, so that both
 * ways of opening an adapter end up with the same LUID.
 */
static const LUID DxgAdapterLuid = { 0x524f5300, 0x00000001 };

/*
 * DxgIntOpenAdapter: the heart of the display-only path. It reserves a slot
 * of the table of adapters and returns its token, together with the LUID and
 * the VidPnSourceId of the adapter.
 */
static NTSTATUS
DxgIntOpenAdapter(
    _Out_ D3DKMT_HANDLE *Handle,
    _Out_ LUID *AdapterLuid,
    _Out_ D3DDDI_VIDEO_PRESENT_SOURCE_ID *VidPnSourceId)
{
    ULONG Index;
    NTSTATUS Status;

    if (!g_DxgkrnlAdapterFdo && !DxgkMiniportIsWddm())
        return STATUS_DEVICE_NOT_CONNECTED;

    for (Index = 0; Index < DXGKRNL_MAX_ADAPTERS; Index++)
    {
        if (InterlockedCompareExchange(&DxgAdapters[Index].InUse, TRUE, FALSE))
            continue;

        DxgAdapters[Index].AdapterLuid = DxgAdapterLuid;
        DxgAdapters[Index].VidPnSourceId = 0;
        DxgAdapters[Index].OwnerProcessId = PsGetCurrentProcessId();

        /* El estado del VidPn empieza limpio: el slot puede haberlo usado
         * otro proceso antes. */
        DxgIntVidPnReset(&DxgAdapters[Index]);

        /*
         * El miniport publica su display (los targets y el modo de cada uno)
         * y con eso el kernel puede decidir el VidPn. Sin esa informacion no
         * hay adaptador que abrir.
         */
        Status = DxgIntVidPnInitialize(&DxgAdapters[Index]);
        if (!NT_SUCCESS(Status))
        {
            InterlockedExchange(&DxgAdapters[Index].InUse, FALSE);
            DPRINT1("DxgKrnl: el miniport no publico su display (0x%lx)\n", Status);
            return Status;
        }

        if (Handle)
            *Handle = DXGKRNL_ADAPTER_HANDLE_TAG | (Index + 1);
        if (AdapterLuid)
            *AdapterLuid = DxgAdapterLuid;
        if (VidPnSourceId)
            *VidPnSourceId = 0;

        return STATUS_SUCCESS;
    }

    DPRINT1("DxgKrnl: no hay adaptadores libres\n");

    return STATUS_INSUFFICIENT_RESOURCES;
}

static NTSTATUS
DxgIntOpenAdapterFromHdc(
    _Inout_ D3DKMT_OPENADAPTERFROMHDC *pOpenAdapter)
{
    if (!pOpenAdapter)
        return STATUS_INVALID_PARAMETER;

    /* With display-only there is only one adapter, so the DC is only
     * validated, not used to choose between adapters. */
    if (!pOpenAdapter->hDc)
        return STATUS_INVALID_PARAMETER;

    return DxgIntOpenAdapter(&pOpenAdapter->hAdapter,
                             &pOpenAdapter->AdapterLuid,
                             &pOpenAdapter->VidPnSourceId);
}

static NTSTATUS
DxgIntOpenAdapterFromDeviceName(
    _Inout_ D3DKMT_OPENADAPTERFROMDEVICENAME *pOpenAdapter)
{
    if (!pOpenAdapter || !pOpenAdapter->pDeviceName)
        return STATUS_INVALID_PARAMETER;

    return DxgIntOpenAdapter(&pOpenAdapter->hAdapter,
                             &pOpenAdapter->AdapterLuid,
                             NULL);
}

static NTSTATUS
DxgIntOpenAdapterFromGdiDisplayName(
    _Inout_ D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME *pOpenAdapter)
{
    if (!pOpenAdapter)
        return STATUS_INVALID_PARAMETER;

    if (!pOpenAdapter->DeviceName[0])
        return STATUS_INVALID_PARAMETER;

    return DxgIntOpenAdapter(&pOpenAdapter->hAdapter,
                             &pOpenAdapter->AdapterLuid,
                             &pOpenAdapter->VidPnSourceId);
}
/*
 * DxgIntFindAdapter: the entry of the table of adapters of a handle, or NULL
 * when the handle is not one of ours.
 */
DXGKRNL_ADAPTER_ENTRY*
DxgIntFindAdapter(
    _In_ D3DKMT_HANDLE hAdapter)
{
    ULONG Index;

    if ((hAdapter & 0xffff0000) != DXGKRNL_ADAPTER_HANDLE_TAG)
        return NULL;

    Index = (hAdapter & 0x0000ffff) - 1;
    if (Index >= DXGKRNL_MAX_ADAPTERS)
        return NULL;

    if (!DxgAdapters[Index].InUse)
        return NULL;

    return &DxgAdapters[Index];
}

static
VOID
DxgIntDestroyDeviceOverlays(
    _In_ DXGKRNL_ADAPTER_ENTRY *Adapter,
    _In_ D3DKMT_HANDLE hDevice);

static
NTSTATUS
DxgIntCloseAdapter(
    _In_ const D3DKMT_CLOSEADAPTER *pCloseAdapter)
{
    DXGKRNL_ADAPTER_ENTRY *Entry;
    DXGKRNL_LOCKSTATE LockState;
    ULONG Index;

    if (!pCloseAdapter)
        return STATUS_INVALID_PARAMETER;

    if (!pCloseAdapter->hAdapter)
        return STATUS_INVALID_PARAMETER;

    /*
     * A handle that is not one of ours is left to the user mode emulation of
     * gdi32, which answers STATUS_PROCEDURE_NOT_FOUND to let it take over.
     */
    if ((pCloseAdapter->hAdapter & 0xffff0000) != DXGKRNL_ADAPTER_HANDLE_TAG)
        return STATUS_PROCEDURE_NOT_FOUND;

    Entry = DxgIntFindAdapter(pCloseAdapter->hAdapter);
    if (!Entry)
        return STATUS_INVALID_HANDLE;

    if (Entry->OwnerProcessId != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    /*
     * Los devices del adaptador se van con el, y con ellos sus objetos de
     * sincronizacion y sus contexts.
     *
     * Los overlays NO se sueltan dentro del bucle: el barrido de mas abajo
     * (con el recurso tomado) cubre las entradas de todos los devices de este
     * adaptador, y soltarlas por device aqui serializaria el cierre con el
     * teardown de la tabla de devices sin necesidad.
     */
    for (Index = 0; Index < DXGKRNL_MAX_DEVICES; Index++)
    {
        if (DxgDevices[Index].InUse &&
            DxgDevices[Index].hAdapter == pCloseAdapter->hAdapter)
        {
            D3DKMT_HANDLE DevHandle = DXGKRNL_DEVICE_HANDLE_TAG | (Index + 1);
            PVOID MiniportDev = DxgDevices[Index].MiniportDeviceHandle;

            DxgIntDestroyDeviceSyncObjects(DevHandle);
            DxgIntDestroyDeviceAllocations(DevHandle);
            DxgIntDestroyDeviceContexts(DevHandle);
            DxgDevices[Index].MiniportDeviceHandle = NULL;
            InterlockedExchange(&DxgDevices[Index].InUse, FALSE);
            if (MiniportDev)
                DxgWddmDestroyDevice(MiniportDev);
        }
    }

    /*
     * El barrido de los overlays del adaptador, con el recurso: es lo que
     * libera el slot de los que quedaran con device vivo (y de los que ya no
     * lo tienen), y es el mismo criterio que `DxgIntVidPnReset` con el estado
     * del VidPn. Sin esto el slot no se recupera nunca y un handle rancio
     * volveria a valer cuando el siguiente proceso reciba el mismo token.
     */
    DxgIntVidPnLockAcquire(Entry, &LockState);
    DxgIntDestroyDeviceOverlays(Entry, 0);
    DxgIntVidPnLockRelease(Entry, &LockState);

    /* Las fuentes del adaptador se van con el. */
    DxgIntVidPnReset(Entry);

    InterlockedExchange(&Entry->InUse, FALSE);

    return STATUS_SUCCESS;
}

/* Los handles D3DKMT pertenecen al proceso que los abrio. Windows los cierra
 * al terminar ese proceso; conservar aqui los de un juego que ha fallado
 * agotaba la tabla y dejaba ademas estado VidPn de un propietario muerto. */
VOID
NTAPI
DxgIntProcessNotify(
    _In_ HANDLE ParentId,
    _In_ HANDLE ProcessId,
    _In_ BOOLEAN Create)
{
    ULONG Index;

    UNREFERENCED_PARAMETER(ParentId);
    if (Create)
        return;

    for (Index = 0; Index < DXGKRNL_MAX_ADAPTERS; Index++)
    {
        D3DKMT_CLOSEADAPTER Close;
        NTSTATUS Status;

        if (!DxgAdapters[Index].InUse ||
            DxgAdapters[Index].OwnerProcessId != ProcessId)
        {
            continue;
        }

        Close.hAdapter = DXGKRNL_ADAPTER_HANDLE_TAG | (Index + 1);
        Status = DxgIntCloseAdapter(&Close);
        if (!NT_SUCCESS(Status))
        {
            DPRINT1("DxgKrnl: cierre de adaptador %lu al terminar pid %p fallo 0x%lx\n",
                    Index, ProcessId, (ULONG)Status);
        }
    }
}

/*
 * DxgIntFindDevice: the entry of the table of devices of a handle, or NULL
 * when the handle is not one of ours.
 */
DXGKRNL_DEVICE_ENTRY*
DxgIntFindDevice(
    _In_ D3DKMT_HANDLE hDevice)
{
    ULONG Index;

    if ((hDevice & 0xffff0000) != DXGKRNL_DEVICE_HANDLE_TAG)
        return NULL;

    Index = (hDevice & 0x0000ffff) - 1;
    if (Index >= DXGKRNL_MAX_DEVICES)
        return NULL;

    if (!DxgDevices[Index].InUse)
        return NULL;

    return &DxgDevices[Index];
}

/*
 * DxgIntCreateDevice: the device of an adapter. With display-only there is
 * nothing to draw with, but the caller needs a device to talk to the adapter
 * with, so a token of the table of devices is handed out.
 */
static
NTSTATUS
DxgIntCreateDevice(
    _Inout_ D3DKMT_CREATEDEVICE *pCreateDevice)
{
    DXGKRNL_ADAPTER_ENTRY *Adapter;
    ULONG Index;

    if (!pCreateDevice)
        return STATUS_INVALID_PARAMETER;

    Adapter = DxgIntFindAdapter(pCreateDevice->hAdapter);
    if (!Adapter)
        return STATUS_INVALID_HANDLE;

    if (Adapter->OwnerProcessId != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    for (Index = 0; Index < DXGKRNL_MAX_DEVICES; Index++)
    {
        D3DKMT_HANDLE DevHandle;
        PVOID MiniportDev = NULL;

        if (InterlockedCompareExchange(&DxgDevices[Index].InUse, TRUE, FALSE))
            continue;

        DevHandle = DXGKRNL_DEVICE_HANDLE_TAG | (Index + 1);
        DxgDevices[Index].hAdapter = pCreateDevice->hAdapter;
        DxgDevices[Index].OwnerProcessId = PsGetCurrentProcessId();
        DxgDevices[Index].MiniportDeviceHandle = NULL;

        if (DxgkMiniportIsWddm())
        {
            NTSTATUS Status = DxgWddmCreateDevice(DevHandle, &MiniportDev);
            if (!NT_SUCCESS(Status))
            {
                InterlockedExchange(&DxgDevices[Index].InUse, FALSE);
                return Status;
            }
            DxgDevices[Index].MiniportDeviceHandle = MiniportDev;
        }

        pCreateDevice->hDevice = DevHandle;
        pCreateDevice->pCommandBuffer = NULL;
        pCreateDevice->CommandBufferSize = 0;
        pCreateDevice->pAllocationList = NULL;
        pCreateDevice->AllocationListSize = 0;
        pCreateDevice->pPatchLocationList = NULL;
        pCreateDevice->PatchLocationListSize = 0;

        return STATUS_SUCCESS;
    }

    DPRINT1("DxgKrnl: no hay dispositivos libres\n");

    return STATUS_INSUFFICIENT_RESOURCES;
}

/*
 * DxgIntDestroyDevice: the device goes back to the table.
 */
static
NTSTATUS
DxgIntDestroyDevice(
    _In_ const D3DKMT_DESTROYDEVICE *pDestroyDevice)
{
    DXGKRNL_DEVICE_ENTRY *Entry;

    if (!pDestroyDevice)
        return STATUS_INVALID_PARAMETER;

    Entry = DxgIntFindDevice(pDestroyDevice->hDevice);
    if (!Entry)
        return STATUS_INVALID_HANDLE;

    if (Entry->OwnerProcessId != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    /* Los objetos de sincronizacion del device se van con el, y las esperas
     * que queden en ellos se cancelan. */
    DxgIntDestroyDeviceSyncObjects(pDestroyDevice->hDevice);

    /* Primero se drenan y destruyen los contextos; las allocations solo se
     * liberan cuando la GPU ya no puede estar usandolas. */
    {
        NTSTATUS Status = DxgIntDestroyDeviceContexts(pDestroyDevice->hDevice);
        if (!NT_SUCCESS(Status))
            return Status;
    }

    /* Las allocations y los recursos del device se van con el. */
    DxgIntDestroyDeviceAllocations(pDestroyDevice->hDevice);

    /*
     * Los overlays del device se van con el (E6.27). Si no, el slot se queda
     * ocupado para siempre: el adaptador no recupera la capacidad, y al
     * reabrirse el device `DxgIntCreateDevice` reparte el mismo token
     * numerico, asi que el overlay viejo pasaria a pertenecer al device
     * nuevo de otro proceso.
     */
    {
        DXGKRNL_ADAPTER_ENTRY *Adapter = DxgIntFindAdapter(Entry->hAdapter);
        DXGKRNL_LOCKSTATE LockState;

        if (Adapter)
        {
            DxgIntVidPnLockAcquire(Adapter, &LockState);
            DxgIntDestroyDeviceOverlays(Adapter, pDestroyDevice->hDevice);
            DxgIntVidPnLockRelease(Adapter, &LockState);
        }
    }

    {
        PVOID MiniportDev = Entry->MiniportDeviceHandle;
        Entry->MiniportDeviceHandle = NULL;
        InterlockedExchange(&Entry->InUse, FALSE);
        if (MiniportDev)
            DxgWddmDestroyDevice(MiniportDev);
    }

    return STATUS_SUCCESS;
}

/*
 * DxgIntSetVidPnSourceOwner: la propiedad de las fuentes de presentacion.
 * Tomarla deja de ser "no soportado": el kernel registra la propiedad,
 * commitea el VidPn con la configuracion que decide y presenta la fuente.
 */
static
NTSTATUS
DxgIntSetVidPnSourceOwner(
    _In_ const D3DKMT_SETVIDPNSOURCEOWNER *pSetVidPnSourceOwner)
{
    DXGKRNL_DEVICE_ENTRY *Entry;
    DXGKRNL_ADAPTER_ENTRY *Adapter;

    if (!pSetVidPnSourceOwner)
        return STATUS_INVALID_PARAMETER;

    Entry = DxgIntFindDevice(pSetVidPnSourceOwner->hDevice);
    if (!Entry)
        return STATUS_INVALID_HANDLE;

    if (Entry->OwnerProcessId != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    Adapter = DxgIntFindAdapter(Entry->hAdapter);
    if (!Adapter)
        return STATUS_INVALID_HANDLE;

    return DxgIntVidPnSetSourceOwner(Adapter,
                                     pSetVidPnSourceOwner->hDevice,
                                     pSetVidPnSourceOwner->pType,
                                     pSetVidPnSourceOwner->pVidPnSourceId,
                                     pSetVidPnSourceOwner->VidPnSourceCount);
}

/*
 * DxgIntCheckExclusiveOwnership: el proceso que llama tiene alguna fuente de
 * presentacion en exclusiva?
 *
 * Es la consulta del ownership real (R5). No recibe peticion porque la
 * pregunta es sobre el proceso que llama (la llamada de win32k no tiene
 * parametros), asi que se mira en todos los adaptadores.
 */
static
BOOLEAN
DxgIntCheckExclusiveOwnership(
    VOID)
{
    HANDLE ProcessId = PsGetCurrentProcessId();
    ULONG Index;
    ULONG Other;
    BOOLEAN Exclusive = FALSE;

    for (Index = 0; Index < DXGKRNL_MAX_ADAPTERS; Index++)
    {
        PDXGKRNL_ADAPTER_ENTRY Adapter = &DxgAdapters[Index];
        DXGKRNL_LOCKSTATE LockState;

        if (!Adapter->InUse)
            continue;

        DxgIntVidPnLockAcquire(Adapter, &LockState);

        for (Other = 0; Other < DXGK_MAX_VIDPN_SOURCES; Other++)
        {
            PDXGKRNL_VIDPN_SOURCE Source = &Adapter->VidPn.Sources[Other];

            if (!Source->InUse ||
                Source->OwnerType != D3DKMT_VIDPNSOURCEOWNER_EXCLUSIVE ||
                Source->OwnerProcessId != ProcessId)
            {
                continue;
            }

            Exclusive = TRUE;
            break;
        }

        DxgIntVidPnLockRelease(Adapter, &LockState);

        if (Exclusive)
            break;
    }

    return Exclusive;
}

/*
 * DxgIntQueryAdapterInfo: the only queries that a display-only miniport can
 * answer are the ones the miniport itself implements. The driver name is
 * answered by dxgkrnl itself, with the name of the service that registered
 * the miniport.
 */
static NTSTATUS
DxgIntQueryAdapterInfo(
    _Inout_ const D3DKMT_QUERYADAPTERINFO *pQueryAdapterInfo)
{
    PDXGKRNL_FDO_EXTENSION Ext;
    DXGKARG_QUERYADAPTERINFO QueryInfo;
    DXGKRNL_LOCKSTATE LockState;
    NTSTATUS Status;

    if (!pQueryAdapterInfo)
        return STATUS_INVALID_PARAMETER;

    if (DxgkMiniportIsWddm())
        return DxgWddmQueryAdapterInfo(pQueryAdapterInfo);

    if (!g_DxgkrnlAdapterFdo)
        return STATUS_DEVICE_NOT_CONNECTED;

    Ext = (PDXGKRNL_FDO_EXTENSION)g_DxgkrnlAdapterFdo->DeviceExtension;

    if (pQueryAdapterInfo->Type == KMTQAITYPE_UMDRIVERNAME)
    {
        WCHAR *Name = (WCHAR *)pQueryAdapterInfo->pPrivateDriverData;
        SIZE_T NameChars;

        if (!Name || pQueryAdapterInfo->PrivateDriverDataSize < sizeof(WCHAR))
            return STATUS_BUFFER_TOO_SMALL;

        if (!g_DxgkrnlMiniportName[0])
            return STATUS_NOT_SUPPORTED;

        NameChars = wcslen(g_DxgkrnlMiniportName) + 1;
        if (pQueryAdapterInfo->PrivateDriverDataSize < NameChars * sizeof(WCHAR))
            return STATUS_BUFFER_TOO_SMALL;

        RtlCopyMemory(Name, g_DxgkrnlMiniportName, NameChars * sizeof(WCHAR));
        return STATUS_SUCCESS;
    }

    /*
     * La identidad del adaptador (E6.27): vendor, device, revision y los BAR
     * con su base y su tamano. Se responde siempre que haya adaptador abierto,
     * como los datos privados: es la foto del adaptador que `D3DKMTOpenAdapter`
     * da a conocer al que lo abre.
     */
    if (pQueryAdapterInfo->Type == KMTQAITYPE_ADAPTERIDENTITY)
    {
        if (!DxgIntFindAdapter(pQueryAdapterInfo->hAdapter))
            return STATUS_INVALID_HANDLE;

        if (!DxgkMiniportIsRddm() ||
            !g_MiniportInitData.DxgkDdiQueryAdapterInfo ||
            !Ext || !Ext->MiniportDeviceContext)
        {
            return STATUS_NOT_SUPPORTED;
        }

        if (!pQueryAdapterInfo->pPrivateDriverData)
            return STATUS_INVALID_PARAMETER;

        RtlZeroMemory(&QueryInfo, sizeof(QueryInfo));
        QueryInfo.Type = DXGKQAITYPE_ADAPTERIDENTITY;
        QueryInfo.pOutputData = pQueryAdapterInfo->pPrivateDriverData;
        QueryInfo.OutputDataSize = pQueryAdapterInfo->PrivateDriverDataSize;

        /* Con el recurso del miniport: el teardown no puede soltar el
           contexto mientras se le pregunta. */
        DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
        Status = g_MiniportInitData.DxgkDdiQueryAdapterInfo(Ext->MiniportDeviceContext,
                                                            &QueryInfo);
        DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);

        return Status;
    }

    if (pQueryAdapterInfo->Type != KMTQAITYPE_UMDRIVERPRIVATE)
        return STATUS_NOT_SUPPORTED;

    /*
     * Los datos privados del miniport solo se leen con un adaptador abierto:
     * sin el, cualquier proceso podria leerlos.
     */
    if (!DxgIntFindAdapter(pQueryAdapterInfo->hAdapter))
        return STATUS_INVALID_HANDLE;

    if (!DxgkMiniportIsRddm() ||
        !g_MiniportInitData.DxgkDdiQueryAdapterInfo ||
        !Ext || !Ext->MiniportDeviceContext)
    {
        return STATUS_NOT_SUPPORTED;
    }

    RtlZeroMemory(&QueryInfo, sizeof(QueryInfo));
    QueryInfo.Type = DXGKQAITYPE_UMDRIVERPRIVATE;
    QueryInfo.pOutputData = pQueryAdapterInfo->pPrivateDriverData;
    QueryInfo.OutputDataSize = pQueryAdapterInfo->PrivateDriverDataSize;

    /* Con el recurso del miniport: el teardown no puede soltar el contexto
     * mientras se le pregunta. */
    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
    Status = g_MiniportInitData.DxgkDdiQueryAdapterInfo(Ext->MiniportDeviceContext,
                                                        &QueryInfo);
    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);

    return Status;
}

/*
 * Los overlays del adaptador (E6.27): `D3DKMTCreateOverlay` y compania
 * estaban sin implementar (`STATUS_PROCEDURE_NOT_FOUND`), que es lo que
 * hacia que gdi32 se llevara la llamada a su emulacion de user mode.
 *
 * Ahora el kernel responde: da de alta el overlay con un token de su tabla,
 * lo voltea pidiendoselo al miniport (`DxgkDdiFlipOverlay`, que registra el
 * volteo: este camino no tiene planos de hardware) y lo destruye.
 *
 * La tabla vive en la entrada del adaptador y los tokens son como los del
 * adaptador y el device: asi el llamante no puede cerrar nada que no sea un
 * overlay de esta tabla. Todo el estado de la tabla se toca con el recurso
 * del adaptador (`Adapter->Lock`, ver `DXGKRNL_OVERLAY` en dxgkrnl.h).
 */
static PDXGKRNL_OVERLAY
DxgIntFindOverlay(
    _In_ DXGKRNL_ADAPTER_ENTRY *Adapter,
    _In_ D3DKMT_HANDLE hDevice,
    _In_ D3DKMT_HANDLE hOverlay)
{
    ULONG Index;

    if (!Adapter || (hOverlay & 0xffff0000) != DXGKRNL_OVERLAY_HANDLE_TAG)
        return NULL;

    Index = (hOverlay & 0x0000ffff) - 1;
    if (Index >= DXGKRNL_MAX_OVERLAYS)
        return NULL;

    if (!Adapter->Overlays[Index].InUse ||
        Adapter->Overlays[Index].hDevice != hDevice)
        return NULL;

    return &Adapter->Overlays[Index];
}

/*
 * DxgIntOverlayIsValid: la revalidacion que se hace CON el recurso tomado.
 *
 * `DxgIntFindOverlay` busca la entrada antes de tomarlo, y entre la busqueda y
 * la toma otro hilo puede cerrar el adaptador o destruir el device: el slot se
 * recicla y el token numerico se reentrega (justo lo que el barrido del cierre
 * existe para evitar), asi que escribir sobre lo que devolvio el finder
 * podria caer en la entrada de otro proceso. El patron de una tabla de tokens
 * se valida dentro del lock, no antes: aqui se comprueba que el adaptador
 * sigue vivo y del proceso que llama, que la entrada sigue ocupada y que sigue
 * siendo del device que la pidio.
 *
 * El llamante tiene el recurso del adaptador.
 */
static BOOLEAN
DxgIntOverlayIsValid(
    _In_ DXGKRNL_ADAPTER_ENTRY *Adapter,
    _In_ D3DKMT_HANDLE hDevice,
    _In_ D3DKMT_HANDLE hOverlay,
    _Out_ PDXGKRNL_OVERLAY *ValidOverlay)
{
    PDXGKRNL_OVERLAY Overlay;

    *ValidOverlay = NULL;

    if (!Adapter->InUse)
        return FALSE;

    if (Adapter->OwnerProcessId != PsGetCurrentProcessId())
        return FALSE;

    Overlay = DxgIntFindOverlay(Adapter, hDevice, hOverlay);
    if (!Overlay)
        return FALSE;

    if (!Overlay->InUse || Overlay->hDevice != hDevice)
        return FALSE;

    *ValidOverlay = Overlay;
    return TRUE;
}

/*
 * La marca de "en uso" es un LONG para poder tomarla con un compare-and-swap:
 * la misma tabla la tocan dos procesos cuando crean overlays del mismo
 * adaptador al mismo tiempo.
 */
static BOOLEAN
DxgIntOverlayTryTake(
    _Inout_ PDXGKRNL_OVERLAY Overlay)
{
    LONG Previous;

    Previous = InterlockedCompareExchange((PLONG)&Overlay->InUse, TRUE, FALSE);

    return (Previous != FALSE);
}

static VOID
DxgIntDestroyOverlayEntry(
    _Inout_ PDXGKRNL_OVERLAY Overlay)
{
    /*
     * Los campos se ponen a cero ANTES de soltar la marca: si no, un alta que
     * este buscando entrada libre podria tomarla con el CAS justo entre el
     * intercambio y los cerros, y se quedaria con `hDevice = 0` (una entrada
     * que nadie puede volver a encontrar por su device).
     *
     * Con todas las rutas pasando por el recurso del adaptador esto no es
     * alcanzable, pero el orden no cuesta nada y hace la entrada valida desde
     * el momento en que se marca como libre.
     */
    Overlay->hDevice = 0;
    Overlay->LastSource = 0;
    Overlay->FlipCount = 0;
    InterlockedExchange(&Overlay->InUse, FALSE);
}

/*
 * DxgIntDestroyDeviceOverlays: suelta los overlays de un device. Se llama
 * cuando el device se destruye y cuando el adaptador se cierra, y es lo que
 * evita que el slot se quede ocupado y que un handle rancio vuelva a valer
 * con el token que reparte `DxgIntCreateDevice` al device siguiente.
 *
 * Con `hDevice == 0` suelta **todas** las entradas del adaptador: es el
 * barrido del cierre, despues de haber soltado las de cada device.
 *
 * El llamante tiene el recurso del adaptador.
 */
static VOID
DxgIntDestroyDeviceOverlays(
    _In_ DXGKRNL_ADAPTER_ENTRY *Adapter,
    _In_ D3DKMT_HANDLE hDevice)
{
    ULONG Index;

    for (Index = 0; Index < DXGKRNL_MAX_OVERLAYS; Index++)
    {
        if (!Adapter->Overlays[Index].InUse)
            continue;

        if (hDevice == 0 || Adapter->Overlays[Index].hDevice == hDevice)
            DxgIntDestroyOverlayEntry(&Adapter->Overlays[Index]);
    }
}

static NTSTATUS
DxgIntCreateOverlay(
    _Inout_ const D3DKMT_CREATEOVERLAY *pCreateOverlay)
{
    DXGKRNL_DEVICE_ENTRY *Device;
    DXGKRNL_ADAPTER_ENTRY *Adapter;
    DXGKRNL_LOCKSTATE LockState;
    /* La interfaz declara la peticion const aunque tenga un campo de salida
       (hOverlay, que el kernel entrega): el puntero sin const es para
       escribirla, y es el que usa el API de user mode. */
    D3DKMT_CREATEOVERLAY *pRequest = (D3DKMT_CREATEOVERLAY *)pCreateOverlay;
    ULONG Index;

    if (!pCreateOverlay)
        return STATUS_INVALID_PARAMETER;

    Device = DxgIntFindDevice(pCreateOverlay->hDevice);
    if (!Device)
        return STATUS_INVALID_HANDLE;

    if (Device->OwnerProcessId != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    Adapter = DxgIntFindAdapter(Device->hAdapter);
    if (!Adapter)
        return STATUS_INVALID_HANDLE;

    /*
     * El estado de la tabla se escribe con el recurso del adaptador, y la
     * validez del adaptador se comprueba CON el tomado: si otro hilo lo cerro
     * mientras tanto, el alta no procede (ver `DxgIntOverlayIsValid`).
     */
    DxgIntVidPnLockAcquire(Adapter, &LockState);

    if (!Adapter->InUse ||
        Adapter->OwnerProcessId != PsGetCurrentProcessId())
    {
        DxgIntVidPnLockRelease(Adapter, &LockState);
        return STATUS_INVALID_HANDLE;
    }

    for (Index = 0; Index < DXGKRNL_MAX_OVERLAYS; Index++)
    {
        if (DxgIntOverlayTryTake(&Adapter->Overlays[Index]))
            continue;

        Adapter->Overlays[Index].hDevice = pCreateOverlay->hDevice;
        Adapter->Overlays[Index].LastSource = 0;
        Adapter->Overlays[Index].FlipCount = 0;
        pRequest->hOverlay = DXGKRNL_OVERLAY_HANDLE_TAG | (Index + 1);

        DxgIntVidPnLockRelease(Adapter, &LockState);
        return STATUS_SUCCESS;
    }

    DxgIntVidPnLockRelease(Adapter, &LockState);

    DPRINT1("DxgKrnl: no hay overlays libres\n");

    return STATUS_INSUFFICIENT_RESOURCES;
}

static NTSTATUS
DxgIntUpdateOverlay(
    _In_ const D3DKMT_UPDATEOVERLAY *pUpdateOverlay)
{
    DXGKRNL_DEVICE_ENTRY *Device;
    DXGKRNL_ADAPTER_ENTRY *Adapter;
    PDXGKRNL_OVERLAY Overlay;
    DXGKRNL_LOCKSTATE LockState;

    if (!pUpdateOverlay)
        return STATUS_INVALID_PARAMETER;

    Device = DxgIntFindDevice(pUpdateOverlay->hDevice);
    if (!Device)
        return STATUS_INVALID_HANDLE;

    if (Device->OwnerProcessId != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    Adapter = DxgIntFindAdapter(Device->hAdapter);
    if (!Adapter)
        return STATUS_INVALID_HANDLE;

    /*
     * El recurso se toma ANTES de buscar y la entrada se revalida dentro, no
     * antes (ver `DxgIntOverlayIsValid`, que ademas devuelve la entrada ya
     * encontrada: no se busca dos veces).
     */
    DxgIntVidPnLockAcquire(Adapter, &LockState);

    if (!DxgIntOverlayIsValid(Adapter, pUpdateOverlay->hDevice,
                              pUpdateOverlay->hOverlay, &Overlay))
    {
        DxgIntVidPnLockRelease(Adapter, &LockState);
        return STATUS_INVALID_HANDLE;
    }

    /* La superficie que el overlay muestra ahora: se queda anotada como la
       ultima volteada hasta que haya un volteo de verdad. */
    Overlay->LastSource = pUpdateOverlay->OverlayInfo.hAllocation;

    DxgIntVidPnLockRelease(Adapter, &LockState);

    return STATUS_SUCCESS;
}

/*
 * DxgIntFlipOverlay: el volteo de un overlay. Antes contestaba
 * STATUS_NOT_SUPPORTED sin mirar nada; ahora el kernel busca el overlay y le
 * pide el volteo al miniport, que es quien registra que superficie se queda
 * a la vista (este camino es display-only: no hay plano que voltear).
 */
static NTSTATUS
DxgIntFlipOverlay(
    _In_ const D3DKMT_FLIPOVERLAY *pFlipOverlay)
{
    DXGKRNL_DEVICE_ENTRY *Device;
    DXGKRNL_ADAPTER_ENTRY *Adapter;
    PDXGKRNL_OVERLAY Overlay;
    NTSTATUS Status;
    DXGKRNL_LOCKSTATE LockState;

    if (!pFlipOverlay)
        return STATUS_INVALID_PARAMETER;

    Device = DxgIntFindDevice(pFlipOverlay->hDevice);
    if (!Device)
        return STATUS_INVALID_HANDLE;

    if (Device->OwnerProcessId != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    Adapter = DxgIntFindAdapter(Device->hAdapter);
    if (!Adapter)
        return STATUS_INVALID_HANDLE;

    /* El recurso se toma ANTES de buscar y la entrada se revalida dentro. */
    DxgIntVidPnLockAcquire(Adapter, &LockState);

    if (!DxgIntOverlayIsValid(Adapter, pFlipOverlay->hDevice,
                              pFlipOverlay->hOverlay, &Overlay))
    {
        DxgIntVidPnLockRelease(Adapter, &LockState);
        return STATUS_INVALID_HANDLE;
    }

    if (!DxgkMiniportIsRddm() || !g_MiniportInitData.DxgkDdiFlipOverlay)
    {
        DxgIntVidPnLockRelease(Adapter, &LockState);
        return STATUS_NOT_SUPPORTED;
    }

    /*
     * Con el recurso tomado desde antes de buscar, el volteo ENTERO queda
     * dentro: la llamada al miniport y la escritura del estado del overlay
     * (que superficie esta a la vista y cuantos volteos lleva), que es el
     * mismo estado que leen `DxgIntUpdateOverlay` y quien consulta la
     * identidad del adaptador. Escribirlo fuera dejaria dos volteos
     * concurrentes del mismo overlay pisandose.
     */
    Status = g_MiniportInitData.DxgkDdiFlipOverlay((HANDLE)pFlipOverlay->hOverlay,
                                                   pFlipOverlay->hSource,
                                                   pFlipOverlay->pPrivateDriverData,
                                                   pFlipOverlay->PrivateDriverDataSize);
    if (NT_SUCCESS(Status))
    {
        Overlay->LastSource = pFlipOverlay->hSource;
        Overlay->FlipCount++;
    }

    DxgIntVidPnLockRelease(Adapter, &LockState);

    return Status;
}

static NTSTATUS
DxgIntDestroyOverlay(
    _In_ const D3DKMT_DESTROYOVERLAY *pDestroyOverlay)
{
    DXGKRNL_DEVICE_ENTRY *Device;
    DXGKRNL_ADAPTER_ENTRY *Adapter;
    PDXGKRNL_OVERLAY Overlay;
    DXGKRNL_LOCKSTATE LockState;

    if (!pDestroyOverlay)
        return STATUS_INVALID_PARAMETER;

    Device = DxgIntFindDevice(pDestroyOverlay->hDevice);
    if (!Device)
        return STATUS_INVALID_HANDLE;

    if (Device->OwnerProcessId != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    Adapter = DxgIntFindAdapter(Device->hAdapter);
    if (!Adapter)
        return STATUS_INVALID_HANDLE;

    DxgIntVidPnLockAcquire(Adapter, &LockState);

    if (!DxgIntOverlayIsValid(Adapter, pDestroyOverlay->hDevice,
                              pDestroyOverlay->hOverlay, &Overlay))
    {
        DxgIntVidPnLockRelease(Adapter, &LockState);
        return STATUS_INVALID_HANDLE;
    }

    DxgIntDestroyOverlayEntry(Overlay);
    DxgIntVidPnLockRelease(Adapter, &LockState);

    return STATUS_SUCCESS;
}

/*
 * The rest of the table: the display-only miniport has nothing to do for
 * them, but the answer has to be coherent (and not "no hay puntero").
 *
 * The answer is STATUS_PROCEDURE_NOT_FOUND, which is what win32k answered
 * before dxgkrnl was connected and what tells the user mode emulation of
 * gdi32 that it has to handle the call itself.
 */
#define DXG_INTERFACE_UNSUPPORTED_CONST(name, type) \
    static NTSTATUS \
    name(type pParam) \
    { \
        UNREFERENCED_PARAMETER(pParam); \
        return STATUS_PROCEDURE_NOT_FOUND; \
    }

#define DXG_INTERFACE_UNSUPPORTED(name, type) \
    static NTSTATUS \
    name(type pParam) \
    { \
        UNREFERENCED_PARAMETER(pParam); \
        return STATUS_PROCEDURE_NOT_FOUND; \
    }

/* La implementacion de DxgIntCreateAllocation esta en dxgalloc.c. */
static NTSTATUS
DxgIntCheckMonitorPowerState(
    const D3DKMT_CHECKMONITORPOWERSTATE *pCheck)
{
    if (!pCheck)
        return STATUS_INVALID_PARAMETER;
    if (!DxgkMiniportIsWddm())
        return STATUS_PROCEDURE_NOT_FOUND;
    if (!DxgIntFindAdapter(pCheck->hAdapter))
        return STATUS_INVALID_HANDLE;
    return STATUS_SUCCESS;
}

static NTSTATUS
DxgIntCheckOcclusion(
    const D3DKMT_CHECKOCCLUSION *pCheck)
{
    if (!pCheck)
        return STATUS_INVALID_PARAMETER;
    if (!DxgkMiniportIsWddm())
        return STATUS_PROCEDURE_NOT_FOUND;
    return STATUS_SUCCESS;
}

/* La implementacion de DxgIntCreateContext esta en dxgsched.c. */
/* La implementacion de DxgIntDestroyAllocation esta en dxgalloc.c. */
/* La implementacion de DxgIntDestroyContext esta en dxgsched.c. */
/* La implementacion de DxgIntGetContextSchedulingPriority esta en dxgsched.c. */
static NTSTATUS
DxgIntGetMultisampleMethodList(
    D3DKMT_GETMULTISAMPLEMETHODLIST *pList)
{
    if (!pList)
        return STATUS_INVALID_PARAMETER;
    if (!DxgkMiniportIsWddm())
        return STATUS_PROCEDURE_NOT_FOUND;
    if (!DxgIntFindAdapter(pList->hAdapter))
        return STATUS_INVALID_HANDLE;

    if (pList->pMethodList && pList->MethodCount >= 1)
    {
        D3DKMT_MULTISAMPLEMETHOD *Methods = (D3DKMT_MULTISAMPLEMETHOD *)(ULONG_PTR)pList->pMethodList;
        Methods[0].NumSamples = 1;
        Methods[0].NumQualityLevels = 1;
        Methods[0].Reserved = 0;
    }
    pList->MethodCount = 1;
    return STATUS_SUCCESS;
}

/* La implementacion de DxgIntGetPresentHistory esta mas abajo. */
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntGetRuntimeData, const D3DKMT_GETRUNTIMEDATA*)

static NTSTATUS
DxgIntGetScanLine(
    D3DKMT_GETSCANLINE *pGetScanLine)
{
    if (!pGetScanLine)
        return STATUS_INVALID_PARAMETER;
    if (!DxgkMiniportIsWddm())
        return STATUS_PROCEDURE_NOT_FOUND;
    if (!DxgIntFindAdapter(pGetScanLine->hAdapter))
        return STATUS_INVALID_HANDLE;

    pGetScanLine->InVerticalBlank = FALSE;
    pGetScanLine->ScanLine = 0;
    return STATUS_SUCCESS;
}

static NTSTATUS
DxgIntGetSharedPrimaryHandle(
    D3DKMT_GETSHAREDPRIMARYHANDLE *pGetSharedPrimary)
{
    if (!DxgkMiniportIsWddm())
        return STATUS_PROCEDURE_NOT_FOUND;
    return DxgWddmGetSharedPrimaryHandle(pGetSharedPrimary);
}

/* La implementacion de DxgIntInvalidateActiveVidPn esta mas abajo. */
/* La implementacion de DxgIntLock/Unlock/OpenResource/QueryResourceInfo esta en dxgalloc.c. */
/* La implementacion de DxgIntPollDisplayChildren esta mas abajo. */
/* La implementacion de DxgIntQueryAllocationResidency esta en dxgalloc.c. */
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntQueryStatistics, const D3DKMT_QUERYSTATISTICS*)
/* La implementacion de DxgIntRender esta en dxgsched.c. */
/* La implementacion de DxgIntSetAllocationPriority esta en dxgalloc.c. */
/* La implementacion de DxgIntSetContextSchedulingPriority esta en dxgsched.c. */
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntSetDisplayMode, const D3DKMT_SETDISPLAYMODE*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntSetDisplayPrivateDriverFormat, const D3DKMT_SETDISPLAYPRIVATEDRIVERFORMAT*)
DXG_INTERFACE_UNSUPPORTED_CONST(DxgIntSetGammaRamp, const D3DKMT_SETGAMMARAMP*)

static NTSTATUS
DxgIntSetQueuedLimit(
    const D3DKMT_SETQUEUEDLIMIT *pSetQueuedLimit)
{
    if (!pSetQueuedLimit)
        return STATUS_INVALID_PARAMETER;
    if (!DxgkMiniportIsWddm())
        return STATUS_PROCEDURE_NOT_FOUND;
    if (!DxgIntFindDevice(pSetQueuedLimit->hDevice))
        return STATUS_INVALID_HANDLE;
    return STATUS_SUCCESS;
}
/* La implementacion de DxgIntWaitForIdle esta en dxgsched.c. */

static NTSTATUS
DxgIntEscape(
    const D3DKMT_ESCAPE *pEscape)
{
    if (!DxgkMiniportIsWddm())
        return STATUS_PROCEDURE_NOT_FOUND;

    return DxgWddmEscape(pEscape);
}

static NTSTATUS
DxgIntWaitForVerticalBlankEvent(
    const D3DKMT_WAITFORVERTICALBLANKEVENT *pWait)
{
    if (!pWait)
        return STATUS_INVALID_PARAMETER;

    if (!DxgkMiniportIsWddm())
        return STATUS_PROCEDURE_NOT_FOUND;

    if (!DxgIntFindAdapter(pWait->hAdapter))
        return STATUS_INVALID_HANDLE;

    DxgkIntWaitForVsync(100);
    return STATUS_SUCCESS;
}

static NTSTATUS
DxgIntGetDeviceState(
    D3DKMT_GETDEVICESTATE *pGetDeviceState)
{
    DXGKRNL_DEVICE_ENTRY *Device;

    if (!pGetDeviceState)
        return STATUS_INVALID_PARAMETER;

    if (!DxgkMiniportIsWddm())
        return STATUS_PROCEDURE_NOT_FOUND;

    Device = DxgIntFindDevice(pGetDeviceState->hDevice);
    if (!Device || Device->OwnerProcessId != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    if (pGetDeviceState->StateType == D3DKMT_DEVICESTATE_EXECUTION)
    {
        pGetDeviceState->ExecutionState = D3DKMT_DEVICEEXECUTION_ACTIVE;
        return STATUS_SUCCESS;
    }

    if (pGetDeviceState->StateType == D3DKMT_DEVICESTATE_PRESENT)
    {
        pGetDeviceState->PresentState.PresentStats.PresentCount = 0;
        pGetDeviceState->PresentState.PresentStats.PresentRefreshCount = DxgkIntGetVsyncCount();
        pGetDeviceState->PresentState.PresentStats.SyncRefreshCount = DxgkIntGetVsyncCount();
        return STATUS_SUCCESS;
    }

    return STATUS_NOT_SUPPORTED;
}

static NTSTATUS
DxgIntGetDisplayModeList(
    D3DKMT_GETDISPLAYMODELIST *pGetDisplayModeList)
{
    ULONG Count = DxgkIntWvGetMonitorModeCount();
    ULONG i;

    if (!pGetDisplayModeList)
        return STATUS_INVALID_PARAMETER;

    if (!DxgkMiniportIsWddm())
        return STATUS_PROCEDURE_NOT_FOUND;

    if (!DxgIntFindAdapter(pGetDisplayModeList->hAdapter))
        return STATUS_INVALID_HANDLE;

    if (!pGetDisplayModeList->pModeList)
    {
        pGetDisplayModeList->ModeCount = Count;
        return STATUS_SUCCESS;
    }

    if (pGetDisplayModeList->ModeCount < Count)
        Count = pGetDisplayModeList->ModeCount;

    for (i = 0; i < Count; i++)
    {
        D3DKMT_DISPLAYMODE *Mode = &pGetDisplayModeList->pModeList[i];
        ULONG ModeWidth, ModeHeight, RefreshNumerator, RefreshDenominator;

        RtlZeroMemory(Mode, sizeof(*Mode));
        if (!DxgkIntWvGetMonitorMode(i,
                                     &ModeWidth,
                                     &ModeHeight,
                                     &RefreshNumerator,
                                     &RefreshDenominator))
        {
            return STATUS_DEVICE_DATA_ERROR;
        }
        Mode->Width = ModeWidth;
        Mode->Height = ModeHeight;
        Mode->Format = D3DDDIFMT_X8R8G8B8;
        Mode->IntegerRefreshRate = RefreshDenominator ?
                                   (RefreshNumerator + RefreshDenominator / 2) /
                                   RefreshDenominator : 0;
        Mode->RefreshRate.Numerator = RefreshNumerator;
        Mode->RefreshRate.Denominator = RefreshDenominator;
        Mode->ScanLineOrdering = D3DDDI_VSSLO_PROGRESSIVE;
        Mode->DisplayOrientation = D3DDDI_ROTATION_IDENTITY;
    }

    pGetDisplayModeList->ModeCount = Count;
    return STATUS_SUCCESS;
}

/*
 * DxgIntInvalidateActiveVidPn: el VidPn activo se invalida. El kernel vuelve
 * a commitearlo para que el miniport vea la configuracion que hay ahora.
 *
 * Los datos privados del llamante se ignoran: ningun DDI de este arbol los
 * usa, asi que no hay a quien entregarlos.
 */
static NTSTATUS
DxgIntInvalidateActiveVidPn(
    const D3DKMT_INVALIDATEACTIVEVIDPN *pParam)
{
    DXGKRNL_ADAPTER_ENTRY *Adapter;

    if (!pParam)
        return STATUS_INVALID_PARAMETER;

    Adapter = DxgIntFindAdapter(pParam->hAdapter);
    if (!Adapter)
        return STATUS_INVALID_HANDLE;

    if (Adapter->OwnerProcessId != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    return DxgIntVidPnInvalidate(Adapter);
}

/*
 * DxgIntPollDisplayChildren: este adaptador display-only no tiene display
 * children que puedan cambiar, asi que el sondeo no encuentra nada y contesta
 * que se hizo. No es un "no se que": es la respuesta de un sondeo que no
 * tiene nada que preguntar.
 */
static NTSTATUS
DxgIntPollDisplayChildren(
    const D3DKMT_POLLDISPLAYCHILDREN *pParam)
{
    DXGKRNL_ADAPTER_ENTRY *Adapter;

    if (!pParam)
        return STATUS_INVALID_PARAMETER;

    Adapter = DxgIntFindAdapter(pParam->hAdapter);
    if (!Adapter)
        return STATUS_INVALID_HANDLE;

    if (Adapter->OwnerProcessId != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    DxgkIntWvRequestHotplug();
    return STATUS_SUCCESS;
}

/*
 * DxgIntGetPresentHistory: no hay modelo de flip ni compositor en este
 * camino, asi que no hay tokens de historico que dar. La respuesta es que no
 * se soporta, no un fallo de parametros.
 */
static NTSTATUS
DxgIntGetPresentHistory(
    D3DKMT_GETPRESENTHISTORY *pParam)
{
    UNREFERENCED_PARAMETER(pParam);
    return STATUS_NOT_SUPPORTED;
}

/*
 * DxgIntReleaseProcessVidPnSourceOwners: un proceso suelta las fuentes que
 * tenia y el kernel vuelve a commitear el VidPn.
 */
static NTSTATUS
DxgIntReleaseProcessVidPnSourceOwners(
    _In_ HANDLE hAdapter)
{
    DXGKRNL_ADAPTER_ENTRY *Adapter;

    Adapter = DxgIntFindAdapter((D3DKMT_HANDLE)hAdapter);
    if (!Adapter)
        return STATUS_INVALID_HANDLE;

    if (Adapter->OwnerProcessId != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    return DxgIntVidPnReleaseProcessSourceOwners(Adapter,
                                                  PsGetCurrentProcessId());
}

/*
 * DxgIntPresent: la presentacion de una fuente. En display-only no hay
 * compositor, asi que el kernel presenta el contenido de la fuente que el
 * proceso posee. El path es el mismo que usara un DWM: win32k -> dxgkrnl ->
 * miniport.
 *
 * Con hSource hay una superficie (la que compone el compositor): ese es el
 * camino con modelo de buffers, en el que el kernel no copia los pixeles.
 * Sin hSource se presenta el contenido de la fuente, que es el camino legacy
 * de la copia a pantalla.
 */
static
NTSTATUS
DxgIntPresent(
    _Inout_ D3DKMT_PRESENT *pPresent)
{
    DXGKRNL_DEVICE_ENTRY *Entry;
    DXGKRNL_ADAPTER_ENTRY *Adapter;

    if (!pPresent)
        return STATUS_INVALID_PARAMETER;

    if (DxgkMiniportIsWddm())
    {
        PDXGKRNL_CONTEXT_ENTRY Ctx = NULL;
        ULONG Index;

        /* Notificacion interna de win32k cuando una ventana 3D se cierra/oculta/minimiza. */
        if (!pPresent->hContext && !pPresent->hDevice &&
            !pPresent->hSource && !pPresent->hDestination &&
            pPresent->hWindow && pPresent->SubRectCnt == 1 && pPresent->pSrcSubRects)
        {
            const RECT *R = (const RECT *)(ULONG_PTR)pPresent->pSrcSubRects;
            if (R->right <= R->left || R->bottom <= R->top)
            {
                DxgkIntWvReleaseApplicationWindow((ULONG_PTR)pPresent->hWindow);
                return STATUS_SUCCESS;
            }
        }

        if ((pPresent->hContext & 0xffff0000) == DXGKRNL_CONTEXT_HANDLE_TAG)
        {
            Index = (pPresent->hContext & 0x0000ffff) - 1;
            if (Index < DXGKRNL_MAX_CONTEXTS && DxgContexts[Index].InUse &&
                DxgContexts[Index].OwnerProcessId == PsGetCurrentProcessId())
            {
                Ctx = &DxgContexts[Index];
            }
        }
        else
        {
            Entry = DxgIntFindDevice(pPresent->hDevice);
            if (!Entry || Entry->OwnerProcessId != PsGetCurrentProcessId())
                return STATUS_INVALID_HANDLE;

            for (Index = 0; Index < DXGKRNL_MAX_CONTEXTS; Index++)
            {
                if (DxgContexts[Index].InUse && DxgContexts[Index].hDevice == pPresent->hDevice)
                {
                    Ctx = &DxgContexts[Index];
                    break;
                }
            }
        }

        if (!Ctx)
        {
            DPRINT1("DxgKrnl: Present interfaz: contexto/dispositivo no resuelto (hctx=0x%lx hdev=0x%lx)\n",
                    (ULONG)pPresent->hContext, (ULONG)pPresent->hDevice);
            return STATUS_INVALID_HANDLE;
        }

        return DxgWddmPresent(Ctx, pPresent);
    }

    Entry = DxgIntFindDevice(pPresent->hDevice);
    if (!Entry)
        return STATUS_INVALID_HANDLE;

    if (Entry->OwnerProcessId != PsGetCurrentProcessId())
        return STATUS_INVALID_HANDLE;

    Adapter = DxgIntFindAdapter(Entry->hAdapter);
    if (!Adapter)
        return STATUS_INVALID_HANDLE;

    if (pPresent->hSource != 0)
        return DxgIntPresentSurface(Adapter, pPresent->hDevice, pPresent);

    return DxgIntVidPnPresent(Adapter, pPresent->VidPnSourceId);
}

/*
 * DxgkrnlFillWin32kInterface: fills the table that win32k asks for with
 * IOCTL_VIDEO_DDI_FUNC_GET_INTERFACE.
 */
VOID
DxgkrnlFillWin32kInterface(
    _Out_ PREACTOS_WIN32K_DXGKRNL_INTERFACE Interface)
{
    if (!Interface)
        return;

    RtlZeroMemory(Interface, sizeof(*Interface));

    Interface->RxgkIntPfnPresent = DxgIntPresent;
    Interface->RxgkIntPfnQueryAdapterInfo = DxgIntQueryAdapterInfo;
    Interface->RxgkIntPfnQueryAllocationResidency = DxgIntQueryAllocationResidency;
    Interface->RxgkIntPfnQueryStatistics = DxgIntQueryStatistics;
    Interface->RxgkIntPfnReleaseProcessVidPnSourceOwners = DxgIntReleaseProcessVidPnSourceOwners;
    Interface->RxgkIntPfnRender = DxgIntRender;
    Interface->RxgkIntPfnSetContextSchedulingPriority = DxgIntSetContextSchedulingPriority;
    Interface->RxgkIntPfnOpenResource = DxgIntOpenResource;
    Interface->RxgkIntPfnPollDisplayChildren = DxgIntPollDisplayChildren;
    Interface->RxgkIntPfnLock = DxgIntLock;
    Interface->RxgkIntPfnGetSharedPrimaryHandle = DxgIntGetSharedPrimaryHandle;
    Interface->RxgkIntPfnInvalidateActiveVidPn = DxgIntInvalidateActiveVidPn;
    Interface->RxgkIntPfnSetAllocationPriority = DxgIntSetAllocationPriority;
    Interface->RxgkIntPfnGetPresentHistory = DxgIntGetPresentHistory;
    Interface->RxgkIntPfnQueryResourceInfo = DxgIntQueryResourceInfo;
    Interface->RxgkIntPfnCreateAllocation = DxgIntCreateAllocation;
    Interface->RxgkIntPfnCheckMonitorPowerState = DxgIntCheckMonitorPowerState;
    Interface->RxgkIntPfnCheckOcclusion = DxgIntCheckOcclusion;
    Interface->RxgkIntPfnCloseAdapter = DxgIntCloseAdapter;
    Interface->RxgkIntPfnCreateContext = DxgIntCreateContext;
    Interface->RxgkIntPfnCreateDevice = DxgIntCreateDevice;
    Interface->RxgkIntPfnCreateOverlay = DxgIntCreateOverlay;
    Interface->RxgkIntPfnCreateSynchronizationObject = DxgIntCreateSynchronizationObject;
    Interface->RxgkIntPfnDestroyContext = DxgIntDestroyContext;
    Interface->RxgkIntPfnDestroyDevice = DxgIntDestroyDevice;
    Interface->RxgkIntPfnDestroyOverlay = DxgIntDestroyOverlay;
    Interface->RxgkIntPfnDestroySynchronizationObject = DxgIntDestroySynchronizationObject;
    Interface->RxgkIntPfnEscape = DxgIntEscape;
    Interface->RxgkIntPfnDestroyAllocation = DxgIntDestroyAllocation;
    Interface->RxgkIntPfnFlipOverlay = DxgIntFlipOverlay;
    Interface->RxgkIntPfnGetContextSchedulingPriority = DxgIntGetContextSchedulingPriority;
    Interface->RxgkIntPfnGetDeviceState = DxgIntGetDeviceState;
    Interface->RxgkIntPfnGetDisplayModeList = DxgIntGetDisplayModeList;
    Interface->RxgkIntPfnGetMultisampleMethodList = DxgIntGetMultisampleMethodList;
    Interface->RxgkIntPfnGetRuntimeData = DxgIntGetRuntimeData;
    Interface->RxgkIntPfnGetScanLine = DxgIntGetScanLine;
    Interface->RxgkIntPfnSignalSynchronizationObject = DxgIntSignalSynchronizationObject;
    Interface->RxgkIntPfnWaitForVerticalBlankEvent = DxgIntWaitForVerticalBlankEvent;
    Interface->RxgkIntPfnWaitForSynchronizationObject = DxgIntWaitForSynchronizationObject;
    Interface->RxgkIntPfnSetVidPnSourceOwner = DxgIntSetVidPnSourceOwner;
    Interface->RxgkIntPfnWaitForIdle = DxgIntWaitForIdle;
    Interface->RxgkIntPfnUpdateOverlay = DxgIntUpdateOverlay;
    Interface->RxgkIntPfnSetQueuedLimit = DxgIntSetQueuedLimit;
    Interface->RxgkIntPfnSetGammaRamp = DxgIntSetGammaRamp;
    Interface->RxgkIntPfnSetDisplayMode = DxgIntSetDisplayMode;
    Interface->RxgkIntPfnSetDisplayPrivateDriverFormat = DxgIntSetDisplayPrivateDriverFormat;
    Interface->RxgkIntPfnUnlock = DxgIntUnlock;
    Interface->RxgkIntPfnOpenAdapterFromHdc = DxgIntOpenAdapterFromHdc;
    Interface->RxgkIntPfnOpenAdapterFromDeviceName = DxgIntOpenAdapterFromDeviceName;
    Interface->RxgkIntPfnOpenAdapterFromGdiDisplayName = DxgIntOpenAdapterFromGdiDisplayName;
    /* El ownership exclusivo (R5). */
    Interface->RxgkIntPfnCheckExclusiveOwnership = DxgIntCheckExclusiveOwnership;
    /* Cursor por hardware WDDM. */
    Interface->RxgkIntPfnSetPointerShape = DxgkIntWvSetPointerShape;
    Interface->RxgkIntPfnSetPointerPosition = DxgkIntWvSetPointerPosition;
}
