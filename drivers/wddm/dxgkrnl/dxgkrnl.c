#include "dxgkrnl.h"
#include <ntifs.h>
#include <reactos/rddm/rddm_private.h>
#define NDEBUG
#include <debug.h>

PDRIVER_OBJECT g_DxgkrnlDriverObject = NULL;
DRIVER_INITIALIZATION_DATA g_MiniportInitData;
BOOLEAN g_DxgkrnlInitialized = FALSE;
/* El miniport registrado habla el contrato RDDM (el nuestro) y no el de WDDM. */
static BOOLEAN g_MiniportIsRddm = TRUE;

/*
 * Miniport de Windows de verdad (E6.30). El RDDM propio no usa nada de
 * esto: su camino es el adaptador sintetico.
 */
PDRIVER_OBJECT g_MiniportDriverObject = NULL;
PVOID g_MiniportDeviceContext = NULL;
PDEVICE_OBJECT g_MiniportPdo = NULL;
PCM_RESOURCE_LIST g_MiniportResourceList = NULL;
ULONG g_MiniportResourceListLength = 0;
UNICODE_STRING g_MiniportRegistryPath;
static WCHAR g_MiniportRegistryPathBuffer[512];


/*
 * Version del DDI que el miniport anuncio y que dxgkrnl acepto (la
 * negociacion: 0 si no hay miniport registrado o el driver se descargo).
 * Las siguientes rebanadas la consultan para adaptar el ABI al miniport
 * (que reciba las estructuras de su generacion).
 */
ULONG g_MiniportDdiVersion = 0;

/*
 * Contrato con el que se registro el miniport (lo decide el export por el
 * que entro) y cuantos bytes entrego en su struct de inicializacion.
 */
DXGKRNL_INIT_CONTRACT g_MiniportInitContract = DxgkrnlInitContractWddm2x;
SIZE_T g_MiniportInitBytes = 0;

/*
 * Version de NDDI (el ABI del kernel) del kernel en el que este driver corre.
 * No se negocia con nadie: es la version de ABI con la que se compilo el
 * kernel, y por tanto la version de las estructuras (ETHREAD, EPROCESS,
 * IRP) que un driver que corre aqui espera encontrar.
 *
 * El valor NO es el de la compilacion de este driver: dxgkrnl se compila con
 * el nivel del SDK (0x06000000 en la variante 0x600) y el kernel de este arbol
 * es un NT 5.2 SP4 (0x05020400). La diferencia es exactamente el desajuste de
 * ABI que la negociacion de NDDI tiene que poder detectar, asi que el kernel
 * se lo dice en tiempo de ejecucion (RtlGetNtDdiVersion, en DriverEntry) y no
 * la macro de compilacion del driver.
 */
ULONG g_OsNddiVersion = 0;

/*
 * El contexto del miniport lo destruye el teardown mientras un present puede
 * estar copiando pixeles: este recurso serializa ambas cosas (ver
 * DXGKRNL_LOCKSTATE en dxgkrnl.h).
 */
ERESOURCE g_DxgkrnlMiniportLock;

/*
 * ExAcquireResourceExclusive exige tener deshabilitadas las APCs normales de
 * kernel (KeEnterCriticalRegion), pero debe mantenerse en PASSIVE_LEVEL (IRQL 0):
 * los DDIs de WDDM (CreateContext, CreateAllocation, Render, Present, etc.) y
 * el RM de nvlddmkm (osMapKernelSpace en 0x166fb8) comprueban KeGetCurrentIrql()
 * == PASSIVE_LEVEL y fallan con NV_ERR_GENERIC (0xffff) si se invocan a APC_LEVEL.
 */
VOID
DxgIntLockAcquire(
    _Inout_ PERESOURCE Resource,
    _Inout_ PDXGKRNL_LOCKSTATE LockState)
{
    LockState->OldIrql = KeGetCurrentIrql();
    KeEnterCriticalRegion();
    ExAcquireResourceExclusive(Resource, TRUE);
}

VOID
DxgIntLockRelease(
    _Inout_ PERESOURCE Resource,
    _In_ PDXGKRNL_LOCKSTATE LockState)
{
    UNREFERENCED_PARAMETER(LockState);
    ExReleaseResource(Resource);
    KeLeaveCriticalRegion();
}
PDEVICE_OBJECT g_DxgkrnlDeviceObject = NULL;
PDEVICE_OBJECT g_DxgkrnlAdapterPdo = NULL;
PDEVICE_OBJECT g_DxgkrnlAdapterFdo = NULL;
WCHAR g_DxgkrnlMiniportName[64] = {0};

static
NTSTATUS
DpiInitialize(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath,
    _In_ PDRIVER_INITIALIZATION_DATA DriverInitializationData);

static
BOOLEAN
DxgkIsRddmDdiVersion(
    _In_ ULONG Version);

static
VOID
DxgkCreateSyntheticAdapter(
    _In_ PDRIVER_INITIALIZATION_DATA PreviousInitData);

static
VOID
DxgkDestroySyntheticAdapter(
    _In_ BOOLEAN SameMiniport);

static
NTSTATUS
NTAPI
DxgkDispatchCreateClose(
    _In_ PDEVICE_OBJECT DeviceObject,
    _In_ PIRP Irp)
{
    Irp->IoStatus.Status = STATUS_SUCCESS;
    Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static
NTSTATUS
NTAPI
DxgkForwardIrp(
    _In_ PDEVICE_OBJECT DeviceObject,
    _In_ PIRP Irp)
{
    PDXGKRNL_FDO_EXTENSION Ext = (PDXGKRNL_FDO_EXTENSION)DeviceObject->DeviceExtension;
    PDEVICE_OBJECT Lower = NULL;

    if (Ext && Ext->LowerDevice)
    {
        Lower = Ext->LowerDevice;
    }
    else if (!g_MiniportIsRddm && g_MiniportPdo)
    {
        /* WDDM clasico: el FDO es del miniport, su DeviceExtension no es
           nuestra y no hay Ext. El lower es el PDO real del dispositivo. */
        Lower = g_MiniportPdo;
    }

    if (Lower)
    {
        IoSkipCurrentIrpStackLocation(Irp);
        return IoCallDriver(Lower, Irp);
    }

    Irp->IoStatus.Status = STATUS_SUCCESS;
    Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static
NTSTATUS
NTAPI
DxgkDispatchDeviceControl(
    _In_ PDEVICE_OBJECT DeviceObject,
    _In_ PIRP Irp)
{
    PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
    PDXGKRNL_FDO_EXTENSION Ext = (PDXGKRNL_FDO_EXTENSION)DeviceObject->DeviceExtension;

    if (DeviceObject == g_DxgkrnlDeviceObject &&
        Stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_VIDEO_DDI_FUNC_REGISTER)
    {
        PVOID Buffer = Irp->UserBuffer;
        ULONG Length = Stack->Parameters.DeviceIoControl.OutputBufferLength;

        if (!Buffer || Length < sizeof(PVOID))
        {
            Irp->IoStatus.Status = STATUS_BUFFER_TOO_SMALL;
            Irp->IoStatus.Information = 0;
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            return STATUS_BUFFER_TOO_SMALL;
        }

        /* El puntero a DpiInitialize es una direccion de kernel: solo un
         * llamante en modo kernel puede pedirlo, y el buffer tiene que
         * estar en memoria de kernel. */
        if (Irp->RequestorMode != KernelMode ||
            (ULONG_PTR)Buffer < (ULONG_PTR)MmHighestUserAddress)
        {
            Irp->IoStatus.Status = STATUS_INVALID_DEVICE_REQUEST;
            Irp->IoStatus.Information = 0;
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            return STATUS_INVALID_DEVICE_REQUEST;
        }

        *(PVOID *)Buffer = (PVOID)DpiInitialize;

        DPRINT1("DxgKrnl: IOCTL_VIDEO_DDI_FUNC_REGISTER -> DpiInitialize=%p\n", (PVOID)DpiInitialize);

        Irp->IoStatus.Status = STATUS_SUCCESS;
        Irp->IoStatus.Information = sizeof(PVOID);
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return STATUS_SUCCESS;
    }

    if (DeviceObject == g_DxgkrnlDeviceObject &&
        Stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_VIDEO_DDI_GET_SHADOW_PRIMARY)
    {
        PDXGKRNL_SHADOW_PRIMARY Shadow = Irp->UserBuffer;
        ULONG Length = Stack->Parameters.DeviceIoControl.OutputBufferLength;
        NTSTATUS ShadowStatus;

        if (!Shadow || Length < sizeof(DXGKRNL_SHADOW_PRIMARY) ||
            Irp->RequestorMode != KernelMode ||
            (ULONG_PTR)Shadow < (ULONG_PTR)MmHighestUserAddress)
        {
            ShadowStatus = STATUS_INVALID_DEVICE_REQUEST;
        }
        else
        {
            ShadowStatus = DxgkIntWvGetShadow(Shadow);
        }

        Irp->IoStatus.Status = ShadowStatus;
        Irp->IoStatus.Information = NT_SUCCESS(ShadowStatus) ? sizeof(DXGKRNL_SHADOW_PRIMARY) : 0;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return ShadowStatus;
    }

    if (DeviceObject == g_DxgkrnlDeviceObject &&
        Stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_VIDEO_DDI_GET_OS_NDDI_VERSION)
    {
        PULONG Version = Irp->UserBuffer;
        ULONG Length = Stack->Parameters.DeviceIoControl.OutputBufferLength;

        if (!Version || Length < sizeof(ULONG))
        {
            Irp->IoStatus.Status = STATUS_BUFFER_TOO_SMALL;
            Irp->IoStatus.Information = 0;
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            return STATUS_BUFFER_TOO_SMALL;
        }

        /* El mismo contrato que el resto de los IOCTL privados: memoria de
           kernel y llamante en modo kernel. */
        if (Irp->RequestorMode != KernelMode ||
            (ULONG_PTR)Version < (ULONG_PTR)MmHighestUserAddress)
        {
            Irp->IoStatus.Status = STATUS_INVALID_DEVICE_REQUEST;
            Irp->IoStatus.Information = 0;
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            return STATUS_INVALID_DEVICE_REQUEST;
        }

        *Version = DxgkrnlGetOsNddiVersion();

        Irp->IoStatus.Status = STATUS_SUCCESS;
        Irp->IoStatus.Information = sizeof(ULONG);
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return STATUS_SUCCESS;
    }

    if (DeviceObject == g_DxgkrnlDeviceObject &&
        Stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_VIDEO_DDI_FUNC_GET_INTERFACE)
    {
        PDXGKRNL_WIN32K_INTERFACE_REQUEST Request = Irp->UserBuffer;
        ULONG Length = Stack->Parameters.DeviceIoControl.OutputBufferLength;

        if (!Request || Length < sizeof(DXGKRNL_WIN32K_INTERFACE_REQUEST))
        {
            Irp->IoStatus.Status = STATUS_BUFFER_TOO_SMALL;
            Irp->IoStatus.Information = 0;
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            return STATUS_BUFFER_TOO_SMALL;
        }

        /*
         * La tabla contiene direcciones de kernel: solo un llamante en modo
         * kernel puede pedirla, y el buffer tiene que estar en memoria de
         * kernel, o un proceso podria escribir en cualquier direccion.
         */
        if (Irp->RequestorMode != KernelMode ||
            (ULONG_PTR)Request < (ULONG_PTR)MmHighestUserAddress)
        {
            Irp->IoStatus.Status = STATUS_INVALID_DEVICE_REQUEST;
            Irp->IoStatus.Information = 0;
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            return STATUS_INVALID_DEVICE_REQUEST;
        }

        if (Request->Size != sizeof(DXGKRNL_WIN32K_INTERFACE_REQUEST))
        {
            Irp->IoStatus.Status = STATUS_INVALID_PARAMETER;
            Irp->IoStatus.Information = 0;
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            return STATUS_INVALID_PARAMETER;
        }

        DxgkrnlFillWin32kInterface(&Request->Interface);

        DPRINT1("DxgKrnl: IOCTL_VIDEO_DDI_FUNC_GET_INTERFACE -> tabla win32k entregada\n");

        Irp->IoStatus.Status = STATUS_SUCCESS;
        Irp->IoStatus.Information = sizeof(DXGKRNL_WIN32K_INTERFACE_REQUEST);
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return STATUS_SUCCESS;
    }

    /*
     * El compositor (R4b): se registra con los dos eventos del handover y
     * se desregistra cuando se va. El buffer es METHOD_BUFFERED, asi que el
     * I/O manager lo deja en memoria de kernel.
     */
    if (DeviceObject == g_DxgkrnlDeviceObject &&
        (Stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_DXGKRNL_COMPOSITOR_REGISTER ||
         Stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_DXGKRNL_COMPOSITOR_UNREGISTER))
    {
        NTSTATUS Status;

        DPRINT1("DxgKrnl: IOCTL del compositor 0x%lx\n",
                Stack->Parameters.DeviceIoControl.IoControlCode);

        if (Stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_DXGKRNL_COMPOSITOR_REGISTER)
        {
            /*
             * El IOCTL es METHOD_BUFFERED: el payload esta en el buffer del
             * sistema, no en UserBuffer (que es el buffer de salida del
             * llamante, y aqui no hay ninguno).
             */
            PDXGKRNL_COMPOSITOR_REGISTRATION Registration =
                (PDXGKRNL_COMPOSITOR_REGISTRATION)Irp->AssociatedIrp.SystemBuffer;
            ULONG Length = Stack->Parameters.DeviceIoControl.InputBufferLength;

            if (!Registration || Length < sizeof(DXGKRNL_COMPOSITOR_REGISTRATION))
            {
                DPRINT1("DxgKrnl: registro del compositor con un buffer de %lu bytes\n",
                        Length);
                Irp->IoStatus.Status = STATUS_BUFFER_TOO_SMALL;
                Irp->IoStatus.Information = 0;
                IoCompleteRequest(Irp, IO_NO_INCREMENT);
                return STATUS_BUFFER_TOO_SMALL;
            }

            Status = DxgIntCompositorRegister(Registration);
        }
        else
        {
            Status = DxgIntCompositorUnregister();
        }

        Irp->IoStatus.Status = Status;
        Irp->IoStatus.Information = 0;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return Status;
    }

    /* Sin lower ni miniport no hay nada que atender: no fingir SUCCESS */
    if (Ext && Ext->LowerDevice)
        return DxgkForwardIrp(DeviceObject, Irp);
    Irp->IoStatus.Status = STATUS_INVALID_DEVICE_REQUEST;
    Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return STATUS_INVALID_DEVICE_REQUEST;
}

/*
 * DxgkIntMiniportContext: el contexto que se le pasa al miniport en su
 * StartDevice.
 *
 * En el contrato RDDM (display-only) el contexto lo devuelve el propio
 * miniport en su AddDevice, asi que dxgkrnl lo tiene guardado.
 *
 * En el contrato WDDM clasico el AddDevice es el de WDM: el miniport crea
 * su FDO y se guarda su contexto en su DriverExtension, sin devolverlo.
 * Ahi lo que se le pasa al StartDevice es el contexto del propio miniport,
 * que es NULL para dxgkrnl: el miniport usa el suyo.
 */
static
PVOID
DxgkIntMiniportContext(
    _In_opt_ PDXGKRNL_FDO_EXTENSION Ext)
{
    if (g_MiniportIsRddm)
        return Ext ? Ext->MiniportDeviceContext : NULL;

    /* WDDM clasico: el contexto lo devolvio el miniport en su AddDevice. */
    return g_MiniportDeviceContext;
}

static
NTSTATUS
NTAPI
DxgkStartDevice(
    _In_ PDEVICE_OBJECT DeviceObject)
{
    PDXGKRNL_FDO_EXTENSION Ext = (PDXGKRNL_FDO_EXTENSION)DeviceObject->DeviceExtension;
    ULONG Sources = 1, Children = 1;
    NTSTATUS Status = STATUS_SUCCESS;

    if (g_MiniportInitData.DxgkDdiStartDevice &&
        (g_MiniportIsRddm ? (Ext && Ext->MiniportDeviceContext) : TRUE))
    {
        DXGK_START_INFO StartInfo;
        DXGKRNL_INTERFACE DxgkInterface;
        RtlZeroMemory(&StartInfo, sizeof(StartInfo));
        RtlZeroMemory(&DxgkInterface, sizeof(DxgkInterface));
        /* La tabla de callbacks (DxgkCb*): el miniport la necesita para
           pedir el PDO, leer el espacio de configuracion del PCI y mapear sus
           BAR. Es la misma tabla para los dos contratos. */
        /*
         * El DeviceHandle que recibe el miniport es el FDO del adaptador
         * (el que creo dxgkrnl): con el el miniport puede asking por el PDO
         * y por los recursos a traves de los callbacks DxgkCb*.
         */
        DPRINT1("DxgKrnl: StartDevice: DeviceObject=%p pdo=%p\n",
                DeviceObject, g_MiniportPdo);
        DxgkIntBuildMiniportInterface(&DxgkInterface,
                                      (HANDLE)DeviceObject,
                                      g_MiniportDdiVersion);
        /* El miniport habilita las interrupciones de la GPU dentro de su
           arranque: desde aqui el ISR ya se las entrega. */
        if (!g_MiniportIsRddm)
        {
            DxgkIntProbeHardware("antes de StartDevice");
            DxgkIntNvLogPrepare();
            DxgkIntArmInterrupt(TRUE);
        }
        Status = g_MiniportInitData.DxgkDdiStartDevice(DxgkIntMiniportContext(Ext),
                                                       &StartInfo,
                                                       &DxgkInterface,
                                                       &Sources,
                                                       &Children);
        if (!NT_SUCCESS(Status))
        {
            DPRINT1("DxgKrnl: miniport StartDevice fallo 0x%lx, fallback 1x1\n", Status);
            /* Un miniport que no arranco no puede atender interrupciones. */
            if (!g_MiniportIsRddm)
            {
                DxgkIntDisconnectInterrupt();
                DxgkIntNvLogDump();
            }
            Sources = 1; Children = 1;
            Status = STATUS_SUCCESS;
        }
        else if (!g_MiniportIsRddm)
        {
            static const GUID GuidDisplayAdapter =
                { 0x5b45201d, 0xf2f2, 0x4f3b, { 0x85, 0xbb, 0x30, 0xff, 0x1f, 0x95, 0x35, 0x99 } };
            static const GUID GuidDisplayArrival =
                { 0x1ca05180, 0xa699, 0x450a, { 0x9a, 0x0c, 0xde, 0x4f, 0xbe, 0x3d, 0xdd, 0x89 } };

            DPRINT1("DxgKrnl: miniport StartDevice ok: %lu fuentes, %lu hijos\n",
                    Sources, Children);

            if (g_MiniportPdo)
            {
                UNICODE_STRING SymLink;
                NTSTATUS IfStatus;

                RtlInitEmptyUnicodeString(&SymLink, NULL, 0);
                IfStatus = IoRegisterDeviceInterface(g_MiniportPdo,
                                                     &GuidDisplayAdapter,
                                                     NULL,
                                                     &SymLink);
                if (NT_SUCCESS(IfStatus))
                {
                    IoSetDeviceInterfaceState(&SymLink, TRUE);
                    RtlFreeUnicodeString(&SymLink);
                }

                RtlInitEmptyUnicodeString(&SymLink, NULL, 0);
                IfStatus = IoRegisterDeviceInterface(g_MiniportPdo,
                                                     &GuidDisplayArrival,
                                                     NULL,
                                                     &SymLink);
                if (NT_SUCCESS(IfStatus))
                {
                    IoSetDeviceInterfaceState(&SymLink, TRUE);
                    RtlFreeUnicodeString(&SymLink);
                }
            }
            /* Las salidas del miniport y cual tiene monitor */
            DxgkIntSystemDisplayExperiment(DxgkIntMiniportContext(Ext), Children);
            /*
             * El estado de la salida (dxgprobe.c).
             *
             * El experimento C (programar la BIOS de video con INT 10h) NO
             * se programa: choca con el miniport. Con la BIOS a medio
             * fijar el modo, un temporizador de nvlddmkm se queda mas de
             * un segundo sondeando un registro y el kernel de depuracion
             * entra en el depurador ("DPC routine > 1 sec"), que en la
             * maquina real no se puede manejar.
             *
             * El experimento B si: son consultas de solo lectura
             * (DxgkDdiQueryAdapterInfo y
             * DxgkDdiGetStandardAllocationDriverData), no tocan el estado
             * del miniport y dan el dato que falta para crear la
             * superficie primaria.
             */
            DxgkIntProbeHardware("tras StartDevice");
            DxgkIntProbeSchedule();

            /*
             * Camino B, primer paso: un VidPn de un camino hacia la salida
             * con monitor y el commit, todavia sin superficie primaria
             * (dxgwvidpn.c). El registro del miniport dice despues que
             * hizo con ello.
             */
            if (g_DxgkConnectedTarget)
            {
                DxgkIntWvScheduleModeset(DxgkIntMiniportContext(Ext),
                                         g_DxgkConnectedTarget, 1024, 768);
            }
            else
            {
                DPRINT1("DxgKrnl: ninguna salida tiene monitor: no se fija modo\n");
            }
        }
    }
    else
    {
        /* Fallback display-only 1x1 sin miniport (QEMU std VGA es XDDM) */
        DPRINT1("DxgKrnl: StartDevice fallback 1x1 VidPn\n");
    }

    if (Ext)
    {
        Ext->NumberOfVideoPresentSources = Sources;
        Ext->NumberOfChildren = Children;
        Ext->Started = TRUE;
    }

    return Status;
}

/* El START vuelve del bus: se despierta al que lo bajo, que lo completa. */
static
NTSTATUS
NTAPI
DxgkStartCompletion(
    _In_ PDEVICE_OBJECT DeviceObject,
    _In_ PIRP Irp,
    _In_opt_ PVOID Context)
{
    UNREFERENCED_PARAMETER(DeviceObject);

    if (Irp->PendingReturned)
        KeSetEvent((PKEVENT)Context, IO_NO_INCREMENT, FALSE);

    return STATUS_MORE_PROCESSING_REQUIRED;
}

static
NTSTATUS
NTAPI
DxgkDispatchPnp(
    _In_ PDEVICE_OBJECT DeviceObject,
    _In_ PIRP Irp)
{
    PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
    PDXGKRNL_FDO_EXTENSION Ext = (PDXGKRNL_FDO_EXTENSION)DeviceObject->DeviceExtension;
    DXGKRNL_LOCKSTATE LockState;
    NTSTATUS Status;

    /*
     * El FDO del adaptador lo crea dxgkrnl en los dos contratos, asi que
     * su DeviceExtension es siempre la nuestra.
     */

    switch (Stack->MinorFunction)
    {
        case IRP_MN_START_DEVICE:
            DPRINT1("DxgKrnl: PnP START_DEVICE\n");
            /*
             * El START se baja primero y el miniport arranca a la vuelta,
             * como manda WDM: es el bus el que habilita el espacio de
             * memoria y de E/S del dispositivo y su ROM de expansion (la
             * VBIOS). Si el miniport arranca antes, toca un hardware que
             * todavia no decodifica sus BAR. En el camino WDDM clasico no
             * hay extension nuestra: el lower es el PDO real.
             */
            {
                PDEVICE_OBJECT Lower = (Ext && Ext->LowerDevice) ? Ext->LowerDevice :
                                       (!Ext ? g_MiniportPdo : NULL);

                if (Lower)
                {
                    KEVENT Event;

                    KeInitializeEvent(&Event, NotificationEvent, FALSE);
                    IoCopyCurrentIrpStackLocationToNext(Irp);
                    IoSetCompletionRoutine(Irp, DxgkStartCompletion, &Event,
                                           TRUE, TRUE, TRUE);
                    Status = IoCallDriver(Lower, Irp);
                    if (Status == STATUS_PENDING)
                    {
                        KeWaitForSingleObject(&Event, Executive, KernelMode,
                                              FALSE, NULL);
                        Status = Irp->IoStatus.Status;
                    }
                    DPRINT1("DxgKrnl: el bus arranco el dispositivo: 0x%lx\n",
                            (ULONG)Status);
                    if (!NT_SUCCESS(Status))
                    {
                        IoCompleteRequest(Irp, IO_NO_INCREMENT);
                        return Status;
                    }
                }
            }
            /* La interrupcion se conecta antes de arrancar el miniport, con
               los recursos traducidos de este IRP. Si no se puede conectar
               el miniport arranca igual: el log dice por que. */
            if (!DxgkMiniportIsRddm())
            {
                DxgkIntConnectInterrupt(
                    Stack->Parameters.StartDevice.AllocatedResourcesTranslated);
            }
            Status = DxgkStartDevice(DeviceObject);
            Irp->IoStatus.Status = Status;
            Irp->IoStatus.Information = 0;
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            return Status;

        case IRP_MN_REMOVE_DEVICE:
            DPRINT1("DxgKrnl: PnP REMOVE_DEVICE\n");
            DxgkIntDisconnectInterrupt();
            if (Ext)
            {
                if (Ext->Started && DxgkMiniportIsRddm() &&
                    g_MiniportInitData.DxgkDdiStopDevice && Ext->MiniportDeviceContext)
                {
                    g_MiniportInitData.DxgkDdiStopDevice(Ext->MiniportDeviceContext);
                }
                if (DxgkMiniportIsRddm() &&
                    g_MiniportInitData.DxgkDdiRemoveDevice && Ext->MiniportDeviceContext)
                {
                    DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
                    g_MiniportInitData.DxgkDdiRemoveDevice(Ext->MiniportDeviceContext);
                    DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
                    Ext->MiniportDeviceContext = NULL;
                }
                Ext->Started = FALSE;
            }
            Irp->IoStatus.Status = STATUS_SUCCESS;
            Irp->IoStatus.Information = 0;
            if (Ext && Ext->LowerDevice)
            {
                PDEVICE_OBJECT Lower = Ext->LowerDevice;
                IoSkipCurrentIrpStackLocation(Irp);
                Status = IoCallDriver(Lower, Irp);
                IoDetachDevice(Lower);
                IoDeleteDevice(DeviceObject);
                return Status;
            }
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            IoDeleteDevice(DeviceObject);
            return STATUS_SUCCESS;

        default:
            DPRINT1("DxgKrnl: PnP Minor=%u forward (tipo %d) en device %p\n",
                    Stack->MinorFunction,
                    (Stack->MinorFunction == IRP_MN_QUERY_DEVICE_RELATIONS) ?
                        (int)Stack->Parameters.QueryDeviceRelations.Type : -1,
                    DeviceObject);
            return DxgkForwardIrp(DeviceObject, Irp);
    }
}

static
NTSTATUS
NTAPI
DxgkDispatchPower(
    _In_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp)
{
    PDXGKRNL_FDO_EXTENSION Ext = (PDXGKRNL_FDO_EXTENSION)DeviceObject->DeviceExtension;

    PoStartNextPowerIrp(Irp);

    if (DeviceObject != g_DxgkrnlDeviceObject && Ext && Ext->LowerDevice)
    {
        IoSkipCurrentIrpStackLocation(Irp);
        return PoCallDriver(Ext->LowerDevice, Irp);
    }

    Irp->IoStatus.Status = STATUS_SUCCESS;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static
VOID
NTAPI
DxgkDriverUnload(
    _In_ PDRIVER_OBJECT DriverObject)
{
    UNICODE_STRING SymbolicLinkName = RTL_CONSTANT_STRING(L"\\DosDevices\\DxgKrnl");
    ULONG Index;

    DPRINT1("DxgKrnl: Unload\n");

    /* No se llama a StopDevice/RemoveDevice del miniport: al descargar
       dxgkrnl no hay forma de saber si el miniport sigue cargado y sus
       punteros DDI podrian estar colgando. */
    if (g_DxgkrnlAdapterFdo)
        DxgkDestroySyntheticAdapter(FALSE);

    if (g_DxgkrnlDeviceObject)
    {
        IoDeleteSymbolicLink(&SymbolicLinkName);
        IoDeleteDevice(g_DxgkrnlDeviceObject);
        g_DxgkrnlDeviceObject = NULL;
    }

    /*
     * Los buffers de las fuentes y los recursos se sueltan aqui: si el
     * driver se descarga con adaptadores vivos, sus buffers se quedan en el
     * pool para siempre.
     */
    for (Index = 0; Index < DXGKRNL_MAX_ADAPTERS; Index++)
    {
        DxgIntVidPnFreeSourceBuffers(&DxgAdapters[Index]);
        ExDeleteResourceLite(&DxgAdapters[Index].Lock);
    }
    ExDeleteResourceLite(&g_DxgkrnlMiniportLock);

    g_DxgkrnlDriverObject = NULL;
    g_DxgkrnlInitialized = FALSE;
    g_MiniportDdiVersion = 0;
    g_MiniportInitContract = DxgkrnlInitContractWddm2x;
    g_MiniportInitBytes = 0;
    RtlZeroMemory(&g_MiniportInitData, sizeof(g_MiniportInitData));
}

/*
 * El tamano del layout del WDK de la generacion que anuncia el miniport. El
 * WDK solo anade miembros al final de DRIVER_INITIALIZATION_DATA, asi que el
 * tamano de cada generacion es una constante: es lo que dice el miniport
 * cuando pone Version = DXGKDDI_INTERFACE_VERSION.
 *
 * MEDIDO sobre el KMD de NVIDIA 365.19 del arbol: el miniport rellena
 * Version + 88 DDI y hace memset de 0x164 bytes (356), que es exactamente
 * DXGK_INIT_SIZE_WDDM1_3 para la version 0x4002 que anuncia.
 */
static
SIZE_T
DxgkrnlInitLayoutSize(
    _In_ ULONG Version)
{
    if (Version >= DXGKDDI_INTERFACE_VERSION_WDDM2_3)
        return DXGK_INIT_SIZE_WDDM2_3;
    if (Version >= DXGKDDI_INTERFACE_VERSION_WDDM2_2)
        return DXGK_INIT_SIZE_WDDM2_2;
    if (Version >= DXGKDDI_INTERFACE_VERSION_WDDM2_1)
        return DXGK_INIT_SIZE_WDDM2_1;
    if (Version >= DXGKDDI_INTERFACE_VERSION_WDDM2_0)
        return DXGK_INIT_SIZE_WDDM2_0;
    if (Version >= DXGKDDI_INTERFACE_VERSION_WDDM1_3)
        return DXGK_INIT_SIZE_WDDM1_3;
    if (Version >= DXGKDDI_INTERFACE_VERSION_WIN8)
        return DXGK_INIT_SIZE_WIN8;
    if (Version >= DXGKDDI_INTERFACE_VERSION_WIN7)
        return DXGK_INIT_SIZE_WIN7;
    return DXGK_INIT_SIZE_WDDM1_0;
}

/*
 * Copia la tabla de DDI que entrego el miniport, campo a campo.
 *
 * El offset de cada campo es el del layout del WDK (los C_ASSERT de
 * dxgkrnlinit.h lo comprueban contra la struct del SDK), y solo se copian
 * los campos que caben en Bytes: asi no se lee nunca mas alla de lo que el
 * miniport entrego. Los que no caben se quedan en NULL, que es como se
 * expresa "este miniport no trae esta DDI".
 */
#define DXGK_INIT_COPY_FIELD(Field) \
    do { \
        if (FIELD_OFFSET(DXGK_INITIALIZE_DATA, Field) + \
            sizeof(g_MiniportInitData.Field) <= Bytes) \
        { \
            RtlCopyMemory(&g_MiniportInitData.Field, \
                          (PUCHAR)InitData + FIELD_OFFSET(DXGK_INITIALIZE_DATA, Field), \
                          sizeof(g_MiniportInitData.Field)); \
        } \
    } while (0)

static
VOID
DxgkrnlCopyInitData(
    _In_ PVOID InitData,
    _In_ SIZE_T Bytes,
    _In_ DXGKRNL_INIT_CONTRACT Contract)
{
    RtlZeroMemory(&g_MiniportInitData, sizeof(g_MiniportInitData));

    DXGK_INIT_COPY_FIELD(Version);
    DXGK_INIT_COPY_FIELD(DxgkDdiAddDevice);
    DXGK_INIT_COPY_FIELD(DxgkDdiStartDevice);
    DXGK_INIT_COPY_FIELD(DxgkDdiStopDevice);
    DXGK_INIT_COPY_FIELD(DxgkDdiRemoveDevice);
    DXGK_INIT_COPY_FIELD(DxgkDdiDispatchIoRequest);
    DXGK_INIT_COPY_FIELD(DxgkDdiInterruptRoutine);
    DXGK_INIT_COPY_FIELD(DxgkDdiDpcRoutine);
    DXGK_INIT_COPY_FIELD(DxgkDdiQueryChildRelations);
    DXGK_INIT_COPY_FIELD(DxgkDdiQueryChildStatus);
    DXGK_INIT_COPY_FIELD(DxgkDdiQueryDeviceDescriptor);
    DXGK_INIT_COPY_FIELD(DxgkDdiSetPowerState);
    DXGK_INIT_COPY_FIELD(DxgkDdiNotifyAcpiEvent);
    DXGK_INIT_COPY_FIELD(DxgkDdiResetDevice);
    DXGK_INIT_COPY_FIELD(DxgkDdiUnload);
    DXGK_INIT_COPY_FIELD(DxgkDdiQueryInterface);
    DXGK_INIT_COPY_FIELD(DxgkDdiControlEtwLogging);
    DXGK_INIT_COPY_FIELD(DxgkDdiQueryAdapterInfo);
    DXGK_INIT_COPY_FIELD(DxgkDdiCreateDevice);
    DXGK_INIT_COPY_FIELD(DxgkDdiCreateAllocation);
    DXGK_INIT_COPY_FIELD(DxgkDdiDestroyAllocation);
    DXGK_INIT_COPY_FIELD(DxgkDdiDescribeAllocation);
    DXGK_INIT_COPY_FIELD(DxgkDdiGetStandardAllocationDriverData);
    DXGK_INIT_COPY_FIELD(DxgkDdiAcquireSwizzlingRange);
    DXGK_INIT_COPY_FIELD(DxgkDdiReleaseSwizzlingRange);
    DXGK_INIT_COPY_FIELD(DxgkDdiPatch);
    DXGK_INIT_COPY_FIELD(DxgkDdiSubmitCommand);
    DXGK_INIT_COPY_FIELD(DxgkDdiPreemptCommand);
    DXGK_INIT_COPY_FIELD(DxgkDdiBuildPagingBuffer);
    DXGK_INIT_COPY_FIELD(DxgkDdiSetPalette);
    DXGK_INIT_COPY_FIELD(DxgkDdiSetPointerPosition);
    DXGK_INIT_COPY_FIELD(DxgkDdiSetPointerShape);
    DXGK_INIT_COPY_FIELD(DxgkDdiResetFromTimeout);
    DXGK_INIT_COPY_FIELD(DxgkDdiRestartFromTimeout);
    DXGK_INIT_COPY_FIELD(DxgkDdiEscape);
    DXGK_INIT_COPY_FIELD(DxgkDdiCollectDbgInfo);
    DXGK_INIT_COPY_FIELD(DxgkDdiQueryCurrentFence);
    DXGK_INIT_COPY_FIELD(DxgkDdiIsSupportedVidPn);
    DXGK_INIT_COPY_FIELD(DxgkDdiRecommendFunctionalVidPn);
    DXGK_INIT_COPY_FIELD(DxgkDdiEnumVidPnCofuncModality);
    DXGK_INIT_COPY_FIELD(DxgkDdiSetVidPnSourceAddress);
    DXGK_INIT_COPY_FIELD(DxgkDdiSetVidPnSourceVisibility);
    DXGK_INIT_COPY_FIELD(DxgkDdiCommitVidPn);
    DXGK_INIT_COPY_FIELD(DxgkDdiUpdateActiveVidPnPresentPath);
    DXGK_INIT_COPY_FIELD(DxgkDdiRecommendMonitorModes);
    DXGK_INIT_COPY_FIELD(DxgkDdiRecommendVidPnTopology);
    DXGK_INIT_COPY_FIELD(DxgkDdiGetScanLine);
    DXGK_INIT_COPY_FIELD(DxgkDdiStopCapture);
    DXGK_INIT_COPY_FIELD(DxgkDdiControlInterrupt);
    DXGK_INIT_COPY_FIELD(DxgkDdiCreateOverlay);
    DXGK_INIT_COPY_FIELD(DxgkDdiDestroyDevice);
    DXGK_INIT_COPY_FIELD(DxgkDdiOpenAllocation);
    DXGK_INIT_COPY_FIELD(DxgkDdiCloseAllocation);
    DXGK_INIT_COPY_FIELD(DxgkDdiRender);
    DXGK_INIT_COPY_FIELD(DxgkDdiPresent);
    DXGK_INIT_COPY_FIELD(DxgkDdiUpdateOverlay);
    DXGK_INIT_COPY_FIELD(DxgkDdiFlipOverlay);
    DXGK_INIT_COPY_FIELD(DxgkDdiDestroyOverlay);
    DXGK_INIT_COPY_FIELD(DxgkDdiCreateContext);
    DXGK_INIT_COPY_FIELD(DxgkDdiDestroyContext);
    DXGK_INIT_COPY_FIELD(DxgkDdiLinkDevice);
    DXGK_INIT_COPY_FIELD(DxgkDdiSetDisplayPrivateDriverFormat);
    DXGK_INIT_COPY_FIELD(DxgkDdiDescribePageTable);
    DXGK_INIT_COPY_FIELD(DxgkDdiUpdatePageTable);
    DXGK_INIT_COPY_FIELD(DxgkDdiUpdatePageDirectory);
    DXGK_INIT_COPY_FIELD(DxgkDdiMovePageDirectory);
    DXGK_INIT_COPY_FIELD(DxgkDdiSubmitRender);
    DXGK_INIT_COPY_FIELD(DxgkDdiCreateAllocation2);
    DXGK_INIT_COPY_FIELD(DxgkDdiRenderKm);
    DXGK_INIT_COPY_FIELD(Reserved);
    DXGK_INIT_COPY_FIELD(DxgkDdiQueryVidPnHWCapability);
    DXGK_INIT_COPY_FIELD(DxgkDdiSetPowerComponentFState);
    DXGK_INIT_COPY_FIELD(DxgkDdiQueryDependentEngineGroup);
    DXGK_INIT_COPY_FIELD(DxgkDdiQueryEngineStatus);
    DXGK_INIT_COPY_FIELD(DxgkDdiResetEngine);
    DXGK_INIT_COPY_FIELD(DxgkDdiStopDeviceAndReleasePostDisplayOwnership);
    DXGK_INIT_COPY_FIELD(DxgkDdiSystemDisplayEnable);
    DXGK_INIT_COPY_FIELD(DxgkDdiSystemDisplayWrite);
    DXGK_INIT_COPY_FIELD(DxgkDdiCancelCommand);
    DXGK_INIT_COPY_FIELD(DxgkDdiGetChildContainerId);
    DXGK_INIT_COPY_FIELD(DxgkDdiPowerRuntimeControlRequest);
    DXGK_INIT_COPY_FIELD(DxgkDdiSetVidPnSourceAddressWithMultiPlaneOverlay);
    DXGK_INIT_COPY_FIELD(DxgkDdiNotifySurpriseRemoval);
    DXGK_INIT_COPY_FIELD(DxgkDdiGetNodeMetadata);
    DXGK_INIT_COPY_FIELD(DxgkDdiSetPowerPState);
    DXGK_INIT_COPY_FIELD(DxgkDdiControlInterrupt2);
    DXGK_INIT_COPY_FIELD(DxgkDdiCheckMultiPlaneOverlaySupport);
    DXGK_INIT_COPY_FIELD(DxgkDdiCalibrateGpuClock);
    DXGK_INIT_COPY_FIELD(DxgkDdiFormatHistoryBuffer);

    /*
     * Los tres ultimos campos del SDK son la extension de ReactOS (la
     * presentacion display-only con modelo de buffers). Viven despues del
     * layout WDDM 1.3, asi que solo se copian si el miniport entrego una
     * struct mas larga que eso.
     */
    if (FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiPresentDisplayOnly) +
        sizeof(g_MiniportInitData.DxgkDdiPresentDisplayOnly) <= Bytes)
    {
        RtlCopyMemory(&g_MiniportInitData.DxgkDdiPresentDisplayOnly,
                      (PUCHAR)InitData + FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiPresentDisplayOnly),
                      sizeof(g_MiniportInitData.DxgkDdiPresentDisplayOnly));
        RtlCopyMemory(&g_MiniportInitData.DxgkDdiQueryDisplayConfig,
                      (PUCHAR)InitData + FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiQueryDisplayConfig),
                      sizeof(g_MiniportInitData.DxgkDdiQueryDisplayConfig));
        RtlCopyMemory(&g_MiniportInitData.DxgkDdiPresentSurface,
                      (PUCHAR)InitData + FIELD_OFFSET(DRIVER_INITIALIZATION_DATA, DxgkDdiPresentSurface),
                      sizeof(g_MiniportInitData.DxgkDdiPresentSurface));
    }

    /*
     * El contrato WDDM 1.x no tiene el modelo de "device grafico con
     * contexto" de WDDM 2.0: no hay CreateDevice, ni CreateContext, ni
     * Render/Present de superficie, ni OpenAllocation/CloseAllocation. Los
     * slots existen en el layout del WDK (su offset es parte del contrato y
     * lo rellena el miniport de NVIDIA), pero en este contrato no se usan:
     * se ponen a NULL para que ningun camino pueda invocarlas, y el puente
     * usa el equivalente de WDDM 1.x (el handle del adaptador).
     */
    if (Contract == DxgkrnlInitContractWddm1x)
    {
        g_MiniportInitData.DxgkDdiCreateDevice = NULL;
        g_MiniportInitData.DxgkDdiDestroyDevice = NULL;
        g_MiniportInitData.DxgkDdiCreateContext = NULL;
        g_MiniportInitData.DxgkDdiDestroyContext = NULL;
        g_MiniportInitData.DxgkDdiRender = NULL;
        g_MiniportInitData.DxgkDdiPresent = NULL;
        g_MiniportInitData.DxgkDdiOpenAllocation = NULL;
        g_MiniportInitData.DxgkDdiCloseAllocation = NULL;
    }
}

#undef DXGK_INIT_COPY_FIELD

/*
 * DxgkInitializeCore: cuerpo comun de los dos entry points. Lo unico que
 * cambia entre ellos es el CONTRATO: el export por el que entra el miniport
 * decide el layout de la struct de inicializacion y que DDI forman parte del
 * contrato. El numero de version NO decide el layout: solo dice cuantos
 * bytes entrego el miniport.
 */
static
NTSTATUS
DxgkInitializeCore(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath,
    _In_ PVOID DriverInitializationData,
    _In_ DXGKRNL_INIT_CONTRACT Contract)
{
    DRIVER_INITIALIZATION_DATA PreviousInitData;
    ULONG Version;
    SIZE_T Bytes;
    BOOLEAN IsRddmMiniport;

    if (!DriverObject || !DriverInitializationData)
        return STATUS_INVALID_PARAMETER;

    /* La Version va en el offset 0 de los dos layouts (WDK). */
    Version = *(PULONG)DriverInitializationData;

    /* Negociacion de DDI: se aceptan WDDM 1.0 (0x1000) y todas las
       generaciones posteriores; por debajo del minimo se rechaza. */
    if (Version < DXGKDDI_INTERFACE_VERSION_WDDM1_0)
    {
        DPRINT1("DxgKrnl: miniport version 0x%lx no soportada (minimo admitido 0x%lx)\n",
                Version,
                (ULONG)DXGKDDI_INTERFACE_VERSION_WDDM1_0);
        return STATUS_NOT_SUPPORTED;
    }

    /*
     * Cuantos bytes entrego el miniport: el tamano del layout del WDK de la
     * generacion que anuncia, acotado por el tamano del contrato. El
     * contrato WDDM 1.x no llega mas alla del layout WDDM 1.3; el WDDM 2.x
     * llega hasta donde llegue el SDK de este arbol.
     */
    Bytes = DxgkrnlInitLayoutSize(Version);
    if (Contract == DxgkrnlInitContractWddm1x)
    {
        if (Bytes > DXGK_WDDM1X_INIT_SIZE)
            Bytes = DXGK_WDDM1X_INIT_SIZE;
    }
    else
    {
        /*
         * El miniport que entra por DpiInitialize entrega una struct
         * DRIVER_INITIALIZATION_DATA COMPLETA (la del SDK de este arbol,
         * con las tres extensiones de ReactOS al final).  No se puede
         * recortar por la version que anuncia: el miniport display-only de
         * ReactOS anuncia 0x1010 (WDDM 1.0) y aun asi entrega las tres
         * extensiones, que son las que le permiten publicar su display
         * (DxgkDdiQueryDisplayConfig) y presentar
         * (DxgkDdiPresentDisplayOnly, DxgkDdiPresentSurface).
         *
         * Sin esto, el miniport display-only se registraba sin sus
         * extensiones y el kernel decia "el miniport no publico su display
         * (0xc000009d)": las diez suites del driver dxgkrnl se caian.
         */
        Bytes = sizeof(DRIVER_INITIALIZATION_DATA);
    }

    DPRINT1("DxgKrnl: %s Version=0x%lx AddDevice=%p StartDevice=%p\n",
           (Contract == DxgkrnlInitContractWddm1x) ? "DxgkInitialize" : "DpiInitialize",
           Version,
           (Bytes >= FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiAddDevice) + sizeof(PVOID)) ?
               *(PVOID *)((PUCHAR)DriverInitializationData + FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiAddDevice)) : NULL,
           (Bytes >= FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiStartDevice) + sizeof(PVOID)) ?
               *(PVOID *)((PUCHAR)DriverInitializationData + FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiStartDevice)) : NULL);

    /*
     * AddDevice y StartDevice tienen que venir: sin ellos el miniport no se
     * puede ni anexar al PDO real ni arrancar. Se comprueba ANTES de tocar
     * la tabla global, para que un registro invalido no deje a medias la
     * tabla del miniport anterior.
     */
    if (!*(PVOID *)((PUCHAR)DriverInitializationData + FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiAddDevice)) ||
        !*(PVOID *)((PUCHAR)DriverInitializationData + FIELD_OFFSET(DXGK_INITIALIZE_DATA, DxgkDdiStartDevice)))
    {
        DPRINT1("DxgKrnl: miniport sin AddDevice/StartDevice\n");
        return STATUS_INVALID_PARAMETER;
    }

    /* El miniport RDDM propio es el que entra por DpiInitialize con una
       version anterior a WIN7; el resto de los que entran por ahi son
       miniport de Windows de verdad. */
    IsRddmMiniport = (Contract == DxgkrnlInitContractWddm2x) &&
                      DxgkIsRddmDdiVersion(Version);

    /* La otra mitad del handshake: la version de NDDI (el ABI del kernel)
       que ve este miniport. No se negocia ni se puede adaptar aqui: es la del
       kernel que esta corriendo, y el miniport solo puede leerla. dxgkrnl ya
       la tiene publicada (g_OsNddiVersion), pero el handshake no tiene sitio
       para entregarsela: DRIVER_INITIALIZATION_DATA es de entrada (lo rellena
       el miniport) y DXGKRNL_INTERFACE, la tabla que si va de dxgkrnl al
       miniport, solo llega a StartDevice y su campo Version es el del DDI, no
       el del NDDI. El hueco queda documentado en docs/nt6/NDDI-NEGOCIACION.md:
       Windows lo resuelve con DRIVER_OBJECT.TargetDdiVersion, que ReactOS no
       tiene. Mientras tanto el miniport (u otro driver) la obtiene por
       IOCTL_VIDEO_DDI_GET_OS_NDDI_VERSION, y aqui se registra en el log la
       pareja completa de la negociacion. */
    DPRINT1("DxgKrnl: handshake: miniport DDI 0x%lx sobre kernel NDDI 0x%lx\n",
            Version,
            DxgkrnlGetOsNddiVersion());

    /* El contrato que se esta negociando: el export por el que entro el
       miniport, la version que anuncia y el layout que se esta parseando.
       Es la evidencia que necesita el resto del proyecto (plan NT6, 3.2). */
    DPRINT1("DxgKrnl: handshake: contrato %s, version DDI 0x%lx, layout %s (%lu bytes entregados, %lu leidos)\n",
            (Contract == DxgkrnlInitContractWddm1x) ? "WDDM 1.x (DxgkInitialize)" : "WDDM 2.x (DpiInitialize)",
            Version,
            (Contract == DxgkrnlInitContractWddm1x) ? "DXGK_INITIALIZE_DATA" : "DRIVER_INITIALIZATION_DATA",
            (ULONG)DxgkrnlInitLayoutSize(Version),
            (ULONG)Bytes);

    if (Contract == DxgkrnlInitContractWddm1x)
    {
        DPRINT1("DxgKrnl: miniport WDDM 1.x: sin DxgkDdiCreateDevice, sin CreateContext/DestroyContext,\n");
        DPRINT1("DxgKrnl: miniport WDDM 1.x: sin Render/Present de superficie, sin OpenAllocation/CloseAllocation\n");
    }

    /* La version negociada se publica ANTES de copiar los punteros: es un
       ULONG alineado, asi que la escritura es atomica y un lector concurrente
       (el teardown, que la pone a 0) no ve nunca una version anterior a la
       ultima negociacion. El par (version, tabla) NO es atomico: la copia
       de abajo no lo es y DpiInitialize no toma
       g_DxgkrnlMiniportLock (que si toman los consumidores del DDI para
       llamar al miniport), asi que un lector puede ver la version nueva con
       la tabla todavia a medio copiar. Hoy no es alcanzable porque aun no hay
       consumidores de la version; quien adapte el ABI del DDI al miniport por
       version (la parte 2 de la negociacion, no E6.26, que publica el NDDI
       del kernel y ese no depende del DDI del miniport) tiene que leer
       version y tabla bajo el lock antes de elegirlo. */
    g_MiniportDdiVersion = Version;
    g_MiniportIsRddm = IsRddmMiniport;

    RtlCopyMemory(&PreviousInitData, &g_MiniportInitData,
                  sizeof(DRIVER_INITIALIZATION_DATA));
    DxgkrnlCopyInitData(DriverInitializationData, Bytes, Contract);
    g_MiniportInitContract = Contract;
    g_MiniportInitBytes = Bytes;
    g_DxgkrnlInitialized = TRUE;

    DPRINT1("DxgKrnl: version DDI negociada 0x%lx\n", g_MiniportDdiVersion);
    DPRINT1("DxgKrnl: contrato del miniport: %s\n",
            g_MiniportIsRddm ? "RDDM (adaptador sintetico)" : "WDDM (PDO real del PCI)");

    /* El nombre del servicio que registro el miniport ("WddmDod") es lo que
     * se devuelve cuando win32k pregunta por el nombre del driver. */
    if (RegistryPath && RegistryPath->Length && RegistryPath->Buffer)
    {
        const WCHAR *Name = RegistryPath->Buffer;
        USHORT NameChars;
        USHORT Start;

        /*
         * La Length que pasa el miniport no es la de la cadena (el driver
         * de NVIDIA la recorta: 112 bytes para una ruta de 120), pero el
         * buffer si esta terminado en NUL y la ruta se lee bien desde ahi.
         * Asi que se lee hasta el NUL, con un tope por si el buffer no
         * estuviera terminado.
         */
        NameChars = 0;
        while (NameChars < RTL_NUMBER_OF(g_DxgkrnlMiniportName) &&
               Name[NameChars] != L'\0')
            NameChars++;

        Start = NameChars;

        /* El nombre del servicio es el ULTIMO componente de la ruta
           ("...\\SERVICES\\NVLDDMKM" -> "NVLDDMKM"). */
        while (Start > 0 && Name[Start - 1] != L'\\')
            Start--;

        if (Start < NameChars && Name[NameChars - 1] == L'\\')
            NameChars--;

        if (NameChars > Start &&
            (NameChars - Start) < RTL_NUMBER_OF(g_DxgkrnlMiniportName))
        {
            RtlCopyMemory(g_DxgkrnlMiniportName,
                          &Name[Start],
                          (NameChars - Start) * sizeof(WCHAR));
            g_DxgkrnlMiniportName[NameChars - Start] = L'\0';
        }

        /*
         * Se imprime la ruta con su Length y su MaximumLength: el miniport
         * recorta la Length, asi que el log deja ver lo que pasa de verdad.
         */
        DPRINT1("DxgKrnl: miniport, ruta de registro %wZ (Length=%u Max=%u) servicio '%ls'\n",
                RegistryPath,
                (ULONG)RegistryPath->Length,
                (ULONG)RegistryPath->MaximumLength,
                g_DxgkrnlMiniportName);
    }

    /*
     * Si el miniport es uno de Windows de verdad (y no el RDDM propio), se
     * guarda su DriverObject y su clave de registro, y se engancha su
     * AddDevice de WDM: el PnP se lo llama con el PDO real del adaptador y
     * ahi es donde hay que darle su DxgkDdiAddDevice.
     */
    if (!g_MiniportIsRddm)
    {
        g_MiniportDriverObject = DriverObject;

        if (RegistryPath && RegistryPath->Buffer && RegistryPath->MaximumLength)
        {
            /*
             * La Length que pasa el miniport esta recortada (el driver de
             * NVIDIA recorta 8 bytes), pero el buffer esta terminado en
             * NUL, asi que la ruta se lee hasta ahi.
             */
            USHORT Chars = 0;

            while (Chars < RTL_NUMBER_OF(g_MiniportRegistryPathBuffer) &&
                   RegistryPath->Buffer[Chars] != L'\0')
                Chars++;

            if (Chars > 0)
            {
                RtlCopyMemory(g_MiniportRegistryPathBuffer,
                              RegistryPath->Buffer,
                              Chars * sizeof(WCHAR));
                g_MiniportRegistryPathBuffer[Chars] = L'\0';
                g_MiniportRegistryPath.Buffer = g_MiniportRegistryPathBuffer;
                g_MiniportRegistryPath.Length = (USHORT)(Chars * sizeof(WCHAR));
                g_MiniportRegistryPath.MaximumLength = (USHORT)(sizeof(g_MiniportRegistryPathBuffer));
            }
        }

        /*
         * En Windows, dxgkrnl **sustituye el AddDevice del miniport por el
         * suyo**: el PnP llama al de dxgkrnl, que crea el FDO del adaptador y
         * le pasa al miniport su DxgkDdiAddDevice con el PDO real.
         *
         * Sin esa sustitucion, el PnP llama al AddDevice del propio miniport,
         * que encadena hacia abajo por DriverExtension->AddDevice: como ese
         * puntero es el suyo, se llama a si mismo hasta desbordar la pila (el
         * fallo acababa en un S-List con la cabecera corrupta y un doble
         * fallo 0x7E).
         */
        if (DriverObject->DriverExtension)
        {
            DPRINT1("DxgKrnl: sustituyo el AddDevice del miniport por el de dxgkrnl\n");
            DriverObject->DriverExtension->AddDevice = DxgkAddDevice;
        }

    }

    /* El DriverObject que llega aqui es el del miniport: los dispatches y el
       AddDevice se instalan en el DriverObject de dxgkrnl, no en el del
       miniport (que es el que manda el IOCTL). */
    if (g_DxgkrnlDriverObject)
    {
        g_DxgkrnlDriverObject->DriverExtension->AddDevice = DxgkAddDevice;
        g_DxgkrnlDriverObject->MajorFunction[IRP_MJ_CREATE] = DxgkDispatchCreateClose;
        g_DxgkrnlDriverObject->MajorFunction[IRP_MJ_CLOSE] = DxgkDispatchCreateClose;
        g_DxgkrnlDriverObject->MajorFunction[IRP_MJ_PNP] = DxgkDispatchPnp;
        g_DxgkrnlDriverObject->MajorFunction[IRP_MJ_POWER] = DxgkDispatchPower;
        g_DxgkrnlDriverObject->MajorFunction[IRP_MJ_DEVICE_CONTROL] = DxgkDispatchDeviceControl;
        g_DxgkrnlDriverObject->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = DxgkDispatchDeviceControl;
        g_DxgkrnlDriverObject->DriverUnload = DxgkDriverUnload;
    }

    DPRINT1("DxgKrnl: inicializado, esperando miniport (Start=3 manual)\n");

    /*
     * El adaptador sintetico solo tiene sentido para el miniport propio
     * (RDDM, "WddmDod"), que espera ese camino: en ReactOS no hay un PDO de
     * display al que dxgkrnl se anexe, asi que el propio driver crea un
     * adaptador y se lo pasa por AddDevice/StartDevice.
     *
     * Un miniport de Windows de verdad (por ejemplo el de NVIDIA, que se
     * registra con el contrato WDDM 1.2) espera otra cosa: el PDO real del
     * dispositivo PCI con sus recursos, y el contrato DDI completo. Darle un
     * PDO sintetico lo deja sin recursos y se cae dentro de su AddDevice
     * (access violation por privilegio). Asi que a un miniport de terceros no
     * se le da el adaptador sintetico: se queda registrado y cargado, pero sin
     * controlar el display, que es lo que falta por hacer (E6.30).
     */
    if (!g_MiniportIsRddm)
    {
        DPRINT1("DxgKrnl: miniport de Windows: no se crea el adaptador sintetico\n");
        DPRINT1("DxgKrnl: el PDO real del PCI se lo da el PnP (E6.30)\n");
        return STATUS_SUCCESS;
    }

    /* En Windows el adaptador lo trae el PnP de display; en ReactOS no hay
       PDO de display al que dxgkrnl se anexe, asi que el propio driver crea
       un adaptador sintetico y le pasa por AddDevice/StartDevice al miniport
       que se acaba de registrar. */
    DxgkCreateSyntheticAdapter(&PreviousInitData);
    return STATUS_SUCCESS;
}

/*
 * DxgkInitialize: exportada por dxgkrnl.sys, llamada por el miniport WDDM.
 * Este es el CONTRATO WDDM 1.x: el miniport rellena el layout WDDM 1.x
 * (DXGK_INITIALIZE_DATA) y dxgkrnl solo usa las DDI de esa generacion.
 * Instala AddDevice + dispatches PnP/Create. Mantiene Start=3 manual
 * (hivesys.inf), nunca boot driver (txtsetup.sif comentado).
 */
NTSTATUS
DxgkInitialize(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath,
    _In_ PDRIVER_INITIALIZATION_DATA DriverInitializationData)
{
    /*
     * Este es el punto de entrada del contrato WDDM: lo usan los miniport de
     * Windows de verdad (el de NVIDIA, por ejemplo, lo resuelve con
     * MmGetSystemRoutineAddress). Un miniport WDDM espera el PDO real del
     * dispositivo PCI, asi que no vale el adaptador sintetico del camino
     * RDDM: el enganche se hace cuando el PnP cree su dispositivo.
     *
     * El layout que se parsea es el de WDDM 1.x, no el de WDDM 2.x: lo
     * decide el export, no el numero de version que anuncie el miniport.
     */
    return DxgkInitializeCore(DriverObject, RegistryPath, DriverInitializationData,
                              DxgkrnlInitContractWddm1x);
}

/*
 * TdrDelay: exportada por dxgkrnl.sys. El miniport la busca por nombre en el
 * modulo dxgkrnl (el de NVIDIA la resuelve al abrir \Device\DxgKrnl) y la
 * usa para saber cuantos milisegundos puede tardar su DDI antes de que
 * entre el TDR. Sin esta export el puntero que obtiene es NULL y el
 * miniport acaba llamando a un puntero que no es una funcion.
 *
 * En ReactOS no hay TDR todavia, asi que se devuelve 0 (sin delay: el TDR
 * no existe todavia, asi que no hay nada que posponer).
 */
__declspec(dllexport)
ULONG
NTAPI
TdrDelay(
    _In_ ULONG Context)
{
    UNREFERENCED_PARAMETER(Context);

    return 0;
}

/*
 * TdrDdiDelay: igual que TdrDelay pero para el delay que se aplica a una
 * llamada DDI concreta. El miniport de NVIDIA la busca por nombre tambien.
 */
__declspec(dllexport)
ULONG
NTAPI
TdrDdiDelay(
    _In_ ULONG Context)
{
    UNREFERENCED_PARAMETER(Context);

    return 0;
}

/*
 * DxgkMiniportIsRddm: dice si el miniport registrado es el nuestro (el
 * RDDM display-only, servicio "WddmDod"), el unico que conoce el contrato
 * que dxgkrnl implementa aqui (adaptador sintetico y DDIs con el layout de
 * DRIVER_INITIALIZATION_DATA de ReactOS).
 *
 * Un miniport de Windows de verdad (el de NVIDIA, por ejemplo) se registra
 * con el mismo mecanismo pero espera el PDO real del dispositivo PCI y el
 * contrato DDI completo de WDDM 1.2: no se le puede llamar con nuestro
 * contrato, asi que no se le llama. Queda registrado y cargado, pero sin
 * controlar el display (E6.30).
 */
BOOLEAN
DxgkMiniportIsRddm(VOID)
{
    return g_DxgkrnlInitialized && g_MiniportIsRddm;
}

BOOLEAN
DxgkMiniportIsWddm(VOID)
{
    return g_DxgkrnlInitialized && !g_MiniportIsRddm && (g_MiniportDeviceContext != NULL);
}

/*
 * DxgkIsRddmDdiVersion: la version de DDI dice si el miniport habla el
 * contrato RDDM (el nuestro: el display-only propio y las pruebas) o el de
 * Windows.
 *
 * El miniport de Windows de verdad pide el puntero de DpiInitialize con el
 * IOCTL estandar IOCTL_VIDEO_DDI_FUNC_REGISTER (igual que el nuestro), asi
 * que el punto de entrada no las distingue. Lo que las distingue es la
 * version que anuncian: el RDDM habla las generaciones previas a Windows 7
 * (0x1000 WDDM 1.0 .. 0x1053 Vista SP1) y un miniport WDDM de Windows
 * anuncia WIN7 (0x2005) o posterior. El de NVIDIA 365.19 anuncia WDDM 1.3
 * (0x4002).
 */
static
BOOLEAN
DxgkIsRddmDdiVersion(
    _In_ ULONG Version)
{
    return Version < DXGKDDI_INTERFACE_VERSION_WIN7;
}

/*
 * DpiInitialize: el puntero que el miniport recibe por el IOCTL
 * IOCTL_VIDEO_DDI_FUNC_REGISTER. Este es el CONTRATO WDDM 2.x: el miniport
 * rellena el layout DRIVER_INITIALIZATION_DATA y dxgkrnl puede usar todas las
 * DDI, incluida la de WDDM 2.0 (CreateDevice, CreateContext, Render, Present).
 *
 * Por este export entran los dos: el miniport RDDM propio (el display-only y
 * las pruebas del handshake) y los miniport de Windows de verdad, como el de
 * NVIDIA 365.19, que anuncia WDDM 1.3 (0x4002) pero rellena el layout
 * completo.
 */
static
NTSTATUS
DpiInitialize(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath,
    _In_ PDRIVER_INITIALIZATION_DATA DriverInitializationData)
{
    return DxgkInitializeCore(DriverObject, RegistryPath, DriverInitializationData,
                              DxgkrnlInitContractWddm2x);
}

/*
 * DxgkrnlMiniportIsWddm1x: el miniport entro por el export DxgkInitialize, o
 * sea por el contrato WDDM 1.x. En ese contrato no existe el modelo de
 * "device grafico con contexto" de WDDM 2.0 (CreateDevice, CreateContext,
 * Render/Present de superficie, OpenAllocation/CloseAllocation): la unidad
 * es el adaptador.
 */
BOOLEAN
DxgkMiniportIsWddm1x(VOID)
{
    return g_DxgkrnlInitialized &&
           (g_MiniportInitContract == DxgkrnlInitContractWddm1x);
}

/*
 * DxgkrnlGetMiniportDdiVersion: la version del DDI que quedo negociada con
 * el miniport registrado (0 si no hay ninguno). Sirve para que el resto del
 * driver adapte el comportamiento a la generacion del miniport.
 */
ULONG
DxgkrnlGetMiniportDdiVersion(
    VOID)
{
    return g_MiniportDdiVersion;
}

/*
 * DxgkrnlGetOsNddiVersion: la version de NDDI (la version de ABI) del kernel
 * en el que dxgkrnl corre. A diferencia de la del DDI del miniport, esta no se
 * negocia: es la de NTDDI_VERSION con la que se construyo el arbol, y es lo que
 * un driver debe comprobar para saber si el kernel que lo carga tiene los
 * layouts que el espera.
 */
ULONG
DxgkrnlGetOsNddiVersion(
    VOID)
{
    return g_OsNddiVersion;
}

/*
 * DxgkCreateAdapterFdo: crea el FDO de dxgkrnl para un adaptador, lo anexa a
 * la pila y llama al miniport guardado en DpiInitialize. Sin miniport (QEMU
 * std VGA es XDDM) queda FDO display-only 1x1 operativo en PnP.
 */
static
NTSTATUS
DxgkCreateAdapterFdo(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PDEVICE_OBJECT PhysicalDeviceObject,
    _In_opt_ PUNICODE_STRING DeviceName,
    _Out_opt_ PDEVICE_OBJECT *CreatedFdo)
{
    PDEVICE_OBJECT Fdo = NULL;
    PDXGKRNL_FDO_EXTENSION Ext;
    PDEVICE_OBJECT Lower = NULL;
    PDEVICE_OBJECT TopOfStack = NULL;
    NTSTATUS Status;

    DPRINT1("DxgKrnl: DxgkAddDevice PDO=%p\n", PhysicalDeviceObject);

    /*
     * El DxgkDdiAddDevice del miniport tiene la firma
     * DxgkDdiAddDevice(PhysicalDeviceObject, &MiniportDeviceContext), la
     * misma que el WDK declara (tambien en WDDM 1.3): el miniport recibe el
     * PDO del adaptador y devuelve su contexto por puntero.
     *
     * (Pasarle el DriverObject en el primer argumento hacia que el driver
     * leyera basura y se cayera al desreferenciarlo.)
     *
     * Se llama UNA SOLA VEZ y ANTES de anexar el FDO de dxgkrnl: si el
     * miniport ve un FDO encima del PDO se confunde (en Windows el miniport
     * es el unico que anexa su FDO, y dxgkrnl se engancha por debajo).
     */
    if (g_MiniportInitData.DxgkDdiAddDevice)
    {
        PVOID MiniportContext = NULL;

        g_MiniportPdo = PhysicalDeviceObject;

        DPRINT1("DxgKrnl: invocando miniport DxgkDdiAddDevice=%p (PDO=%p)\n",
               g_MiniportInitData.DxgkDdiAddDevice, PhysicalDeviceObject);
        Status = g_MiniportInitData.DxgkDdiAddDevice(PhysicalDeviceObject,
                                                     &MiniportContext);
        if (!NT_SUCCESS(Status))
        {
            DPRINT1("DxgKrnl: miniport AddDevice fallo 0x%lx\n", Status);
            return Status;
        }

        g_MiniportDeviceContext = MiniportContext;
        DPRINT1("DxgKrnl: miniport AddDevice ok, contexto %p\n",
                MiniportContext);
    }


    /*
     * El FDO del adaptador se crea con el DriverObject de dxgkrnl, no con
     * el del miniport: un device object hereda los MajorFunction de su
     * DriverObject, asi que si se crea con el del miniport los IRPs de PnP
     * (IRP_MN_START_DEVICE, IRP_MN_FILTER_RESOURCE_REQUIREMENTS...) los
     * receberia el dispatch del miniport en vez del de dxgkrnl, y el PnP no
     * llegaria nunca al StartDevice del miniport.
     */
    {
        PDRIVER_OBJECT FdoDriverObject = g_DxgkrnlDriverObject ?
                                        g_DxgkrnlDriverObject : DriverObject;

        Status = IoCreateDevice(FdoDriverObject,
                                sizeof(DXGKRNL_FDO_EXTENSION),
                                DeviceName,
                                FILE_DEVICE_VIDEO,
                                FILE_DEVICE_SECURE_OPEN,
                                FALSE,
                                &Fdo);
    }
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DxgKrnl: IoCreateDevice fallo 0x%lx\n", Status);
        return Status;
    }

    Ext = (PDXGKRNL_FDO_EXTENSION)Fdo->DeviceExtension;
    RtlZeroMemory(Ext, sizeof(*Ext));
    Ext->PhysicalDeviceObject = PhysicalDeviceObject;
    Ext->MiniportDeviceContext = g_MiniportDeviceContext;

    /*
     * El FDO del adaptador se apila ENCIMA de la pila del dispositivo, no
     * directamente sobre el PDO: en Windows el miniport queda debajo de
     * dxgkrnl, asi que los IRPs del display los ve el miniport por debajo.
     */
    TopOfStack = IoGetAttachedDeviceReference(PhysicalDeviceObject);
    Lower = IoAttachDeviceToDeviceStack(Fdo, TopOfStack);
    ObDereferenceObject(TopOfStack);
    if (!Lower)
    {
        DPRINT1("DxgKrnl: attach fallo, FDO huerfano (sigue operativo)\n");
        Lower = PhysicalDeviceObject;
    }
    Ext->LowerDevice = Lower;
    DPRINT1("DxgKrnl: FDO del adaptador apilado sobre %p (lower %p)\n",
            TopOfStack, Lower);

    /* El miniport ya recibio su AddDevice antes de anexar este FDO (mas
       arriba): llamarlo otra vez hacia que se inicializara dos veces y se
       cayera con un puntero a medias. */
    if (!g_MiniportInitData.DxgkDdiAddDevice)
    {
        DPRINT1("DxgKrnl: sin miniport, FDO display-only (fallback 1x1 en START)\n");
    }

    Fdo->Flags &= ~DO_DEVICE_INITIALIZING;
    DPRINT1("DxgKrnl: FDO %p creado (lower=%p ctx=%p)\n",
            Fdo, Lower, Ext->MiniportDeviceContext);
    if (CreatedFdo)
        *CreatedFdo = Fdo;
    return STATUS_SUCCESS;
}


/*
 * DxgkAddDevice: AddDevice de dxgkrnl.
 */
NTSTATUS
NTAPI
DxgkAddDevice(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PDEVICE_OBJECT PhysicalDeviceObject)
{
    return DxgkCreateAdapterFdo(DriverObject, PhysicalDeviceObject, NULL, NULL);
}

/*
 * DxgkDestroySyntheticAdapter: tira el adaptador sintetico anterior. Solo
 * llama a StopDevice/RemoveDevice del miniport si es el mismo que lo creo
 * (los punteros DDI coinciden): si otro miniport se registro antes, el
 * anterior puede haberse descargado ya y sus punteros estar colgando.
 */
static
VOID
DxgkDestroySyntheticAdapter(
    _In_ BOOLEAN SameMiniport)
{
    DXGKRNL_LOCKSTATE LockState;
    PDXGKRNL_FDO_EXTENSION Ext;

    if (!g_DxgkrnlAdapterFdo)
        return;

    Ext = (PDXGKRNL_FDO_EXTENSION)g_DxgkrnlAdapterFdo->DeviceExtension;

    if (SameMiniport && Ext && Ext->MiniportDeviceContext)
    {
        /*
         * El teardown se serializa con las llamadas al miniport: si una
         * presentacion esta copiando al framebuffer del miniport, este
         *RemoveDevice lo liberaria mientras se usa.
         */
        DxgIntLockAcquire(&g_DxgkrnlMiniportLock, &LockState);
        if (g_MiniportInitData.DxgkDdiStopDevice)
            g_MiniportInitData.DxgkDdiStopDevice(Ext->MiniportDeviceContext);
        if (g_MiniportInitData.DxgkDdiRemoveDevice)
            g_MiniportInitData.DxgkDdiRemoveDevice(Ext->MiniportDeviceContext);
        DxgIntLockRelease(&g_DxgkrnlMiniportLock, &LockState);
    }

    if (Ext)
    {
        if (Ext->LowerDevice)
        {
            IoDetachDevice(Ext->LowerDevice);
            Ext->LowerDevice = NULL;
        }
        Ext->MiniportDeviceContext = NULL;
        Ext->Started = FALSE;
    }

    IoDeleteDevice(g_DxgkrnlAdapterFdo);
    g_DxgkrnlAdapterFdo = NULL;

    if (g_DxgkrnlAdapterPdo)
    {
        IoDeleteDevice(g_DxgkrnlAdapterPdo);
        g_DxgkrnlAdapterPdo = NULL;
    }
}

/*
 * DxgkCreateSyntheticAdapter: crea el adaptador sintetico (el PDO de display
 * no existe en ReactOS para dxgkrnl) y le pasa por AddDevice y StartDevice al
 * miniport registrado.
 */
static
VOID
DxgkCreateSyntheticAdapter(
    _In_ PDRIVER_INITIALIZATION_DATA PreviousInitData)
{
    PDEVICE_OBJECT Pdo = NULL;
    PDEVICE_OBJECT Fdo = NULL;
    UNICODE_STRING AdapterName = RTL_CONSTANT_STRING(L"\\Device\\DxgKrnlAdapter");
    BOOLEAN SameMiniport;
    NTSTATUS Status;

    SameMiniport = (PreviousInitData->DxgkDdiAddDevice != NULL) &&
                   (PreviousInitData->DxgkDdiAddDevice == g_MiniportInitData.DxgkDdiAddDevice) &&
                   (PreviousInitData->DxgkDdiStopDevice == g_MiniportInitData.DxgkDdiStopDevice);

    if (g_DxgkrnlAdapterFdo)
        DxgkDestroySyntheticAdapter(SameMiniport);

    if (!g_MiniportInitData.DxgkDdiAddDevice)
        return;

    /* El PDO sintetico no tiene nombre: el que se abre desde user mode es
     * el FDO del adaptador, \Device\DxgKrnlAdapter. */
    Status = IoCreateDevice(g_DxgkrnlDriverObject,
                            0,
                            NULL,
                            FILE_DEVICE_VIDEO,
                            FILE_DEVICE_SECURE_OPEN,
                            FALSE,
                            &Pdo);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DxgKrnl: IoCreateDevice(adaptador sintetico) fallo 0x%lx\n", Status);
        return;
    }

    /* Sin un PDO real de display el adaptador se queda sin device inferior:
       se marca como inicializando para que el attach falle, igual que en la
       prueba de la Fase 4.2. */
    Pdo->Flags |= DO_DEVICE_INITIALIZING;

    Status = DxgkCreateAdapterFdo(g_DxgkrnlDriverObject, Pdo, &AdapterName, &Fdo);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DxgKrnl: AddDevice del adaptador sintetico fallo 0x%lx\n", Status);
        IoDeleteDevice(Pdo);
        return;
    }

    g_DxgkrnlAdapterPdo = Pdo;
    g_DxgkrnlAdapterFdo = Fdo;

    Status = DxgkStartDevice(Fdo);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DxgKrnl: StartDevice del adaptador sintetico fallo 0x%lx\n", Status);
    }
}

/*
 * Fallbacks de bring-up para display-only sin miniport (fase 1).
 * Cuando haya miniport real, dxgkrnl llamara a g_MiniportInitData.*.
 */
NTSTATUS
NTAPI
DxgkDdiAddDeviceFallback(
    _In_ PVOID MiniportDeviceContext,
    _In_ PDEVICE_OBJECT PhysicalDeviceObject,
    _Out_ PDEVICE_OBJECT *FunctionalDeviceObject)
{
    UNREFERENCED_PARAMETER(MiniportDeviceContext);
    UNREFERENCED_PARAMETER(PhysicalDeviceObject);

    DPRINT1("DxgKrnl: AddDeviceFallback (sin miniport)\n");
    if (FunctionalDeviceObject)
        *FunctionalDeviceObject = NULL;
    return STATUS_SUCCESS;
}

NTSTATUS
NTAPI
DxgkDdiStartDeviceFallback(
    _In_ PVOID MiniportDeviceContext,
    _In_ PDXGK_START_INFO DxgkStartInfo,
    _In_ PDXGKRNL_INTERFACE DxgkInterface,
    _Out_ PULONG NumberOfVideoPresentSources,
    _Out_ PULONG NumberOfVideoPresentTargets)
{
    UNREFERENCED_PARAMETER(MiniportDeviceContext);
    UNREFERENCED_PARAMETER(DxgkStartInfo);
    UNREFERENCED_PARAMETER(DxgkInterface);

    DPRINT1("DxgKrnl: StartDeviceFallback 1x1 VidPn\n");
    if (NumberOfVideoPresentSources)
        *NumberOfVideoPresentSources = 1;
    if (NumberOfVideoPresentTargets)
        *NumberOfVideoPresentTargets = 1;
    return STATUS_SUCCESS;
}

NTSTATUS
NTAPI
DriverEntry(
    IN PDRIVER_OBJECT DriverObject,
    IN PUNICODE_STRING RegistryPath)
{
    UNICODE_STRING DeviceName = RTL_CONSTANT_STRING(L"\\Device\\DxgKrnl");
    UNICODE_STRING SymbolicLinkName = RTL_CONSTANT_STRING(L"\\DosDevices\\DxgKrnl");
    NTSTATUS Status;
    ULONG Index;

    UNREFERENCED_PARAMETER(RegistryPath);

    DPRINT1("DxgKrnl: DriverEntry (operativo display-only, Start=3 manual, invoca miniport si hay)\n");

    /* Una segunda carga del mismo servicio no debe volver a crear el dispositivo
       de control ni rehacer los recursos: con el driver propietario en la imagen
       el servicio DXGKrnl se registraba dos veces (al arranque y por PnP) y la
       segunda creacion de \Device\DxgKrnl devolvia STATUS_OBJECT_NAME_COLLISION
       (0xc0000035) y el sistema acababa en 0x7e. Si ya esta inicializado, se
       acepta la carga y no se toca nada. */
    if (g_DxgkrnlDriverObject)
    {
        DPRINT1("DxgKrnl: DriverEntry repetido, no se reinicializa\n");
        return STATUS_SUCCESS;
    }

    g_DxgkrnlDriverObject = DriverObject;

    /* La version de NDDI (el ABI del kernel) la publica el kernel que esta
       corriendo, no la compilacion de este driver: RtlGetNtDdiVersion devuelve
       el NTDDI_VERSION con el que se compilo ntoskrnl. */
    RtlGetNtDdiVersion(&g_OsNddiVersion);
    DPRINT1("DxgKrnl: version de NDDI del kernel 0x%lx\n", g_OsNddiVersion);

    /* El recurso de cada adaptador serializa su estado de VidPn, y el
     * global serializa el contexto del miniport con su teardown. */
    ExInitializeResourceLite(&g_DxgkrnlMiniportLock);
    for (Index = 0; Index < DXGKRNL_MAX_ADAPTERS; Index++)
        ExInitializeResourceLite(&DxgAdapters[Index].Lock);

    /* El compositor (R4b): su estado y su recurso. */
    DxgIntCompositorInitialize();
    DxgkIntCallbacksInit();

    /* Sin miniport aun: solo registra dispatches base para carga manual `sc start` */
    DriverObject->DriverExtension->AddDevice = DxgkAddDevice;
    DriverObject->MajorFunction[IRP_MJ_CREATE] = DxgkDispatchCreateClose;
    DriverObject->MajorFunction[IRP_MJ_CLOSE] = DxgkDispatchCreateClose;
    DriverObject->MajorFunction[IRP_MJ_PNP] = DxgkDispatchPnp;
    DriverObject->MajorFunction[IRP_MJ_POWER] = DxgkDispatchPower;
    DriverObject->MajorFunction[IRP_MJ_DEVICE_CONTROL] = DxgkDispatchDeviceControl;
    DriverObject->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = DxgkDispatchDeviceControl;
    DriverObject->DriverUnload = DxgkDriverUnload;

    /* Device de control: por el el miniport obtiene el puntero a
       DpiInitialize con IOCTL_VIDEO_DDI_FUNC_REGISTER (contrato RDDM). */
    Status = IoCreateDevice(DriverObject,
                            sizeof(DXGKRNL_FDO_EXTENSION),
                            &DeviceName,
                            FILE_DEVICE_VIDEO,
                            FILE_DEVICE_SECURE_OPEN,
                            FALSE,
                            &g_DxgkrnlDeviceObject);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DxgKrnl: IoCreateDevice(\\Device\\DxgKrnl) fallo 0x%lx\n", Status);
        return Status;
    }

    RtlZeroMemory(g_DxgkrnlDeviceObject->DeviceExtension,
                  sizeof(DXGKRNL_FDO_EXTENSION));
    g_DxgkrnlDeviceObject->Flags &= ~DO_DEVICE_INITIALIZING;

    Status = IoCreateSymbolicLink(&SymbolicLinkName, &DeviceName);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DxgKrnl: IoCreateSymbolicLink fallo 0x%lx\n", Status);
        IoDeleteDevice(g_DxgkrnlDeviceObject);
        g_DxgkrnlDeviceObject = NULL;
        return Status;
    }

    DPRINT1("DxgKrnl: device \\Device\\DxgKrnl creado (%p)\n", g_DxgkrnlDeviceObject);

    return STATUS_SUCCESS;
} // end DriverEntry()
