/*
 * PROJECT:     ReactOS Kernel - Vista+ APIs
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Io functions of Vista+
 * COPYRIGHT:   2016 Pierre Schweitzer (pierre@reactos.org)
 *              2020 Victor Perevertkin (victor.perevertkin@reactos.org)
 */

#include <ntdef.h>
#include <ntifs.h>

/*
 * El work item que reserva el propio driver con IoSizeofWorkItem(): el
 * nucleo no le puede imponer su estructura interna, asi que la que se
 * reserva es la de aqui. El driver la trata como opaca (en Windows tambien
 * lo es), de modo que lo unico que importa es que el tamano que dice
 * IoSizeofWorkItem() sea el de esta estructura.
 */
typedef struct _IO_WORKITEM_EX
{
    WORK_QUEUE_ITEM Item;
    PIO_WORKITEM_ROUTINE_EX WorkerRoutineEx;
    PIO_WORKITEM_ROUTINE WorkerRoutine;
    PVOID Context;
    PDEVICE_OBJECT DeviceObject;
    ULONG Signature;
} IO_WORKITEM_EX, *PIO_WORKITEM_EX;

#define IO_WORKITEM_EX_SIGNATURE 0x58494f57 /* 'WIOX' */

#define TAG_IOWI 'IWOI'

NTKRNLVISTAAPI
NTSTATUS
NTAPI
IoGetIrpExtraCreateParameter(IN PIRP Irp,
                             OUT PECP_LIST *ExtraCreateParameter)
{
    /* Check we have a create operation */
    if (!BooleanFlagOn(Irp->Flags, IRP_CREATE_OPERATION))
    {
        return STATUS_INVALID_PARAMETER;
    }

    /* If so, return user buffer */
    *ExtraCreateParameter = Irp->UserBuffer;
    return STATUS_SUCCESS;
}

/*
 * La rutina que encola el work item que reserva el driver: se guarda el
 * objeto de dispositivo para que no se pueda quitar mientras el trabajo
 * esta pendiente, que es lo que hace Windows.
 */
static
VOID
NTAPI
IopWorkItemExDispatch(
    PVOID Parameter)
{
    PIO_WORKITEM_EX WorkItem = (PIO_WORKITEM_EX)Parameter;

    if (WorkItem->WorkerRoutineEx)
    {
        WorkItem->WorkerRoutineEx(WorkItem->DeviceObject,
                                  WorkItem->Context,
                                  (PIO_WORKITEM)WorkItem);
    }

    if (WorkItem->DeviceObject)
    {
        ObDereferenceObject(WorkItem->DeviceObject);
        WorkItem->DeviceObject = NULL;
    }
}

/*
 * @implemented
 * El tamano del work item que el driver tiene que reservar.
 */
NTKRNLVISTAAPI
ULONG
NTAPI
IoSizeofWorkItem(
    VOID)
{
    return sizeof(IO_WORKITEM_EX);
}

/*
 * @implemented
 * Inicializa un work item reservado por el driver.
 */
NTKRNLVISTAAPI
VOID
NTAPI
IoInitializeWorkItem(
    _In_ PVOID IoWorkItem,
    _In_ PIO_WORKITEM_ROUTINE WorkerRoutine,
    _In_opt_ PVOID Context)
{
    PIO_WORKITEM_EX WorkItem = (PIO_WORKITEM_EX)IoWorkItem;

    if (!WorkItem)
    {
        return;
    }

    RtlZeroMemory(WorkItem, sizeof(*WorkItem));
    WorkItem->WorkerRoutine = WorkerRoutine;
    WorkItem->Context = Context;
    WorkItem->Signature = IO_WORKITEM_EX_SIGNATURE;
}

/*
 * @implemented
 * Libera un work item inicializado con IoInitializeWorkItem().
 */
NTKRNLVISTAAPI
VOID
NTAPI
IoUninitializeWorkItem(
    _In_ PVOID IoWorkItem)
{
    PIO_WORKITEM_EX WorkItem = (PIO_WORKITEM_EX)IoWorkItem;

    if (!WorkItem)
    {
        return;
    }

    WorkItem->Signature = 0;
    WorkItem->WorkerRoutine = NULL;
    WorkItem->WorkerRoutineEx = NULL;
    WorkItem->Context = NULL;
    WorkItem->DeviceObject = NULL;
}

/*
 * @implemented
 * Encola un work item reservado por el driver. La firma es la de Windows:
 * el objeto de dispositivo va en segundo lugar, y la routine es la variante
 * "Ex", que recibe tambien el propio work item.
 */
NTKRNLVISTAAPI
VOID
NTAPI
IoQueueWorkItemEx(
    _Inout_ PIO_WORKITEM IoWorkItem,
    _In_ PDEVICE_OBJECT DeviceObject,
    _In_ PIO_WORKITEM_ROUTINE_EX WorkerRoutine,
    _In_opt_ __drv_aliasesMem PVOID Context)
{
    PIO_WORKITEM_EX WorkItem = (PIO_WORKITEM_EX)IoWorkItem;

    if (!WorkItem || !DeviceObject || !WorkerRoutine)
    {
        return;
    }

    if (WorkItem->Signature != IO_WORKITEM_EX_SIGNATURE)
    {
        /* El work item no se inicializo con IoInitializeWorkItem(): encolar
           esto seria escribir fuera del buffer del driver. */
        return;
    }

    /* El objeto de dispositivo no se puede quitar mientras el trabajo este
       pendiente. */
    ObReferenceObject(DeviceObject);

    WorkItem->DeviceObject = DeviceObject;
    WorkItem->WorkerRoutineEx = WorkerRoutine;
    WorkItem->Context = Context;

    ExInitializeWorkItem(&WorkItem->Item, IopWorkItemExDispatch, WorkItem);
    /* La cola de trabajo retrasada corre en un hilo a PASSIVE_LEVEL: la
       routine del driver puede tocar memoria paginada. */
    ExQueueWorkItem(&WorkItem->Item, DelayedWorkQueue);
}


#if (DLL_EXPORT_VERSION < _WIN32_WINNT_VISTA)
/*
 * The kernel only exports the properties of the devices from the Vista set,
 * so the drivers that use them need this copy of the stub in the builds
 * with the Windows 5.2 export set. In the builds with the Vista set the
 * drivers use the implementation of the kernel.
 */

_IRQL_requires_max_(PASSIVE_LEVEL)
_Must_inspect_result_
NTKRNLVISTAAPI
NTSTATUS
NTAPI
IoSetDevicePropertyData(
    _In_ PDEVICE_OBJECT Pdo,
    _In_ CONST DEVPROPKEY *PropertyKey,
    _In_ LCID Lcid,
    _Reserved_ ULONG Flags,
    _In_ DEVPROPTYPE Type,
    _In_ ULONG Size,
    _In_opt_ PVOID Data)
{
    return STATUS_NOT_IMPLEMENTED;
}

_IRQL_requires_max_(PASSIVE_LEVEL)
_Must_inspect_result_
NTKRNLVISTAAPI
NTSTATUS
NTAPI
IoGetDevicePropertyData(
    _In_ PDEVICE_OBJECT Pdo,
    _In_ CONST DEVPROPKEY *PropertyKey,
    _In_ LCID Lcid,
    _Reserved_ ULONG Flags,
    _In_ ULONG Size,
    _Out_ PVOID Data,
    _Out_ PULONG RequiredSize,
    _Out_ PDEVPROPTYPE Type)
{
    return STATUS_NOT_IMPLEMENTED;
}
#endif /* (DLL_EXPORT_VERSION < _WIN32_WINNT_VISTA) */


_IRQL_requires_max_(PASSIVE_LEVEL)
_Must_inspect_result_
NTKRNLVISTAAPI
NTSTATUS
IoSetDeviceInterfacePropertyData(
    _In_ PUNICODE_STRING SymbolicLinkName,
    _In_ CONST DEVPROPKEY *PropertyKey,
    _In_ LCID Lcid,
    _In_ ULONG Flags,
    _In_ DEVPROPTYPE Type,
    _In_ ULONG Size,
    _In_reads_bytes_opt_(Size) PVOID Data)
{
    return STATUS_NOT_IMPLEMENTED;
}

NTKRNLVISTAAPI
IO_PRIORITY_HINT
NTAPI
IoGetIoPriorityHint(
    _In_ PIRP Irp)
{
    return IoPriorityNormal;
}

NTKRNLVISTAAPI
VOID
IoSetMasterIrpStatus(
    _Inout_ PIRP MasterIrp,
    _In_ NTSTATUS Status)
{
    NTSTATUS MasterStatus = MasterIrp->IoStatus.Status;

    if (Status == STATUS_FT_READ_FROM_COPY)
    {
        return;
    }

    if ((Status == STATUS_VERIFY_REQUIRED) ||
        (MasterStatus == STATUS_SUCCESS && !NT_SUCCESS(Status)) ||
        (!NT_SUCCESS(MasterStatus) && !NT_SUCCESS(Status) && Status > MasterStatus))
    {
        MasterIrp->IoStatus.Status = Status;
    }
}
