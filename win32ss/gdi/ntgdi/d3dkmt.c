/*
 * PROJECT:     ReactOS Display Driver Model
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     D3DKMT dxgkrnl callbacks
 * COPYRIGHT:   Copyright 2023 Justin Miller <justin.miller@reactos.org>
 */

#include <win32k.h>
#include <reactos/rddm/rxgkinterface.h>
#include <reactos/rddm/rddm_private.h>
#include <debug.h>

/*
 * It looks like Windows saves all the function pointers globally inside win32k.
 * Instead, we're going to keep it static to this file and keep it organized in struct
 * we obtained with the IOCTL.
 */
static REACTOS_WIN32K_DXGKRNL_INTERFACE DxgAdapterCallbacks = {0};

/* Set once the table above is filled in with the callbacks of dxgkrnl. */
static volatile BOOLEAN DxgInterfaceConnected = FALSE;

/* The device name of OpenAdapterFromDeviceName is copied to a kernel buffer
 * of this size before the provider gets to see it. */
#define DXG_MAX_DEVICE_NAME_CHARS 64

/* The private driver data of QueryAdapterInfo/Escape is bounced through a
 * kernel buffer of this size at most. */
#define DXG_MAX_PRIVATE_DRIVER_DATA (1024 * 1024)

#define DXG_PRESENT_WINDOW_SLOTS 16
#define DXG_MAX_VISIBLE_SUBRECTS 64

static PVOID DxgPresentWindows[DXG_PRESENT_WINDOW_SLOTS];
static volatile LONG DxgPresentWindowCount = 0;

static
VOID
DxgTrackPresentWindow(
    _In_ HWND hWnd)
{
    ULONG Index;

    if (!hWnd)
        return;

    for (Index = 0; Index < DXG_PRESENT_WINDOW_SLOTS; Index++)
    {
        if (DxgPresentWindows[Index] == (PVOID)hWnd)
            return;
    }

    for (Index = 0; Index < DXG_PRESENT_WINDOW_SLOTS; Index++)
    {
        if (InterlockedCompareExchangePointer(&DxgPresentWindows[Index],
                                              (PVOID)hWnd,
                                              NULL) == NULL)
        {
            InterlockedIncrement(&DxgPresentWindowCount);
            return;
        }
    }
}

VOID
FASTCALL
DxgWin32kOnWindowHidden(
    _In_ HWND hWnd)
{
    ULONG Index;
    BOOLEAN Found = FALSE;

    if (!hWnd || DxgPresentWindowCount <= 0)
        return;

    for (Index = 0; Index < DXG_PRESENT_WINDOW_SLOTS; Index++)
    {
        if (DxgPresentWindows[Index] == (PVOID)hWnd &&
            InterlockedCompareExchangePointer(&DxgPresentWindows[Index],
                                              NULL,
                                              (PVOID)hWnd) == (PVOID)hWnd)
        {
            InterlockedDecrement(&DxgPresentWindowCount);
            Found = TRUE;
        }
    }

    if (Found && DxgInterfaceConnected && DxgAdapterCallbacks.RxgkIntPfnPresent)
    {
        D3DKMT_PRESENT ClearReq;
        RECT EmptyRect;

        RtlZeroMemory(&ClearReq, sizeof(ClearReq));
        RtlZeroMemory(&EmptyRect, sizeof(EmptyRect));
        ClearReq.hWindow = hWnd;
        ClearReq.Flags.Blt = 1;
        ClearReq.SubRectCnt = 1;
        ClearReq.pSrcSubRects = &EmptyRect;
        DxgAdapterCallbacks.RxgkIntPfnPresent(&ClearReq);
    }
}

/*
 * An OpenGL driver only draws on windows of the process that calls it. The GPU
 * process of a browser gets round that with a hidden window of its own that
 * names, in a property, the window of the other process where its frames go:
 * the GPU then copies them to the screen, instead of reading them back to
 * draw them with GDI. Only the owner of a window decides on its frames.
 */
static
HWND
DxgGetPresentTarget(
    _In_ HWND hWnd)
{
    PWND Wnd;
    HANDLE Target;

    Wnd = ValidateHwndNoErr(hWnd);
    if (!Wnd || Wnd->head.pti->ppi != PsGetCurrentProcessWin32Process())
        return NULL;

    Target = UserGetProp(Wnd, AtomPresentTarget, FALSE);
    return (HWND)Target;
}

/* Tells the owner of the hidden window that this win32k knows its property */
static
VOID
DxgMarkPresentDone(
    _In_ HWND hWnd)
{
    PWND Wnd;

    UserEnterExclusive();
    Wnd = ValidateHwndNoErr(hWnd);
    if (Wnd && Wnd->head.pti->ppi == PsGetCurrentProcessWin32Process())
        UserSetProp(Wnd, AtomPresentDone, UlongToHandle(1), FALSE);
    UserLeave();
}

static
ULONG
DxgIntersectRectList(
    _In_reads_(VisCount) const RECTL *VisRects,
    _In_ ULONG VisCount,
    _In_ const RECT *ClipDst,
    _In_reads_opt_(UserCount) const RECT *UserRects,
    _In_ ULONG UserCount,
    _Out_writes_(MaxOut) RECT *OutRects,
    _In_ ULONG MaxOut)
{
    ULONG OutCount = 0;
    ULONG v, u;

    for (v = 0; v < VisCount && OutCount < MaxOut; v++)
    {
        RECT Base;

        Base.left = max(VisRects[v].left, ClipDst->left);
        Base.top = max(VisRects[v].top, ClipDst->top);
        Base.right = min(VisRects[v].right, ClipDst->right);
        Base.bottom = min(VisRects[v].bottom, ClipDst->bottom);

        if (Base.left < 0) Base.left = 0;
        if (Base.top < 0) Base.top = 0;
        if (Base.right <= Base.left || Base.bottom <= Base.top)
            continue;

        if (UserRects && UserCount > 0)
        {
            for (u = 0; u < UserCount && OutCount < MaxOut; u++)
            {
                RECT Part;

                Part.left = max(Base.left, UserRects[u].left);
                Part.top = max(Base.top, UserRects[u].top);
                Part.right = min(Base.right, UserRects[u].right);
                Part.bottom = min(Base.bottom, UserRects[u].bottom);
                if (Part.right > Part.left && Part.bottom > Part.top)
                    OutRects[OutCount++] = Part;
            }
        }
        else
        {
            OutRects[OutCount++] = Base;
        }
    }

    return OutCount;
}

/*
 * DxStartupDxgkInt: the handshake with dxgkrnl (CORE-20027).
 *
 * dxgkrnl exposes \Device\DxgKrnl. This opens it and asks for the callback
 * table with IOCTL_VIDEO_DDI_FUNC_GET_INTERFACE. The table is the provider
 * of the GdiDdDDI* syscalls: from here on win32k forwards them to dxgkrnl
 * instead of answering "I don't know".
 *
 * The handshake is done lazily (the first time a DDI syscall arrives) and
 * not at win32k startup: dxgkrnl is a service started by the SCM, so at the
 * time win32k initializes it is usually not there yet.
 */
static
NTSTATUS
DxgQueryInterface(
    _Out_ PREACTOS_WIN32K_DXGKRNL_INTERFACE Interface)
{
    UNICODE_STRING DeviceName = RTL_CONSTANT_STRING(L"\\Device\\DxgKrnl");
    DXGKRNL_WIN32K_INTERFACE_REQUEST Request;
    PFILE_OBJECT FileObject = NULL;
    PDEVICE_OBJECT DeviceObject = NULL;
    IO_STATUS_BLOCK IoStatusBlock;
    KEVENT Event;
    PIRP Irp;
    NTSTATUS Status;

    RtlZeroMemory(&Request, sizeof(Request));
    Request.Size = sizeof(Request);

    Status = IoGetDeviceObjectPointer(&DeviceName,
                                      FILE_READ_DATA,
                                      &FileObject,
                                      &DeviceObject);
    if (!NT_SUCCESS(Status))
        return Status;

    KeInitializeEvent(&Event, NotificationEvent, FALSE);

    Irp = IoBuildDeviceIoControlRequest(IOCTL_VIDEO_DDI_FUNC_GET_INTERFACE,
                                        DeviceObject,
                                        NULL,
                                        0,
                                        &Request,
                                        sizeof(Request),
                                        FALSE,
                                        &Event,
                                        &IoStatusBlock);
    if (!Irp)
    {
        ObDereferenceObject(FileObject);
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    /*
     * The table holds kernel addresses, so only a kernel caller may ask for
     * it. IoBuildDeviceIoControlRequest already marks the IRP as a kernel
     * one, this makes it explicit.
     */
    Irp->RequestorMode = KernelMode;

    Status = IoCallDriver(DeviceObject, Irp);
    if (Status == STATUS_PENDING)
    {
        (VOID)KeWaitForSingleObject(&Event, Executive, KernelMode, FALSE, NULL);
        Status = IoStatusBlock.Status;
    }

    ObDereferenceObject(FileObject);

    if (!NT_SUCCESS(Status))
        return Status;

    if (IoStatusBlock.Information < sizeof(Request))
        return STATUS_DATA_ERROR;

    RtlCopyMemory(Interface, &Request.Interface, sizeof(*Interface));

    return STATUS_SUCCESS;
}

VOID
APIENTRY
DxStartupDxgkInt(VOID)
{
    REACTOS_WIN32K_DXGKRNL_INTERFACE Interface;

    DPRINT("DxStartupDxgkInt: Entry\n");

    if (DxgInterfaceConnected)
        return;

    if (!NT_SUCCESS(DxgQueryInterface(&Interface)))
    {
        DPRINT("DxStartupDxgkInt: dxgkrnl no esta disponible\n");
        return;
    }

    RtlCopyMemory(&DxgAdapterCallbacks, &Interface, sizeof(DxgAdapterCallbacks));
    DxgInterfaceConnected = TRUE;

    DPRINT("DxStartupDxgkInt: la interfaz de dxgkrnl esta lista\n");
}

/*
 * DxgEnsureInterface: makes sure that the table of callbacks is there before
 * a syscall uses it. The handshake is only attempted once per attempt, so
 * a system without dxgkrnl does not pay for it on every call.
 */
static
BOOLEAN
DxgEnsureInterface(VOID)
{
    if (!DxgInterfaceConnected)
        DxStartupDxgkInt();

    return DxgInterfaceConnected;
}

NTSTATUS
FASTCALL
DxgWin32kSetPointerShape(
    _In_ ULONG Flags,
    _In_ UINT Width,
    _In_ UINT Height,
    _In_ UINT Pitch,
    _In_ const VOID *pPixels,
    _In_ UINT XHot,
    _In_ UINT YHot)
{
    if (!DxgEnsureInterface() || !DxgAdapterCallbacks.RxgkIntPfnSetPointerShape)
        return STATUS_NOT_SUPPORTED;

    return DxgAdapterCallbacks.RxgkIntPfnSetPointerShape(Flags,
                                                         Width,
                                                         Height,
                                                         Pitch,
                                                         pPixels,
                                                         XHot,
                                                         YHot);
}

NTSTATUS
FASTCALL
DxgWin32kSetPointerPosition(
    _In_ INT X,
    _In_ INT Y,
    _In_ BOOLEAN Visible)
{
    if (!DxgEnsureInterface() || !DxgAdapterCallbacks.RxgkIntPfnSetPointerPosition)
        return STATUS_NOT_SUPPORTED;

    return DxgAdapterCallbacks.RxgkIntPfnSetPointerPosition(X, Y, Visible);
}

/*
 * The DDI syscalls get their arguments from the address space of the calling
 * process, but the provider (dxgkrnl) runs in kernel mode. Win32k owns that
 * boundary: it copies the request to kernel memory before handing it over,
 * and copies the answer back when the provider may fill the request.
 */
static
NTSTATUS
DxgCopyFromUser(
    _Out_writes_bytes_(Size) PVOID KernelBuffer,
    _In_reads_bytes_(Size) PVOID UserBuffer,
    _In_ SIZE_T Size)
{
    NTSTATUS Status = STATUS_SUCCESS;

    if (!KernelBuffer || !UserBuffer || Size > MAXULONG)
        return STATUS_INVALID_PARAMETER;

    _SEH2_TRY
    {
        ProbeForRead(UserBuffer, (ULONG)Size, 1);
        RtlCopyMemory(KernelBuffer, UserBuffer, Size);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Status = STATUS_ACCESS_VIOLATION;
    }
    _SEH2_END;

    return Status;
}

static
NTSTATUS
DxgCopyToUser(
    _Out_writes_bytes_(Size) PVOID UserBuffer,
    _In_reads_bytes_(Size) PVOID KernelBuffer,
    _In_ SIZE_T Size)
{
    NTSTATUS Status = STATUS_SUCCESS;

    if (!KernelBuffer || !UserBuffer || Size > MAXULONG)
        return STATUS_INVALID_PARAMETER;

    _SEH2_TRY
    {
        ProbeForWrite(UserBuffer, (ULONG)Size, 1);
        RtlCopyMemory(UserBuffer, KernelBuffer, Size);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Status = STATUS_ACCESS_VIOLATION;
    }
    _SEH2_END;

    return Status;
}

/*
 * Checks that the answer can be written back before the provider is called,
 * so that a provider that fills the request does not leave the caller with
 * a half done operation.
 */
static
NTSTATUS
DxgProbeUserWritable(
    _Inout_ PVOID UserBuffer,
    _In_ SIZE_T Size)
{
    NTSTATUS Status = STATUS_SUCCESS;

    if (!UserBuffer || Size > MAXULONG)
        return STATUS_INVALID_PARAMETER;

    _SEH2_TRY
    {
        ProbeForWrite(UserBuffer, (ULONG)Size, 1);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Status = STATUS_ACCESS_VIOLATION;
    }
    _SEH2_END;

    return Status;
}

/*
 * Copies a string of the calling process into a kernel buffer, so that the
 * provider never sees a user mode pointer.
 */
static
NTSTATUS
DxgCopyStringFromUser(
    _Out_writes_(BufferChars) PWCHAR Buffer,
    _In_ SIZE_T BufferChars,
    _In_ PCWSTR UserString)
{
    NTSTATUS Status = STATUS_SUCCESS;
    SIZE_T Index;
    volatile PWCHAR Source = (volatile PWCHAR)UserString;

    if (!Buffer || !UserString || BufferChars == 0)
        return STATUS_INVALID_PARAMETER;

    _SEH2_TRY
    {
        ProbeForRead(UserString, (ULONG)(BufferChars * sizeof(WCHAR)), 1);

        for (Index = 0; Index < BufferChars; Index++)
        {
            Buffer[Index] = Source[Index];
            if (!Buffer[Index])
                break;
        }

        if (Index == BufferChars)
            Status = STATUS_BUFFER_TOO_SMALL;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Status = STATUS_ACCESS_VIOLATION;
    }
    _SEH2_END;

    if (NT_SUCCESS(Status))
        Buffer[BufferChars - 1] = L'\0';

    return Status;
}

/*
 * Forwards a request to the provider of dxgkrnl. The provider only sees a
 * kernel mode copy of the request.
 */
#define DXG_FORWARD_IN(Type, Pfn) \
    do \
    { \
        Type Request; \
        NTSTATUS Status; \
    \
        if (!DxgEnsureInterface() || !DxgAdapterCallbacks.Pfn) \
            return STATUS_PROCEDURE_NOT_FOUND; \
    \
        Status = DxgCopyFromUser(&Request, (PVOID)(ULONG_PTR)unnamedParam1, sizeof(Type)); \
        if (!NT_SUCCESS(Status)) \
            return Status; \
    \
        return DxgAdapterCallbacks.Pfn(&Request); \
    } while (0)

/*
 * El numero maximo de allocations de una peticion. Lo limita el kernel (la
 * tabla de allocations del driver), asi que el valor tiene que ser el mismo
 * que DXGKRNL_MAX_ALLOCATIONS de drivers/wddm/dxgkrnl/dxgkrnl.h.
 */
#define DXG_MAX_ALLOCATIONS_PER_REQUEST 64

/*
 * El numero maximo de buffers de historico de una peticion de SubmitCommand.
 */
#define DXG_MAX_HISTORY_BUFFERS 64

/*
 * Same, for the requests whose answer is written back to the caller.
 */
#define DXG_FORWARD_INOUT(Type, Pfn) \
    do \
    { \
        Type Request; \
        NTSTATUS Status; \
    \
        if (!DxgEnsureInterface() || !DxgAdapterCallbacks.Pfn) \
            return STATUS_PROCEDURE_NOT_FOUND; \
    \
        Status = DxgCopyFromUser(&Request, (PVOID)(ULONG_PTR)unnamedParam1, sizeof(Type)); \
        if (!NT_SUCCESS(Status)) \
            return Status; \
    \
        Status = DxgProbeUserWritable((PVOID)(ULONG_PTR)unnamedParam1, sizeof(Type)); \
        if (!NT_SUCCESS(Status)) \
            return Status; \
    \
        Status = DxgAdapterCallbacks.Pfn(&Request); \
        if (NT_SUCCESS(Status)) \
            DxgCopyToUser((PVOID)(ULONG_PTR)unnamedParam1, &Request, sizeof(Type)); \
    \
        return Status; \
    } while (0)

BOOLEAN
APIENTRY
NtGdiDdDDICheckExclusiveOwnership(VOID)
{
    /*
     * La consulta del ownership exclusivo (R5). No tiene parametros porque la
     * pregunta es sobre el proceso que llama ("tengo yo alguna fuente de
     * presentacion en exclusiva?"), asi que la responde el provider: el
     * driver de video es quien sabe quien tiene cada fuente.
     *
     * Sin provider (sin dxgkrnl) no hay ownership que consultar.
     */
    if (!DxgEnsureInterface() || !DxgAdapterCallbacks.RxgkIntPfnCheckExclusiveOwnership)
        return FALSE;

    return DxgAdapterCallbacks.RxgkIntPfnCheckExclusiveOwnership();
}

/* The Win32 priority classes, as ReactOS keeps them. */
#define DXG_PRIORITY_CLASS_IDLE   0x40
#define DXG_PRIORITY_CLASS_NORMAL 0x20
#define DXG_PRIORITY_CLASS_HIGH   0x80

/*
 * ReactOS keeps the priority class of a process in a byte and the values of
 * the Win32 priority classes are not the ones of the D3DKMT enumeration. The
 * classes that do not fit in a byte are stored as the D3DKMT value, so that
 * the answer of the Get call is still the expected one.
 */
static
D3DKMT_SCHEDULINGPRIORITYCLASS
DxgProcessPriorityToD3DKMT(
    _In_ ULONG ProcessPriorityClass)
{
    switch (ProcessPriorityClass)
    {
        case DXG_PRIORITY_CLASS_IDLE:
            return D3DKMT_SCHEDULINGPRIORITYCLASS_IDLE;
        case DXG_PRIORITY_CLASS_NORMAL:
            return D3DKMT_SCHEDULINGPRIORITYCLASS_NORMAL;
        case DXG_PRIORITY_CLASS_HIGH:
            return D3DKMT_SCHEDULINGPRIORITYCLASS_HIGH;
        default:
            break;
    }

    if (ProcessPriorityClass <= D3DKMT_SCHEDULINGPRIORITYCLASS_REALTIME)
        return (D3DKMT_SCHEDULINGPRIORITYCLASS)ProcessPriorityClass;

    return D3DKMT_SCHEDULINGPRIORITYCLASS_NORMAL;
}

static
ULONG
DxgD3DKMTToProcessPriority(
    _In_ D3DKMT_SCHEDULINGPRIORITYCLASS PriorityClass)
{
    switch (PriorityClass)
    {
        case D3DKMT_SCHEDULINGPRIORITYCLASS_IDLE:
            return DXG_PRIORITY_CLASS_IDLE;
        case D3DKMT_SCHEDULINGPRIORITYCLASS_NORMAL:
            return DXG_PRIORITY_CLASS_NORMAL;
        case D3DKMT_SCHEDULINGPRIORITYCLASS_HIGH:
            return DXG_PRIORITY_CLASS_HIGH;
        default:
            return (ULONG)PriorityClass;
    }
}

NTSTATUS
APIENTRY
NtGdiDdDDIGetProcessSchedulingPriorityClass(_In_  HANDLE unnamedParam1,
                                            _Out_ D3DKMT_SCHEDULINGPRIORITYCLASS *unnamedParam2)
{
    D3DKMT_SCHEDULINGPRIORITYCLASS PriorityClass;
    NTSTATUS Status;

    UNREFERENCED_PARAMETER(unnamedParam1);

    if (!unnamedParam2)
        return STATUS_INVALID_PARAMETER;

    PriorityClass = DxgProcessPriorityToD3DKMT(PsGetProcessPriorityClass(PsGetCurrentProcess()));

    Status = DxgCopyToUser(unnamedParam2, &PriorityClass, sizeof(PriorityClass));
    if (!NT_SUCCESS(Status))
        return Status;

    return STATUS_SUCCESS;
}

NTSTATUS
APIENTRY
NtGdiDdDDISetProcessSchedulingPriorityClass(_In_ HANDLE unnamedParam1,
                                            _In_ D3DKMT_SCHEDULINGPRIORITYCLASS unnamedParam2)
{
    UNREFERENCED_PARAMETER(unnamedParam1);

    if (unnamedParam2 > D3DKMT_SCHEDULINGPRIORITYCLASS_REALTIME)
        return STATUS_INVALID_PARAMETER;

    /* Only the scheduling priority of the calling process is affected. */
    PsSetProcessPriorityClass(PsGetCurrentProcess(),
                              DxgD3DKMTToProcessPriority(unnamedParam2));

    return STATUS_SUCCESS;
}

NTSTATUS
APIENTRY
NtGdiDdDDISharedPrimaryLockNotification(_In_ const D3DKMT_SHAREDPRIMARYLOCKNOTIFICATION* unnamedParam1)
{
    UNREFERENCED_PARAMETER(unnamedParam1);

    /* There is no shared primary surface without DWM. */
    return STATUS_NOT_SUPPORTED;
}

NTSTATUS
APIENTRY
NtGdiDdDDISharedPrimaryUnLockNotification(_In_ const D3DKMT_SHAREDPRIMARYUNLOCKNOTIFICATION* unnamedParam1)
{
    UNREFERENCED_PARAMETER(unnamedParam1);

    /* There is no shared primary surface without DWM. */
    return STATUS_NOT_SUPPORTED;
}

NTSTATUS
APIENTRY
NtGdiDdDDIOpenAdapterFromGdiDisplayName(_Inout_ D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME* unnamedParam1)
{
    D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME Request;
    NTSTATUS Status;

    if (!DxgEnsureInterface() || !DxgAdapterCallbacks.RxgkIntPfnOpenAdapterFromGdiDisplayName)
        return STATUS_PROCEDURE_NOT_FOUND;

    Status = DxgCopyFromUser(&Request, (PVOID)(ULONG_PTR)unnamedParam1, sizeof(Request));
    if (!NT_SUCCESS(Status))
        return Status;

    Status = DxgProbeUserWritable(unnamedParam1, sizeof(Request));
    if (!NT_SUCCESS(Status))
        return Status;

    Status = DxgAdapterCallbacks.RxgkIntPfnOpenAdapterFromGdiDisplayName(&Request);
    if (NT_SUCCESS(Status))
        DxgCopyToUser(unnamedParam1, &Request, sizeof(Request));

    return Status;
}

NTSTATUS
APIENTRY
NtGdiDdDDIOpenAdapterFromHdc(_Inout_ D3DKMT_OPENADAPTERFROMHDC* unnamedParam1)
{
    D3DKMT_OPENADAPTERFROMHDC Request;
    NTSTATUS Status;

    if (!DxgEnsureInterface() || !DxgAdapterCallbacks.RxgkIntPfnOpenAdapterFromHdc)
        return STATUS_PROCEDURE_NOT_FOUND;

    Status = DxgCopyFromUser(&Request, (PVOID)(ULONG_PTR)unnamedParam1, sizeof(Request));
    if (!NT_SUCCESS(Status))
        return Status;

    Status = DxgProbeUserWritable(unnamedParam1, sizeof(Request));
    if (!NT_SUCCESS(Status))
        return Status;

    Status = DxgAdapterCallbacks.RxgkIntPfnOpenAdapterFromHdc(&Request);
    if (NT_SUCCESS(Status))
        DxgCopyToUser(unnamedParam1, &Request, sizeof(Request));

    return Status;
}

NTSTATUS
APIENTRY
NtGdiDdDDIOpenAdapterFromDeviceName(_Inout_ D3DKMT_OPENADAPTERFROMDEVICENAME* unnamedParam1)
{
    D3DKMT_OPENADAPTERFROMDEVICENAME Request;
    WCHAR DeviceName[DXG_MAX_DEVICE_NAME_CHARS];
    PCWSTR UserDeviceName;
    NTSTATUS Status;

    if (!DxgEnsureInterface() || !DxgAdapterCallbacks.RxgkIntPfnOpenAdapterFromDeviceName)
        return STATUS_PROCEDURE_NOT_FOUND;

    Status = DxgCopyFromUser(&Request, (PVOID)(ULONG_PTR)unnamedParam1, sizeof(Request));
    if (!NT_SUCCESS(Status))
        return Status;

    Status = DxgProbeUserWritable(unnamedParam1, sizeof(Request));
    if (!NT_SUCCESS(Status))
        return Status;

    UserDeviceName = Request.pDeviceName;
    if (UserDeviceName)
    {
        Status = DxgCopyStringFromUser(DeviceName,
                                       ARRAYSIZE(DeviceName),
                                       UserDeviceName);
        if (!NT_SUCCESS(Status))
            return Status;

        Request.pDeviceName = DeviceName;
    }

    Status = DxgAdapterCallbacks.RxgkIntPfnOpenAdapterFromDeviceName(&Request);

    if (NT_SUCCESS(Status))
    {
        /* The provider must not leave the address of the kernel buffer in
         * the answer that goes back to the caller. */
        Request.pDeviceName = UserDeviceName;
        DxgCopyToUser(unnamedParam1, &Request, sizeof(Request));
    }

    return Status;
}


/*
 * The following APIs all have the same idea.
 * Most of the parameters are stuffed in custom typedefs with a bunch of types inside them.
 * The idea here is this:
 * if we're dealing with a d3dkmt API that directly calls into a miniport if the function pointer doesn't
 * exist we're returning STATUS_PROCEDURE_NOT_FOUND.
 *
 * This essentially means the Dxgkrnl interface was never made as Win32k doesn't do any handling for these routines.
 */

NTSTATUS
APIENTRY
NtGdiDdDDICreateAllocation(_Inout_ D3DKMT_CREATEALLOCATION* unnamedParam1)
{
    D3DKMT_CREATEALLOCATION Request;
    D3DKMT_CREATESTANDARDALLOCATION *StandardAllocation = NULL;
    D3DDDI_ALLOCATIONINFO *AllocationInfo = NULL;
    PVOID UserAllocationInfo;
    PVOID UserStandardAllocation;
    PVOID UserPrivDriverData = NULL;
    PVOID KernelPrivDriverData = NULL;
    PVOID *UserAllocPriv = NULL;
    PVOID *KernelAllocPriv = NULL;
    ULONG i;
    NTSTATUS Status;

    if (!DxgEnsureInterface() || !DxgAdapterCallbacks.RxgkIntPfnCreateAllocation)
        return STATUS_PROCEDURE_NOT_FOUND;

    Status = DxgCopyFromUser(&Request, (PVOID)(ULONG_PTR)unnamedParam1, sizeof(Request));
    if (!NT_SUCCESS(Status))
        return Status;

    if (Request.NumAllocations == 0 ||
        Request.NumAllocations > DXG_MAX_ALLOCATIONS_PER_REQUEST)
    {
        return STATUS_INVALID_PARAMETER;
    }

    UserAllocationInfo = (PVOID)(ULONG_PTR)Request.pAllocationInfo;
    UserStandardAllocation = (PVOID)(ULONG_PTR)Request.pStandardAllocation;
    UserPrivDriverData = (PVOID)(ULONG_PTR)Request.pPrivateDriverData;

    if (UserPrivDriverData && Request.PrivateDriverDataSize)
    {
        if (Request.PrivateDriverDataSize > DXG_MAX_PRIVATE_DRIVER_DATA)
            return STATUS_INVALID_PARAMETER;

        KernelPrivDriverData = ExAllocatePoolWithTag(NonPagedPool,
                                                     Request.PrivateDriverDataSize,
                                                     'dXaD');
        if (!KernelPrivDriverData)
            return STATUS_INSUFFICIENT_RESOURCES;

        Status = DxgCopyFromUser(KernelPrivDriverData,
                                 UserPrivDriverData,
                                 Request.PrivateDriverDataSize);
        if (!NT_SUCCESS(Status))
        {
            ExFreePoolWithTag(KernelPrivDriverData, 'dXaD');
            return Status;
        }
        Request.pPrivateDriverData = KernelPrivDriverData;
    }

    if (Request.pStandardAllocation)
    {
        StandardAllocation = ExAllocatePoolWithTag(NonPagedPool,
                                                   sizeof(D3DKMT_CREATESTANDARDALLOCATION),
                                                   'dXaS');
        if (!StandardAllocation)
        {
            Status = STATUS_INSUFFICIENT_RESOURCES;
            goto Cleanup;
        }

        Status = DxgCopyFromUser(StandardAllocation,
                                 (PVOID)(ULONG_PTR)Request.pStandardAllocation,
                                 sizeof(D3DKMT_CREATESTANDARDALLOCATION));
        if (!NT_SUCCESS(Status))
            goto Cleanup;

        Request.pStandardAllocation = StandardAllocation;
    }

    AllocationInfo = ExAllocatePoolWithTag(NonPagedPool,
                                            Request.NumAllocations * sizeof(D3DDDI_ALLOCATIONINFO),
                                            'dXaI');
    UserAllocPriv = ExAllocatePoolWithTag(NonPagedPool,
                                          Request.NumAllocations * sizeof(PVOID),
                                          'dXaU');
    KernelAllocPriv = ExAllocatePoolWithTag(NonPagedPool,
                                            Request.NumAllocations * sizeof(PVOID),
                                            'dXaK');
    if (!AllocationInfo || !UserAllocPriv || !KernelAllocPriv)
    {
        Status = STATUS_INSUFFICIENT_RESOURCES;
        goto Cleanup;
    }

    RtlZeroMemory(UserAllocPriv, Request.NumAllocations * sizeof(PVOID));
    RtlZeroMemory(KernelAllocPriv, Request.NumAllocations * sizeof(PVOID));

    Status = DxgCopyFromUser(AllocationInfo,
                             UserAllocationInfo,
                             Request.NumAllocations * sizeof(D3DDDI_ALLOCATIONINFO));
    if (!NT_SUCCESS(Status))
        goto Cleanup;

    for (i = 0; i < Request.NumAllocations; i++)
    {
        UserAllocPriv[i] = (PVOID)(ULONG_PTR)AllocationInfo[i].pPrivateDriverData;
        if (UserAllocPriv[i] && AllocationInfo[i].PrivateDriverDataSize)
        {
            if (AllocationInfo[i].PrivateDriverDataSize > DXG_MAX_PRIVATE_DRIVER_DATA)
            {
                Status = STATUS_INVALID_PARAMETER;
                goto Cleanup;
            }
            KernelAllocPriv[i] = ExAllocatePoolWithTag(NonPagedPool,
                                                       AllocationInfo[i].PrivateDriverDataSize,
                                                       'dXaP');
            if (!KernelAllocPriv[i])
            {
                Status = STATUS_INSUFFICIENT_RESOURCES;
                goto Cleanup;
            }
            Status = DxgCopyFromUser(KernelAllocPriv[i],
                                     UserAllocPriv[i],
                                     AllocationInfo[i].PrivateDriverDataSize);
            if (!NT_SUCCESS(Status))
                goto Cleanup;
            AllocationInfo[i].pPrivateDriverData = KernelAllocPriv[i];
        }
    }

    Request.pAllocationInfo = AllocationInfo;

    Status = DxgAdapterCallbacks.RxgkIntPfnCreateAllocation(&Request);
    if (!NT_SUCCESS(Status))
        DPRINT1("DxgWin32k: CreateAllocation fallo 0x%lx (num=%lu)\n",
                (ULONG)Status, (ULONG)Request.NumAllocations);

    if (NT_SUCCESS(Status))
    {
        for (i = 0; i < Request.NumAllocations; i++)
        {
            if (KernelAllocPriv[i] && UserAllocPriv[i])
            {
                DxgCopyToUser(UserAllocPriv[i],
                              KernelAllocPriv[i],
                              AllocationInfo[i].PrivateDriverDataSize);
            }
            AllocationInfo[i].pPrivateDriverData = UserAllocPriv[i];
        }

        if (KernelPrivDriverData && UserPrivDriverData)
            DxgCopyToUser(UserPrivDriverData, KernelPrivDriverData, Request.PrivateDriverDataSize);

        DxgCopyToUser(UserAllocationInfo,
                      AllocationInfo,
                      Request.NumAllocations * sizeof(D3DDDI_ALLOCATIONINFO));

        Request.pAllocationInfo = (D3DDDI_ALLOCATIONINFO *)UserAllocationInfo;
        Request.pStandardAllocation = (D3DKMT_CREATESTANDARDALLOCATION *)UserStandardAllocation;
        Request.pPrivateDriverData = UserPrivDriverData;

        DxgCopyToUser((PVOID)(ULONG_PTR)unnamedParam1, &Request, sizeof(Request));
    }

Cleanup:
    if (KernelAllocPriv)
    {
        for (i = 0; i < Request.NumAllocations; i++)
        {
            if (KernelAllocPriv[i])
                ExFreePoolWithTag(KernelAllocPriv[i], 'dXaP');
        }
        ExFreePoolWithTag(KernelAllocPriv, 'dXaK');
    }
    if (UserAllocPriv)
        ExFreePoolWithTag(UserAllocPriv, 'dXaU');
    if (AllocationInfo)
        ExFreePoolWithTag(AllocationInfo, 'dXaI');
    if (StandardAllocation)
        ExFreePoolWithTag(StandardAllocation, 'dXaS');
    if (KernelPrivDriverData)
        ExFreePoolWithTag(KernelPrivDriverData, 'dXaD');

    return Status;
}

NTSTATUS
APIENTRY
NtGdiDdDDICheckMonitorPowerState(_In_ const D3DKMT_CHECKMONITORPOWERSTATE* unnamedParam1)
{
    DXG_FORWARD_IN(D3DKMT_CHECKMONITORPOWERSTATE, RxgkIntPfnCheckMonitorPowerState);
}

NTSTATUS
APIENTRY
NtGdiDdDDICheckOcclusion(_In_ const D3DKMT_CHECKOCCLUSION* unnamedParam1)
{
    DXG_FORWARD_IN(D3DKMT_CHECKOCCLUSION, RxgkIntPfnCheckOcclusion);
}


NTSTATUS
APIENTRY
NtGdiDdDDICloseAdapter(_In_ const D3DKMT_CLOSEADAPTER* unnamedParam1)
{
    DXG_FORWARD_IN(D3DKMT_CLOSEADAPTER, RxgkIntPfnCloseAdapter);
}

NTSTATUS
APIENTRY
NtGdiDdDDICreateContext(_Inout_ D3DKMT_CREATECONTEXT* unnamedParam1)
{
    D3DKMT_CREATECONTEXT Request;
    PVOID UserPriv = NULL;
    PVOID KernelPriv = NULL;
    NTSTATUS Status;

    if (!DxgEnsureInterface() || !DxgAdapterCallbacks.RxgkIntPfnCreateContext)
        return STATUS_PROCEDURE_NOT_FOUND;

    Status = DxgCopyFromUser(&Request, (PVOID)(ULONG_PTR)unnamedParam1, sizeof(Request));
    if (!NT_SUCCESS(Status))
        return Status;

    Status = DxgProbeUserWritable(unnamedParam1, sizeof(Request));
    if (!NT_SUCCESS(Status))
        return Status;

    UserPriv = (PVOID)(ULONG_PTR)Request.pPrivateDriverData;
    if (UserPriv && Request.PrivateDriverDataSize)
    {
        if (Request.PrivateDriverDataSize > DXG_MAX_PRIVATE_DRIVER_DATA)
            return STATUS_INVALID_PARAMETER;

        KernelPriv = ExAllocatePoolWithTag(NonPagedPool, Request.PrivateDriverDataSize, 'dXcP');
        if (!KernelPriv)
            return STATUS_INSUFFICIENT_RESOURCES;

        Status = DxgCopyFromUser(KernelPriv, UserPriv, Request.PrivateDriverDataSize);
        if (!NT_SUCCESS(Status))
        {
            ExFreePoolWithTag(KernelPriv, 'dXcP');
            return Status;
        }
        Request.pPrivateDriverData = KernelPriv;
    }

    Status = DxgAdapterCallbacks.RxgkIntPfnCreateContext(&Request);
    if (NT_SUCCESS(Status))
    {
        if (KernelPriv && UserPriv)
            DxgCopyToUser(UserPriv, KernelPriv, Request.PrivateDriverDataSize);
        Request.pPrivateDriverData = UserPriv;
        DxgCopyToUser(unnamedParam1, &Request, sizeof(Request));
    }
    else
    {
        DPRINT1("DxgWin32k: CreateContext fallo 0x%lx\n", (ULONG)Status);
    }

    if (KernelPriv)
    {
        ExFreePoolWithTag(KernelPriv, 'dXcP');
    }

    return Status;
}

NTSTATUS
APIENTRY
NtGdiDdDDICreateDevice(_Inout_ D3DKMT_CREATEDEVICE* unnamedParam1)
{
    DXG_FORWARD_INOUT(D3DKMT_CREATEDEVICE, RxgkIntPfnCreateDevice);
}

NTSTATUS
APIENTRY
NtGdiDdDDICreateOverlay(_Inout_ D3DKMT_CREATEOVERLAY* unnamedParam1)
{
    DXG_FORWARD_INOUT(D3DKMT_CREATEOVERLAY, RxgkIntPfnCreateOverlay);
}

NTSTATUS
APIENTRY
NtGdiDdDDICreateSynchronizationObject(_Inout_ D3DKMT_CREATESYNCHRONIZATIONOBJECT* unnamedParam1)
{
    DXG_FORWARD_INOUT(D3DKMT_CREATESYNCHRONIZATIONOBJECT, RxgkIntPfnCreateSynchronizationObject);
}

NTSTATUS
APIENTRY
NtGdiDdDDIDestroyAllocation(_In_ const D3DKMT_DESTROYALLOCATION* unnamedParam1)
{
    D3DKMT_DESTROYALLOCATION Request;
    D3DKMT_HANDLE *AllocationList = NULL;
    NTSTATUS Status;

    if (!DxgEnsureInterface() || !DxgAdapterCallbacks.RxgkIntPfnDestroyAllocation)
        return STATUS_PROCEDURE_NOT_FOUND;

    Status = DxgCopyFromUser(&Request, (PVOID)(ULONG_PTR)unnamedParam1, sizeof(Request));
    if (!NT_SUCCESS(Status))
        return Status;

    if (Request.AllocationCount > DXG_MAX_ALLOCATIONS_PER_REQUEST)
        return STATUS_INVALID_PARAMETER;

    if (Request.AllocationCount == 0)
    {
        if (!Request.hResource)
            return STATUS_INVALID_PARAMETER;
        Request.phAllocationList = NULL;
        return DxgAdapterCallbacks.RxgkIntPfnDestroyAllocation(&Request);
    }

    /* El array de handles es del proceso que llama: se rebota a kernel. */
    AllocationList = ExAllocatePoolWithTag(NonPagedPool,
                                            Request.AllocationCount * sizeof(D3DKMT_HANDLE),
                                            'dXaL');
    if (!AllocationList)
        return STATUS_INSUFFICIENT_RESOURCES;

    Status = DxgCopyFromUser(AllocationList,
                             (PVOID)(ULONG_PTR)Request.phAllocationList,
                             Request.AllocationCount * sizeof(D3DKMT_HANDLE));
    if (!NT_SUCCESS(Status))
    {
        ExFreePoolWithTag(AllocationList, 'dXaL');
        return Status;
    }

    Request.phAllocationList = AllocationList;

    Status = DxgAdapterCallbacks.RxgkIntPfnDestroyAllocation(&Request);

    ExFreePoolWithTag(AllocationList, 'dXaL');

    return Status;
}

NTSTATUS
APIENTRY
NtGdiDdDDIDestroyContext(_In_ const D3DKMT_DESTROYCONTEXT* unnamedParam1)
{
    DXG_FORWARD_IN(D3DKMT_DESTROYCONTEXT, RxgkIntPfnDestroyContext);
}

NTSTATUS
APIENTRY
NtGdiDdDDIDestroyDevice(_In_ const D3DKMT_DESTROYDEVICE* unnamedParam1)
{
    DXG_FORWARD_IN(D3DKMT_DESTROYDEVICE, RxgkIntPfnDestroyDevice);
}

NTSTATUS
APIENTRY
NtGdiDdDDIDestroyOverlay(_In_ const D3DKMT_DESTROYOVERLAY* unnamedParam1)
{
    DXG_FORWARD_IN(D3DKMT_DESTROYOVERLAY, RxgkIntPfnDestroyOverlay);
}

NTSTATUS
APIENTRY
NtGdiDdDDIDestroySynchronizationObject(_In_ const D3DKMT_DESTROYSYNCHRONIZATIONOBJECT* unnamedParam1)
{
    DXG_FORWARD_IN(D3DKMT_DESTROYSYNCHRONIZATIONOBJECT, RxgkIntPfnDestroySynchronizationObject);
}

NTSTATUS
APIENTRY
NtGdiDdDDIEscape(_In_ const D3DKMT_ESCAPE* unnamedParam1)
{
    D3DKMT_ESCAPE Request;
    PVOID UserPriv = NULL;
    PVOID KernelPriv = NULL;
    NTSTATUS Status;

    if (!DxgEnsureInterface() || !DxgAdapterCallbacks.RxgkIntPfnEscape)
        return STATUS_PROCEDURE_NOT_FOUND;

    Status = DxgCopyFromUser(&Request, (PVOID)(ULONG_PTR)unnamedParam1, sizeof(Request));
    if (!NT_SUCCESS(Status))
        return Status;

    UserPriv = (PVOID)(ULONG_PTR)Request.pPrivateDriverData;
    if (UserPriv && Request.PrivateDriverDataSize)
    {
        if (Request.PrivateDriverDataSize > DXG_MAX_PRIVATE_DRIVER_DATA)
            return STATUS_INVALID_PARAMETER;

        KernelPriv = ExAllocatePoolWithTag(NonPagedPool, Request.PrivateDriverDataSize, 'dXeP');
        if (!KernelPriv)
            return STATUS_INSUFFICIENT_RESOURCES;

        Status = DxgCopyFromUser(KernelPriv, UserPriv, Request.PrivateDriverDataSize);
        if (!NT_SUCCESS(Status))
        {
            ExFreePoolWithTag(KernelPriv, 'dXeP');
            return Status;
        }
        Request.pPrivateDriverData = KernelPriv;
    }

    Status = DxgAdapterCallbacks.RxgkIntPfnEscape(&Request);
    if (NT_SUCCESS(Status) && KernelPriv && UserPriv)
        DxgCopyToUser(UserPriv, KernelPriv, Request.PrivateDriverDataSize);

    if (KernelPriv)
        ExFreePoolWithTag(KernelPriv, 'dXeP');

    return Status;
}

NTSTATUS
APIENTRY
NtGdiDdDDIFlipOverlay(_In_ const D3DKMT_FLIPOVERLAY* unnamedParam1)
{
    DXG_FORWARD_IN(D3DKMT_FLIPOVERLAY, RxgkIntPfnFlipOverlay);
}

NTSTATUS
APIENTRY
NtGdiDdDDIGetContextSchedulingPriority(_Inout_ D3DKMT_GETCONTEXTSCHEDULINGPRIORITY* unnamedParam1)
{
    DXG_FORWARD_INOUT(D3DKMT_GETCONTEXTSCHEDULINGPRIORITY, RxgkIntPfnGetContextSchedulingPriority);
}

NTSTATUS
APIENTRY
NtGdiDdDDIGetDeviceState(_Inout_ D3DKMT_GETDEVICESTATE* unnamedParam1)
{
    DXG_FORWARD_INOUT(D3DKMT_GETDEVICESTATE, RxgkIntPfnGetDeviceState);
}

NTSTATUS
APIENTRY
NtGdiDdDDIGetDisplayModeList(_Inout_ D3DKMT_GETDISPLAYMODELIST* unnamedParam1)
{
    D3DKMT_GETDISPLAYMODELIST Request;
    D3DKMT_DISPLAYMODE *UserModes = NULL;
    D3DKMT_DISPLAYMODE *KernelModes = NULL;
    NTSTATUS Status;

    if (!DxgEnsureInterface() || !DxgAdapterCallbacks.RxgkIntPfnGetDisplayModeList)
        return STATUS_PROCEDURE_NOT_FOUND;

    Status = DxgCopyFromUser(&Request, (PVOID)(ULONG_PTR)unnamedParam1, sizeof(Request));
    if (!NT_SUCCESS(Status))
        return Status;

    Status = DxgProbeUserWritable(unnamedParam1, sizeof(Request));
    if (!NT_SUCCESS(Status))
        return Status;

    UserModes = (D3DKMT_DISPLAYMODE *)(ULONG_PTR)Request.pModeList;
    if (UserModes && Request.ModeCount)
    {
        if (Request.ModeCount > 256)
            return STATUS_INVALID_PARAMETER;

        KernelModes = ExAllocatePoolWithTag(NonPagedPool,
                                            Request.ModeCount * sizeof(D3DKMT_DISPLAYMODE),
                                            'dXmL');
        if (!KernelModes)
            return STATUS_INSUFFICIENT_RESOURCES;

        RtlZeroMemory(KernelModes, Request.ModeCount * sizeof(D3DKMT_DISPLAYMODE));
        Request.pModeList = KernelModes;
    }

    Status = DxgAdapterCallbacks.RxgkIntPfnGetDisplayModeList(&Request);
    if (NT_SUCCESS(Status))
    {
        if (KernelModes && UserModes && Request.ModeCount)
        {
            DxgCopyToUser(UserModes,
                          KernelModes,
                          Request.ModeCount * sizeof(D3DKMT_DISPLAYMODE));
        }
        Request.pModeList = UserModes;
        DxgCopyToUser(unnamedParam1, &Request, sizeof(Request));
    }

    if (KernelModes)
        ExFreePoolWithTag(KernelModes, 'dXmL');

    return Status;
}

NTSTATUS
APIENTRY
NtGdiDdDDIGetMultisampleMethodList(_Inout_ D3DKMT_GETMULTISAMPLEMETHODLIST* unnamedParam1)
{
    D3DKMT_GETMULTISAMPLEMETHODLIST Request;
    D3DKMT_MULTISAMPLEMETHOD *UserMethods = NULL;
    D3DKMT_MULTISAMPLEMETHOD *KernelMethods = NULL;
    ULONG OrigCount;
    NTSTATUS Status;

    if (!DxgEnsureInterface() || !DxgAdapterCallbacks.RxgkIntPfnGetMultisampleMethodList)
        return STATUS_PROCEDURE_NOT_FOUND;

    Status = DxgCopyFromUser(&Request, (PVOID)(ULONG_PTR)unnamedParam1, sizeof(Request));
    if (!NT_SUCCESS(Status))
        return Status;

    Status = DxgProbeUserWritable(unnamedParam1, sizeof(Request));
    if (!NT_SUCCESS(Status))
        return Status;

    UserMethods = (D3DKMT_MULTISAMPLEMETHOD *)(ULONG_PTR)Request.pMethodList;
    OrigCount = Request.MethodCount;
    if (UserMethods && OrigCount)
    {
        if (OrigCount > 64)
            return STATUS_INVALID_PARAMETER;

        KernelMethods = ExAllocatePoolWithTag(NonPagedPool,
                                              OrigCount * sizeof(D3DKMT_MULTISAMPLEMETHOD),
                                              'dXmM');
        if (!KernelMethods)
            return STATUS_INSUFFICIENT_RESOURCES;

        RtlZeroMemory(KernelMethods, OrigCount * sizeof(D3DKMT_MULTISAMPLEMETHOD));
        Request.pMethodList = KernelMethods;
    }

    Status = DxgAdapterCallbacks.RxgkIntPfnGetMultisampleMethodList(&Request);
    if (NT_SUCCESS(Status))
    {
        if (KernelMethods && UserMethods && Request.MethodCount)
        {
            ULONG CopyCount = min(Request.MethodCount, OrigCount);
            DxgCopyToUser(UserMethods,
                          KernelMethods,
                          CopyCount * sizeof(D3DKMT_MULTISAMPLEMETHOD));
        }
        Request.pMethodList = UserMethods;
        DxgCopyToUser(unnamedParam1, &Request, sizeof(Request));
    }

    if (KernelMethods)
        ExFreePoolWithTag(KernelMethods, 'dXmM');

    return Status;
}

NTSTATUS
APIENTRY
NtGdiDdDDIGetPresentHistory(_Inout_ D3DKMT_GETPRESENTHISTORY* unnamedParam1)
{
    DXG_FORWARD_INOUT(D3DKMT_GETPRESENTHISTORY, RxgkIntPfnGetPresentHistory);
}

NTSTATUS
APIENTRY
NtGdiDdDDIGetRuntimeData(_In_ const D3DKMT_GETRUNTIMEDATA* unnamedParam1)
{
    DXG_FORWARD_IN(D3DKMT_GETRUNTIMEDATA, RxgkIntPfnGetRuntimeData);
}

NTSTATUS
APIENTRY
NtGdiDdDDIGetScanLine(_In_ D3DKMT_GETSCANLINE* unnamedParam1)
{
    DXG_FORWARD_INOUT(D3DKMT_GETSCANLINE, RxgkIntPfnGetScanLine);
}

NTSTATUS
APIENTRY
NtGdiDdDDIGetSharedPrimaryHandle(_Inout_ D3DKMT_GETSHAREDPRIMARYHANDLE* unnamedParam1)
{
    DXG_FORWARD_INOUT(D3DKMT_GETSHAREDPRIMARYHANDLE, RxgkIntPfnGetSharedPrimaryHandle);
}

NTSTATUS
APIENTRY
NtGdiDdDDIInvalidateActiveVidPn(_In_ const D3DKMT_INVALIDATEACTIVEVIDPN* unnamedParam1)
{
    DXG_FORWARD_IN(D3DKMT_INVALIDATEACTIVEVIDPN, RxgkIntPfnInvalidateActiveVidPn);
}

NTSTATUS
APIENTRY
NtGdiDdDDILock(_Inout_ D3DKMT_LOCK* unnamedParam1)
{
    DXG_FORWARD_INOUT(D3DKMT_LOCK, RxgkIntPfnLock);
}

NTSTATUS
APIENTRY
NtGdiDdDDIOpenResource(_Inout_ D3DKMT_OPENRESOURCE* unnamedParam1)
{
    DXG_FORWARD_INOUT(D3DKMT_OPENRESOURCE, RxgkIntPfnOpenResource);
}

NTSTATUS
APIENTRY
NtGdiDdDDIPollDisplayChildren(_In_ const D3DKMT_POLLDISPLAYCHILDREN* unnamedParam1)
{
    DXG_FORWARD_IN(D3DKMT_POLLDISPLAYCHILDREN, RxgkIntPfnPollDisplayChildren);
}

NTSTATUS
APIENTRY
NtGdiDdDDIPresent(_In_ D3DKMT_PRESENT* unnamedParam1)
{
    D3DKMT_PRESENT Request;
    const RECT *UserSubRects = NULL;
    RECT *KernelSubRects = NULL;
    HWND MarkHwnd = NULL;
#if (DXGKDDI_INTERFACE_VERSION >= DXGKDDI_INTERFACE_VERSION_WDDM2_0)
    PVOID UserPriv = NULL;
    PVOID KernelPriv = NULL;
#endif
    NTSTATUS Status;

    if (!DxgEnsureInterface() || !DxgAdapterCallbacks.RxgkIntPfnPresent)
        return STATUS_PROCEDURE_NOT_FOUND;

    Status = DxgCopyFromUser(&Request, (PVOID)(ULONG_PTR)unnamedParam1, sizeof(Request));
    if (!NT_SUCCESS(Status))
        return Status;

    UserSubRects = (const RECT *)(ULONG_PTR)Request.pSrcSubRects;
    if (UserSubRects && Request.SubRectCnt > 0)
    {
        if (Request.SubRectCnt > 1024)
            return STATUS_INVALID_PARAMETER;

        KernelSubRects = ExAllocatePoolWithTag(NonPagedPool,
                                               Request.SubRectCnt * sizeof(RECT),
                                               'dXpR');
        if (!KernelSubRects)
            return STATUS_INSUFFICIENT_RESOURCES;

        Status = DxgCopyFromUser(KernelSubRects,
                                 (PVOID)UserSubRects,
                                 Request.SubRectCnt * sizeof(RECT));
        if (!NT_SUCCESS(Status))
        {
            ExFreePoolWithTag(KernelSubRects, 'dXpR');
            return Status;
        }
        Request.pSrcSubRects = KernelSubRects;
    }

    if (Request.hWindow && !Request.hDestination)
    {
        HWND TargetHwnd = (HWND)(ULONG_PTR)Request.hWindow;
        HWND RealHwnd;
        PWND Wnd;
        RECTL ClientRect;
        RECT VisibleRects[DXG_MAX_VISIBLE_SUBRECTS];
        ULONG VisibleCount = 0;
        BOOLEAN HaveWindowClip = FALSE;
        static PVOID LastWindow = NULL;
        static LONG LastLeft = 0, LastTop = 0;
        static volatile LONG TraceCount = 0;

        RtlZeroMemory(&ClientRect, sizeof(ClientRect));

        UserEnterShared();
        RealHwnd = DxgGetPresentTarget(TargetHwnd);
        if (RealHwnd)
        {
            Wnd = ValidateHwndNoErr(TargetHwnd);
            if (!UserGetProp(Wnd, AtomPresentDone, FALSE))
                MarkHwnd = TargetHwnd;
            TargetHwnd = RealHwnd;
            Request.hWindow = RealHwnd;
        }
        Wnd = UserGetWindowObject(TargetHwnd);
        if (Wnd)
        {
            ULONG Index;

            HaveWindowClip = TRUE;
            ClientRect = Wnd->rcClient;
            if (Request.DstRect.right <= Request.DstRect.left ||
                Request.DstRect.bottom <= Request.DstRect.top)
            {
                Request.DstRect.left = ClientRect.left;
                Request.DstRect.top = ClientRect.top;
                Request.DstRect.right = ClientRect.right;
                Request.DstRect.bottom = ClientRect.bottom;
            }
            else
            {
                Request.DstRect.left += ClientRect.left;
                Request.DstRect.top += ClientRect.top;
                Request.DstRect.right += ClientRect.left;
                Request.DstRect.bottom += ClientRect.top;
            }

            if (KernelSubRects)
            {
                for (Index = 0; Index < Request.SubRectCnt; Index++)
                {
                    KernelSubRects[Index].left += ClientRect.left;
                    KernelSubRects[Index].top += ClientRect.top;
                    KernelSubRects[Index].right += ClientRect.left;
                    KernelSubRects[Index].bottom += ClientRect.top;
                }
            }

            if ((Wnd->style & WS_VISIBLE) &&
                !(Wnd->style & WS_MINIMIZE) &&
                ClientRect.right > ClientRect.left &&
                ClientRect.bottom > ClientRect.top)
            {
                PREGION VisRgn = VIS_ComputeVisibleRegion(Wnd, TRUE, TRUE, TRUE);
                if (VisRgn)
                {
                    if (VisRgn->rdh.nCount > 0 && VisRgn->Buffer)
                    {
                        VisibleCount = DxgIntersectRectList(VisRgn->Buffer,
                                                            VisRgn->rdh.nCount,
                                                            &Request.DstRect,
                                                            KernelSubRects,
                                                            Request.SubRectCnt,
                                                            VisibleRects,
                                                            DXG_MAX_VISIBLE_SUBRECTS);
                    }
                    REGION_Delete(VisRgn);
                }
            }
        }
        else
        {
            /* Ventana destruida: limpiar recorte y omitir Blit. */
            HaveWindowClip = TRUE;
            VisibleCount = 0;
        }
        UserLeave();

        if (HaveWindowClip)
        {
            RECT *ClipSubRects;
            ULONG AllocCount = VisibleCount ? VisibleCount : 1;

            ClipSubRects = ExAllocatePoolWithTag(NonPagedPool,
                                                 AllocCount * sizeof(RECT),
                                                 'dXpR');
            if (!ClipSubRects)
            {
                if (KernelSubRects)
                    ExFreePoolWithTag(KernelSubRects, 'dXpR');
                return STATUS_INSUFFICIENT_RESOURCES;
            }

            if (VisibleCount > 0)
            {
                RtlCopyMemory(ClipSubRects, VisibleRects, VisibleCount * sizeof(RECT));
                DxgTrackPresentWindow(TargetHwnd);
            }
            else
            {
                /* Subrectangulo vacio: senala ventana oculta/ocluida a dxgkrnl. */
                RtlZeroMemory(&ClipSubRects[0], sizeof(RECT));
            }

            if (KernelSubRects)
                ExFreePoolWithTag(KernelSubRects, 'dXpR');
            KernelSubRects = ClipSubRects;
            Request.SubRectCnt = AllocCount;
            Request.pSrcSubRects = KernelSubRects;

            if (VisibleCount > 0 &&
                (InterlockedIncrement(&TraceCount) <= 4 ||
                 LastWindow != (PVOID)TargetHwnd ||
                 LastLeft != ClientRect.left || LastTop != ClientRect.top))
            {
                DPRINT("DxgWin32k: Present hwnd=%p origen=(%ld,%ld) dst=[%ld,%ld-%ld,%ld] vis=%lu\n",
                       (PVOID)TargetHwnd,
                       ClientRect.left, ClientRect.top,
                       Request.DstRect.left, Request.DstRect.top,
                       Request.DstRect.right, Request.DstRect.bottom,
                       VisibleCount);
                LastWindow = (PVOID)TargetHwnd;
                LastLeft = ClientRect.left;
                LastTop = ClientRect.top;
            }
        }
    }

#if (DXGKDDI_INTERFACE_VERSION >= DXGKDDI_INTERFACE_VERSION_WDDM2_0)
    UserPriv = (PVOID)(ULONG_PTR)Request.pPrivateDriverData;
    if (UserPriv && Request.PrivateDriverDataSize > 0)
    {
        if (Request.PrivateDriverDataSize > DXG_MAX_PRIVATE_DRIVER_DATA)
        {
            if (KernelSubRects) ExFreePoolWithTag(KernelSubRects, 'dXpR');
            return STATUS_INVALID_PARAMETER;
        }

        KernelPriv = ExAllocatePoolWithTag(NonPagedPool,
                                           Request.PrivateDriverDataSize,
                                           'dXpD');
        if (!KernelPriv)
        {
            if (KernelSubRects) ExFreePoolWithTag(KernelSubRects, 'dXpR');
            return STATUS_INSUFFICIENT_RESOURCES;
        }

        Status = DxgCopyFromUser(KernelPriv, UserPriv, Request.PrivateDriverDataSize);
        if (!NT_SUCCESS(Status))
        {
            ExFreePoolWithTag(KernelPriv, 'dXpD');
            if (KernelSubRects) ExFreePoolWithTag(KernelSubRects, 'dXpR');
            return Status;
        }
        Request.pPrivateDriverData = KernelPriv;
    }
#endif

    Status = DxgAdapterCallbacks.RxgkIntPfnPresent(&Request);
    if (MarkHwnd && NT_SUCCESS(Status))
        DxgMarkPresentDone(MarkHwnd);

#if (DXGKDDI_INTERFACE_VERSION >= DXGKDDI_INTERFACE_VERSION_WDDM2_0)
    if (KernelPriv)
        ExFreePoolWithTag(KernelPriv, 'dXpD');
#endif
    if (KernelSubRects)
        ExFreePoolWithTag(KernelSubRects, 'dXpR');

    return Status;
}

NTSTATUS
APIENTRY
NtGdiDdDDIQueryAdapterInfo(_Inout_ const D3DKMT_QUERYADAPTERINFO* unnamedParam1)
{
    D3DKMT_QUERYADAPTERINFO Request;
    PVOID UserData;
    PVOID KernelData = NULL;
    NTSTATUS Status;

    if (!DxgEnsureInterface() || !DxgAdapterCallbacks.RxgkIntPfnQueryAdapterInfo)
        return STATUS_PROCEDURE_NOT_FOUND;

    Status = DxgCopyFromUser(&Request, (PVOID)(ULONG_PTR)unnamedParam1, sizeof(Request));
    if (!NT_SUCCESS(Status))
        return Status;

    UserData = Request.pPrivateDriverData;

    if (!UserData || !Request.PrivateDriverDataSize)
    {
        Request.pPrivateDriverData = NULL;
        return DxgAdapterCallbacks.RxgkIntPfnQueryAdapterInfo(&Request);
    }

    if (Request.PrivateDriverDataSize > DXG_MAX_PRIVATE_DRIVER_DATA)
        return STATUS_BUFFER_TOO_SMALL;

    /*
     * The private data is a buffer of the calling process and the provider
     * writes into it, so it gets a kernel buffer and the answer is copied
     * back afterwards.
     */
    KernelData = ExAllocatePoolWithTag(NonPagedPool,
                                       Request.PrivateDriverDataSize,
                                       'dXqB');
    if (!KernelData)
        return STATUS_INSUFFICIENT_RESOURCES;

    Status = DxgCopyFromUser(KernelData, UserData, Request.PrivateDriverDataSize);
    if (NT_SUCCESS(Status))
    {
        Request.pPrivateDriverData = KernelData;
        Status = DxgAdapterCallbacks.RxgkIntPfnQueryAdapterInfo(&Request);
    }

    if (NT_SUCCESS(Status))
        Status = DxgCopyToUser(UserData, KernelData, Request.PrivateDriverDataSize);

    ExFreePool(KernelData);

    return Status;
}

NTSTATUS
APIENTRY
NtGdiDdDDIQueryAllocationResidency(_In_ const D3DKMT_QUERYALLOCATIONRESIDENCY* unnamedParam1)
{
    D3DKMT_QUERYALLOCATIONRESIDENCY Request;
    D3DKMT_HANDLE *AllocationList = NULL;
    D3DKMT_ALLOCATIONRESIDENCYSTATUS *ResidencyStatus = NULL;
    PVOID UserResidencyStatus;
    NTSTATUS Status;

    if (!DxgEnsureInterface() || !DxgAdapterCallbacks.RxgkIntPfnQueryAllocationResidency)
        return STATUS_PROCEDURE_NOT_FOUND;

    Status = DxgCopyFromUser(&Request, (PVOID)(ULONG_PTR)unnamedParam1, sizeof(Request));
    if (!NT_SUCCESS(Status))
        return Status;

    if (Request.AllocationCount == 0 ||
        Request.AllocationCount > DXG_MAX_ALLOCATIONS_PER_REQUEST)
    {
        return STATUS_INVALID_PARAMETER;
    }

    /* El puntero del proceso que llama: el del array de estado. */
    UserResidencyStatus = (PVOID)(ULONG_PTR)Request.pResidencyStatus;

    /* El array de handles y el de estado son del proceso que llama: se
     * rebotan a kernel y el estado vuelve a copiarse al proceso. */
    AllocationList = ExAllocatePoolWithTag(NonPagedPool,
                                            Request.AllocationCount * sizeof(D3DKMT_HANDLE),
                                            'dXaL');
    ResidencyStatus = ExAllocatePoolWithTag(NonPagedPool,
                                             Request.AllocationCount * sizeof(D3DKMT_ALLOCATIONRESIDENCYSTATUS),
                                             'dXaR');
    if (!AllocationList || !ResidencyStatus)
    {
        if (AllocationList)
            ExFreePoolWithTag(AllocationList, 'dXaL');
        if (ResidencyStatus)
            ExFreePoolWithTag(ResidencyStatus, 'dXaR');
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    Status = DxgCopyFromUser(AllocationList,
                             (PVOID)(ULONG_PTR)Request.phAllocationList,
                             Request.AllocationCount * sizeof(D3DKMT_HANDLE));
    if (!NT_SUCCESS(Status))
    {
        ExFreePoolWithTag(AllocationList, 'dXaL');
        ExFreePoolWithTag(ResidencyStatus, 'dXaR');
        return Status;
    }

    Request.phAllocationList = AllocationList;
    Request.pResidencyStatus = ResidencyStatus;

    Status = DxgAdapterCallbacks.RxgkIntPfnQueryAllocationResidency(&Request);

    if (NT_SUCCESS(Status))
    {
        DxgCopyToUser(UserResidencyStatus,
                      ResidencyStatus,
                      Request.AllocationCount * sizeof(D3DKMT_ALLOCATIONRESIDENCYSTATUS));
    }

    ExFreePoolWithTag(AllocationList, 'dXaL');
    ExFreePoolWithTag(ResidencyStatus, 'dXaR');

    return Status;
}

NTSTATUS
APIENTRY
NtGdiDdDDIQueryResourceInfo(_Inout_ D3DKMT_QUERYRESOURCEINFO* unnamedParam1)
{
    DXG_FORWARD_INOUT(D3DKMT_QUERYRESOURCEINFO, RxgkIntPfnQueryResourceInfo);
}

NTSTATUS
APIENTRY
NtGdiDdDDIQueryStatistics(_Inout_ const D3DKMT_QUERYSTATISTICS* unnamedParam1)
{
    DXG_FORWARD_INOUT(D3DKMT_QUERYSTATISTICS, RxgkIntPfnQueryStatistics);
}

NTSTATUS
APIENTRY
NtGdiDdDDIReleaseProcessVidPnSourceOwners(_In_ HANDLE unnamedParam1)
{
    if (!unnamedParam1)
        return STATUS_INVALID_PARAMETER;

    if (!DxgEnsureInterface() || !DxgAdapterCallbacks.RxgkIntPfnReleaseProcessVidPnSourceOwners)
        return STATUS_PROCEDURE_NOT_FOUND;

    return DxgAdapterCallbacks.RxgkIntPfnReleaseProcessVidPnSourceOwners(unnamedParam1);
}

NTSTATUS
APIENTRY
NtGdiDdDDIRender(_Inout_ D3DKMT_RENDER* unnamedParam1)
{
    DXG_FORWARD_INOUT(D3DKMT_RENDER, RxgkIntPfnRender);
}

NTSTATUS
APIENTRY
NtGdiDdDDISetAllocationPriority(_In_ const D3DKMT_SETALLOCATIONPRIORITY* unnamedParam1)
{
    D3DKMT_SETALLOCATIONPRIORITY Request;
    D3DKMT_HANDLE *AllocationList = NULL;
    UINT *Priorities = NULL;
    NTSTATUS Status;

    if (!DxgEnsureInterface() || !DxgAdapterCallbacks.RxgkIntPfnSetAllocationPriority)
        return STATUS_PROCEDURE_NOT_FOUND;

    Status = DxgCopyFromUser(&Request, (PVOID)(ULONG_PTR)unnamedParam1, sizeof(Request));
    if (!NT_SUCCESS(Status))
        return Status;

    if (Request.AllocationCount == 0 ||
        Request.AllocationCount > DXG_MAX_ALLOCATIONS_PER_REQUEST)
    {
        return STATUS_INVALID_PARAMETER;
    }

    /* Los dos arrays (los handles y las prioridades) son del proceso que
     * llama: se rebotan a kernel. */
    AllocationList = ExAllocatePoolWithTag(NonPagedPool,
                                            Request.AllocationCount * sizeof(D3DKMT_HANDLE),
                                            'dXaL');
    Priorities = ExAllocatePoolWithTag(NonPagedPool,
                                        Request.AllocationCount * sizeof(UINT),
                                        'dXaP');
    if (!AllocationList || !Priorities)
    {
        if (AllocationList)
            ExFreePoolWithTag(AllocationList, 'dXaL');
        if (Priorities)
            ExFreePoolWithTag(Priorities, 'dXaP');
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    Status = DxgCopyFromUser(AllocationList,
                             (PVOID)(ULONG_PTR)Request.phAllocationList,
                             Request.AllocationCount * sizeof(D3DKMT_HANDLE));
    if (NT_SUCCESS(Status))
    {
        Status = DxgCopyFromUser(Priorities,
                                 (PVOID)(ULONG_PTR)Request.pPriorities,
                                 Request.AllocationCount * sizeof(UINT));
    }

    if (!NT_SUCCESS(Status))
    {
        ExFreePoolWithTag(AllocationList, 'dXaL');
        ExFreePoolWithTag(Priorities, 'dXaP');
        return Status;
    }

    Request.phAllocationList = AllocationList;
    Request.pPriorities = Priorities;

    Status = DxgAdapterCallbacks.RxgkIntPfnSetAllocationPriority(&Request);

    ExFreePoolWithTag(AllocationList, 'dXaL');
    ExFreePoolWithTag(Priorities, 'dXaP');

    return Status;
}

NTSTATUS
APIENTRY
NtGdiDdDDISetContextSchedulingPriority(_In_ const D3DKMT_SETCONTEXTSCHEDULINGPRIORITY* unnamedParam1)
{
    DXG_FORWARD_IN(D3DKMT_SETCONTEXTSCHEDULINGPRIORITY, RxgkIntPfnSetContextSchedulingPriority);
}

/*
 * NtGdiDdDDISubmitCommand: el envio del command buffer de D3D11 (WDDM 1.2).
 *
 * El UMD ya ha escrito el command buffer en una allocation y pasa su
 * direccion de GPU (Commands), el tamano y los datos privados. Los punteros
 * embebidos (pPrivateDriverData y HistoryBufferArray) son del proceso que
 * llama, asi que se rebotan a memoria de kernel antes de pasar la peticion
 * al proveedor; los arrays en linea (BroadcastContext y WrittenPrimaries) van
 * dentro de la struct y se copian con ella.
 */
NTSTATUS
APIENTRY
NtGdiDdDDISubmitCommand(_In_ const D3DKMT_SUBMITCOMMAND* unnamedParam1)
{
    D3DKMT_SUBMITCOMMAND Request;
    D3DKMT_HANDLE *HistoryBuffers = NULL;
    PVOID PrivateDriverData = NULL;
    NTSTATUS Status;

    if (!DxgEnsureInterface() || !DxgAdapterCallbacks.RxgkIntPfnSubmitCommand)
        return STATUS_PROCEDURE_NOT_FOUND;

    Status = DxgCopyFromUser(&Request, (PVOID)(ULONG_PTR)unnamedParam1, sizeof(Request));
    if (!NT_SUCCESS(Status))
        return Status;

    if (Request.CommandLength == 0)
        return STATUS_INVALID_PARAMETER;

    if (Request.BroadcastContextCount > D3DDDI_MAX_BROADCAST_CONTEXT ||
        Request.NumPrimaries > D3DDDI_MAX_WRITTEN_PRIMARIES ||
        Request.NumHistoryBuffers > DXG_MAX_HISTORY_BUFFERS)
    {
        return STATUS_INVALID_PARAMETER;
    }

    if (Request.PrivateDriverDataSize > DXG_MAX_PRIVATE_DRIVER_DATA)
        return STATUS_INVALID_PARAMETER;

    if (Request.PrivateDriverDataSize > 0)
    {
        if (!Request.pPrivateDriverData)
            return STATUS_INVALID_PARAMETER;

        PrivateDriverData = ExAllocatePoolWithTag(NonPagedPool,
                                                  Request.PrivateDriverDataSize,
                                                  'dXaP');
        if (!PrivateDriverData)
            return STATUS_INSUFFICIENT_RESOURCES;

        Status = DxgCopyFromUser(PrivateDriverData,
                                 (PVOID)(ULONG_PTR)Request.pPrivateDriverData,
                                 Request.PrivateDriverDataSize);
        if (!NT_SUCCESS(Status))
        {
            ExFreePoolWithTag(PrivateDriverData, 'dXaP');
            return Status;
        }
    }

    if (Request.NumHistoryBuffers > 0)
    {
        if (!Request.HistoryBufferArray)
        {
            if (PrivateDriverData)
                ExFreePoolWithTag(PrivateDriverData, 'dXaP');
            return STATUS_INVALID_PARAMETER;
        }

        HistoryBuffers = ExAllocatePoolWithTag(NonPagedPool,
                                                Request.NumHistoryBuffers * sizeof(D3DKMT_HANDLE),
                                                'dXaL');
        if (!HistoryBuffers)
        {
            if (PrivateDriverData)
                ExFreePoolWithTag(PrivateDriverData, 'dXaP');
            return STATUS_INSUFFICIENT_RESOURCES;
        }

        Status = DxgCopyFromUser(HistoryBuffers,
                                 (PVOID)(ULONG_PTR)Request.HistoryBufferArray,
                                 Request.NumHistoryBuffers * sizeof(D3DKMT_HANDLE));
        if (!NT_SUCCESS(Status))
        {
            ExFreePoolWithTag(HistoryBuffers, 'dXaL');
            if (PrivateDriverData)
                ExFreePoolWithTag(PrivateDriverData, 'dXaP');
            return Status;
        }
    }

    Request.pPrivateDriverData = PrivateDriverData;
    Request.HistoryBufferArray = HistoryBuffers;

    Status = DxgAdapterCallbacks.RxgkIntPfnSubmitCommand(&Request);

    if (HistoryBuffers)
        ExFreePoolWithTag(HistoryBuffers, 'dXaL');
    if (PrivateDriverData)
        ExFreePoolWithTag(PrivateDriverData, 'dXaP');

    return Status;
}

NTSTATUS
APIENTRY
NtGdiDdDDISetDisplayMode(_In_ const D3DKMT_SETDISPLAYMODE* unnamedParam1)
{
    DXG_FORWARD_IN(D3DKMT_SETDISPLAYMODE, RxgkIntPfnSetDisplayMode);
}

NTSTATUS
APIENTRY
NtGdiDdDDISetDisplayPrivateDriverFormat(_In_ const D3DKMT_SETDISPLAYPRIVATEDRIVERFORMAT* unnamedParam1)
{
    DXG_FORWARD_IN(D3DKMT_SETDISPLAYPRIVATEDRIVERFORMAT, RxgkIntPfnSetDisplayPrivateDriverFormat);
}

NTSTATUS
APIENTRY
NtGdiDdDDISetGammaRamp(_In_ const D3DKMT_SETGAMMARAMP* unnamedParam1)
{
    DXG_FORWARD_IN(D3DKMT_SETGAMMARAMP, RxgkIntPfnSetGammaRamp);
}


NTSTATUS
APIENTRY
NtGdiDdDDISetQueuedLimit(_Inout_ const D3DKMT_SETQUEUEDLIMIT* unnamedParam1)
{
    DXG_FORWARD_IN(D3DKMT_SETQUEUEDLIMIT, RxgkIntPfnSetQueuedLimit);
}

NTSTATUS
APIENTRY
NtGdiDdDDISetVidPnSourceOwner(_In_ const D3DKMT_SETVIDPNSOURCEOWNER* unnamedParam1)
{
    D3DKMT_SETVIDPNSOURCEOWNER Request;
    D3DKMT_VIDPNSOURCEOWNER_TYPE *Types = NULL;
    D3DDDI_VIDEO_PRESENT_SOURCE_ID *SourceIds = NULL;
    NTSTATUS Status;

    if (!DxgEnsureInterface() || !DxgAdapterCallbacks.RxgkIntPfnSetVidPnSourceOwner)
        return STATUS_PROCEDURE_NOT_FOUND;

    Status = DxgCopyFromUser(&Request, (PVOID)(ULONG_PTR)unnamedParam1, sizeof(Request));
    if (!NT_SUCCESS(Status))
        return Status;

    /*
     * Los dos arrays de la peticion (los tipos de propietario y los
     * identificadores de source) son punteros del proceso que llama, asi que
     * se rebotan a memoria de kernel antes de que el provider los vea.
     */
    if (Request.VidPnSourceCount)
    {
        if (!Request.pType || !Request.pVidPnSourceId)
            return STATUS_INVALID_PARAMETER;

        if (Request.VidPnSourceCount > DXGK_MAX_VIDPN_SOURCES)
            return STATUS_INVALID_PARAMETER;

        Types = ExAllocatePoolWithTag(NonPagedPool,
                                      Request.VidPnSourceCount * sizeof(D3DKMT_VIDPNSOURCEOWNER_TYPE),
                                      'dXqT');
        SourceIds = ExAllocatePoolWithTag(NonPagedPool,
                                          Request.VidPnSourceCount * sizeof(D3DDDI_VIDEO_PRESENT_SOURCE_ID),
                                          'dXqS');
        if (!Types || !SourceIds)
        {
            if (Types)
                ExFreePoolWithTag(Types, 'dXqT');
            if (SourceIds)
                ExFreePoolWithTag(SourceIds, 'dXqS');
            return STATUS_INSUFFICIENT_RESOURCES;
        }

        Status = DxgCopyFromUser(Types,
                                 (PVOID)(ULONG_PTR)Request.pType,
                                 Request.VidPnSourceCount * sizeof(D3DKMT_VIDPNSOURCEOWNER_TYPE));
        if (NT_SUCCESS(Status))
        {
            Status = DxgCopyFromUser(SourceIds,
                                     (PVOID)(ULONG_PTR)Request.pVidPnSourceId,
                                     Request.VidPnSourceCount * sizeof(D3DDDI_VIDEO_PRESENT_SOURCE_ID));
        }

        if (!NT_SUCCESS(Status))
        {
            ExFreePoolWithTag(Types, 'dXqT');
            ExFreePoolWithTag(SourceIds, 'dXqS');
            return Status;
        }

        Request.pType = Types;
        Request.pVidPnSourceId = SourceIds;
    }
    else
    {
        Request.pType = NULL;
        Request.pVidPnSourceId = NULL;
    }

    Status = DxgAdapterCallbacks.RxgkIntPfnSetVidPnSourceOwner(&Request);

    if (Types)
        ExFreePoolWithTag(Types, 'dXqT');
    if (SourceIds)
        ExFreePoolWithTag(SourceIds, 'dXqS');

    return Status;
}

NTSTATUS
WINAPI
NtGdiDdDDIUnlock(_In_ const D3DKMT_UNLOCK* unnamedParam1)
{
    D3DKMT_UNLOCK Request;
    D3DKMT_HANDLE *Handles = NULL;
    NTSTATUS Status;

    if (!DxgEnsureInterface() || !DxgAdapterCallbacks.RxgkIntPfnUnlock)
        return STATUS_PROCEDURE_NOT_FOUND;

    Status = DxgCopyFromUser(&Request, (PVOID)(ULONG_PTR)unnamedParam1, sizeof(Request));
    if (!NT_SUCCESS(Status))
        return Status;

    if (Request.NumAllocations == 0 || Request.NumAllocations > DXG_MAX_ALLOCATIONS_PER_REQUEST)
        return STATUS_INVALID_PARAMETER;

    Handles = ExAllocatePoolWithTag(NonPagedPool,
                                    Request.NumAllocations * sizeof(D3DKMT_HANDLE),
                                    'dXuL');
    if (!Handles)
        return STATUS_INSUFFICIENT_RESOURCES;

    Status = DxgCopyFromUser(Handles,
                             (PVOID)(ULONG_PTR)Request.phAllocations,
                             Request.NumAllocations * sizeof(D3DKMT_HANDLE));
    if (NT_SUCCESS(Status))
    {
        Request.phAllocations = Handles;
        Status = DxgAdapterCallbacks.RxgkIntPfnUnlock(&Request);
    }

    ExFreePoolWithTag(Handles, 'dXuL');
    return Status;
}

NTSTATUS
APIENTRY
NtGdiDdDDIUpdateOverlay(_In_ const D3DKMT_UPDATEOVERLAY* unnamedParam1)
{
    DXG_FORWARD_IN(D3DKMT_UPDATEOVERLAY, RxgkIntPfnUpdateOverlay);
}

NTSTATUS
APIENTRY
NtGdiDdDDIWaitForIdle(_In_ const D3DKMT_WAITFORIDLE* unnamedParam1)
{
    DXG_FORWARD_IN(D3DKMT_WAITFORIDLE, RxgkIntPfnWaitForIdle);
}

NTSTATUS
APIENTRY
NtGdiDdDDIWaitForSynchronizationObject(_Inout_ D3DKMT_WAITFORSYNCHRONIZATIONOBJECT* unnamedParam1)
{
    DXG_FORWARD_INOUT(D3DKMT_WAITFORSYNCHRONIZATIONOBJECT, RxgkIntPfnWaitForSynchronizationObject);
}

NTSTATUS
APIENTRY
NtGdiDdDDIWaitForVerticalBlankEvent(_In_ const D3DKMT_WAITFORVERTICALBLANKEVENT* unnamedParam1)
{
    DXG_FORWARD_IN(D3DKMT_WAITFORVERTICALBLANKEVENT, RxgkIntPfnWaitForVerticalBlankEvent);
}

NTSTATUS
APIENTRY
NtGdiDdDDISignalSynchronizationObject(_In_ const D3DKMT_SIGNALSYNCHRONIZATIONOBJECT* unnamedParam1)
{
    DXG_FORWARD_IN(D3DKMT_SIGNALSYNCHRONIZATIONOBJECT, RxgkIntPfnSignalSynchronizationObject);
}
