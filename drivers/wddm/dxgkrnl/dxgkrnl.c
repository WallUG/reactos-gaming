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
UNICODE_STRING g_MiniportRegistryPath;
static WCHAR g_MiniportRegistryPathBuffer[512];
static BOOLEAN g_MiniportAttachStarted = FALSE;


/*
 * Version del DDI que el miniport anuncio y que dxgkrnl acepto (la
 * negociacion: 0 si no hay miniport registrado o el driver se descargo).
 * Las siguientes rebanadas la consultan para adaptar el ABI al miniport
 * (que reciba las estructuras de su generacion).
 */
ULONG g_MiniportDdiVersion = 0;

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
 * La toma del recurso de ReactOS avisa (y entra en el depurador) si se hace
 * por debajo de APC_LEVEL, asi que la toma sube a APC_LEVEL y bloquea las
 * APCs de kernel. El estado es del hilo (va en la pila), no del recurso: dos
 * hilos pueden estar esperando el mismo.
 */
VOID
DxgIntLockAcquire(
    _Inout_ PERESOURCE Resource,
    _Inout_ PDXGKRNL_LOCKSTATE LockState)
{
    KeEnterCriticalRegion();
    KeRaiseIrql(APC_LEVEL, &LockState->OldIrql);
    ExAcquireResourceExclusive(Resource, TRUE);
}

VOID
DxgIntLockRelease(
    _Inout_ PERESOURCE Resource,
    _In_ PDXGKRNL_LOCKSTATE LockState)
{
    ExReleaseResource(Resource);
    KeLowerIrql(LockState->OldIrql);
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
    if (Ext && Ext->LowerDevice)
    {
        IoSkipCurrentIrpStackLocation(Irp);
        return IoCallDriver(Ext->LowerDevice, Irp);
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

static
NTSTATUS
NTAPI
DxgkStartDevice(
    _In_ PDEVICE_OBJECT DeviceObject)
{
    PDXGKRNL_FDO_EXTENSION Ext = (PDXGKRNL_FDO_EXTENSION)DeviceObject->DeviceExtension;
    ULONG Sources = 1, Children = 1;
    NTSTATUS Status = STATUS_SUCCESS;

    if (Ext && DxgkMiniportIsRddm() && g_MiniportInitData.DxgkDdiStartDevice &&
        Ext->MiniportDeviceContext)
    {
        DXGK_START_INFO StartInfo;
        DXGKRNL_INTERFACE DxgkInterface;
        RtlZeroMemory(&StartInfo, sizeof(StartInfo));
        RtlZeroMemory(&DxgkInterface, sizeof(DxgkInterface));
        DxgkInterface.Size = sizeof(DXGKRNL_INTERFACE);
        /* TODO Fase 2+: rellenar DxgkCb* reales (paginado, DMA, fences).
         * Sin miniport en QEMU este path no se ejecuta. */
        Status = g_MiniportInitData.DxgkDdiStartDevice(Ext->MiniportDeviceContext,
                                                       &StartInfo,
                                                       &DxgkInterface,
                                                       &Sources,
                                                       &Children);
        if (!NT_SUCCESS(Status))
        {
            DPRINT1("DxgKrnl: miniport StartDevice fallo 0x%lx, fallback 1x1\n", Status);
            Sources = 1; Children = 1;
            Status = STATUS_SUCCESS;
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

    switch (Stack->MinorFunction)
    {
        case IRP_MN_START_DEVICE:
            DPRINT1("DxgKrnl: PnP START_DEVICE\n");
            Status = DxgkStartDevice(DeviceObject);
            Irp->IoStatus.Status = Status;
            Irp->IoStatus.Information = 0;
            /* Propaga al lower para completar el arranque PnP */
            if (Ext && Ext->LowerDevice)
            {
                IoSkipCurrentIrpStackLocation(Irp);
                return IoCallDriver(Ext->LowerDevice, Irp);
            }
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            return Status;

        case IRP_MN_REMOVE_DEVICE:
            DPRINT1("DxgKrnl: PnP REMOVE_DEVICE\n");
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
            DPRINT1("DxgKrnl: PnP Minor=%u forward\n", Stack->MinorFunction);
            return DxgkForwardIrp(DeviceObject, Irp);
    }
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
    RtlZeroMemory(&g_MiniportInitData, sizeof(g_MiniportInitData));
}

/*
 * DxgkFindMiniportPhysicalDevice: busca el PDO fisico del adaptador.
 *
 * El miniport es un driver de PnP: cuando el PnP le llama su AddDevice, el
 * miniport crea su FDO sobre el PDO del dispositivo. Ese FDO es el unico
 * objeto del arbol que pertenece al DriverObject del miniport, y el PDO es
 * el final de la pila de dispositivos (el unico sin LowerDeviceObject).
 */
static
NTSTATUS
DxgkFindMiniportPhysicalDevice(
    _Out_ PDEVICE_OBJECT *PhysicalDeviceObject,
    _Out_ PDEVICE_OBJECT *MiniportDevice)
{
    PDEVICE_OBJECT Objects[32];
    PDEVICE_OBJECT Bottom = NULL;
    ULONG Count = 0;
    ULONG i;
    NTSTATUS Status;

    *PhysicalDeviceObject = NULL;
    *MiniportDevice = NULL;

    if (!g_MiniportDriverObject)
        return STATUS_INVALID_DEVICE_STATE;

    Status = IoEnumerateDeviceObjectList(g_MiniportDriverObject,
                                          Objects,
                                          sizeof(Objects) / sizeof(Objects[0]),
                                          &Count);
    if (!NT_SUCCESS(Status) || Count == 0)
        return STATUS_DEVICE_NOT_READY;

    for (i = 0; i < Count; i++)
    {
        PDEVICE_OBJECT Device = Objects[i];
        PDEVICE_OBJECT Lower;

        UNREFERENCED_PARAMETER(Device);

        /* El fondo de la pila: el PDO del bus. ReactOS no tiene el campo
           LowerDeviceObject en el DEVICE_OBJECT, asi que se baja con
           IoGetLowerDeviceObject. */
        while ((Lower = IoGetLowerDeviceObject(Device)) != NULL)
        {
            ObDereferenceObject(Device);
            Device = Lower;
        }

        if (!Bottom)
        {
            Bottom = Device;
            *MiniportDevice = Objects[i];
        }
        else
        {
            ObDereferenceObject(Device);
        }
    }

    for (i = 0; i < Count; i++)
        ObDereferenceObject(Objects[i]);

    if (!Bottom)
        return STATUS_DEVICE_NOT_READY;

    *PhysicalDeviceObject = Bottom;
    return STATUS_SUCCESS;
}

/*
 * DxgkMiniportAttachThread: el hilo que engancha el miniport real.
 *
 * Espera a que el PnP cree el dispositivo del miniport (y a que termine de
 * iniciarlo), le da su DxgkDdiAddDevice con el PDO real y su
 * DxgkDdiStartDevice con la DXGKRNL_INTERFACE.
 */
static
VOID
NTAPI
DxgkMiniportAttachThread(
    _In_ PVOID Context)
{
    PDEVICE_OBJECT Pdo = NULL;
    LARGE_INTEGER Timeout;
    ULONG Attempt;

    UNREFERENCED_PARAMETER(Context);

    DPRINT1("DxgKrnl: hilo de enganche esperando el dispositivo del miniport\n");

    for (Attempt = 0; Attempt < 200; Attempt++)
    {
        NTSTATUS Status;
        PDEVICE_OBJECT MiniportDevice = NULL;

        Status = DxgkFindMiniportPhysicalDevice(&Pdo, &MiniportDevice);

        if (NT_SUCCESS(Status) && Pdo)
        {
            /* Se espera a que el dispositivo este iniciado: el miniport
               necesita su FDO listo antes de su DxgkDdiAddDevice. */
            if (!(MiniportDevice->Flags & DO_DEVICE_INITIALIZING))
                break;

            if (Attempt == 0)
                DPRINT1("DxgKrnl: dispositivo del miniport aun inicializandose\n");
        }

        Pdo = NULL;

        Timeout.QuadPart = -500000; /* 50 ms */
        KeDelayExecutionThread(KernelMode, FALSE, &Timeout);
    }

    if (!Pdo)
    {
        DPRINT1("DxgKrnl: no se encontro el PDO del miniport real\n");
        return;
    }

    DPRINT1("DxgKrnl: miniport real: PDO %p\n", Pdo);

    DxgkAttachThirdPartyMiniport(Pdo);
}

/*
 * DxgkStartMiniportAttachThread: arranca el hilo que engancha el miniport
 * real cuando este se registre.
 */
static
VOID
DxgkStartMiniportAttachThread(VOID)
{
    HANDLE Thread;

    if (g_MiniportAttachStarted)
        return;

    g_MiniportAttachStarted = TRUE;

    if (!NT_SUCCESS(PsCreateSystemThread(&Thread,
                                          THREAD_ALL_ACCESS,
                                          NULL,
                                          NULL,
                                          NULL,
                                          DxgkMiniportAttachThread,
                                          NULL)))
    {
        DPRINT1("DxgKrnl: no se pudo crear el hilo de enganche del miniport\n");
        return;
    }

    ZwClose(Thread);
}

/*
 * DxgkAttachThirdPartyMiniport: le da al miniport real el PDO del
 * adaptador y le llama AddDevice y StartDevice.
 */
NTSTATUS
DxgkAttachThirdPartyMiniport(
    _In_ PDEVICE_OBJECT PhysicalDeviceObject)
{
    NTSTATUS Status;
    DXGK_START_INFO StartInfo;
    DXGKRNL_INTERFACE Interface;
    ULONG Sources = 0, Children = 0;

    if (g_MiniportAttachStarted || !g_MiniportInitData.DxgkDdiAddDevice)
        return STATUS_SUCCESS;

    g_MiniportAttachStarted = TRUE;
    g_MiniportPdo = PhysicalDeviceObject;

    DPRINT1("DxgKrnl: miniport real: AddDevice con el PDO real %p\n",
            PhysicalDeviceObject);

    Status = g_MiniportInitData.DxgkDdiAddDevice(PhysicalDeviceObject,
                                                 &g_MiniportDeviceContext);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DxgKrnl: miniport real AddDevice fallo 0x%lx\n", Status);
        return Status;
    }

    DPRINT1("DxgKrnl: miniport real AddDevice ok, contexto %p\n",
            g_MiniportDeviceContext);

    if (!g_MiniportInitData.DxgkDdiStartDevice)
        return STATUS_SUCCESS;

    RtlZeroMemory(&StartInfo, sizeof(StartInfo));
    RtlZeroMemory(&Interface, sizeof(Interface));
    DxgkIntBuildMiniportInterface(&Interface,
                                  (HANDLE)PhysicalDeviceObject,
                                  g_MiniportDdiVersion);

    Status = g_MiniportInitData.DxgkDdiStartDevice(g_MiniportDeviceContext,
                                                   &StartInfo,
                                                   &Interface,
                                                   &Sources,
                                                   &Children);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DxgKrnl: miniport real StartDevice fallo 0x%lx\n", Status);
        return Status;
    }

    DPRINT1("DxgKrnl: miniport real StartDevice ok: %lu fuentes, %lu hijos\n",
            Sources, Children);

    return STATUS_SUCCESS;
}

/*
 * DpiInitialize: el puntero que el miniport recibe por el IOCTL
 * IOCTL_VIDEO_DDI_FUNC_REGISTER. Es el mismo cuerpo que DxgkInitialize
 * (el export que usa el modelo WDDM clasico): valida la version del
 * miniport, guarda DRIVER_INITIALIZATION_DATA y instala los dispatches.
 */
static
NTSTATUS
DxgkInitializeCore(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath,
    _In_ PDRIVER_INITIALIZATION_DATA DriverInitializationData,
    _In_ BOOLEAN IsRddmMiniport)
{
    DRIVER_INITIALIZATION_DATA PreviousInitData;

    DPRINT1("DxgKrnl: DpiInitialize Version=0x%lx AddDevice=%p StartDevice=%p\n",
           DriverInitializationData ? DriverInitializationData->Version : 0,
           DriverInitializationData ? DriverInitializationData->DxgkDdiAddDevice : NULL,
           DriverInitializationData ? DriverInitializationData->DxgkDdiStartDevice : NULL);

    if (!DriverObject || !DriverInitializationData)
        return STATUS_INVALID_PARAMETER;

    /* Negociacion de DDI: se aceptan WDDM 1.0 (0x1000) y todas las
       generaciones posteriores; por debajo del minimo se rechaza. */
    if (DriverInitializationData->Version < DXGKDDI_INTERFACE_VERSION_WDDM1_0)
    {
        DPRINT1("DxgKrnl: miniport version 0x%lx no soportada (minimo admitido 0x%lx)\n",
                DriverInitializationData->Version,
                (ULONG)DXGKDDI_INTERFACE_VERSION_WDDM1_0);
        return STATUS_NOT_SUPPORTED;
    }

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
            DriverInitializationData->Version,
            DxgkrnlGetOsNddiVersion());

    if (!DriverInitializationData->DxgkDdiAddDevice ||
        !DriverInitializationData->DxgkDdiStartDevice)
    {
        DPRINT1("DxgKrnl: miniport sin AddDevice/StartDevice\n");
        return STATUS_INVALID_PARAMETER;
    }

    /* La version negociada se publica ANTES de copiar los punteros: es un
       ULONG alineado, asi que la escritura es atomica y un lector concurrente
       (el teardown, que la pone a 0) no ve nunca una version anterior a la
       ultima negociacion. El par (version, tabla) NO es atomico: el
       RtlCopyMemory de abajo no lo es y DpiInitialize no toma
       g_DxgkrnlMiniportLock (que si toman los consumidores del DDI para
       llamar al miniport), asi que un lector puede ver la version nueva con
       la tabla todavia a medio copiar. Hoy no es alcanzable porque aun no hay
       consumidores de la version; quien adapte el ABI del DDI al miniport por
       version (la parte 2 de la negociacion, no E6.26, que publica el NDDI
       del kernel y ese no depende del DDI del miniport) tiene que leer
       version y tabla bajo el lock antes de elegirlo. */
    g_MiniportDdiVersion = DriverInitializationData->Version;
    g_MiniportIsRddm = IsRddmMiniport &&
                      DxgkIsRddmDdiVersion(DriverInitializationData->Version);

    RtlCopyMemory(&PreviousInitData, &g_MiniportInitData,
                  sizeof(DRIVER_INITIALIZATION_DATA));
    RtlCopyMemory(&g_MiniportInitData, DriverInitializationData,
                  sizeof(DRIVER_INITIALIZATION_DATA));
    g_DxgkrnlInitialized = TRUE;

    DPRINT1("DxgKrnl: version DDI negociada 0x%lx\n", g_MiniportDdiVersion);
    DPRINT1("DxgKrnl: contrato del miniport: %s\n",
            g_MiniportIsRddm ? "RDDM (adaptador sintetico)" : "WDDM (PDO real del PCI)");

    /* El nombre del servicio que registro el miniport ("WddmDod") es lo que
     * se devuelve cuando win32k pregunta por el nombre del driver. */
    if (RegistryPath && RegistryPath->Length && RegistryPath->Buffer)
    {
        const WCHAR *Name = RegistryPath->Buffer;
        USHORT NameChars = 0;
        USHORT Start;

        /* El miniport de Windows recorta la Length Y la MaximumLength de la
           ruta (dejan 4 bytes), pero el buffer sigue siendo la cadena
           terminada en NUL, asi que el final se busca ahi (con un tope
           razonable). */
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

        DPRINT1("DxgKrnl: miniport, ruta de registro %wZ, servicio '%s'\n",
                RegistryPath, g_DxgkrnlMiniportName);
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
            /* La Length del miniport de Windows no es fiable (la recorta),
               asi que la ruta se toma hasta el terminador. */
            USHORT Chars = 0;

            /* La Length y la MaximumLength del miniport de Windows estan
               recortadas: el final de la ruta se busca en el buffer. */
            while (Chars < RTL_NUMBER_OF(g_MiniportRegistryPathBuffer) &&
                   RegistryPath->Buffer[Chars] != L'\0')
                Chars++;

            if (Chars < RTL_NUMBER_OF(g_MiniportRegistryPathBuffer))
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
         * El AddDevice del miniport NO se sustituye: su propio driver
         * encadena hacia abajo por DriverExtension->AddDevice, asi que
         * tocar ese puntero hace que el miniport se llame a si mismo (la
         * recursion que desbordaba la pila) y, si se corta la reentrada, la
         * cadena del driver se queda a medias y el dispositivo no arranca.
         *
         * El PDO real se busca de otra forma: el miniport es un driver de
         * PnP, asi que su dispositivo aparece en el arbol cuando el PnP le
         * llama su AddDevice. Un hilo de trabajo lo busca y le da su
         * DxgkDdiAddDevice con el PDO de verdad.
         */
        DxgkStartMiniportAttachThread();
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
 * Fase 1: valida version, guarda DRIVER_INITIALIZATION_DATA, instala
 * AddDevice + dispatches PnP/Create. Mantiene Start=3 manual (hivesys.inf),
 * nunca boot driver (txtsetup.sif comentado).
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
     */
    return DxgkInitializeCore(DriverObject, RegistryPath, DriverInitializationData, FALSE);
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
 * IOCTL_VIDEO_DDI_FUNC_REGISTER. Es el camino RDDM: el miniport que lo usa
 * (el display-only propio y las pruebas del handshake) conoce el contrato
 * del adaptador sintetico.
 */
static
NTSTATUS
DpiInitialize(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath,
    _In_ PDRIVER_INITIALIZATION_DATA DriverInitializationData)
{
    return DxgkInitializeCore(DriverObject, RegistryPath, DriverInitializationData, TRUE);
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
    NTSTATUS Status;

    DPRINT1("DxgKrnl: DxgkAddDevice PDO=%p\n", PhysicalDeviceObject);

    Status = IoCreateDevice(DriverObject,
                            sizeof(DXGKRNL_FDO_EXTENSION),
                            DeviceName,
                            FILE_DEVICE_VIDEO,
                            FILE_DEVICE_SECURE_OPEN,
                            FALSE,
                            &Fdo);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("DxgKrnl: IoCreateDevice fallo 0x%lx\n", Status);
        return Status;
    }

    Ext = (PDXGKRNL_FDO_EXTENSION)Fdo->DeviceExtension;
    RtlZeroMemory(Ext, sizeof(*Ext));
    Ext->PhysicalDeviceObject = PhysicalDeviceObject;

    Lower = IoAttachDeviceToDeviceStack(Fdo, PhysicalDeviceObject);
    if (!Lower)
    {
        DPRINT1("DxgKrnl: attach fallo, FDO huerfano (sigue operativo)\n");
    }
    Ext->LowerDevice = Lower;

    /* Invoca al miniport si DpiInitialize lo registro */
    if (DxgkMiniportIsRddm() && g_MiniportInitData.DxgkDdiAddDevice)
    {
        PVOID MiniportContext = NULL;
        DPRINT1("DxgKrnl: invocando miniport DxgkDdiAddDevice=%p\n",
               g_MiniportInitData.DxgkDdiAddDevice);
        Status = g_MiniportInitData.DxgkDdiAddDevice(PhysicalDeviceObject,
                                                     &MiniportContext);
        if (!NT_SUCCESS(Status))
        {
            DPRINT1("DxgKrnl: miniport AddDevice fallo 0x%lx\n", Status);
            if (Lower) IoDetachDevice(Lower);
            IoDeleteDevice(Fdo);
            return Status;
        }
        Ext->MiniportDeviceContext = MiniportContext;
    }
    else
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

    /* Sin miniport aun: solo registra dispatches base para carga manual `sc start` */
    DriverObject->DriverExtension->AddDevice = DxgkAddDevice;
    DriverObject->MajorFunction[IRP_MJ_CREATE] = DxgkDispatchCreateClose;
    DriverObject->MajorFunction[IRP_MJ_CLOSE] = DxgkDispatchCreateClose;
    DriverObject->MajorFunction[IRP_MJ_PNP] = DxgkDispatchPnp;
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
