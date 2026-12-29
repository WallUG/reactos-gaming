#pragma once

/*
 * Contratos de inicializacion del miniport (plan NT6, seccion 3.2).
 *
 * El repo exporta dos entry points y cada uno habla un contrato distinto:
 *
 *   - DxgkInitialize : contrato WDDM 1.x. El miniport rellena el layout de
 *     WDDM 1.x y dxgkrnl solo puede usar las DDI que existian en esa
 *     generacion.
 *   - DpiInitialize  : contrato WDDM 2.x. El miniport rellena el layout
 *     completo de DRIVER_INITIALIZATION_DATA.
 *
 * El layout de cada uno NO se deduce del numero de version que anuncia el
 * miniport: lo decide el export por el que entra. Lo que si hace la version
 * es marcar CUANTO entrego el miniport (el WDK solo anade miembros al final
 * de la struct, asi que el tamano de cada generacion es conocido), y eso es
 * lo que permite no leer mas alla de lo entregado.
 *
 * ORIGEN DEL LAYOUT (medido, no supuesto):
 *
 *  - Microsoft Learn, "DRIVER_INITIALIZATION_DATA (dispmprt.h)" y
 *    "DxgkInitialize function (dispmprt.h)": la unica struct de
 *    inicializacion que documenta Microsoft es DRIVER_INITIALIZATION_DATA, y
 *    DxgkInitialize recibe un PDRIVER_INITIALIZATION_DATA. No existe un tipo
 *    publico llamado DXGK_INITIALIZE_DATA.
 *  - El WDK (Include/10.0.16299.0/km/dispmprt.h, y el de este arbol en
 *    sdk/include/ddk/dispmprt.h) define esa struct con 89 miembros hasta la
 *    generacion WDDM 1.3 y anade los miembros de WIN7, WIN8 y WDDM 1.3 AL
 *    FINAL. DxgkDdiCreateDevice esta en la posicion 17 (offset 0x48 en x86)
 *    en todas las generaciones: NO se inserta en medio en WDDM 2.0.
 *  - MEDICION sobre el KMD real de NVIDIA 365.19 del arbol
 *    (boot/bootdata/livecd/nvlddmkm.sys, seccion INIT en RVA 0xA3D000): la
 *    funcion que rellena la tabla hace memset de 0x164 bytes (356) y escribe
 *    Version=0x4002 en el offset 0 y cada DDI en el offset del WDK. El
 *    offset mas alto que escribe es 0x118 (DxgkDdiQueryVidPnHWCapability) y
 *    el struct mide exactamente Version + 88 DDI: el layout WDDM 1.3.
 *
 * Los C_ASSERT de abajo fijan cada offset con un valor literal Y lo
 * contrastan con el offset de la struct del SDK, para que cualquier cambio
 * en el header del WDK reviente la compilacion en vez de producir un
 * puntero desplazado en silencio.
 */

/*
 * Las DDI que solo existen en el modelo WDDM 2.0 (el "device grafico con
 * contexto": CreateDevice -> CreateContext -> Render/Present ->
 * OpenAllocation/CloseAllocation -> DestroyDevice). Un miniport WDDM 1.x no
 * las implementa: su unidad es el adaptador, no hay device por proceso.
 *
 * En el layout del WDK estos slots existen (su offset es parte del contrato
 * del WDK y lo rellena el miniport de NVIDIA), pero en el CONTRATO WDDM 1.x
 * no se leen y no se invocan: dxgkrnl usa el equivalente de WDDM 1.x (el
 * handle del adaptador) o deja la operacion sin hacer con una traza.
 *
 * Son ocho: DxgkDdiCreateDevice, DxgkDdiDestroyDevice, DxgkDdiCreateContext,
 * DxgkDdiDestroyContext, DxgkDdiRender, DxgkDdiPresent, DxgkDdiOpenAllocation
 * y DxgkDdiCloseAllocation.
 */

/*
 * Contrato WDDM 1.x: la DRIVER_INITIALIZATION_DATA del WDK truncada en la
 * generacion WDDM 1.3 (Version + 88 punteros a DDI = 356 bytes en x86).
 */
typedef struct _DXGK_INITIALIZE_DATA
{
    ULONG                                    Version;
    PDXGKDDI_ADD_DEVICE                      DxgkDdiAddDevice;
    PDXGKDDI_START_DEVICE                    DxgkDdiStartDevice;
    PDXGKDDI_STOP_DEVICE                     DxgkDdiStopDevice;
    PDXGKDDI_REMOVE_DEVICE                   DxgkDdiRemoveDevice;
    PDXGKDDI_DISPATCH_IO_REQUEST             DxgkDdiDispatchIoRequest;
    PDXGKDDI_INTERRUPT_ROUTINE               DxgkDdiInterruptRoutine;
    PDXGKDDI_DPC_ROUTINE                     DxgkDdiDpcRoutine;
    PDXGKDDI_QUERY_CHILD_RELATIONS           DxgkDdiQueryChildRelations;
    PDXGKDDI_QUERY_CHILD_STATUS              DxgkDdiQueryChildStatus;
    PDXGKDDI_QUERY_DEVICE_DESCRIPTOR         DxgkDdiQueryDeviceDescriptor;
    PDXGKDDI_SET_POWER_STATE                 DxgkDdiSetPowerState;
    PDXGKDDI_NOTIFY_ACPI_EVENT               DxgkDdiNotifyAcpiEvent;
    PDXGKDDI_RESET_DEVICE                    DxgkDdiResetDevice;
    PDXGKDDI_UNLOAD                          DxgkDdiUnload;
    PDXGKDDI_QUERY_INTERFACE                 DxgkDdiQueryInterface;
    PDXGKDDI_CONTROL_ETW_LOGGING             DxgkDdiControlEtwLogging;
    PDXGKDDI_QUERYADAPTERINFO                DxgkDdiQueryAdapterInfo;
    PDXGKDDI_CREATEDEVICE                    DxgkDdiCreateDevice;
    PDXGKDDI_CREATEALLOCATION                DxgkDdiCreateAllocation;
    PDXGKDDI_DESTROYALLOCATION               DxgkDdiDestroyAllocation;
    PDXGKDDI_DESCRIBEALLOCATION              DxgkDdiDescribeAllocation;
    PDXGKDDI_GETSTANDARDALLOCATIONDRIVERDATA DxgkDdiGetStandardAllocationDriverData;
    PDXGKDDI_ACQUIRESWIZZLINGRANGE           DxgkDdiAcquireSwizzlingRange;
    PDXGKDDI_RELEASESWIZZLINGRANGE           DxgkDdiReleaseSwizzlingRange;
    PDXGKDDI_PATCH                           DxgkDdiPatch;
    PDXGKDDI_SUBMITCOMMAND                   DxgkDdiSubmitCommand;
    PDXGKDDI_PREEMPTCOMMAND                  DxgkDdiPreemptCommand;
    PDXGKDDI_BUILDPAGINGBUFFER               DxgkDdiBuildPagingBuffer;
    PDXGKDDI_SETPALETTE                      DxgkDdiSetPalette;
    PDXGKDDI_SETPOINTERPOSITION              DxgkDdiSetPointerPosition;
    PDXGKDDI_SETPOINTERSHAPE                 DxgkDdiSetPointerShape;
    PDXGKDDI_RESETFROMTIMEOUT                DxgkDdiResetFromTimeout;
    PDXGKDDI_RESTARTFROMTIMEOUT              DxgkDdiRestartFromTimeout;
    PDXGKDDI_ESCAPE                          DxgkDdiEscape;
    PDXGKDDI_COLLECTDBGINFO                  DxgkDdiCollectDbgInfo;
    PDXGKDDI_QUERYCURRENTFENCE               DxgkDdiQueryCurrentFence;
    PDXGKDDI_ISSUPPORTEDVIDPN                DxgkDdiIsSupportedVidPn;
    PDXGKDDI_RECOMMENDFUNCTIONALVIDPN        DxgkDdiRecommendFunctionalVidPn;
    PDXGKDDI_ENUMVIDPNCOFUNCMODALITY         DxgkDdiEnumVidPnCofuncModality;
    PDXGKDDI_SETVIDPNSOURCEADDRESS           DxgkDdiSetVidPnSourceAddress;
    PDXGKDDI_SETVIDPNSOURCEVISIBILITY        DxgkDdiSetVidPnSourceVisibility;
    PDXGKDDI_COMMITVIDPN                     DxgkDdiCommitVidPn;
    PDXGKDDI_UPDATEACTIVEVIDPNPRESENTPATH    DxgkDdiUpdateActiveVidPnPresentPath;
    PDXGKDDI_RECOMMENDMONITORMODES           DxgkDdiRecommendMonitorModes;
    PDXGKDDI_RECOMMENDVIDPNTOPOLOGY          DxgkDdiRecommendVidPnTopology;
    PDXGKDDI_GETSCANLINE                     DxgkDdiGetScanLine;
    PDXGKDDI_STOPCAPTURE                     DxgkDdiStopCapture;
    PDXGKDDI_CONTROLINTERRUPT                DxgkDdiControlInterrupt;
    PDXGKDDI_CREATEOVERLAY                   DxgkDdiCreateOverlay;
    PDXGKDDI_DESTROYDEVICE                   DxgkDdiDestroyDevice;
    PDXGKDDI_OPENALLOCATIONINFO              DxgkDdiOpenAllocation;
    PDXGKDDI_CLOSEALLOCATION                 DxgkDdiCloseAllocation;
    PDXGKDDI_RENDER                          DxgkDdiRender;
    PDXGKDDI_PRESENT                         DxgkDdiPresent;
    PDXGKDDI_UPDATEOVERLAY                   DxgkDdiUpdateOverlay;
    PDXGKDDI_FLIPOVERLAY                     DxgkDdiFlipOverlay;
    PDXGKDDI_DESTROYOVERLAY                  DxgkDdiDestroyOverlay;
    PDXGKDDI_CREATECONTEXT                   DxgkDdiCreateContext;
    PDXGKDDI_DESTROYCONTEXT                  DxgkDdiDestroyContext;
    PDXGKDDI_LINK_DEVICE                     DxgkDdiLinkDevice;
    PDXGKDDI_SETDISPLAYPRIVATEDRIVERFORMAT   DxgkDdiSetDisplayPrivateDriverFormat;
    PVOID                                   DxgkDdiDescribePageTable;
    PVOID                                   DxgkDdiUpdatePageTable;
    PVOID                                   DxgkDdiUpdatePageDirectory;
    PVOID                                   DxgkDdiMovePageDirectory;
    PVOID                                   DxgkDdiSubmitRender;
    PVOID                                   DxgkDdiCreateAllocation2;
    PDXGKDDI_RENDER                         DxgkDdiRenderKm;
    VOID*                                   Reserved;
    PDXGKDDI_QUERYVIDPNHWCAPABILITY         DxgkDdiQueryVidPnHWCapability;
    PDXGKDDISETPOWERCOMPONENTFSTATE         DxgkDdiSetPowerComponentFState;
    PDXGKDDI_QUERYDEPENDENTENGINEGROUP      DxgkDdiQueryDependentEngineGroup;
    PDXGKDDI_QUERYENGINESTATUS              DxgkDdiQueryEngineStatus;
    PDXGKDDI_RESETENGINE                    DxgkDdiResetEngine;
    PDXGKDDI_STOP_DEVICE_AND_RELEASE_POST_DISPLAY_OWNERSHIP DxgkDdiStopDeviceAndReleasePostDisplayOwnership;
    PDXGKDDI_SYSTEM_DISPLAY_ENABLE          DxgkDdiSystemDisplayEnable;
    PDXGKDDI_SYSTEM_DISPLAY_WRITE           DxgkDdiSystemDisplayWrite;
    PDXGKDDI_CANCELCOMMAND                  DxgkDdiCancelCommand;
    PDXGKDDI_GET_CHILD_CONTAINER_ID         DxgkDdiGetChildContainerId;
    PDXGKDDIPOWERRUNTIMECONTROLREQUEST      DxgkDdiPowerRuntimeControlRequest;
    PDXGKDDI_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY DxgkDdiSetVidPnSourceAddressWithMultiPlaneOverlay;
    PDXGKDDI_NOTIFY_SURPRISE_REMOVAL        DxgkDdiNotifySurpriseRemoval;
    PDXGKDDI_GETNODEMETADATA                DxgkDdiGetNodeMetadata;
    PDXGKDDISETPOWERPSTATE                  DxgkDdiSetPowerPState;
    PDXGKDDI_CONTROLINTERRUPT2              DxgkDdiControlInterrupt2;
    PDXGKDDI_CHECKMULTIPLANEOVERLAYSUPPORT  DxgkDdiCheckMultiPlaneOverlaySupport;
    PDXGKDDI_CALIBRATEGPUCLOCK              DxgkDdiCalibrateGpuClock;
    PDXGKDDI_FORMATHISTORYBUFFER            DxgkDdiFormatHistoryBuffer;
} DXGK_INITIALIZE_DATA, *PDXGK_INITIALIZE_DATA;

/*
 * Tamano del layout WDDM 1.x en x86 (Version + 88 DDI).
 */
#define DXGK_WDDM1X_INIT_SIZE 0x164

/*
 * Offsets verificados del layout WDDM 1.x (x86). Cada aserto mira
 * dos cosas: el valor literal medido y el offset que le da la
 * struct del SDK, para que los dos contratos no se separen.
 */
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, Version) == 0x00);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, Version) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, Version));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiAddDevice) == 0x04);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiAddDevice) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiAddDevice));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiStartDevice) == 0x08);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiStartDevice) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiStartDevice));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiStopDevice) == 0x0C);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiStopDevice) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiStopDevice));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiRemoveDevice) == 0x10);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiRemoveDevice) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiRemoveDevice));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiDispatchIoRequest) == 0x14);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiDispatchIoRequest) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiDispatchIoRequest));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiInterruptRoutine) == 0x18);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiInterruptRoutine) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiInterruptRoutine));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiDpcRoutine) == 0x1C);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiDpcRoutine) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiDpcRoutine));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiQueryChildRelations) == 0x20);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiQueryChildRelations) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiQueryChildRelations));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiQueryChildStatus) == 0x24);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiQueryChildStatus) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiQueryChildStatus));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiQueryDeviceDescriptor) == 0x28);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiQueryDeviceDescriptor) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiQueryDeviceDescriptor));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiSetPowerState) == 0x2C);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiSetPowerState) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiSetPowerState));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiNotifyAcpiEvent) == 0x30);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiNotifyAcpiEvent) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiNotifyAcpiEvent));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiResetDevice) == 0x34);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiResetDevice) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiResetDevice));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiUnload) == 0x38);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiUnload) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiUnload));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiQueryInterface) == 0x3C);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiQueryInterface) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiQueryInterface));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiControlEtwLogging) == 0x40);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiControlEtwLogging) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiControlEtwLogging));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiQueryAdapterInfo) == 0x44);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiQueryAdapterInfo) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiQueryAdapterInfo));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiCreateDevice) == 0x48);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiCreateDevice) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiCreateDevice));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiCreateAllocation) == 0x4C);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiCreateAllocation) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiCreateAllocation));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiDestroyAllocation) == 0x50);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiDestroyAllocation) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiDestroyAllocation));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiDescribeAllocation) == 0x54);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiDescribeAllocation) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiDescribeAllocation));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiGetStandardAllocationDriverData) == 0x58);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiGetStandardAllocationDriverData) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiGetStandardAllocationDriverData));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiAcquireSwizzlingRange) == 0x5C);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiAcquireSwizzlingRange) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiAcquireSwizzlingRange));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiReleaseSwizzlingRange) == 0x60);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiReleaseSwizzlingRange) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiReleaseSwizzlingRange));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiPatch) == 0x64);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiPatch) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiPatch));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiSubmitCommand) == 0x68);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiSubmitCommand) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiSubmitCommand));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiPreemptCommand) == 0x6C);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiPreemptCommand) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiPreemptCommand));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiBuildPagingBuffer) == 0x70);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiBuildPagingBuffer) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiBuildPagingBuffer));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiSetPalette) == 0x74);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiSetPalette) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiSetPalette));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiSetPointerPosition) == 0x78);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiSetPointerPosition) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiSetPointerPosition));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiSetPointerShape) == 0x7C);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiSetPointerShape) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiSetPointerShape));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiResetFromTimeout) == 0x80);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiResetFromTimeout) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiResetFromTimeout));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiRestartFromTimeout) == 0x84);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiRestartFromTimeout) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiRestartFromTimeout));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiEscape) == 0x88);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiEscape) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiEscape));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiCollectDbgInfo) == 0x8C);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiCollectDbgInfo) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiCollectDbgInfo));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiQueryCurrentFence) == 0x90);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiQueryCurrentFence) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiQueryCurrentFence));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiIsSupportedVidPn) == 0x94);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiIsSupportedVidPn) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiIsSupportedVidPn));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiRecommendFunctionalVidPn) == 0x98);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiRecommendFunctionalVidPn) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiRecommendFunctionalVidPn));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiEnumVidPnCofuncModality) == 0x9C);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiEnumVidPnCofuncModality) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiEnumVidPnCofuncModality));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiSetVidPnSourceAddress) == 0xA0);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiSetVidPnSourceAddress) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiSetVidPnSourceAddress));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiSetVidPnSourceVisibility) == 0xA4);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiSetVidPnSourceVisibility) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiSetVidPnSourceVisibility));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiCommitVidPn) == 0xA8);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiCommitVidPn) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiCommitVidPn));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiUpdateActiveVidPnPresentPath) == 0xAC);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiUpdateActiveVidPnPresentPath) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiUpdateActiveVidPnPresentPath));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiRecommendMonitorModes) == 0xB0);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiRecommendMonitorModes) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiRecommendMonitorModes));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiRecommendVidPnTopology) == 0xB4);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiRecommendVidPnTopology) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiRecommendVidPnTopology));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiGetScanLine) == 0xB8);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiGetScanLine) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiGetScanLine));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiStopCapture) == 0xBC);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiStopCapture) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiStopCapture));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiControlInterrupt) == 0xC0);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiControlInterrupt) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiControlInterrupt));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiCreateOverlay) == 0xC4);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiCreateOverlay) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiCreateOverlay));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiDestroyDevice) == 0xC8);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiDestroyDevice) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiDestroyDevice));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiOpenAllocation) == 0xCC);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiOpenAllocation) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiOpenAllocation));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiCloseAllocation) == 0xD0);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiCloseAllocation) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiCloseAllocation));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiRender) == 0xD4);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiRender) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiRender));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiPresent) == 0xD8);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiPresent) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiPresent));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiUpdateOverlay) == 0xDC);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiUpdateOverlay) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiUpdateOverlay));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiFlipOverlay) == 0xE0);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiFlipOverlay) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiFlipOverlay));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiDestroyOverlay) == 0xE4);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiDestroyOverlay) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiDestroyOverlay));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiCreateContext) == 0xE8);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiCreateContext) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiCreateContext));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiDestroyContext) == 0xEC);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiDestroyContext) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiDestroyContext));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiLinkDevice) == 0xF0);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiLinkDevice) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiLinkDevice));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiSetDisplayPrivateDriverFormat) == 0xF4);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiSetDisplayPrivateDriverFormat) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiSetDisplayPrivateDriverFormat));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiDescribePageTable) == 0xF8);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiDescribePageTable) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiDescribePageTable));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiUpdatePageTable) == 0xFC);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiUpdatePageTable) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiUpdatePageTable));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiUpdatePageDirectory) == 0x100);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiUpdatePageDirectory) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiUpdatePageDirectory));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiMovePageDirectory) == 0x104);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiMovePageDirectory) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiMovePageDirectory));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiSubmitRender) == 0x108);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiSubmitRender) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiSubmitRender));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiCreateAllocation2) == 0x10C);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiCreateAllocation2) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiCreateAllocation2));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiRenderKm) == 0x110);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiRenderKm) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiRenderKm));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, Reserved) == 0x114);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, Reserved) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, Reserved));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiQueryVidPnHWCapability) == 0x118);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiQueryVidPnHWCapability) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiQueryVidPnHWCapability));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiSetPowerComponentFState) == 0x11C);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiSetPowerComponentFState) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiSetPowerComponentFState));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiQueryDependentEngineGroup) == 0x120);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiQueryDependentEngineGroup) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiQueryDependentEngineGroup));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiQueryEngineStatus) == 0x124);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiQueryEngineStatus) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiQueryEngineStatus));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiResetEngine) == 0x128);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiResetEngine) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiResetEngine));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiStopDeviceAndReleasePostDisplayOwnership) == 0x12C);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiStopDeviceAndReleasePostDisplayOwnership) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiStopDeviceAndReleasePostDisplayOwnership));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiSystemDisplayEnable) == 0x130);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiSystemDisplayEnable) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiSystemDisplayEnable));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiSystemDisplayWrite) == 0x134);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiSystemDisplayWrite) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiSystemDisplayWrite));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiCancelCommand) == 0x138);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiCancelCommand) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiCancelCommand));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiGetChildContainerId) == 0x13C);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiGetChildContainerId) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiGetChildContainerId));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiPowerRuntimeControlRequest) == 0x140);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiPowerRuntimeControlRequest) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiPowerRuntimeControlRequest));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiSetVidPnSourceAddressWithMultiPlaneOverlay) == 0x144);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiSetVidPnSourceAddressWithMultiPlaneOverlay) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiSetVidPnSourceAddressWithMultiPlaneOverlay));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiNotifySurpriseRemoval) == 0x148);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiNotifySurpriseRemoval) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiNotifySurpriseRemoval));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiGetNodeMetadata) == 0x14C);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiGetNodeMetadata) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiGetNodeMetadata));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiSetPowerPState) == 0x150);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiSetPowerPState) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiSetPowerPState));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiControlInterrupt2) == 0x154);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiControlInterrupt2) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiControlInterrupt2));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiCheckMultiPlaneOverlaySupport) == 0x158);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiCheckMultiPlaneOverlaySupport) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiCheckMultiPlaneOverlaySupport));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiCalibrateGpuClock) == 0x15C);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiCalibrateGpuClock) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiCalibrateGpuClock));
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiFormatHistoryBuffer) == 0x160);
C_ASSERT(FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiFormatHistoryBuffer) == FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiFormatHistoryBuffer));

/*
 * Contrato con el que se registro el miniport. Lo decide el export por el
 * que entro, no el numero de version que anuncia.
 */
typedef enum _DXGKRNL_INIT_CONTRACT
{
    /* DxgkInitialize: layout WDDM 1.x (DXGK_INITIALIZE_DATA). */
    DxgkrnlInitContractWddm1x = 0,
    /* DpiInitialize: layout WDDM 2.x (DRIVER_INITIALIZATION_DATA). */
    DxgkrnlInitContractWddm2x = 1
} DXGKRNL_INIT_CONTRACT, *PDXGKRNL_INIT_CONTRACT;

/*
 * Tamano del layout del WDK de cada generacion (x86). El WDK solo anade
 * miembros al final de DRIVER_INITIALIZATION_DATA, asi que el tamano de cada
 * generacion es una constante conocida: es lo que dice el miniport cuando
 * anuncia su DXGKDDI_INTERFACE_VERSION.
 *
 *   WDDM 1.0/1.1/1.2 (0x1000..0x1053) : Version + 61 DDI  = 0x0F8 (248)
 *   WIN7 (0x2005)                      : + 9 DDI           = 0x11C (284)
 *   WIN8 (0x300E)                      : + 12 DDI          = 0x14C (332)
 *   WDDM 1.3 (0x4002)                  : + 6 DDI           = 0x164 (356)
 *   WDDM 2.0 (0x5023)                  : + 15 DDI          = 0x1A0 (416)
 *   WDDM 2.1 (0x6003)                  : + 7 DDI           = 0x1BC (444)
 *   WDDM 2.2 (0x700A)                  : + 19 DDI          = 0x208 (520)
 *   WDDM 2.3 (0x8001)                  : + 3 DDI           = 0x214 (532)
 */
#define DXGK_INIT_SIZE_WDDM1_0  0x0F8
#define DXGK_INIT_SIZE_WIN7     0x11C
#define DXGK_INIT_SIZE_WIN8     0x14C
#define DXGK_INIT_SIZE_WDDM1_3  0x164
#define DXGK_INIT_SIZE_WDDM2_0  0x1A0
#define DXGK_INIT_SIZE_WDDM2_1  0x1BC
#define DXGK_INIT_SIZE_WDDM2_2  0x208
#define DXGK_INIT_SIZE_WDDM2_3  0x214
