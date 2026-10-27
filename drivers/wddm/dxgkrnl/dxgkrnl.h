#pragma once

#include <ntddk.h>
#include <windef.h>
#include <stdio.h>
#include <dispmprt.h>
#include <d3dkmddi.h>
#include <reactos/rddm/rxgkinterface.h>

/* Fase 1 operativa: estado global DxgKrnl + extension por FDO.
 * Sin miniport (QEMU std VGA es XDDM) todo es fallback 1x1, pero los paths
 * son reales: attach, START_DEVICE con DXGK_START_INFO/DXGKRNL_INTERFACE,
 * invocacion al miniport si DxgkInitialize lo registro, forward PnP. */
typedef struct _DXGKRNL_FDO_EXTENSION
{
    PDEVICE_OBJECT LowerDevice;
    PDEVICE_OBJECT PhysicalDeviceObject;
    PVOID MiniportDeviceContext;
    BOOLEAN Started;
    ULONG NumberOfVideoPresentSources;
    ULONG NumberOfChildren;
} DXGKRNL_FDO_EXTENSION, *PDXGKRNL_FDO_EXTENSION;

/*
 * El handle de un adaptador es un token de una tabla de este driver, no un
 * handle del sistema: asi el llamante no puede cerrar nada que no sea un
 * adaptador, y el token siempre mide 32 bits como el D3DKMT_HANDLE de user
 * mode.
 */
#define DXGKRNL_ADAPTER_HANDLE_TAG 0x0d3a0000
#define DXGKRNL_MAX_ADAPTERS 16

/*
 * El device de un adaptador es un token de una tabla de este driver tambien,
 * por la misma razon que el adaptador: el llamante no puede usar ni cerrar
 * nada que no sea un device.
 */
#define DXGKRNL_DEVICE_HANDLE_TAG 0x0d3e0000
#define DXGKRNL_MAX_DEVICES 64

/*
 * El tope del modo de una fuente: el modo lo publica el miniport y un modo
 * absurdo no se sanea, se rechaza (el buffer de la fuente se pide en el kernel).
 */
#define DXGK_VIDPN_MAX_WIDTH 4096
#define DXGK_VIDPN_MAX_HEIGHT 4096

/*
 * Una fuente de presentacion del adaptador: quien la posee y el contenido que
 * se presenta cuando es suya.
 */
typedef struct _DXGKRNL_VIDPN_SOURCE
{
    LONG InUse;
    /* El proceso que posee la fuente (su PID, como HANDLE). */
    HANDLE OwnerProcessId;
    D3DKMT_HANDLE hDevice;
    D3DKMT_VIDPNSOURCEOWNER_TYPE OwnerType;
    PVOID SourceBuffer;
    ULONG SourceBufferSize;
    /* La geometria para la que se pidio el buffer: si cambia, el buffer
     * viejo ya no vale y hay que pedirlo de nuevo. */
    ULONG SourceBufferWidth;
    ULONG SourceBufferHeight;
    ULONG SourceBufferBitsPerPixel;
} DXGKRNL_VIDPN_SOURCE, *PDXGKRNL_VIDPN_SOURCE;

/*
 * El estado del VidPn de un adaptador: las fuentes, sus propietarios, los
 * targets que publica el miniport y la configuracion commiteada.
 */
typedef struct _DXGKRNL_VIDPN_STATE
{
    DXGK_VIDPN_CONFIG PublishedConfig;
    DXGK_VIDPN_CONFIG CommittedConfig;
    DXGKRNL_VIDPN_SOURCE Sources[DXGK_MAX_VIDPN_SOURCES];
    BOOLEAN HasCommittedConfig;
    ULONG CommitCount;
} DXGKRNL_VIDPN_STATE, *PDXGKRNL_VIDPN_STATE;

typedef struct _DXGKRNL_ADAPTER_ENTRY
{
    LONG InUse;
    LUID AdapterLuid;
    D3DDDI_VIDEO_PRESENT_SOURCE_ID VidPnSourceId;
    /* El proceso que abrio el adaptador (su PID, como HANDLE). */
    HANDLE OwnerProcessId;
    DXGKRNL_VIDPN_STATE VidPn;
    /*
     * El estado del VidPn lo comparten varios procesos: el que toma la
     * propiedad, el que presenta y el que cierra el adaptador. El recurso
     * serializa esas operaciones (los buffers de las fuentes se liberan al
     * cerrar el adaptador, y un present puede estar copiandolos).
     */
    ERESOURCE Lock;
    /* El identificador del VidPn funcional: no se repite aunque el estado
     * del VidPn se reinicie (el valor 0 esta reservado). */
    ULONG FunctionalVidPn;
} DXGKRNL_ADAPTER_ENTRY, *PDXGKRNL_ADAPTER_ENTRY;

typedef struct _DXGKRNL_DEVICE_ENTRY
{
    LONG InUse;
    D3DKMT_HANDLE hAdapter;
    /* El proceso que creo el device (su PID, como HANDLE). */
    HANDLE OwnerProcessId;
} DXGKRNL_DEVICE_ENTRY, *PDXGKRNL_DEVICE_ENTRY;

extern PDRIVER_OBJECT g_DxgkrnlDriverObject;
extern DRIVER_INITIALIZATION_DATA g_MiniportInitData;
extern BOOLEAN g_DxgkrnlInitialized;
extern PDEVICE_OBJECT g_DxgkrnlAdapterFdo;

/*
 * El contexto del miniport es global (hay un solo adaptador sintetico) y lo
 * destruye el teardown (StopDevice/RemoveDevice) mientras un present puede
 * estar copiando pixeles: sin serializar ambas cosas, el teardown libera el
 * framebuffer mientras la presentacion lo usa. Este recurso cubre el
 * contexto del miniport; el de cada adaptador (DXGKRNL_ADAPTER_ENTRY.Lock)
 * cubre el estado del VidPn. El orden es siempre adaptador y luego
 * miniport, para que no haya bloqueos cruzados.
 */
extern ERESOURCE g_DxgkrnlMiniportLock;

typedef struct _DXGKRNL_LOCKSTATE
{
    KIRQL OldIrql;
} DXGKRNL_LOCKSTATE, *PDXGKRNL_LOCKSTATE;

VOID
DxgIntLockAcquire(
    _Inout_ PERESOURCE Resource,
    _Inout_ PDXGKRNL_LOCKSTATE LockState);

VOID
DxgIntLockRelease(
    _Inout_ PERESOURCE Resource,
    _In_ PDXGKRNL_LOCKSTATE LockState);
extern DXGKRNL_ADAPTER_ENTRY DxgAdapters[DXGKRNL_MAX_ADAPTERS];
extern DXGKRNL_DEVICE_ENTRY DxgDevices[DXGKRNL_MAX_DEVICES];

/* Name of the service that registered the miniport ("WddmDod"), used to
 * answer the driver name query of the win32k interface. */
extern WCHAR g_DxgkrnlMiniportName[64];

NTSTATUS
NTAPI
DxgkAddDevice(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PDEVICE_OBJECT PhysicalDeviceObject);

VOID
DxgkrnlFillWin32kInterface(
    _Out_ PREACTOS_WIN32K_DXGKRNL_INTERFACE Interface);

/*
 * El gestor de VidPn (Fase 5.1, R0): las fuentes de un adaptador, quien es su
 * propietario, los targets que publica el miniport y la configuracion que
 * esta commiteada.
 */
VOID
DxgIntVidPnFreeSourceBuffers(
    _Inout_ PDXGKRNL_ADAPTER_ENTRY Adapter);

VOID
DxgIntVidPnReset(
    _Inout_ PDXGKRNL_ADAPTER_ENTRY Adapter);

NTSTATUS
DxgIntVidPnInitialize(
    _Inout_ PDXGKRNL_ADAPTER_ENTRY Adapter);

NTSTATUS
DxgIntVidPnSetSourceOwner(
    _Inout_ PDXGKRNL_ADAPTER_ENTRY Adapter,
    _In_ D3DKMT_HANDLE hDevice,
    _In_ const D3DKMT_VIDPNSOURCEOWNER_TYPE *Types,
    _In_ const D3DDDI_VIDEO_PRESENT_SOURCE_ID *SourceIds,
    _In_ ULONG SourceCount);

NTSTATUS
DxgIntVidPnReleaseProcessSourceOwners(
    _Inout_ PDXGKRNL_ADAPTER_ENTRY Adapter,
    _In_ HANDLE Process);

NTSTATUS
DxgIntVidPnCommit(
    _Inout_ PDXGKRNL_ADAPTER_ENTRY Adapter);

NTSTATUS
DxgIntVidPnPresent(
    _Inout_ PDXGKRNL_ADAPTER_ENTRY Adapter,
    _In_ D3DDDI_VIDEO_PRESENT_SOURCE_ID SourceId);
