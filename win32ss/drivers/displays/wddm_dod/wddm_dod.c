/*
 * Miniport RDDM display-only para ReactOS.
 *
 * El miniport se registra con dxgkrnl por el contrato RDDM: abre
 * \Device\DxgKrnl, manda el IOCTL IOCTL_VIDEO_DDI_FUNC_REGISTER y llama a la
 * funcion DpiInitialize que devuelve. A partir de ahi dxgkrnl llama a los DDI
 * de este driver.
 *
 * Es display-only: no hay GPU, no hay DMA y no hay presentacion real. El
 * VidPn es de un source y un target, en modo 1x1.
 */

#include "wddm_dod.h"
#define NDEBUG
#include <debug.h>

#define WDDM_DOD_MODE_WIDTH   1
#define WDDM_DOD_MODE_HEIGHT  1
#define WDDM_DOD_BPP          32

static NTSTATUS
APIENTRY
DxgkDdiAddDevice(
    _In_ CONST PDEVICE_OBJECT PhysicalDeviceObject,
    _Out_ PVOID *MiniportDeviceContext);

static NTSTATUS
APIENTRY
DxgkDdiStartDevice(
    _In_ CONST PVOID MiniportDeviceContext,
    _In_ PDXGK_START_INFO DxgkStartInfo,
    _In_ PDXGKRNL_INTERFACE DxgkInterface,
    _Out_ PULONG NumberOfVideoPresentSources,
    _Out_ PULONG NumberOfChildren);

static NTSTATUS
APIENTRY
DxgkDdiStopDevice(
    _In_ CONST PVOID MiniportDeviceContext);

static NTSTATUS
APIENTRY
DxgkDdiRemoveDevice(
    _In_ CONST PVOID MiniportDeviceContext);

static NTSTATUS
APIENTRY
DxgkDdiQueryAdapterInfo(
    _In_ const HANDLE hAdapter,
    _In_ const DXGKARG_QUERYADAPTERINFO *pQueryAdapterInfo);

static NTSTATUS
APIENTRY
DxgkDdiCommitVidPn(
    _In_ const HANDLE hAdapter,
    _In_ const DXGKARG_COMMITVIDPN *pCommitVidPn);

static NTSTATUS
APIENTRY
DxgkDdiPresentDisplayOnly(
    _In_ const HANDLE hAdapter,
    _In_ const DXGKARG_PRESENT_DISPLAYONLY *pPresentDisplayOnly);

/*
 * DxgkDdiAddDevice: dxgkrnl crea el contexto del miniport y se lo pasa en
 * StartDevice y en el resto de DDI.
 */
static NTSTATUS
APIENTRY
DxgkDdiAddDevice(
    _In_ CONST PDEVICE_OBJECT PhysicalDeviceObject,
    _Out_ PVOID *MiniportDeviceContext)
{
    PWDDM_DOD_CONTEXT Context;

    DPRINT1("WddmDod: DxgkDdiAddDevice PDO=%p\n", PhysicalDeviceObject);

    if (!MiniportDeviceContext)
        return STATUS_INVALID_PARAMETER;

    Context = ExAllocatePool(NonPagedPool, sizeof(WDDM_DOD_CONTEXT));
    if (!Context)
    {
        DPRINT1("WddmDod: sin memoria para el contexto\n");
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    RtlZeroMemory(Context, sizeof(*Context));
    Context->PhysicalDeviceObject = (PDEVICE_OBJECT)PhysicalDeviceObject;
    *MiniportDeviceContext = Context;

    DPRINT1("WddmDod: contexto %p creado\n", Context);
    return STATUS_SUCCESS;
}

/*
 * DxgkDdiStartDevice: display-only, un source y un target.
 */
static NTSTATUS
APIENTRY
DxgkDdiStartDevice(
    _In_ CONST PVOID MiniportDeviceContext,
    _In_ PDXGK_START_INFO DxgkStartInfo,
    _In_ PDXGKRNL_INTERFACE DxgkInterface,
    _Out_ PULONG NumberOfVideoPresentSources,
    _Out_ PULONG NumberOfChildren)
{
    PWDDM_DOD_CONTEXT Context = (PWDDM_DOD_CONTEXT)MiniportDeviceContext;

    DPRINT1("WddmDod: DxgkDdiStartDevice ctx=%p\n", Context);

    if (!Context || !NumberOfVideoPresentSources || !NumberOfChildren)
        return STATUS_INVALID_PARAMETER;

    Context->Started = TRUE;

    *NumberOfVideoPresentSources = 1;
    *NumberOfChildren = 1;

    DPRINT1("WddmDod: display-only %ux%u %u bpp, DxgkInterface=%p size=%u\n",
            WDDM_DOD_MODE_WIDTH, WDDM_DOD_MODE_HEIGHT, WDDM_DOD_BPP,
            DxgkInterface, DxgkInterface ? DxgkInterface->Size : 0);

    return STATUS_SUCCESS;
}

static NTSTATUS
APIENTRY
DxgkDdiStopDevice(
    _In_ CONST PVOID MiniportDeviceContext)
{
    PWDDM_DOD_CONTEXT Context = (PWDDM_DOD_CONTEXT)MiniportDeviceContext;

    DPRINT1("WddmDod: DxgkDdiStopDevice ctx=%p\n", Context);
    if (Context)
        Context->Started = FALSE;
    return STATUS_SUCCESS;
}

static NTSTATUS
APIENTRY
DxgkDdiRemoveDevice(
    _In_ CONST PVOID MiniportDeviceContext)
{
    PWDDM_DOD_CONTEXT Context = (PWDDM_DOD_CONTEXT)MiniportDeviceContext;

    DPRINT1("WddmDod: DxgkDdiRemoveDevice ctx=%p\n", Context);
    if (Context)
    {
        ExFreePool(Context);
    }
    return STATUS_SUCCESS;
}

/*
 * DxgkDdiQueryAdapterInfo: solo se responde al tipo de capacidades del
 * driver; el resto de tipos no los pide nadie todavia.
 */
static NTSTATUS
APIENTRY
DxgkDdiQueryAdapterInfo(
    _In_ const HANDLE hAdapter,
    _In_ const DXGKARG_QUERYADAPTERINFO *pQueryAdapterInfo)
{
    DPRINT1("WddmDod: DxgkDdiQueryAdapterInfo tipo=%u\n",
            pQueryAdapterInfo ? (UINT)pQueryAdapterInfo->Type : 0);

    if (!pQueryAdapterInfo)
        return STATUS_INVALID_PARAMETER;

    if (pQueryAdapterInfo->Type == DXGKQAITYPE_DRIVERCAPS)
    {
        DXGK_DRIVERCAPS *Caps;

        if (!pQueryAdapterInfo->pOutputData ||
            pQueryAdapterInfo->OutputDataSize < sizeof(DXGK_DRIVERCAPS))
            return STATUS_BUFFER_TOO_SMALL;

        Caps = (DXGK_DRIVERCAPS *)pQueryAdapterInfo->pOutputData;
        RtlZeroMemory(Caps, sizeof(*Caps));
        Caps->WDDMVersion = DXGKDDI_WDDMv1_2;
        Caps->SupportNonVGA = FALSE;
        Caps->HighestAcceptableAddress.QuadPart = 0xFFFFFFFFFFFFFFFFLL;

        DPRINT1("WddmDod: capacidades WDDM %u entregadas\n", Caps->WDDMVersion);
        return STATUS_SUCCESS;
    }

    return STATUS_NOT_SUPPORTED;
}

/*
 * DxgkDdiCommitVidPn: display-only, el unico path posible es el 1x1.
 */
static NTSTATUS
APIENTRY
DxgkDdiCommitVidPn(
    _In_ const HANDLE hAdapter,
    _In_ const DXGKARG_COMMITVIDPN *pCommitVidPn)
{
    DPRINT1("WddmDod: DxgkDdiCommitVidPn hAdapter=%p VidPn=%p\n",
            hAdapter, pCommitVidPn ? pCommitVidPn->hFunctionalVidPn : NULL);

    if (!pCommitVidPn)
        return STATUS_INVALID_PARAMETER;

    return STATUS_SUCCESS;
}

/*
 * DxgkDdiPresentDisplayOnly: no hay framebuffer al que escribir, la
 * presentacion se cuenta y se descarta.
 */
static NTSTATUS
APIENTRY
DxgkDdiPresentDisplayOnly(
    _In_ const HANDLE hAdapter,
    _In_ const DXGKARG_PRESENT_DISPLAYONLY *pPresentDisplayOnly)
{
    DPRINT1("WddmDod: DxgkDdiPresentDisplayOnly source=%u bytes=%u\n",
            pPresentDisplayOnly ? pPresentDisplayOnly->VidPnSourceId : 0,
            pPresentDisplayOnly ? pPresentDisplayOnly->BytesPerPixel : 0);

    if (!pPresentDisplayOnly)
        return STATUS_INVALID_PARAMETER;

    return STATUS_SUCCESS;
}

/*
 * DriverEntry: registra el miniport con dxgkrnl por la ruta KMDOD
 * (display-only) de displib.
 */
NTSTATUS
NTAPI
DriverEntry(
    IN PDRIVER_OBJECT DriverObject,
    IN PUNICODE_STRING RegistryPath)
{
    KMDDOD_INITIALIZATION_DATA InitData;
    NTSTATUS Status;

    DPRINT1("WddmDod: DriverEntry\n");

    RtlZeroMemory(&InitData, sizeof(InitData));
    InitData.Version = DXGKDDI_INTERFACE_VERSION_WIN8;
    InitData.DxgkDdiAddDevice = DxgkDdiAddDevice;
    InitData.DxgkDdiStartDevice = DxgkDdiStartDevice;
    InitData.DxgkDdiStopDevice = DxgkDdiStopDevice;
    InitData.DxgkDdiRemoveDevice = DxgkDdiRemoveDevice;
    InitData.DxgkDdiQueryAdapterInfo = DxgkDdiQueryAdapterInfo;
    InitData.DxgkDdiCommitVidPn = DxgkDdiCommitVidPn;
    InitData.DxgkDdiPresentDisplayOnly = DxgkDdiPresentDisplayOnly;

    Status = DxgkInitializeDisplayOnlyDriver(DriverObject, RegistryPath, &InitData);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("WddmDod: DxgkInitializeDisplayOnlyDriver fallo 0x%lx\n", Status);
        return Status;
    }

    DPRINT1("WddmDod: registrado con dxgkrnl\n");
    return STATUS_SUCCESS;
}
