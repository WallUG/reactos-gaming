/*
 * PROJECT:     ReactOS Win32k subsystem
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Display driver for a WDDM adapter (the role of cdd.dll)
 *
 * With a classic WDDM miniport there is no GDI display driver for the
 * card: GDI draws on a shadow of the primary surface, in system memory,
 * and dxgkrnl copies it to the scanout. This is that driver, internal to
 * win32k. It hooks nothing: the engine draws on the shadow by itself.
 *
 * dxgkrnl owns the shadow and hands it over with
 * IOCTL_VIDEO_DDI_GET_SHADOW_PRIMARY.
 */

#include <win32k.h>
#include <reactos/rddm/rddm_private.h>
#define NDEBUG
#include <debug.h>

static DXGKRNL_SHADOW_PRIMARY gCddShadow;
static BOOLEAN gbCddShadowValid = FALSE;
static HPALETTE ghpalCdd = NULL;
static HSURF ghsurfCdd = NULL;
static HDEV ghdevCdd = NULL;
static BOOLEAN gbCddHotplugStarted = FALSE;
static PEPROCESS gCddProcess = NULL;

static
NTSTATUS
CddShadowIoctl(
    _In_ ULONG Code,
    _Inout_opt_ PVOID Buffer,
    _In_ ULONG Length)
{
    UNICODE_STRING DeviceName = RTL_CONSTANT_STRING(L"\\Device\\DxgKrnl");
    PFILE_OBJECT FileObject = NULL;
    PDEVICE_OBJECT DeviceObject = NULL;
    IO_STATUS_BLOCK IoStatusBlock;
    KEVENT Event;
    PIRP Irp;
    NTSTATUS Status;

    Status = IoGetDeviceObjectPointer(&DeviceName,
                                      FILE_READ_DATA,
                                      &FileObject,
                                      &DeviceObject);
    if (!NT_SUCCESS(Status))
        return Status;

    KeInitializeEvent(&Event, NotificationEvent, FALSE);
    Irp = IoBuildDeviceIoControlRequest(Code,
                                        DeviceObject,
                                        Buffer,
                                        Length,
                                        Buffer,
                                        Length,
                                        FALSE,
                                        &Event,
                                        &IoStatusBlock);
    if (!Irp)
    {
        ObDereferenceObject(FileObject);
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    Irp->RequestorMode = KernelMode;
    Status = IoCallDriver(DeviceObject, Irp);
    if (Status == STATUS_PENDING)
    {
        KeWaitForSingleObject(&Event, Executive, KernelMode, FALSE, NULL);
        Status = IoStatusBlock.Status;
    }
    ObDereferenceObject(FileObject);
    return Status;
}

static
VOID
NTAPI
CddHotplugThread(
    _In_ PVOID Parameter)
{
    DXGKRNL_SHADOW_PRIMARY Shadow;
    ULONG Generation = 0;

    UNREFERENCED_PARAMETER(Parameter);

    RtlZeroMemory(&Shadow, sizeof(Shadow));
    if (NT_SUCCESS(CddShadowIoctl(IOCTL_VIDEO_DDI_GET_SHADOW_PRIMARY,
                                  &Shadow,
                                  sizeof(Shadow))))
    {
        Generation = Shadow.Generation;
    }

    for (;;)
    {
        DEVMODEW Mode;
        NTSTATUS Status = CddShadowIoctl(IOCTL_VIDEO_DDI_WAIT_SHADOW_CHANGE,
                                         &Generation,
                                         sizeof(Generation));

        if (Status == STATUS_TIMEOUT)
            continue;
        if (!NT_SUCCESS(Status))
        {
            LARGE_INTEGER Delay;
            Delay.QuadPart = -10000LL * 1000;
            KeDelayExecutionThread(KernelMode, FALSE, &Delay);
            continue;
        }

        RtlZeroMemory(&Shadow, sizeof(Shadow));
        if (!NT_SUCCESS(CddShadowIoctl(IOCTL_VIDEO_DDI_GET_SHADOW_PRIMARY,
                                       &Shadow,
                                       sizeof(Shadow))))
        {
            continue;
        }

        RtlZeroMemory(&Mode, sizeof(Mode));
        Mode.dmSize = sizeof(Mode);
        Mode.dmPelsWidth = Shadow.Width;
        Mode.dmPelsHeight = Shadow.Height;
        Mode.dmBitsPerPel = Shadow.BitsPerPixel;
        Mode.dmDisplayFrequency = Shadow.Frequency;
        Mode.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL | DM_DISPLAYFREQUENCY;

        /* La primera generacion describe el PDEV que win32k acaba de crear:
         * no hay que cambiarlo otra vez al mismo modo. Solo una generacion
         * posterior representa un hotplug o un cambio de modo real. */
        if (Generation <= 1)
            continue;

        /* La sombra antigua sigue viva durante este cambio. Solo se retira
         * despues de que el nuevo PDEV tenga su propia superficie. gpmdev
         * pertenece a la sesion: un system thread no la tiene adjunta por
         * defecto y no puede tocarla directamente. */
        {
            BOOLEAN Attached = gCddProcess != NULL;

            if (Attached)
                KeAttachProcess(&gCddProcess->Pcb);

            gbCddShadowValid = FALSE;
            if (Attached && gpmdev && gpmdev->ppdevGlobal &&
                PDEVOBJ_bSwitchMode(gpmdev->ppdevGlobal, &Mode))
            {
                CddShadowIoctl(IOCTL_VIDEO_DDI_RELEASE_RETIRED_SHADOW, NULL, 0);
            }
            else
            {
                DPRINT1("CDD: no se pudo cambiar al modo %lux%lu (sesion adjunta=%u)\n",
                        Shadow.Width, Shadow.Height, Attached ? 1 : 0);
            }

            if (Attached)
                KeDetachProcess();
        }
    }
}

BOOL
NTAPI
CddQueryShadow(
    _Out_opt_ PULONG pulWidth,
    _Out_opt_ PULONG pulHeight,
    _Out_opt_ PULONG pulBitsPerPel,
    _Out_opt_ PULONG pulFrequency)
{
    if (!gbCddShadowValid)
    {
        UNICODE_STRING DeviceName = RTL_CONSTANT_STRING(L"\\Device\\DxgKrnl");
        DXGKRNL_SHADOW_PRIMARY Shadow;
        PFILE_OBJECT FileObject = NULL;
        PDEVICE_OBJECT DeviceObject = NULL;
        IO_STATUS_BLOCK IoStatusBlock;
        KEVENT Event;
        PIRP Irp;
        NTSTATUS Status;

        Status = IoGetDeviceObjectPointer(&DeviceName,
                                          FILE_READ_DATA,
                                          &FileObject,
                                          &DeviceObject);
        if (!NT_SUCCESS(Status))
            return FALSE;

        RtlZeroMemory(&Shadow, sizeof(Shadow));
        KeInitializeEvent(&Event, NotificationEvent, FALSE);

        Irp = IoBuildDeviceIoControlRequest(IOCTL_VIDEO_DDI_GET_SHADOW_PRIMARY,
                                            DeviceObject,
                                            NULL,
                                            0,
                                            &Shadow,
                                            sizeof(Shadow),
                                            FALSE,
                                            &Event,
                                            &IoStatusBlock);
        if (!Irp)
        {
            ObDereferenceObject(FileObject);
            return FALSE;
        }

        Irp->RequestorMode = KernelMode;

        Status = IoCallDriver(DeviceObject, Irp);
        if (Status == STATUS_PENDING)
        {
            (VOID)KeWaitForSingleObject(&Event, Executive, KernelMode, FALSE, NULL);
            Status = IoStatusBlock.Status;
        }

        ObDereferenceObject(FileObject);

        if (!NT_SUCCESS(Status) ||
            Shadow.Size != sizeof(Shadow) ||
            !Shadow.Bits ||
            Shadow.BitsPerPixel != 32 ||
            !Shadow.Width ||
            !Shadow.Height)
        {
            return FALSE;
        }

        gCddShadow = Shadow;
        gbCddShadowValid = TRUE;

        DPRINT1("CDD: dxgkrnl shadow primary %p, %lux%lu, pitch %lu\n",
                Shadow.Bits, Shadow.Width, Shadow.Height, Shadow.Pitch);
    }

    if (pulWidth) *pulWidth = gCddShadow.Width;
    if (pulHeight) *pulHeight = gCddShadow.Height;
    if (pulBitsPerPel) *pulBitsPerPel = gCddShadow.BitsPerPixel;
    if (pulFrequency) *pulFrequency = gCddShadow.Frequency;
    return TRUE;
}

BOOL
NTAPI
CddGetWddmDeviceInfo(
    _Out_opt_ PDEVICE_OBJECT *ppPdo,
    _Out_opt_ PCWSTR *ppwszDescription,
    _Out_opt_ PCWSTR *ppwszDeviceKey)
{
    if (!gbCddShadowValid)
        CddQueryShadow(NULL, NULL, NULL, NULL);

    if (!gbCddShadowValid || !gCddShadow.PhysicalDeviceObject)
        return FALSE;

    if (ppPdo)
        *ppPdo = (PDEVICE_OBJECT)gCddShadow.PhysicalDeviceObject;
    if (ppwszDescription)
        *ppwszDescription = gCddShadow.DeviceDescription[0] ? gCddShadow.DeviceDescription : NULL;
    if (ppwszDeviceKey)
        *ppwszDeviceKey = gCddShadow.DeviceKey[0] ? gCddShadow.DeviceKey : NULL;
    return TRUE;
}

static
DHPDEV
APIENTRY
CddEnablePDEV(
    _In_ DEVMODEW *pdm,
    _In_ LPWSTR pwszLogAddress,
    _In_ ULONG cPat,
    _Out_opt_ HSURF *phsurfPatterns,
    _In_ ULONG cjCaps,
    _Out_ ULONG *pdevcaps,
    _In_ ULONG cjDevInfo,
    _Out_ DEVINFO *pdi,
    _In_ HDEV hdev,
    _In_ LPWSTR pwszDeviceName,
    _In_ HANDLE hDriver)
{
    GDIINFO gdiinfo;
    DEVINFO devinfo;
    static const LOGFONTW lfSystem =
        {16, 7, 0, 0, 700, 0, 0, 0, ANSI_CHARSET, OUT_DEFAULT_PRECIS,
         CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, VARIABLE_PITCH | FF_DONTCARE, L"System"};
    static const LOGFONTW lfAnsiVar =
        {12, 9, 0, 0, 400, 0, 0, 0, ANSI_CHARSET, OUT_DEFAULT_PRECIS,
         CLIP_STROKE_PRECIS, PROOF_QUALITY, VARIABLE_PITCH | FF_DONTCARE, L"MS Sans Serif"};
    static const LOGFONTW lfAnsiFixed =
        {12, 9, 0, 0, 400, 0, 0, 0, ANSI_CHARSET, OUT_DEFAULT_PRECIS,
         CLIP_STROKE_PRECIS, PROOF_QUALITY, FIXED_PITCH | FF_DONTCARE, L"Courier"};

    if (!gbCddShadowValid)
        return NULL;

    RtlZeroMemory(&gdiinfo, sizeof(gdiinfo));
    RtlZeroMemory(&devinfo, sizeof(devinfo));

    gdiinfo.ulVersion = GDI_DRIVER_VERSION;
    gdiinfo.ulTechnology = DT_RASDISPLAY;
    gdiinfo.ulHorzSize = 320;
    gdiinfo.ulVertSize = 240;
    gdiinfo.ulHorzRes = gCddShadow.Width;
    gdiinfo.ulVertRes = gCddShadow.Height;
    gdiinfo.ulPanningHorzRes = gCddShadow.Width;
    gdiinfo.ulPanningVertRes = gCddShadow.Height;
    gdiinfo.cBitsPixel = 32;
    gdiinfo.cPlanes = 1;
    gdiinfo.ulNumColors = (ULONG)-1;
    gdiinfo.ulVRefresh = gCddShadow.Frequency;
    gdiinfo.ulBltAlignment = 1;
    gdiinfo.ulLogPixelsX = 96;
    gdiinfo.ulLogPixelsY = 96;
    gdiinfo.flTextCaps = TC_RA_ABLE;
    gdiinfo.ulDACRed = 8;
    gdiinfo.ulDACGreen = 8;
    gdiinfo.ulDACBlue = 8;
    gdiinfo.ulAspectX = 0x24;
    gdiinfo.ulAspectY = 0x24;
    gdiinfo.ulAspectXY = 0x33;
    gdiinfo.xStyleStep = 1;
    gdiinfo.yStyleStep = 1;
    gdiinfo.denStyleStep = 3;
    gdiinfo.ptlPhysOffset.x = 0;
    gdiinfo.ptlPhysOffset.y = 0;
    gdiinfo.szlPhysSize.cx = 0;
    gdiinfo.szlPhysSize.cy = 0;
    gdiinfo.ciDevice.Red.x = 6700;
    gdiinfo.ciDevice.Red.y = 3300;
    gdiinfo.ciDevice.Green.x = 2100;
    gdiinfo.ciDevice.Green.y = 7100;
    gdiinfo.ciDevice.Blue.x = 1400;
    gdiinfo.ciDevice.Blue.y = 800;
    gdiinfo.ciDevice.AlignmentWhite.x = 3127;
    gdiinfo.ciDevice.AlignmentWhite.y = 3290;
    gdiinfo.ciDevice.RedGamma = 20000;
    gdiinfo.ciDevice.GreenGamma = 20000;
    gdiinfo.ciDevice.BlueGamma = 20000;
    gdiinfo.ulPrimaryOrder = PRIMARY_ORDER_CBA;
    gdiinfo.ulHTPatternSize = HT_PATSIZE_4x4_M;
    gdiinfo.ulHTOutputFormat = HT_FORMAT_32BPP;
    gdiinfo.flHTFlags = HT_FLAG_ADDITIVE_PRIMS;

    if (!ghpalCdd)
    {
        ghpalCdd = EngCreatePalette(PAL_BITFIELDS, 0, NULL,
                                    0x00FF0000, 0x0000FF00, 0x000000FF);
        if (!ghpalCdd)
            return NULL;
    }

    devinfo.flGraphicsCaps = 0;
    devinfo.lfDefaultFont = lfSystem;
    devinfo.lfAnsiVarFont = lfAnsiVar;
    devinfo.lfAnsiFixFont = lfAnsiFixed;
    devinfo.cFonts = 0;
    devinfo.iDitherFormat = BMF_32BPP;
    devinfo.cxDither = 0;
    devinfo.cyDither = 0;
    devinfo.hpalDefault = ghpalCdd;
    devinfo.flGraphicsCaps2 = 0;

    RtlCopyMemory(pdevcaps, &gdiinfo, min(cjCaps, sizeof(gdiinfo)));
    RtlCopyMemory(pdi, &devinfo, min(cjDevInfo, sizeof(devinfo)));

    ghdevCdd = hdev;
    return (DHPDEV)&gCddShadow;
}

static
VOID
APIENTRY
CddCompletePDEV(
    _In_ DHPDEV dhpdev,
    _In_ HDEV hdev)
{
    ghdevCdd = hdev;
}

static
VOID
APIENTRY
CddDisablePDEV(
    _In_ DHPDEV dhpdev)
{
    UNREFERENCED_PARAMETER(dhpdev);

    ghdevCdd = NULL;
    gbCddShadowValid = FALSE;
}

static
HSURF
APIENTRY
CddEnableSurface(
    _In_ DHPDEV dhpdev)
{
    SIZEL sizl;

    if (ghsurfCdd && gbCddShadowValid)
        return ghsurfCdd;
    if (ghsurfCdd)
    {
        EngDeleteSurface(ghsurfCdd);
        ghsurfCdd = NULL;
    }

    sizl.cx = gCddShadow.Width;
    sizl.cy = gCddShadow.Height;

    ghsurfCdd = (HSURF)EngCreateBitmap(sizl,
                                       gCddShadow.Pitch,
                                       BMF_32BPP,
                                       BMF_TOPDOWN,
                                       gCddShadow.Bits);
    if (!ghsurfCdd)
        return NULL;

    if (!EngAssociateSurface(ghsurfCdd, ghdevCdd, 0))
    {
        EngDeleteSurface(ghsurfCdd);
        ghsurfCdd = NULL;
        return NULL;
    }

    DPRINT1("CDD: GDI draws on the shadow primary, surface %p\n", ghsurfCdd);

    if (!gbCddHotplugStarted)
    {
        HANDLE Thread;
        NTSTATUS Status;

        gCddProcess = PsGetCurrentProcess();
        ObReferenceObject(gCddProcess);
        gbCddHotplugStarted = TRUE;
        Status = PsCreateSystemThread(&Thread,
                                      THREAD_ALL_ACCESS,
                                      NULL,
                                      NULL,
                                      NULL,
                                      CddHotplugThread,
                                      NULL);
        if (NT_SUCCESS(Status))
            ZwClose(Thread);
        else
            gbCddHotplugStarted = FALSE;
    }

    return ghsurfCdd;
}

static
VOID
APIENTRY
CddDisableSurface(
    _In_ DHPDEV dhpdev)
{
}

static
BOOL
APIENTRY
CddAssertMode(
    _In_ DHPDEV dhpdev,
    _In_ BOOL bEnable)
{
    return TRUE;
}

static DRVFN gCddDrvFn[] =
{
    { INDEX_DrvEnablePDEV,     (PFN)CddEnablePDEV },
    { INDEX_DrvCompletePDEV,   (PFN)CddCompletePDEV },
    { INDEX_DrvDisablePDEV,    (PFN)CddDisablePDEV },
    { INDEX_DrvEnableSurface,  (PFN)CddEnableSurface },
    { INDEX_DrvDisableSurface, (PFN)CddDisableSurface },
    { INDEX_DrvAssertMode,     (PFN)CddAssertMode },
};

BOOL
APIENTRY
CddEnableDriver(
    _In_ ULONG iEngineVersion,
    _In_ ULONG cj,
    _Inout_bytecount_(cj) PDRVENABLEDATA pded)
{
    if (cj < sizeof(DRVENABLEDATA))
        return FALSE;

    pded->iDriverVersion = DDI_DRIVER_VERSION_NT5;
    pded->c = RTL_NUMBER_OF(gCddDrvFn);
    pded->pdrvfn = gCddDrvFn;
    return TRUE;
}
