#pragma once

#include <ntddk.h>
#include <windef.h>
#include <stdio.h>
#include <dispmprt.h>
#include <d3dkmddi.h>
#include <reactos/rddm/rxgkinterface.h>
#include <reactos/rddm/dxgcompositor.h>
#include "dxgkrnlinit.h"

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

/*
 * Los overlays (E6.27): el kernel es quien los crea y quien los destruye, y
 * el handle que reparte es un token de esta tabla, como el del adaptador y
 * el del device. El estado que se guarda es el que permite observar el
 * volteo sin plano de hardware (que superficie esta a la vista en cada
 * overlay y cuantos volteos lleva).
 *
 * El lock que manda sobre la tabla es el recurso del adaptador
 * (`Adapter->Lock`, el mismo que serializa el estado del VidPn): el alta, el
 * volteo, la actualizacion y la destruccion lo toman, y el cierre del
 * adaptador y del device suelta con el las entradas que les pertenecen. La
 * marca `InUse` es un LONG, igual que en el adaptador y el device, para
 * poder tomarla con un compare-and-swap mientras se busca una entrada libre.
 */
#define DXGKRNL_OVERLAY_HANDLE_TAG 0x0d0a0000
#define DXGKRNL_MAX_OVERLAYS       8

typedef struct _DXGKRNL_OVERLAY
{
    LONG InUse;
    /* El device por el que se creo: el overlay se destruye con el. */
    D3DKMT_HANDLE hDevice;
    /* La ultima superficie volteada y cuantos volteos lleva. */
    D3DKMT_HANDLE LastSource;
    ULONG FlipCount;
} DXGKRNL_OVERLAY, *PDXGKRNL_OVERLAY;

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
    /* El contexto que tiene la GPU (R3): solo uno puede tenerla a la vez, y
     * el planificador decide quien lo expulsa (ver dxgsched.c). */
    D3DKMT_HANDLE GpuOwnerContext;
    /* Los overlays del adaptador (E6.27). */
    DXGKRNL_OVERLAY Overlays[DXGKRNL_MAX_OVERLAYS];
} DXGKRNL_ADAPTER_ENTRY, *PDXGKRNL_ADAPTER_ENTRY;

typedef struct _DXGKRNL_DEVICE_ENTRY
{
    LONG InUse;
    D3DKMT_HANDLE hAdapter;
    /* El proceso que creo el device (su PID, como HANDLE). */
    HANDLE OwnerProcessId;
    PVOID MiniportDeviceHandle;
} DXGKRNL_DEVICE_ENTRY, *PDXGKRNL_DEVICE_ENTRY;

/*
 * Los objetos de sincronizacion (R2): un mutex (binario) o un semaforo (con
 * su cuenta maxima). Son de la WDDM 1.0, que es la que describe el SDK de
 * este arbol: el tipo va en la informacion de la creacion.
 *
 * El handle es un token de una tabla de este driver, como el del adaptador y
 * el del device: el llamante no puede usar ni cerrar nada que no sea un
 * objeto de sincronizacion.
 */
#define DXGKRNL_SYNC_HANDLE_TAG 0x0d530000
#define DXGKRNL_MAX_SYNC_OBJECTS 64

/*
 * El que espera en un objeto: cada uno tiene su propio evento, para poder
 * despertarlo solo a el y para poder cancelarlo sin despertar a los demas.
 */
typedef struct _DXGKRNL_SYNC_WAITER
{
    LIST_ENTRY ListEntry;
    KEVENT Event;
    BOOLEAN Cancelled;
} DXGKRNL_SYNC_WAITER, *PDXGKRNL_SYNC_WAITER;

/*
 * El estado del objeto (la cuenta de senales y la lista de los que esperan)
 * esta bajo el spinlock de la tabla: la senal y la espera pueden venir de
 * hilos distintos y el estado tiene que ser coherente entre ellos.
 */
typedef struct _DXGKRNL_SYNC_OBJECT
{
    LONG InUse;
    /* Las referencias: el dueño del objeto y los que esperan en el. */
    LONG References;
    D3DKMT_HANDLE hDevice;
    /* El proceso que creo el objeto (su PID, como HANDLE). */
    HANDLE OwnerProcessId;
    D3DDDI_SYNCHRONIZATIONOBJECT_TYPE Type;
    ULONG MaxCount;
    LONG SignalCount;
    ULONGLONG FenceValue;
    LIST_ENTRY Waiters;
    /* El objeto se destruyo: las esperas que quedan en el se cancelan. */
    BOOLEAN Destroyed;
} DXGKRNL_SYNC_OBJECT, *PDXGKRNL_SYNC_OBJECT;

extern PDRIVER_OBJECT g_DxgkrnlDriverObject;
extern DRIVER_INITIALIZATION_DATA g_MiniportInitData;
extern BOOLEAN g_DxgkrnlInitialized;

/* Si el miniport registrado es el RDDM propio (el unico que entiende este
   contrato) o un miniport de Windows de verdad (que todavia no se puede
   llamar, E6.30). */
BOOLEAN
DxgkMiniportIsRddm(VOID);
BOOLEAN
DxgkMiniportIsWddm(VOID);
/* Version del DDI negociada con el miniport registrado (0 si no hay). */
extern ULONG g_MiniportDdiVersion;
/*
 * Contrato con el que se registro el miniport (plan NT6, seccion 3.2). Lo
 * decide el export por el que entro:
 *
 *  - DxgkrnlInitContractWddm1x: entro por DxgkInitialize. El layout es el de
 *    WDDM 1.x (DXGK_INITIALIZE_DATA) y las DDI del modelo WDDM 2.0 (device
 *    grafico con contexto) no son parte del contrato.
 *  - DxgkrnlInitContractWddm2x: entro por DpiInitialize. El layout es el de
 *    WDDM 2.x (DRIVER_INITIALIZATION_DATA) y todas las DDI estan disponibles.
 */
extern DXGKRNL_INIT_CONTRACT g_MiniportInitContract;
/*
 * Cuantos bytes entrego el miniport en su struct de inicializacion. Es el
 * tamano del layout del WDK de la generacion que anuncio, acotado por el
 * tamano del contrato: nunca se lee mas alla de este valor.
 */
extern SIZE_T g_MiniportInitBytes;
/* El miniport entro por el contrato WDDM 1.x (DxgkInitialize). */
BOOLEAN
DxgkMiniportIsWddm1x(VOID);
/* Version de NDDI (el ABI del kernel) del kernel sobre el que corre dxgkrnl. */
extern ULONG g_OsNddiVersion;

/*
 * Miniport de Windows de verdad (no el RDDM propio): con el se habla el
 * contrato de la era WDDM 1.x, el mismo que documenta el WDK.
 *
 *  - g_MiniportDriverObject: el DriverObject del miniport (lo pasa el
 *    propio miniport en su DpiInitialize).
 *  - g_MiniportOriginalAddDevice: su AddDevice de WDM, al que se engancha
 *    dxgkrnl para saber el PDO real del adaptador.
 *  - g_MiniportDeviceContext: el contexto que devuelve su
 *    DxgkDdiAddDevice.
 *  - g_MiniportPdo: el PDO real del dispositivo PCI del adaptador.
 *  - g_MiniportRegistryPath: la clave de registro del servicio del
 *    miniport (la que devuelve DxgkCbGetDeviceInformation).
 */
extern PDRIVER_OBJECT g_MiniportDriverObject;
extern PVOID g_MiniportDeviceContext;
extern PDEVICE_OBJECT g_MiniportPdo;
/* Los recursos traducidos del dispositivo (los pide el PnP). */
extern PCM_RESOURCE_LIST g_MiniportResourceList;
extern ULONG g_MiniportResourceListLength;
extern UNICODE_STRING g_MiniportRegistryPath;

/* La interrupcion del adaptador del miniport de Windows (dxgkrnlcb.c). */
NTSTATUS
DxgkIntConnectInterrupt(
    _In_opt_ PCM_RESOURCE_LIST TranslatedResources);
BOOLEAN
DxgkIntFenceMoved(
    _In_ ULONG CurrentFence);

VOID
DxgkIntFenceAdvanced(VOID);

ULONG
DxgkIntDmaCompletedFence(VOID);

ULONG
DxgkIntGetNodeCompletedFence(
    _In_ ULONG NodeOrdinal);

/* El paginador tiene un espacio de fences distinto del de los contextos de
 * usuario. La interrupcion solo lleva el identificador, asi que el rango es
 * lo que lo distingue de las fences de usuario y de preemption. */
#define DXGK_PAGING_FENCE_BASE 0x40000000UL

ULONG
DxgkIntGetPagingCompletedFence(VOID);

ULONG
DxgkIntGetVsyncCount(VOID);

NTSTATUS
DxgkIntWaitForFence(
    _In_ ULONG NodeOrdinal,
    _In_ ULONG FenceId,
    _In_ ULONG TimeoutMs);

NTSTATUS
DxgkIntWaitForVsync(
    _In_ ULONG TimeoutMs);

VOID
DxgkIntCallbacksInit(VOID);

VOID
DxgIntSyncOnDmaCompleted(
    _In_ ULONG CompletedFence);

VOID
DxgkIntArmInterrupt(
    _In_ BOOLEAN Armed);
VOID
DxgkIntDisconnectInterrupt(VOID);

/* Diagnostico: el registro interno de eventos de nvlddmkm (dxgnvlog.c). */
VOID
DxgkIntNvLogPrepare(VOID);
VOID
DxgkIntNvLogDump(VOID);
VOID
DxgkIntNvLogDelta(_In_ PCSTR Tag);

/* Experimento: imagen por el miniport sin VidPn (dxgsysdisp.c). */
VOID
DxgkIntSystemDisplayExperiment(
    _In_ PVOID Context,
    _In_ ULONG NumberOfChildren);

/* Experimentos sobre la salida de video (dxgprobe.c). */
VOID
DxgkIntProbeHardware(
    _In_ PCSTR When);
VOID
DxgkIntProbeSchedule(VOID);
VOID
DxgkIntProbeVramDump(
    _In_ PCSTR When,
    _In_ ULONGLONG Physical,
    _In_ ULONG Words);

ULONG
DxgkIntProbeVramRead1(
    _In_ ULONGLONG Physical);

VOID
DxgkIntProbeVramWrite(
    _In_ ULONGLONG Physical,
    _In_reads_(Words) const ULONG *Data,
    _In_ ULONG Words);

VOID
DxgkIntProbeVramRead(
    _In_ ULONGLONG Physical,
    _Out_writes_(Words) PULONG Data,
    _In_ ULONG Words);

VOID
DxgkIntProbeVramCount(
    _In_ ULONGLONG Physical,
    _In_ ULONG Words,
    _In_ ULONG Match,
    _In_ ULONG Other,
    _Out_ PULONG Matches,
    _Out_ PULONG Others);

BOOLEAN
DxgkIntProbeReadRam(
    _In_ ULONGLONG Physical,
    _Out_writes_bytes_(Bytes) PVOID Buffer,
    _In_ ULONG Bytes);

BOOLEAN
DxgkIntProbeFindPdb(
    _Out_ PULONGLONG Pdb);

VOID
DxgkIntProbeMmuInvalidate(
    _In_ ULONGLONG Pdb);

VOID
DxgkIntProbeGpuFault(
    _In_ PCSTR When);

VOID
DxgkIntProbeChannels(
    _In_ PCSTR When);

ULONG
DxgkIntProbeExpectedOffset(
    _In_ ULONG Physical,
    _In_ ULONG X,
    _In_ ULONG Y,
    _In_ ULONG Width,
    _In_ ULONG Height);

/* Copia una imagen a la VRAM con el layout del panel (bloques de 8 KB con swizzle de 3 bits). */
ULONG
DxgkIntProbeVramBlit(
    _In_ ULONGLONG Physical,
    _In_reads_(Stride * Height) const ULONG *Pixels,
    _Inout_updates_opt_(Stride * Height) PULONG Front,
    _In_ ULONG Width,
    _In_ ULONG Height,
    _In_ ULONG Stride);

struct _DXGKRNL_SHADOW_PRIMARY;
NTSTATUS
DxgkIntWvGetShadow(
    _Out_ struct _DXGKRNL_SHADOW_PRIMARY *Shadow);

VOID
DxgkIntWvGetActiveMode(
    _Out_ PULONG Width,
    _Out_ PULONG Height);

NTSTATUS
DxgkIntWvMapAperture(
    _In_opt_ PVOID hAllocation,
    _In_ PMDL Mdl,
    _In_ SIZE_T OffsetInPages,
    _In_ SIZE_T NumberOfPages);

NTSTATUS
DxgkIntWvUnmapAperture(
    _In_opt_ PVOID hAllocation,
    _In_ SIZE_T OffsetInPages,
    _In_ SIZE_T NumberOfPages);

NTSTATUS
DxgkIntWvFillVram(
    _In_opt_ PVOID hAllocation,
    _In_ ULONG SegmentId,
    _In_ ULONGLONG SegmentAddress,
    _In_ SIZE_T FillSize);

NTSTATUS
DxgWddmReadDeviceRegString(
    _In_ PCWSTR ValueName,
    _Out_writes_bytes_(BufferSize) PWSTR Buffer,
    _In_ ULONG BufferSize);

NTSTATUS
DxgWddmQueryAdapterInfo(
    _Inout_ const D3DKMT_QUERYADAPTERINFO *pQueryAdapterInfo);

NTSTATUS
DxgWddmCreateDevice(
    _In_ D3DKMT_HANDLE KernelDeviceHandle,
    _Out_ PVOID *MiniportDeviceOut);

VOID
DxgWddmDestroyDevice(
    _In_opt_ PVOID MiniportDeviceHandle);

NTSTATUS
DxgWddmEscape(
    _In_ const D3DKMT_ESCAPE *pEscape);

NTSTATUS
DxgIntLock(
    _Inout_ D3DKMT_LOCK *pLock);

NTSTATUS
DxgIntUnlock(
    _In_ const D3DKMT_UNLOCK *pUnlock);

NTSTATUS
DxgIntOpenResource(
    _Inout_ D3DKMT_OPENRESOURCE *pOpenResource);

NTSTATUS
DxgIntQueryResourceInfo(
    _Inout_ D3DKMT_QUERYRESOURCEINFO *pQueryResourceInfo);

VOID
DxgkIntProbeDisplayDump(
    _In_ PCSTR When);

/* VidPn con el contrato de Windows para el miniport clasico (dxgwvidpn.c). */
NTSTATUS
DxgkIntWvQueryVidPnInterface(
    _In_ const D3DKMDT_HVIDPN hVidPn,
    _In_ const DXGK_VIDPN_INTERFACE_VERSION Version,
    _Outptr_ const DXGK_VIDPN_INTERFACE** ppInterface);
NTSTATUS
DxgkIntWvQueryMonitorInterface(
    _Outptr_ const DXGK_MONITOR_INTERFACE** ppInterface);
VOID
DxgkIntWvModeset(
    _In_ PVOID Context,
    _In_ ULONG TargetId,
    _In_ ULONG Width,
    _In_ ULONG Height);
VOID
DxgkIntWvScheduleModeset(
    _In_ PVOID Context,
    _In_ ULONG TargetId,
    _In_ ULONG Width,
    _In_ ULONG Height);
/* La primera salida con monitor que encontro la enumeracion (0 si ninguna) */
extern ULONG g_DxgkConnectedTarget;

/* Lo que el miniport notifico desde su ISR (dxgkrnlcb.c). */
VOID
DxgkIntNotifyDump(
    _In_ PCSTR When);

/* DxgkIntBuildMiniportInterface: rellena la DXGKRNL_INTERFACE. */
VOID
DxgkIntBuildMiniportInterface(
    _Out_ PDXGKRNL_INTERFACE Interface,
    _In_ HANDLE DeviceHandle,
    _In_ ULONG Version);

NTSTATUS
NTAPI
DxgkCbGetDeviceInformation(
    _In_ HANDLE DeviceHandle,
    _Out_ PDXGK_DEVICE_INFO DeviceInfo);

NTSTATUS
NTAPI
DxgkCbReadDeviceSpace(
    _In_ HANDLE DeviceHandle,
    _In_ ULONG DataType,
    _Out_writes_bytes_to_(Length, *BytesRead) PVOID Buffer,
    _In_ ULONG Offset,
    _In_ ULONG Length,
    _Out_ PULONG BytesRead);

NTSTATUS
NTAPI
DxgkCbWriteDeviceSpace(
    _In_ HANDLE DeviceHandle,
    _In_ ULONG DataType,
    _In_reads_bytes_(Length) PVOID Buffer,
    _In_ ULONG Offset,
    _In_ ULONG Length,
    _Out_ PULONG BytesWritten);

NTSTATUS
NTAPI
DxgkCbMapMemory(
    _In_ HANDLE DeviceHandle,
    _In_ PHYSICAL_ADDRESS TranslatedAddress,
    _In_ ULONG Length,
    _In_ BOOLEAN InIoSpace,
    _In_ BOOLEAN MapToUserMode,
    _In_ MEMORY_CACHING_TYPE CacheType,
    _Outptr_ PVOID *VirtualAddress);

NTSTATUS
NTAPI
DxgkCbUnmapMemory(
    _In_ HANDLE DeviceHandle,
    _In_ PVOID VirtualAddress);

NTSTATUS
NTAPI
DxgkCbQueryServices(
    _In_ HANDLE DeviceHandle,
    _In_ DXGK_SERVICES ServicesType,
    _Inout_ PINTERFACE Interface);

NTSTATUS
NTAPI
DxgkCbIsDevicePresent(
    _In_ HANDLE DeviceHandle,
    _In_ PPCI_DEVICE_PRESENCE_PARAMETERS DevicePresenceParameters,
    _Out_ PBOOLEAN DevicePresent);

NTSTATUS
NTAPI
DxgkCbSynchronizeExecution(
    _In_ HANDLE DeviceHandle,
    _In_ PKSYNCHRONIZE_ROUTINE SynchronizeRoutine,
    _In_ PVOID Context,
    _In_ ULONG MessageNumber,
    _Out_ PBOOLEAN ReturnValue);

VOID
NTAPI
DxgkCbNotifyInterrupt(
    _In_ const HANDLE hAdapter,
    _In_ IN_CONST_PDXGKARGCB_NOTIFY_INTERRUPT_DATA InterruptData);

VOID
NTAPI
DxgkCbNotifyDpc(
    _In_ HANDLE DeviceHandle);

BOOLEAN
NTAPI
DxgkCbQueueDpc(
    _In_ HANDLE DeviceHandle);

VOID
NTAPI
DxgkCbLogEtwEvent(
    _In_ CONST LPCGUID EventGuid,
    _In_ UCHAR Type,
    _In_ USHORT EventBufferSize,
    _In_reads_bytes_(EventBufferSize) PVOID EventBuffer);

PVOID
NTAPI
DxgkCbGetHandleData(
    _In_ IN_CONST_PDXGKARGCB_GETHANDLEDATA Args);

D3DKMT_HANDLE
NTAPI
DxgkCbGetHandleParent(
    _In_ D3DKMT_HANDLE hAllocation);

D3DKMT_HANDLE
NTAPI
DxgkCbEnumHandleChildren(
    _In_ IN_CONST_PDXGKARGCB_ENUMHANDLECHILDREN Args);

NTSTATUS
NTAPI
DxgkCbIndicateChildStatus(
    _In_ HANDLE DeviceHandle,
    _In_ PDXGK_CHILD_STATUS ChildStatus);

NTSTATUS
NTAPI
DxgkCbEvalAcpiMethod(
    _In_ HANDLE DeviceHandle,
    _In_ ULONG DeviceUid,
    _In_reads_bytes_(AcpiInputSize) PACPI_EVAL_INPUT_BUFFER_COMPLEX AcpiInputBuffer,
    _In_range_(>=, sizeof(ACPI_EVAL_INPUT_BUFFER_COMPLEX)) ULONG AcpiInputSize,
    _Out_writes_bytes_(AcpiOutputSize) PACPI_EVAL_OUTPUT_BUFFER AcpiOutputBuffer,
    _In_range_(>=, sizeof(ACPI_EVAL_OUTPUT_BUFFER)) ULONG AcpiOutputSize);

NTSTATUS
NTAPI
DxgkCbGetCaptureAddress(
    _Inout_ PDXGKARGCB_GETCAPTUREADDRESS Args);

NTSTATUS
NTAPI
DxgkCbExcludeAdapterAccess(
    _In_ HANDLE DeviceHandle,
    _In_ ULONG Attributes,
    _In_ DXGKDDI_PROTECTED_CALLBACK DxgkProtectedCallback,
    _In_ PVOID ProtectedCallbackContext);

NTSTATUS
APIENTRY
CALLBACK
DxgkCbQueryVidPnInterface(
    _In_ const D3DKMDT_HVIDPN hVidPn,
    _In_ const DXGK_VIDPN_INTERFACE_VERSION VidPnInterfaceVersion,
    _Outptr_ const DXGK_VIDPN_INTERFACE** ppVidPnInterface);

NTSTATUS
APIENTRY
CALLBACK
DxgkCbQueryMonitorInterface(
    _In_ const HANDLE hAdapter,
    _In_ const DXGK_MONITOR_INTERFACE_VERSION MonitorInterfaceVersion,
    _Outptr_ const DXGK_MONITOR_INTERFACE** ppMonitorInterface);

extern PDEVICE_OBJECT g_DxgkrnlAdapterFdo;

/*
 * Tabla de handles del miniport. En Windows el miniport crea sus handles
 * con DxgkCbCreateHandle y el kernel guarda el tag y el buffer; luego el
 * miniport los resuelve con DxgkCbGetHandleData. Sin esto, el miniport no
 * puede resolver el hFunctionalVidPn del CommitVidPn y no hace nada.
 *
 * El handle es el puntero a la entrada, como en Windows. Se valida con un
 * numero magico para no confundirlo con cualquier otro puntero.
 */
typedef struct _DXGK_HANDLE_ENTRY
{
    LIST_ENTRY ListEntry;
    ULONG Magic;
    ULONG Tag;
    PVOID Data;
    ULONG Length;
} DXGK_HANDLE_ENTRY, *PDXGK_HANDLE_ENTRY;

#define DXGK_HANDLE_MAGIC 0x484B4744  /* 'DGKH' */

VOID
DxgkIntProbeCreatePrimarySurface(
    _In_ PVOID Context,
    _Out_ DXGK_ALLOCATIONINFO *Info);

/* Una asignacion de VRAM de Width x Height x 4 bytes (describe una primaria de ese tamano al driver). */
VOID
DxgkIntProbeCreateSurface(
    _In_ PVOID Context,
    _In_ ULONG Width,
    _In_ ULONG Height,
    _Out_ DXGK_ALLOCATIONINFO *Info);

D3DKMT_HANDLE
DxgkIntCreateHandle(
    _In_ ULONG Tag,
    _In_ PVOID Data,
    _In_ ULONG Length);

PVOID
DxgkIntGetHandleData(
    _In_ D3DKMT_HANDLE Handle,
    _Out_ PULONG Tag,
    _Out_ PULONG Length);

BOOLEAN
DxgkIntDestroyHandle(
    _In_ D3DKMT_HANDLE Handle);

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
/*
 * The lookup of the entries of the tables by handle. They are shared with
 * the manager of the synchronization objects, which needs to know the device
 * (and its adapter) of the object it waits on.
 */
DXGKRNL_ADAPTER_ENTRY*
DxgIntFindAdapter(
    _In_ D3DKMT_HANDLE hAdapter);

DXGKRNL_DEVICE_ENTRY*
DxgIntFindDevice(
    _In_ D3DKMT_HANDLE hDevice);

extern DXGKRNL_ADAPTER_ENTRY DxgAdapters[DXGKRNL_MAX_ADAPTERS];
extern DXGKRNL_DEVICE_ENTRY DxgDevices[DXGKRNL_MAX_DEVICES];
extern DXGKRNL_SYNC_OBJECT DxgSyncObjects[DXGKRNL_MAX_SYNC_OBJECTS];

/*
 * Las allocations (R1): una allocation cuelga de un recurso y el recurso de
 * un device. Los handles son tokens de las tablas de este driver, como el
 * del adaptador, el del device y el del objeto de sincronizacion.
 */
#define DXGKRNL_ALLOCATION_HANDLE_TAG 0x0d540000
#define DXGKRNL_RESOURCE_HANDLE_TAG 0x0d550000
#define DXGKRNL_MAX_ALLOCATIONS 512
#define DXGKRNL_MAX_RESOURCES 256
#define DXGKRNL_MAX_ALLOCS_PER_CREATE 64

/*
 * La memoria de una allocation: la del usuario (pSystemMem) o la que
 * reserva el kernel. La del usuario no se libera nunca.
 */
typedef struct _DXGKRNL_ALLOCATION_ENTRY
{
    LONG InUse;
    D3DKMT_HANDLE hAdapter;
    D3DKMT_HANDLE hDevice;
    D3DKMT_HANDLE hResource;
    /* El proceso que creo la allocation (su PID, como HANDLE). */
    HANDLE OwnerProcessId;
    SIZE_T Size;
    PVOID pMemory;
    BOOLEAN bUserMemory;
    BOOLEAN MdlLocked;
    BOOLEAN WriteCombined;
    BOOLEAN PagesFromMdl;
    D3DDDI_VIDEO_PRESENT_SOURCE_ID VidPnSourceId;
    ULONG Flags;
    ULONG Priority;
    PVOID MiniportAllocation;
    PVOID MiniportDeviceAllocation;
    D3DKMT_HANDLE MiniportOsHandle;
    ULONG SegmentId;
    ULONGLONG SegmentAddress;
    ULONGLONG GpuVirtualAddress;
    PMDL BackingMdl;
    PVOID UserLockAddress;
    BOOLEAN Locked;
    PVOID PrivateDriverData;
    ULONG PrivateDriverDataSize;
} DXGKRNL_ALLOCATION_ENTRY, *PDXGKRNL_ALLOCATION_ENTRY;

/*
 * El recurso: el grupo de allocations de un device. El hResource solo vale
 * dentro del device que lo creo.
 */
typedef struct _DXGKRNL_RESOURCE_ENTRY
{
    LONG InUse;
    D3DKMT_HANDLE hDevice;
    HANDLE OwnerProcessId;
    ULONG AllocationCount;
    PVOID MiniportResource;
    D3DKMT_HANDLE hGlobalShare;
    PVOID PrivateRuntimeData;
    ULONG PrivateRuntimeDataSize;
    PVOID ResourcePrivateDriverData;
    ULONG ResourcePrivateDriverDataSize;
} DXGKRNL_RESOURCE_ENTRY, *PDXGKRNL_RESOURCE_ENTRY;

extern DXGKRNL_ALLOCATION_ENTRY DxgAllocations[DXGKRNL_MAX_ALLOCATIONS];
extern DXGKRNL_RESOURCE_ENTRY DxgResources[DXGKRNL_MAX_RESOURCES];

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
 * La version del DDI que quedo negociada con el miniport (0 si no hay
 * ninguno registrado): el resto del driver la usa para adaptar el ABI a
 * la generacion del miniport.
 */
ULONG
DxgkrnlGetMiniportDdiVersion(
    VOID);

/*
 * La version de NDDI (el ABI del kernel) del kernel sobre el que corre
 * dxgkrnl: la de NTDDI_VERSION, no la que se negocia con el miniport.
 */
ULONG
DxgkrnlGetOsNddiVersion(
    VOID);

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

/*
 * El recurso del adaptador serializa el estado del VidPn: lo necesitan el
 * gestor de VidPn y el camino de presentacion.
 */
VOID
DxgIntVidPnLockAcquire(
    _Inout_ PDXGKRNL_ADAPTER_ENTRY Adapter,
    _Inout_ PDXGKRNL_LOCKSTATE LockState);

VOID
DxgIntVidPnLockRelease(
    _Inout_ PDXGKRNL_ADAPTER_ENTRY Adapter,
    _In_ PDXGKRNL_LOCKSTATE LockState);

/*
 * La fuente del adaptador con ese identificador (NULL si no hay ninguna o si
 * no tiene propietario).
 */
PDXGKRNL_VIDPN_SOURCE
DxgIntVidPnFindSource(
    _In_ PDXGKRNL_ADAPTER_ENTRY Adapter,
    _In_ D3DDDI_VIDEO_PRESENT_SOURCE_ID SourceId);

/*
 * El path de presentacion con modelo de buffers (R4a): el kernel entrega al
 * miniport la superficie por referencia, con su geometria y los rectangulos
 * de la presentacion, sin copiar los pixeles a la pantalla.
 */
NTSTATUS
DxgIntPresentSurface(
    _Inout_ PDXGKRNL_ADAPTER_ENTRY Adapter,
    _In_ D3DKMT_HANDLE hDevice,
    _In_ const D3DKMT_PRESENT *pPresent);

/*
 * El VidPn activo se invalida: el kernel vuelve a commitearlo para que el
 * miniport vea la configuracion nueva.
 */
NTSTATUS
DxgIntVidPnInvalidate(
    _Inout_ PDXGKRNL_ADAPTER_ENTRY Adapter);

/*
 * El compositor (R4b): el handover entre el path de presentacion y el
 * compositor (el DWM), que es otro proceso. El compositor se registra con un
 * IOCTL y da los dos eventos del handover; el kernel los referencia (no copia
 * los pixeles) y los usa para senalar el frame y esperar a que este compuesto.
 */

/* Cuanto espera el kernel a que el compositor componga el frame. */
#define DXGKRNL_COMPOSITOR_TIMEOUT 5000

VOID
DxgIntCompositorInitialize(
    VOID);

NTSTATUS
DxgIntCompositorRegister(
    _In_ PDXGKRNL_COMPOSITOR_REGISTRATION pRegistration);

NTSTATUS
DxgIntCompositorUnregister(
    VOID);

BOOLEAN
DxgIntCompositorIsRegistered(
    VOID);

NTSTATUS
DxgIntCompositorHandover(
    _In_ ULONG TimeoutMs);

/*
 * El handover de la pantalla (R5).
 *
 * El compositor (el DWM) es el propietario de la pantalla del escritorio: el
 * kernel le cede la fuente de presentacion cuando el cliente la suelta, y se
 * la quita cuando el cliente la pide en exclusiva. El compositor se enterar
 * con los dos eventos de la pantalla (perdida y recuperada).
 *
 * El pid del compositor lo sabe el kernel por el proceso del IOCTL de
 * registro: es el que dice si una fuente la tiene el compositor (y se puede
 * ceder) o cualquier otro proceso (y no se puede).
 */

HANDLE
DxgIntCompositorGetProcessId(
    VOID);

BOOLEAN
DxgIntCompositorIsOwner(
    _In_ HANDLE ProcessId);

VOID
DxgIntCompositorNotifyScreenLost(
    VOID);

VOID
DxgIntCompositorNotifyScreenGained(
    VOID);

/*
 * Los objetos de sincronizacion (R2). El miniport de display-only no tiene
 * los callbacks de la WDDM 1.0 para esto, asi que los objetos son del kernel:
 * el mutex y el semaforo viven en la tabla de objetos y las esperas se
 * hacen con un evento por cada hilo que espera.
 */
NTSTATUS
DxgIntCreateSynchronizationObject(
    _Inout_ D3DKMT_CREATESYNCHRONIZATIONOBJECT *pCreateSynchronizationObject);

NTSTATUS
DxgIntDestroySynchronizationObject(
    _In_ const D3DKMT_DESTROYSYNCHRONIZATIONOBJECT *pDestroySynchronizationObject);

NTSTATUS
DxgIntSignalSynchronizationObject(
    _In_ const D3DKMT_SIGNALSYNCHRONIZATIONOBJECT *pSignalSynchronizationObject);

NTSTATUS
DxgIntWaitForSynchronizationObject(
    _Inout_ D3DKMT_WAITFORSYNCHRONIZATIONOBJECT *pWaitSynchronizationObject);

/*
 * DxgIntDestroyDeviceSyncObjects: los objetos de un device se van con el, y
 * las esperas que queden en ellos se cancelan.
 */
VOID
DxgIntDestroyDeviceSyncObjects(
    _In_ D3DKMT_HANDLE hDevice);

/*
 * Las allocations (R1): se crean y se destruyen por recurso, la prioridad se
 * guarda y el residency responde donde esta cada una. En este camino
 * display-only no hay memoria de video: la memoria de las allocations esta
 * en la memoria del sistema.
 */
NTSTATUS
DxgIntCreateAllocation(
    _Inout_ D3DKMT_CREATEALLOCATION *pCreateAllocation);

/*
 * La entrada de la tabla de allocations de un handle (NULL si el handle no es
 * uno nuestro). La necesita el camino de presentacion, que busca la
 * superficie que se presenta.
 */
PDXGKRNL_ALLOCATION_ENTRY
DxgIntAllocationFind(
    _In_ D3DKMT_HANDLE hAllocation);

PDXGKRNL_RESOURCE_ENTRY
DxgIntResourceFind(
    _In_ D3DKMT_HANDLE hResource);

NTSTATUS
DxgIntDestroyAllocation(
    _In_ const D3DKMT_DESTROYALLOCATION *pDestroyAllocation);

NTSTATUS
DxgIntSetAllocationPriority(
    _In_ const D3DKMT_SETALLOCATIONPRIORITY *pSetAllocationPriority);

NTSTATUS
DxgIntQueryAllocationResidency(
    _In_ const D3DKMT_QUERYALLOCATIONRESIDENCY *pQueryAllocationResidency);

/*
 * DxgIntDestroyDeviceAllocations: las allocations y los recursos del device
 * se van con el.
 */
VOID
DxgIntDestroyDeviceAllocations(
    _In_ D3DKMT_HANDLE hDevice);

/*
 * Los contextos y el scheduler (R3). Un contexto es un objeto del kernel con
 * un handle tokenizado, como el del adaptador, el del device, el del objeto de
 * sincronizacion y el de la allocation.
 *
 * La prioridad es la de las clases del SDK (D3DKMT_SCHEDULINGPRIORITYCLASS):
 * seis valores, y el numero mas alto es el mas importante.
 */
#define DXGKRNL_CONTEXT_HANDLE_TAG 0x0d560000
#define DXGKRNL_MAX_CONTEXTS 64

/*
 * Los buffers de DMA que se han quedado pequenos y se han apartado. La GPU
 * puede estar leyendolos todavia, asi que no se sueltan hasta que se
 * destruye el contexto.
 */
#define WDDM_MAX_RETIRED_DMA_BUFFERS 4

/*
 * Cuantas veces se pregunta al driver si el motor responde antes de dejar de
 * hacerlo.  Es el disparador minimo del TDR: sin watchdog, cada espera que
 * se alarga es una occasion de preguntar.
 */
#define WDDM_MAX_TDR_CHECKS 8

typedef struct _DXGKRNL_RETIRED_DMA
{
    PVOID Buffer;
    PMDL Mdl;
    ULONGLONG ApertureOffset;
    ULONG Size;
} DXGKRNL_RETIRED_DMA, *PDXGKRNL_RETIRED_DMA;

typedef struct _DXGKRNL_CONTEXT_ENTRY
{
    LONG InUse;
    /* El handle del contexto (el token de la tabla). */
    D3DKMT_HANDLE hContext;
    D3DKMT_HANDLE hAdapter;
    D3DKMT_HANDLE hDevice;
    /* El proceso que creo el contexto (su PID, como HANDLE). */
    HANDLE OwnerProcessId;
    INT Priority;
    /* Los envios que esperan su turno en la cola del contexto. */
    ULONG PendingPackets;
    /* El orden del envio mas viejo de la cola (para desempatar por
     * antiguedad). */
    ULONG OldestPendingSequence;
    ULONG SubmittedPackets;
    ULONG ExecutedPackets;
    PVOID MiniportContext;
    ULONG NodeOrdinal;
    ULONG EngineAffinity;
    /* El motor dentro del nodo. Lo deduce el miniport de la afinidad
     * (miniport WDDM 1.3: el bucle busca el bit de EngineAffinity), asi
     * que aqui se calcula igual. */
    ULONG EngineOrdinal;
    /* El tamano del command buffer que ve el UMD. */
    ULONG DmaBufferSize;
    /* El tamano real del buffer de DMA del kernel. Puede ser mayor que el
     * del UMD: el miniport pide mas sitio cuando su comando no cabe
     * (STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER). */
    ULONG DmaBufferKernelSize;
    ULONG DmaBufferSegmentSet;
    ULONG DmaBufferPrivateDataSize;
    ULONG AllocationListSize;
    ULONG PatchLocationListSize;
    PVOID UserCommandBuffer;
    PVOID UserAllocationList;
    PVOID UserPatchLocationList;
    PVOID DmaBufferKernel;
    PVOID DmaPrivateKernel;
    PMDL DmaBufferMdl;
    ULONGLONG DmaBufferApertureOffset;
    ULONG LastSubmittedFence;
    /* El mecanismo de cerca del driver funciona para este contexto: se ha
     * visto llegar al menos una cerca.  Si no llega ninguna, el buffer de
     * DMA se reutiliza sin esperar (como antes) porque el driver no avisa de
     * la finalizacion de este trabajo. */
    BOOLEAN FenceWaitUseful;
    /* El mecanismo de cerca no funciona para este contexto: no se espera
     * (se mantiene el comportamiento anterior) hasta que el driver empiece
     * a avisar de DMA completadas. */
    BOOLEAN FenceWaitUseless;
    /* Hay una preemption pedida al driver para este contexto. */
    BOOLEAN PreemptPending;
    /* Cuantas veces se ha preguntado al driver si el motor responde (TDR). */
    ULONG TdrChecks;
    /* El motor de este contexto se ha tenido que resetear (TDR). */
    BOOLEAN TdrHung;
    /* Los buffers de DMA que se han quedado pequenos. No se sueltan hasta
     * que se destruye el contexto, porque la GPU puede estar leyendolos. */
    DXGKRNL_RETIRED_DMA RetiredDma[WDDM_MAX_RETIRED_DMA_BUFFERS];
    ULONG RetiredDmaCount;
} DXGKRNL_CONTEXT_ENTRY, *PDXGKRNL_CONTEXT_ENTRY;

extern DXGKRNL_CONTEXT_ENTRY DxgContexts[DXGKRNL_MAX_CONTEXTS];

/*
 * El scheduler (R3): la GPU es un recurso que solo un contexto puede tener a
 * la vez. Un envio a un contexto con mas prioridad que el que tiene la GPU lo
 * **expulsa** (preempcion) y se sirve en el acto; un envio a un contexto con
 * la misma o menos prioridad **espera** en su cola. DxgIntWaitForIdle() drena
 * las colas: sirve el trabajo pendiente por orden de prioridad.
 */
NTSTATUS
DxgIntCreateContext(
    _Inout_ D3DKMT_CREATECONTEXT *pCreateContext);

NTSTATUS
DxgIntDestroyContext(
    _In_ const D3DKMT_DESTROYCONTEXT *pDestroyContext);

NTSTATUS
DxgIntSetContextSchedulingPriority(
    _In_ const D3DKMT_SETCONTEXTSCHEDULINGPRIORITY *pSetPriority);

NTSTATUS
DxgIntGetContextSchedulingPriority(
    _Inout_ D3DKMT_GETCONTEXTSCHEDULINGPRIORITY *pGetPriority);

NTSTATUS
DxgIntRender(
    _Inout_ D3DKMT_RENDER *pRender);

NTSTATUS
DxgIntWaitForIdle(
    _In_ const D3DKMT_WAITFORIDLE *pWaitForIdle);

/*
 * DxgIntDestroyDeviceContexts: los contextos de un device se van con el.
 */
VOID
DxgIntDestroyDeviceContexts(
    _In_ D3DKMT_HANDLE hDevice);

NTSTATUS
DxgWddmCreateAllocation(
    _In_ PDXGKRNL_DEVICE_ENTRY Device,
    _Inout_ PDXGKRNL_RESOURCE_ENTRY Resource,
    _Inout_ D3DKMT_CREATEALLOCATION *pCreate,
    _Inout_ PDXGKRNL_ALLOCATION_ENTRY *AllocEntries);

VOID
DxgWddmDestroyAllocation(
    _In_opt_ PDXGKRNL_DEVICE_ENTRY Device,
    _Inout_ PDXGKRNL_ALLOCATION_ENTRY Entry,
    _In_opt_ PVOID MiniportResource,
    _In_ BOOLEAN DestroyResource);

NTSTATUS
DxgWddmLockAllocation(
    _Inout_ PDXGKRNL_ALLOCATION_ENTRY Entry,
    _Inout_ D3DKMT_LOCK *pLock);

NTSTATUS
DxgWddmUnlockAllocation(
    _Inout_ PDXGKRNL_ALLOCATION_ENTRY Entry);

NTSTATUS
DxgWddmCreateContext(
    _In_ PDXGKRNL_DEVICE_ENTRY Device,
    _Inout_ PDXGKRNL_CONTEXT_ENTRY Context,
    _Inout_ D3DKMT_CREATECONTEXT *pCreateContext);

VOID
DxgWddmDestroyContext(
    _Inout_ PDXGKRNL_CONTEXT_ENTRY Context);

NTSTATUS
DxgWddmRender(
    _Inout_ PDXGKRNL_CONTEXT_ENTRY Context,
    _Inout_ D3DKMT_RENDER *pRender);

NTSTATUS
DxgWddmSubmitCommand(
    _In_ const D3DKMT_SUBMITCOMMAND *pSubmitCommand);

NTSTATUS
DxgWddmPresent(
    _In_ PDXGKRNL_CONTEXT_ENTRY Context,
    _In_ const D3DKMT_PRESENT *pPresent);

NTSTATUS
DxgWddmGetSharedPrimaryHandle(
    _Inout_ D3DKMT_GETSHAREDPRIMARYHANDLE *pGetSharedPrimary);

BOOLEAN
DxgkIntWvGetPrimaryInfo(
    _Out_opt_ PVOID *MiniportAllocation,
    _Out_opt_ PULONG SegmentId,
    _Out_opt_ PULONGLONG PhysicalAddress);

/*
 * TDR: la via hacia el miniport.  El 365.19 implementa las cuatro DDI
 * (nvlddm.cpp:2975 ResetFromTimeout, :3088 RestartFromTimeout, :5667
 * QueryEngineStatus y :5753 ResetEngine) y este repositorio no las llamaba.
 * Estas funciones son la via; el disparador (el watchdog) es lo que falta
 * (ver DxgWddmWaitContextFence, que hace de disparador minimo).
 */
NTSTATUS
DxgWddmQueryEngineStatus(
    _In_ ULONG NodeOrdinal,
    _In_ ULONG EngineOrdinal,
    _Out_ PBOOLEAN Responsive);

NTSTATUS
DxgWddmResetEngine(
    _In_ ULONG NodeOrdinal,
    _In_ ULONG EngineOrdinal,
    _Out_opt_ PULONG LastAbortedFenceId);

NTSTATUS
DxgWddmResetFromTimeout(VOID);

NTSTATUS
DxgWddmRestartFromTimeout(VOID);

/*
 * TRUE si el driver ha declarado ese segmento con una base y un tamano
 * creibles (DXGKQAITYPE_QUERYSEGMENT).  Es el criterio que se usa para
 * decidir si el scanout puede ser una superficie de VRAM.
 */
BOOLEAN
DxgWddmIsDriverSegment(
    _In_ ULONG SegmentId);

/*
 * La presentacion por frame por el camino WDDM 1.x: SetVidPnSourceAddress
 * (un flip, no un cambio de modo) y CommitVidPn.  Devuelve STATUS_SUCCESS
 * solo si el driver ha aceptdo el flip.
 */
NTSTATUS
DxgkIntWvPresentFrame(
    _In_ PVOID hAllocation,
    _In_ ULONG SegmentId,
    _In_ ULONGLONG SegmentAddress);

/*
 * Copia de paginas del sistema a un segmento con DXGK_OPERATION_TRANSFER,
 * que es la forma que tiene WDDM 1.x de hacer residente una asignacion en
 * VRAM (el DXGK_OPERATION_MAP/UNMAP es de WDDM 2.0 y el driver 365.19 no lo
 * implementa: contrato WDDM 1.3: el paginador solo acepta TRANSFER, FILL,
 * DISCARD_CONTENT, READ/WRITE_PHYSICAL, MAP/UNMAP_APERTURE_SEGMENT,
 * SPECIAL_LOCK_TRANSFER e INIT_CONTEXT_RESOURCE).
 */
NTSTATUS
DxgkIntWvTransferPages(
    _In_opt_ PVOID hAllocation,
    _In_ PMDL Mdl,
    _In_ SIZE_T OffsetInPages,
    _In_ SIZE_T NumberOfPages,
    _In_ ULONG DestinationSegmentId,
    _In_ ULONGLONG DestinationSegmentAddress);

/*
 * La memoria de video que usa el miniport.  El segmento 2 es el de VRAM y su
 * direccion base en el espacio de la GPU es WDDM_VRAM_GPU_BASE.
 */
#define WDDM_VRAM_SEGMENT       2
#define WDDM_VRAM_GPU_BASE      0x050000000ULL
#define WDDM_VRAM_START         0x01000000ULL
#define WDDM_VRAM_LIMIT         0x08000000ULL

ULONGLONG
DxgWddmAllocVramSpace(
    _In_ SIZE_T Bytes,
    _In_ ULONG Alignment);

/*
 * El espacio de la apertura (el segmento 1, que es donde el driver puede
 * leer la RAM).  Es compartido: lo usan las asignaciones de usuario, los
 * buffers de DMA del contexto y la copia de paginas a la VRAM.
 */
ULONGLONG
DxgWddmAllocApertureSpace(
    _In_ SIZE_T Bytes);


/*
 * El argumento de DxgkDdiBuildPagingBuffer, con el layout exacto que
 * espera el driver NVIDIA 365.19.
 */
typedef struct _WV_ARG_BUILDPAGINGBUFFER
{
    PVOID pDmaBuffer;                   /* 0x00 */
    ULONG DmaSize;                      /* 0x04 */
    PVOID pDmaBufferPrivateData;        /* 0x08 */
    ULONG DmaBufferPrivateDataSize;     /* 0x0C */
    ULONG Operation;                    /* 0x10 */
    ULONG MultipassOffset;              /* 0x14 */
    union                               /* 0x18 */
    {
        struct
        {
            PVOID hAllocation;
            SIZE_T FillSize;
            ULONG FillPattern;
            struct
            {
                ULONG SegmentId;
                ULONGLONG SegmentAddress;
            } Destination;
        } Fill;
        /*
         * El Transfer con el layout del WDK 8.1 (DXGKARG_BUILDPAGINGBUFFER).
         * Es el layout que usa el driver de NVIDIA 365.19, porque su codigo
         * (paginador WDDM 1.3) lee
         * directamente estos campos:
         *
         *   pPaging->Transfer.hAllocation
         *   pPaging->Transfer.TransferOffset
         *   pPaging->Transfer.TransferSize
         *   pPaging->Transfer.Source.SegmentId / .SegmentAddress
         *   pPaging->Transfer.Destination.SegmentId / .SegmentAddress
         *   pPaging->Transfer.Flags
         *
         * Los offsets de abajo son los de x86 con la ABI de MSVC (la que usa
         * el driver): los PHYSICAL_ADDRESS alinean a 8, asi que el Source
         * empieza en 0x28 y el Destination en 0x38.
         *
         * El Source y el Destination pueden ser un segmento (SegmentId != 0,
         * que es el caso normal: se copia de un segmento a otro) o un MDL
         * (SegmentId == 0), pero el MDL solo se admite en el
         * SPECIAL_LOCK_TRANSFER (contrato WDDM 1.3: "MDL source is only
         * expected in special lock transfer").
         */
        struct
        {
            PVOID hAllocation;                       /* 0x18 */
            ULONG TransferOffset;                    /* 0x1C */
            SIZE_T TransferSize;                     /* 0x20 */
            struct
            {
                ULONG SegmentId;                     /* 0x28 */
                ULONGLONG SegmentAddress;            /* 0x30 */
            } Source;
            struct
            {
                ULONG SegmentId;                     /* 0x38 */
                ULONGLONG SegmentAddress;            /* 0x40 */
            } Destination;
            ULONG Flags;                             /* 0x48 */
            ULONG MdlOffset;                         /* 0x4C */
        } Transfer;
        struct
        {
            PVOID hDevice;
            PVOID hAllocation;
            ULONG SegmentId;
            SIZE_T OffsetInPages;
            SIZE_T NumberOfPages;
            PMDL pMdl;
            ULONG Flags;
            ULONG MdlOffset;
        } MapApertureSegment;
        /*
         * La inicializacion del recurso de contexto.  El driver NVIDIA 365.19
         * es WDDM 1.3, asi que la direccion va en GpuVirtualAddress (en WDDM
         * 1.x iba en SegmentAddress).
         */
        struct
        {
            PVOID hAllocation;                       /* 0x18 */
            ULONG SegmentId;                         /* 0x20 */
            ULONGLONG GpuVirtualAddress;             /* 0x24 */
        } InitContextResource;
        ULONG Reserved[64];
    };
    PVOID hSystemContext;               /* 0x118 */
} WV_ARG_BUILDPAGINGBUFFER;

#define WV_OP_TRANSFER               0
#define WV_OP_FILL                   1
#define WV_OP_DISCARD_CONTENT        2
#define WV_OP_MAP_APERTURE_SEGMENT   5
#define WV_OP_UNMAP_APERTURE_SEGMENT 6
#define WV_OP_INIT_CONTEXT_RESOURCE  10

/*
 * Los flags del Transfer (DXGK_TRANSFERFLAGS del WDK 8.1): el driver los lee
 * en el paginador WDDM 1.3 para saber si el comando es
 * el principio o el final de una serie de transferencias.
 */
#define WV_TRANSFER_START            0x00000008
#define WV_TRANSFER_END              0x00000010

/*
 * Los offsets del Transfer dentro de WV_ARG_BUILDPAGINGBUFFER.  El driver
 * los lee con el layout del WDK 8.1 (contrato WDDM 1.3).
 */
C_ASSERT(FIELD_OFFSET(WV_ARG_BUILDPAGINGBUFFER, Transfer.TransferOffset) == 0x1C);
C_ASSERT(FIELD_OFFSET(WV_ARG_BUILDPAGINGBUFFER, Transfer.TransferSize) == 0x20);
C_ASSERT(FIELD_OFFSET(WV_ARG_BUILDPAGINGBUFFER, Transfer.Source.SegmentId) == 0x28);
C_ASSERT(FIELD_OFFSET(WV_ARG_BUILDPAGINGBUFFER, Transfer.Source.SegmentAddress) == 0x30);
C_ASSERT(FIELD_OFFSET(WV_ARG_BUILDPAGINGBUFFER, Transfer.Destination.SegmentId) == 0x38);
C_ASSERT(FIELD_OFFSET(WV_ARG_BUILDPAGINGBUFFER, Transfer.Destination.SegmentAddress) == 0x40);
C_ASSERT(FIELD_OFFSET(WV_ARG_BUILDPAGINGBUFFER, Transfer.Flags) == 0x48);
C_ASSERT(FIELD_OFFSET(WV_ARG_BUILDPAGINGBUFFER, Transfer.MdlOffset) == 0x4C);
C_ASSERT(FIELD_OFFSET(WV_ARG_BUILDPAGINGBUFFER, hSystemContext) == 0x118);


NTSTATUS
WvBuildAndSubmit(
    _In_ PVOID Context,
    _Inout_ WV_ARG_BUILDPAGINGBUFFER *Arg,
    _In_ PCSTR What);


PVOID
DxgkIntWvGetSystemContext(VOID);


NTSTATUS
DxgkIntWvInitContextResource(
    _In_ HANDLE hDriverAllocation);


typedef struct _DXGK_CONTEXT_ALLOC_ENTRY
{
    LIST_ENTRY ListEntry;
    HANDLE hAdapter;
    HANDLE hDevice;
    HANDLE hContext;
    HANDLE hDriverAllocation;
    D3DKMT_HANDLE hOsAllocation;
    SIZE_T Size;
    UINT Alignment;
    UINT SupportedSegmentSet;
    PVOID BackingBuffer;
    PMDL BackingMdl;
    /*
     * La parte del contexto que vive en la memoria de video.  El driver
     * necesita la direccion de VRAM para escribir ahi el contexto grafico:
     * sin ella, el motor grafico de la GPU carga el contexto desde la
     * direccion 0 y falla con un fallo de PDE (GR_FAULT_DURING_CTXSW).
     */
    UINT SegmentId;
    ULONGLONG SegmentAddress;
    ULONGLONG GpuVirtualAddress;
} DXGK_CONTEXT_ALLOC_ENTRY, *PDXGK_CONTEXT_ALLOC_ENTRY;


PDXGK_CONTEXT_ALLOC_ENTRY
DxgkIntFindContextAllocByOsHandle(
    _In_ HANDLE OsAllocation);


