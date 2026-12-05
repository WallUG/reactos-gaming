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

typedef struct _CDD_PDEV
{
    HDEV hdev;
    HSURF hsurf;
    DXGKRNL_SHADOW_PRIMARY Shadow;
} CDD_PDEV, *PCDD_PDEV;

static DXGKRNL_SHADOW_PRIMARY gCddShadow;
static BOOLEAN gbCddShadowValid = FALSE;
static HPALETTE ghpalCdd = NULL;
static volatile LONG gCddActivePdevCount = 0;
static BOOLEAN gbCddHotplugStarted = FALSE;
static PEPROCESS gCddProcess = NULL;
static volatile LONG gCddAppliedGeneration = 0;
static volatile LONG gCddUserModesetDepth = 0;

#define CDD_CURSOR_MAX_SIZE     64
#define CDD_DXGK_POINTER_COLOR  0x2UL
static ULONG gCddCursorBits[CDD_CURSOR_MAX_SIZE * CDD_CURSOR_MAX_SIZE];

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

        /* Si el cambio lo inicio el usuario desde ChangeDisplaySettings, esperar
         * a que termine y no duplicar PDEVOBJ_bSwitchMode. */
        while (InterlockedCompareExchange(&gCddUserModesetDepth, 0, 0) > 0)
        {
            LARGE_INTEGER WaitDelay;
            WaitDelay.QuadPart = -10000LL * 50;
            KeDelayExecutionThread(KernelMode, FALSE, &WaitDelay);
        }
        if (Generation <= (ULONG)InterlockedCompareExchange(&gCddAppliedGeneration, 0, 0))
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
                InterlockedExchange(&gCddAppliedGeneration, (LONG)Generation);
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

ULONG
NTAPI
CddGetModes(
    _Out_ PDEVMODEW *ppdm)
{
    DXGKRNL_DISPLAY_MODES Modes;
    PDEVMODEW pdm;
    ULONG i, j, cbSize;

    *ppdm = NULL;

    RtlZeroMemory(&Modes, sizeof(Modes));
    Modes.Size = sizeof(Modes);
    if (!NT_SUCCESS(CddShadowIoctl(IOCTL_VIDEO_DDI_GET_DISPLAY_MODES,
                                   &Modes,
                                   sizeof(Modes))) ||
        Modes.Count == 0 ||
        Modes.Count > DXGKRNL_MAX_DISPLAY_MODES)
    {
        return 0;
    }

    /* Ordenar ascendente por ancho, alto y frecuencia para la barra de
     * resoluciones de Propiedades de pantalla. */
    for (i = 0; i + 1 < Modes.Count; i++)
    {
        for (j = i + 1; j < Modes.Count; j++)
        {
            if (Modes.Modes[j].Width < Modes.Modes[i].Width ||
                (Modes.Modes[j].Width == Modes.Modes[i].Width &&
                 Modes.Modes[j].Height < Modes.Modes[i].Height) ||
                (Modes.Modes[j].Width == Modes.Modes[i].Width &&
                 Modes.Modes[j].Height == Modes.Modes[i].Height &&
                 Modes.Modes[j].Frequency < Modes.Modes[i].Frequency))
            {
                DXGKRNL_DISPLAY_MODE_ENTRY Tmp = Modes.Modes[i];
                Modes.Modes[i] = Modes.Modes[j];
                Modes.Modes[j] = Tmp;
            }
        }
    }

    cbSize = Modes.Count * sizeof(DEVMODEW);
    pdm = ExAllocatePoolWithTag(PagedPool, cbSize, GDITAG_DEVMODE);
    if (!pdm)
        return 0;

    RtlZeroMemory(pdm, cbSize);
    for (i = 0; i < Modes.Count; i++)
    {
        RtlStringCbCopyW(pdm[i].dmDeviceName, sizeof(pdm[i].dmDeviceName), L"cdd");
        pdm[i].dmSpecVersion = DM_SPECVERSION;
        pdm[i].dmDriverVersion = DM_SPECVERSION;
        pdm[i].dmSize = sizeof(DEVMODEW);
        pdm[i].dmDriverExtra = 0;
        pdm[i].dmFields = DM_BITSPERPEL | DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY;
        pdm[i].dmBitsPerPel = Modes.Modes[i].BitsPerPixel ? Modes.Modes[i].BitsPerPixel : 32;
        pdm[i].dmPelsWidth = Modes.Modes[i].Width;
        pdm[i].dmPelsHeight = Modes.Modes[i].Height;
        pdm[i].dmDisplayFrequency = Modes.Modes[i].Frequency ? Modes.Modes[i].Frequency : 60;
    }

    *ppdm = pdm;
    return cbSize;
}

BOOL
NTAPI
CddSetDisplayMode(
    _In_ ULONG Width,
    _In_ ULONG Height,
    _In_ ULONG Frequency)
{
    DXGKRNL_SET_DISPLAY_MODE Req;
    NTSTATUS Status;
    ULONG NewW = 0, NewH = 0;

    RtlZeroMemory(&Req, sizeof(Req));
    Req.Size = sizeof(Req);
    Req.Width = Width;
    Req.Height = Height;
    Req.Frequency = Frequency;

    InterlockedIncrement(&gCddUserModesetDepth);
    Status = CddShadowIoctl(IOCTL_VIDEO_DDI_SET_DISPLAY_MODE, &Req, sizeof(Req));
    if (NT_SUCCESS(Status))
    {
        if (Req.Generation)
            InterlockedExchange(&gCddAppliedGeneration, (LONG)Req.Generation);
        gbCddShadowValid = FALSE;
        if (!CddQueryShadow(&NewW, &NewH, NULL, NULL) ||
            NewW != Width || NewH != Height)
        {
            Status = STATUS_UNSUCCESSFUL;
        }
    }
    InterlockedDecrement(&gCddUserModesetDepth);

    if (!NT_SUCCESS(Status))
    {
        DPRINT1("CDD: CddSetDisplayMode(%lux%lu@%lu) fallo 0x%lx\n",
                Width, Height, Frequency, (ULONG)Status);
        return FALSE;
    }

    DPRINT1("CDD: CddSetDisplayMode(%lux%lu@%lu) OK (gen=%lu)\n",
            Width, Height, Frequency, Req.Generation);
    return TRUE;
}

VOID
NTAPI
CddReleaseRetiredShadow(VOID)
{
    CddShadowIoctl(IOCTL_VIDEO_DDI_RELEASE_RETIRED_SHADOW, NULL, 0);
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
    PCDD_PDEV pCdd;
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
        CddQueryShadow(NULL, NULL, NULL, NULL);
    if (!gbCddShadowValid)
        return NULL;

    pCdd = ExAllocatePoolWithTag(PagedPool, sizeof(CDD_PDEV), GDITAG_PDEV);
    if (!pCdd)
        return NULL;
    RtlZeroMemory(pCdd, sizeof(*pCdd));
    pCdd->hdev = hdev;
    pCdd->Shadow = gCddShadow;

    RtlZeroMemory(&gdiinfo, sizeof(gdiinfo));
    RtlZeroMemory(&devinfo, sizeof(devinfo));

    gdiinfo.ulVersion = GDI_DRIVER_VERSION;
    gdiinfo.ulTechnology = DT_RASDISPLAY;
    gdiinfo.ulHorzSize = 320;
    gdiinfo.ulVertSize = 240;
    gdiinfo.ulHorzRes = pCdd->Shadow.Width;
    gdiinfo.ulVertRes = pCdd->Shadow.Height;
    gdiinfo.ulPanningHorzRes = pCdd->Shadow.Width;
    gdiinfo.ulPanningVertRes = pCdd->Shadow.Height;
    gdiinfo.cBitsPixel = 32;
    gdiinfo.cPlanes = 1;
    gdiinfo.ulNumColors = (ULONG)-1;
    gdiinfo.ulVRefresh = pCdd->Shadow.Frequency;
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
        {
            ExFreePoolWithTag(pCdd, GDITAG_PDEV);
            return NULL;
        }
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

    InterlockedIncrement(&gCddActivePdevCount);
    return (DHPDEV)pCdd;
}

static
VOID
APIENTRY
CddCompletePDEV(
    _In_ DHPDEV dhpdev,
    _In_ HDEV hdev)
{
    PCDD_PDEV pCdd = (PCDD_PDEV)dhpdev;

    if (pCdd)
        pCdd->hdev = hdev;
}

static
VOID
APIENTRY
CddDisablePDEV(
    _In_ DHPDEV dhpdev)
{
    PCDD_PDEV pCdd = (PCDD_PDEV)dhpdev;

    if (pCdd)
    {
        if (pCdd->hsurf)
        {
            EngDeleteSurface(pCdd->hsurf);
            pCdd->hsurf = NULL;
        }
        ExFreePoolWithTag(pCdd, GDITAG_PDEV);
    }

    if (InterlockedDecrement(&gCddActivePdevCount) <= 0)
    {
        InterlockedExchange(&gCddActivePdevCount, 0);
        DxgWin32kSetPointerPosition(0, 0, FALSE);
        gbCddShadowValid = FALSE;
    }
}

static
HSURF
APIENTRY
CddEnableSurface(
    _In_ DHPDEV dhpdev)
{
    PCDD_PDEV pCdd = (PCDD_PDEV)dhpdev;
    SIZEL sizl;
    HSURF hsurf;

    if (!pCdd || !pCdd->Shadow.Bits || !pCdd->Shadow.Width || !pCdd->Shadow.Height)
        return NULL;

    if (pCdd->hsurf)
        return pCdd->hsurf;

    sizl.cx = pCdd->Shadow.Width;
    sizl.cy = pCdd->Shadow.Height;

    hsurf = (HSURF)EngCreateBitmap(sizl,
                                   pCdd->Shadow.Pitch,
                                   BMF_32BPP,
                                   BMF_TOPDOWN,
                                   pCdd->Shadow.Bits);
    if (!hsurf)
        return NULL;

    if (!EngAssociateSurface(hsurf, pCdd->hdev, 0))
    {
        EngDeleteSurface(hsurf);
        return NULL;
    }

    pCdd->hsurf = hsurf;
    DPRINT1("CDD: GDI draws on the shadow primary, surface %p (%p %lux%lu pitch=%lu)\n",
            hsurf, pCdd->Shadow.Bits, pCdd->Shadow.Width, pCdd->Shadow.Height, pCdd->Shadow.Pitch);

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

    return hsurf;
}

static
VOID
APIENTRY
CddDisableSurface(
    _In_ DHPDEV dhpdev)
{
    PCDD_PDEV pCdd = (PCDD_PDEV)dhpdev;

    if (pCdd && pCdd->hsurf)
    {
        EngDeleteSurface(pCdd->hsurf);
        pCdd->hsurf = NULL;
    }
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

static
ULONG
CddReadColorPixel(
    _In_ const SURFOBJ *pso,
    _In_ ULONG x,
    _In_ ULONG y,
    _In_opt_ XLATEOBJ *pxlo)
{
    const BYTE *Row;
    ULONG Raw;

    Row = (const BYTE *)pso->pvScan0 + (LONG)y * pso->lDelta;

    switch (pso->iBitmapFormat)
    {
        case BMF_32BPP:
            Raw = ((const ULONG *)Row)[x];
            break;
        case BMF_24BPP:
            Raw = (ULONG)Row[x * 3] |
                  ((ULONG)Row[x * 3 + 1] << 8) |
                  ((ULONG)Row[x * 3 + 2] << 16);
            break;
        case BMF_16BPP:
            Raw = ((const USHORT *)Row)[x];
            break;
        case BMF_8BPP:
            Raw = Row[x];
            break;
        case BMF_4BPP:
            Raw = (x & 1) ? (Row[x >> 1] & 0x0F) : ((Row[x >> 1] >> 4) & 0x0F);
            break;
        case BMF_1BPP:
            Raw = (Row[x >> 3] >> (7 - (x & 7))) & 1;
            break;
        default:
            return 0;
    }

    if (pxlo)
        Raw = XLATEOBJ_iXlate(pxlo, Raw);

    return Raw & 0x00FFFFFFUL;
}

static
ULONG
CddReadMaskBit(
    _In_ const SURFOBJ *psoMask,
    _In_ ULONG x,
    _In_ ULONG y)
{
    const BYTE *Row = (const BYTE *)psoMask->pvScan0 + (LONG)y * psoMask->lDelta;
    return (Row[x >> 3] >> (7 - (x & 7))) & 1;
}

static
ULONG
APIENTRY
CddSetPointerShape(
    _In_ SURFOBJ *pso,
    _In_opt_ SURFOBJ *psoMask,
    _In_opt_ SURFOBJ *psoColor,
    _In_opt_ XLATEOBJ *pxlo,
    _In_ LONG xHot,
    _In_ LONG yHot,
    _In_ LONG x,
    _In_ LONG y,
    _Inout_opt_ RECTL *prcl,
    _In_ FLONG fl)
{
    ULONG Width, Height, HwSize;
    ULONG RowY, ColX;
    UINT HotX, HotY;
    NTSTATUS Status;

    UNREFERENCED_PARAMETER(pso);

    if (!psoMask && !psoColor)
    {
        Status = DxgWin32kSetPointerPosition(0, 0, FALSE);
        if (!NT_SUCCESS(Status))
            return SPS_DECLINE;

        if (prcl)
            prcl->left = prcl->top = prcl->right = prcl->bottom = -1;
        return SPS_ACCEPT_NOEXCLUDE;
    }

    if (psoColor)
    {
        if (!psoColor->pvScan0)
            return SPS_DECLINE;

        Width = (ULONG)psoColor->sizlBitmap.cx;
        Height = (ULONG)psoColor->sizlBitmap.cy;

        if (!(fl & SPS_ALPHA) && psoMask)
        {
            if (!psoMask->pvScan0 || psoMask->iBitmapFormat != BMF_1BPP ||
                (ULONG)psoMask->sizlBitmap.cx < Width ||
                (ULONG)psoMask->sizlBitmap.cy < Height)
            {
                return SPS_DECLINE;
            }
        }
    }
    else
    {
        if (!psoMask->pvScan0 || psoMask->iBitmapFormat != BMF_1BPP)
            return SPS_DECLINE;

        Width = (ULONG)psoMask->sizlBitmap.cx;
        Height = (ULONG)psoMask->sizlBitmap.cy / 2;
    }

    if (Width == 0 || Height == 0 ||
        Width > CDD_CURSOR_MAX_SIZE || Height > CDD_CURSOR_MAX_SIZE)
    {
        return SPS_DECLINE;
    }

    HwSize = (Width <= 32 && Height <= 32) ? 32 : 64;
    RtlZeroMemory(gCddCursorBits, HwSize * HwSize * sizeof(ULONG));

    if ((fl & SPS_ALPHA) && psoColor && psoColor->iBitmapFormat == BMF_32BPP)
    {
        for (RowY = 0; RowY < Height; RowY++)
        {
            const ULONG *Src = (const ULONG *)((const BYTE *)psoColor->pvScan0 +
                                               (LONG)RowY * psoColor->lDelta);
            RtlCopyMemory(&gCddCursorBits[RowY * HwSize], Src, Width * sizeof(ULONG));
        }
    }
    else if (psoColor)
    {
        for (RowY = 0; RowY < Height; RowY++)
        {
            for (ColX = 0; ColX < Width; ColX++)
            {
                ULONG Rgb = CddReadColorPixel(psoColor, ColX, RowY, pxlo);
                ULONG Pixel;

                if (psoMask)
                {
                    ULONG AndBit = CddReadMaskBit(psoMask, ColX, RowY);
                    if (AndBit == 0)
                        Pixel = 0xFF000000UL | Rgb;
                    else if (Rgb != 0)
                        Pixel = 0xFF000000UL | Rgb;
                    else
                        Pixel = 0x00000000UL;
                }
                else
                {
                    Pixel = 0xFF000000UL | Rgb;
                }

                gCddCursorBits[RowY * HwSize + ColX] = Pixel;
            }
        }
    }
    else
    {
        for (RowY = 0; RowY < Height; RowY++)
        {
            for (ColX = 0; ColX < Width; ColX++)
            {
                ULONG AndBit = CddReadMaskBit(psoMask, ColX, RowY);
                ULONG XorBit = CddReadMaskBit(psoMask, ColX, RowY + Height);
                ULONG Pixel;

                if (AndBit == 0)
                    Pixel = XorBit ? 0xFFFFFFFFUL : 0xFF000000UL;
                else
                    Pixel = XorBit ? 0xFF000000UL : 0x00000000UL;

                gCddCursorBits[RowY * HwSize + ColX] = Pixel;
            }
        }
    }

    HotX = (xHot >= 0 && (ULONG)xHot < HwSize) ? (UINT)xHot : 0;
    HotY = (yHot >= 0 && (ULONG)yHot < HwSize) ? (UINT)yHot : 0;

    Status = DxgWin32kSetPointerShape(CDD_DXGK_POINTER_COLOR,
                                      HwSize,
                                      HwSize,
                                      HwSize * sizeof(ULONG),
                                      gCddCursorBits,
                                      HotX,
                                      HotY);
    if (!NT_SUCCESS(Status))
        return SPS_DECLINE;

    if (x != -1)
    {
        Status = DxgWin32kSetPointerPosition((INT)x, (INT)y, TRUE);
        if (!NT_SUCCESS(Status))
            return SPS_DECLINE;
    }
    else
    {
        DxgWin32kSetPointerPosition(0, 0, FALSE);
    }

    return SPS_ACCEPT_NOEXCLUDE;
}

static
VOID
APIENTRY
CddMovePointer(
    _In_ SURFOBJ *pso,
    _In_ LONG x,
    _In_ LONG y,
    _Inout_opt_ RECTL *prcl)
{
    UNREFERENCED_PARAMETER(pso);
    UNREFERENCED_PARAMETER(prcl);

    if (x == -1)
        DxgWin32kSetPointerPosition(0, 0, FALSE);
    else
        DxgWin32kSetPointerPosition((INT)x, (INT)y, TRUE);
}

static DRVFN gCddDrvFn[] =
{
    { INDEX_DrvEnablePDEV,      (PFN)CddEnablePDEV },
    { INDEX_DrvCompletePDEV,    (PFN)CddCompletePDEV },
    { INDEX_DrvDisablePDEV,     (PFN)CddDisablePDEV },
    { INDEX_DrvEnableSurface,   (PFN)CddEnableSurface },
    { INDEX_DrvDisableSurface,  (PFN)CddDisableSurface },
    { INDEX_DrvAssertMode,      (PFN)CddAssertMode },
    { INDEX_DrvSetPointerShape, (PFN)CddSetPointerShape },
    { INDEX_DrvMovePointer,     (PFN)CddMovePointer },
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
