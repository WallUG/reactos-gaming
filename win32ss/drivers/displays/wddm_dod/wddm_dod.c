/*
 * Miniport RDDM display-only para ReactOS.
 *
 * El miniport se registra con dxgkrnl por el contrato RDDM: abre
 * \Device\DxgKrnl, manda el IOCTL IOCTL_VIDEO_DDI_FUNC_REGISTER y llama a la
 * funcion DpiInitialize que devuelve. A partir de ahi dxgkrnl llama a los DDI
 * de este driver.
 *
 * Es display-only: no hay GPU ni DMA, pero si un display propio con su
 * framebuffer en memoria de kernel. El VidPn es de un source y un target, y
 * la presentacion copia los pixeles a ese framebuffer.
 */

#include "wddm_dod.h"
#define NDEBUG
#include <debug.h>

#define WDDM_DOD_MODE_WIDTH   640
#define WDDM_DOD_MODE_HEIGHT  480
#define WDDM_DOD_BPP          32
#define WDDM_DOD_REFRESH_RATE 60
#define WDDM_DOD_SOURCE_ID    0
#define WDDM_DOD_TARGET_ID    0
#define WDDM_DOD_MAX_DIRTY_RECTS 64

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

static NTSTATUS
APIENTRY
DxgkDdiPresentSurface(
    _In_ const HANDLE hAdapter,
    _In_ const DXGKARG_PRESENT_SURFACE *pPresentSurface);

static NTSTATUS
APIENTRY
DxgkDdiQueryDisplayConfig(
    _In_ const HANDLE hAdapter,
    _Out_ DXGKARG_QUERYDISPLAYCONFIG *pQueryDisplayConfig);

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

    /*
     * La configuracion del display que se publica a dxgkrnl: un target con
     * el modo del miniport y un source del mismo tamano, que es lo que
     * espera un display-only sin escalado.
     */
    Context->FrameBufferWidth = WDDM_DOD_MODE_WIDTH;
    Context->FrameBufferHeight = WDDM_DOD_MODE_HEIGHT;
    Context->FrameBufferBpp = WDDM_DOD_BPP;

    RtlZeroMemory(&Context->VidPnConfig, sizeof(Context->VidPnConfig));
    Context->VidPnConfig.SourceCount = 1;
    Context->VidPnConfig.Sources[0].VidPnSourceId = WDDM_DOD_SOURCE_ID;
    Context->VidPnConfig.Sources[0].Width = WDDM_DOD_MODE_WIDTH;
    Context->VidPnConfig.Sources[0].Height = WDDM_DOD_MODE_HEIGHT;
    Context->VidPnConfig.Sources[0].BitsPerPixel = WDDM_DOD_BPP;
    Context->VidPnConfig.TargetCount = 1;
    Context->VidPnConfig.Targets[0].VidPnTargetId = WDDM_DOD_TARGET_ID;
    Context->VidPnConfig.Targets[0].Width = WDDM_DOD_MODE_WIDTH;
    Context->VidPnConfig.Targets[0].Height = WDDM_DOD_MODE_HEIGHT;
    Context->VidPnConfig.Targets[0].BitsPerPixel = WDDM_DOD_BPP;
    Context->VidPnConfig.Targets[0].RefreshRate = WDDM_DOD_REFRESH_RATE;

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
        if (Context->FrameBuffer)
        {
            ExFreePoolWithTag(Context->FrameBuffer, 'fDmW');
            Context->FrameBuffer = NULL;
        }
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

    /*
     * Los datos privados del miniport: como van el commit y la presentacion.
     * Es la via por la que un programa de usuario puede comprobar que el
     * path de VidPn hace lo que tiene que hacer.
     */
    if (pQueryAdapterInfo->Type == DXGKQAITYPE_UMDRIVERPRIVATE)
    {
        PWDDM_DOD_PRIVATE_DATA Private;
        PWDDM_DOD_CONTEXT Context = (PWDDM_DOD_CONTEXT)hAdapter;

        if (!pQueryAdapterInfo->pOutputData ||
            pQueryAdapterInfo->OutputDataSize < sizeof(WDDM_DOD_PRIVATE_DATA))
            return STATUS_BUFFER_TOO_SMALL;

        if (!Context)
            return STATUS_INVALID_PARAMETER;

        Private = (PWDDM_DOD_PRIVATE_DATA)pQueryAdapterInfo->pOutputData;
        RtlZeroMemory(Private, sizeof(*Private));
        Private->Signature = WDDM_DOD_PRIVATE_DATA_SIGNATURE;
        Private->Size = sizeof(*Private);
        Private->CommitVidPnCount = Context->CommitVidPnCount;
        Private->PresentCount = Context->PresentCount;
        Private->PresentBytes = Context->PresentBytes;
        Private->PresentFailures = Context->PresentFailures;
        Private->FrameBufferChecksum = Context->FrameBufferChecksum;
        Private->FrameBufferWidth = Context->FrameBufferWidth;
        Private->FrameBufferHeight = Context->FrameBufferHeight;
        Private->FrameBufferBpp = Context->FrameBufferBpp;
        Private->SourceOwnerCount = Context->SourceOwnerCount;
        Private->LastSourceId = Context->LastSourceId;
        Private->PresentSurfaceCount = Context->PresentSurfaceCount;
        Private->LastSurface = Context->LastSurface;
        Private->LastSurfaceWidth = Context->LastSurfaceWidth;
        Private->LastSurfaceHeight = Context->LastSurfaceHeight;
        Private->LastSurfaceBytesPerPixel = Context->LastSurfaceBytesPerPixel;
        Private->LastSurfacePitch = Context->LastSurfacePitch;
        Private->LastSourceRect = Context->LastSourceRect;
        Private->LastTargetRect = Context->LastTargetRect;
        Private->LastPresentSourceId = Context->LastPresentSourceId;

        return STATUS_SUCCESS;
    }

    return STATUS_NOT_SUPPORTED;
}

/*
 * DxgkDdiQueryDisplayConfig: el miniport publica los targets de su display y
 * el modo de cada uno. dxgkrnl lo necesita para decidir el VidPn que le va
 * a entregar en el commit.
 */
static NTSTATUS
APIENTRY
DxgkDdiQueryDisplayConfig(
    _In_ const HANDLE hAdapter,
    _Out_ DXGKARG_QUERYDISPLAYCONFIG *pQueryDisplayConfig)
{
    PWDDM_DOD_CONTEXT Context = (PWDDM_DOD_CONTEXT)hAdapter;

    DPRINT1("WddmDod: DxgkDdiQueryDisplayConfig ctx=%p\n", Context);

    if (!Context || !pQueryDisplayConfig)
        return STATUS_INVALID_PARAMETER;

    if (!Context->Started)
        return STATUS_DEVICE_NOT_READY;

    RtlCopyMemory(&pQueryDisplayConfig->VidPnConfig,
                  &Context->VidPnConfig,
                  sizeof(pQueryDisplayConfig->VidPnConfig));

    DPRINT1("WddmDod: configuracion publicada: %u source(s), %u target(s)\n",
            pQueryDisplayConfig->VidPnConfig.SourceCount,
            pQueryDisplayConfig->VidPnConfig.TargetCount);

    return STATUS_SUCCESS;
}

/*
 * DxgkDdiCommitVidPn: el miniport acepta la configuracion solo si corresponde
 * con su display. Un commit con un target que no es el suyo, o con un modo
 * distinto del que publica, se rechaza.
 */
static NTSTATUS
APIENTRY
DxgkDdiCommitVidPn(
    _In_ const HANDLE hAdapter,
    _In_ const DXGKARG_COMMITVIDPN *pCommitVidPn)
{
    PWDDM_DOD_CONTEXT Context = (PWDDM_DOD_CONTEXT)hAdapter;
    const DXGK_VIDPN_CONFIG *Config;
    ULONG Index;

    DPRINT1("WddmDod: DxgkDdiCommitVidPn hAdapter=%p VidPn=%p\n",
            hAdapter, pCommitVidPn ? pCommitVidPn->hFunctionalVidPn : NULL);

    if (!Context || !pCommitVidPn)
        return STATUS_INVALID_PARAMETER;

    Config = &pCommitVidPn->VidPnConfig;

    if (Config->SourceCount > DXGK_MAX_VIDPN_SOURCES ||
        Config->TargetCount > DXGK_MAX_VIDPN_TARGETS ||
        Config->PathCount > DXGK_MAX_VIDPN_PATHS)
    {
        DPRINT1("WddmDod: commit con demasiados elementos\n");
        return STATUS_UNSUCCESSFUL;
    }

    /* Display-only: el unico target es el del miniport. */
    if (Config->TargetCount > 1)
    {
        DPRINT1("WddmDod: commit con %u targets, display-only admite uno\n",
                Config->TargetCount);
        return STATUS_UNSUCCESSFUL;
    }

    for (Index = 0; Index < Config->TargetCount; Index++)
    {
        const DXGK_VIDPN_TARGET *Target = &Config->Targets[Index];

        if (Target->VidPnTargetId != WDDM_DOD_TARGET_ID ||
            Target->Width != Context->FrameBufferWidth ||
            Target->Height != Context->FrameBufferHeight ||
            Target->BitsPerPixel != Context->FrameBufferBpp)
        {
            DPRINT1("WddmDod: commit con un target que no es el del display\n");
            return STATUS_UNSUCCESSFUL;
        }
    }

    /* Cada source tiene que caber en el display: si no, la copia se sale. */
    for (Index = 0; Index < Config->SourceCount; Index++)
    {
        const DXGK_VIDPN_SOURCE *Source = &Config->Sources[Index];

        if (Source->Width > Context->FrameBufferWidth ||
            Source->Height > Context->FrameBufferHeight)
        {
            DPRINT1("WddmDod: commit con un source de %ux%u en un display de %ux%u\n",
                    Source->Width, Source->Height,
                    Context->FrameBufferWidth, Context->FrameBufferHeight);
            return STATUS_UNSUCCESSFUL;
        }
    }

    /* Cada path tiene que ir de un source del commit a un target del commit. */
    for (Index = 0; Index < Config->PathCount; Index++)
    {
        const DXGK_VIDPN_PATH *Path = &Config->Paths[Index];
        BOOLEAN SourceFound = FALSE;
        BOOLEAN TargetFound = FALSE;
        ULONG Other;

        for (Other = 0; Other < Config->SourceCount; Other++)
        {
            if (Config->Sources[Other].VidPnSourceId == Path->VidPnSourceId)
            {
                SourceFound = TRUE;
                break;
            }
        }

        for (Other = 0; Other < Config->TargetCount; Other++)
        {
            if (Config->Targets[Other].VidPnTargetId == Path->VidPnTargetId)
            {
                TargetFound = TRUE;
                break;
            }
        }

        if (!SourceFound || !TargetFound)
        {
            DPRINT1("WddmDod: commit con un path que no une source y target del commit\n");
            return STATUS_UNSUCCESSFUL;
        }
    }

    RtlCopyMemory(&Context->CommittedVidPnConfig, Config, sizeof(*Config));

    Context->CommitVidPnCount++;
    Context->SourceOwnerCount = Config->SourceCount;
    Context->LastSourceId = Config->SourceCount ? Config->Sources[0].VidPnSourceId : 0;

    DPRINT1("WddmDod: commit %u aceptado (%u source(s), %u target(s), %u path(s))\n",
            Context->CommitVidPnCount,
            Config->SourceCount, Config->TargetCount, Config->PathCount);

    return STATUS_SUCCESS;
}

/*
 * El kernel espera que el miniport avise del progreso de la presentacion: si
 * devuelve un error sin avisar, se queda esperando. Se avisa siempre, con el
 * identificador de completado o de fallo.
 */
static VOID
WddmDodReportProgress(
    _In_ const HANDLE hAdapter,
    _In_ const DXGKARG_PRESENT_DISPLAYONLY *pPresentDisplayOnly,
    _In_ const DXGK_PRESENT_DISPLAY_ONLY_PROGRESS_ID ProgressId)
{
    DXGKARGCB_PRESENT_DISPLAYONLY_PROGRESS Args;

    if (!pPresentDisplayOnly || !pPresentDisplayOnly->pfnPresentDisplayOnlyProgress)
        return;

    Args.VidPnSourceId = pPresentDisplayOnly->VidPnSourceId;
    Args.ProgressId = ProgressId;
    pPresentDisplayOnly->pfnPresentDisplayOnlyProgress(hAdapter, &Args);
}

/*
 * DxgkDdiPresentDisplayOnly: la presentacion copia los pixeles de la fuente al
 * framebuffer del display. El framebuffer se pide la primera vez, para que un
 * sistema que no presenta no lo pague.
 */
static NTSTATUS
APIENTRY
DxgkDdiPresentDisplayOnly(
    _In_ const HANDLE hAdapter,
    _In_ const DXGKARG_PRESENT_DISPLAYONLY *pPresentDisplayOnly)
{
    PWDDM_DOD_CONTEXT Context = (PWDDM_DOD_CONTEXT)hAdapter;
    const DXGK_VIDPN_SOURCE *Source = NULL;
    ULONG SourceIndex;
    ULONG RectIndex;
    ULONG RectCount;
    ULONG BytesCopied = 0;
    ULONG Checksum = 0;
    ULONG WordIndex;

    DPRINT1("WddmDod: DxgkDdiPresentDisplayOnly source=%u bytes=%u\n",
            pPresentDisplayOnly ? pPresentDisplayOnly->VidPnSourceId : 0,
            pPresentDisplayOnly ? pPresentDisplayOnly->BytesPerPixel : 0);

    if (!Context || !pPresentDisplayOnly)
        return STATUS_INVALID_PARAMETER;

    if (!pPresentDisplayOnly->pSource)
    {
        WddmDodReportProgress(hAdapter, pPresentDisplayOnly,
                              DXGK_PRESENT_DISPLAYONLY_PROGRESS_ID_FAILED);
        return STATUS_INVALID_PARAMETER;
    }

    if (pPresentDisplayOnly->BytesPerPixel != Context->FrameBufferBpp / 8)
    {
        DPRINT1("WddmDod: presentacion con %u bytes por pixel, el display usa %u\n",
                pPresentDisplayOnly->BytesPerPixel, Context->FrameBufferBpp / 8);
        Context->PresentFailures++;
        WddmDodReportProgress(hAdapter, pPresentDisplayOnly,
                              DXGK_PRESENT_DISPLAYONLY_PROGRESS_ID_FAILED);
        return STATUS_UNSUCCESSFUL;
    }

    /* Los movimientos no se soportan: el kernel no los pide, pero si los
     * pidiera, el contenido movido se perderia en silencio. */
    if (pPresentDisplayOnly->NumMoves != 0)
    {
        DPRINT1("WddmDod: presentacion con %u movimientos, que no se soportan\n",
                pPresentDisplayOnly->NumMoves);
        Context->PresentFailures++;
        WddmDodReportProgress(hAdapter, pPresentDisplayOnly,
                              DXGK_PRESENT_DISPLAYONLY_PROGRESS_ID_FAILED);
        return STATUS_NOT_SUPPORTED;
    }

    /* La fuente tiene que ser una de las del ultimo commit. */
    for (SourceIndex = 0; SourceIndex < Context->CommittedVidPnConfig.SourceCount; SourceIndex++)
    {
        if (Context->CommittedVidPnConfig.Sources[SourceIndex].VidPnSourceId ==
            pPresentDisplayOnly->VidPnSourceId)
        {
            Source = &Context->CommittedVidPnConfig.Sources[SourceIndex];
            break;
        }
    }

    if (!Source)
    {
        DPRINT1("WddmDod: presentacion de una fuente que no esta en el VidPn\n");
        Context->PresentFailures++;
        WddmDodReportProgress(hAdapter, pPresentDisplayOnly,
                              DXGK_PRESENT_DISPLAYONLY_PROGRESS_ID_FAILED);
        return STATUS_INVALID_PARAMETER;
    }

    if (!Context->FrameBuffer)
    {
        Context->FrameBufferSize =
            Context->FrameBufferWidth * Context->FrameBufferHeight * (Context->FrameBufferBpp / 8);
        Context->FrameBuffer = ExAllocatePoolWithTag(NonPagedPool,
                                                     Context->FrameBufferSize,
                                                     'fDmW');
        if (!Context->FrameBuffer)
        {
            DPRINT1("WddmDod: sin memoria para el framebuffer\n");
            Context->PresentFailures++;
            WddmDodReportProgress(hAdapter, pPresentDisplayOnly,
                                  DXGK_PRESENT_DISPLAYONLY_PROGRESS_ID_FAILED);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        RtlZeroMemory(Context->FrameBuffer, Context->FrameBufferSize);
    }

    /* Sin rectangulos sucios se presenta la fuente entera. */
    if (pPresentDisplayOnly->NumDirtyRects > WDDM_DOD_MAX_DIRTY_RECTS)
    {
        Context->PresentFailures++;
        return STATUS_INVALID_PARAMETER;
    }

    /*
     * El pitch es la distancia entre lineas de la fuente: si no cuadra con el
     * ancho, la copia leeria fuera del buffer.
     */
    if (pPresentDisplayOnly->Pitch <= 0 ||
        pPresentDisplayOnly->Pitch < (LONG)(Source->Width * pPresentDisplayOnly->BytesPerPixel))
    {
        DPRINT1("WddmDod: presentacion con un pitch de %ld para una fuente de %u pixeles\n",
                pPresentDisplayOnly->Pitch, Source->Width);
        Context->PresentFailures++;
        WddmDodReportProgress(hAdapter, pPresentDisplayOnly,
                              DXGK_PRESENT_DISPLAYONLY_PROGRESS_ID_FAILED);
        return STATUS_INVALID_PARAMETER;
    }

    RectCount = pPresentDisplayOnly->NumDirtyRects ? pPresentDisplayOnly->NumDirtyRects : 1;

    for (RectIndex = 0; RectIndex < RectCount; RectIndex++)
    {
        RECT Rect;
        LONG Y;
        LONG Left, Top, Right, Bottom;

        if (pPresentDisplayOnly->NumDirtyRects)
        {
            if (!pPresentDisplayOnly->pDirtyRect)
            {
                Context->PresentFailures++;
                WddmDodReportProgress(hAdapter, pPresentDisplayOnly,
                                      DXGK_PRESENT_DISPLAYONLY_PROGRESS_ID_FAILED);
                return STATUS_INVALID_PARAMETER;
            }
            Rect = pPresentDisplayOnly->pDirtyRect[RectIndex];
        }
        else
        {
            RtlZeroMemory(&Rect, sizeof(Rect));
            Rect.right = (LONG)Source->Width;
            Rect.bottom = (LONG)Source->Height;
        }

        Left = Rect.left;
        Top = Rect.top;
        Right = Rect.right;
        Bottom = Rect.bottom;

        if (Left < 0)
            Left = 0;
        if (Top < 0)
            Top = 0;

        /*
         * El rect se recorta contra la fuente (de donde se lee) y contra el
         * framebuffer (donde se escribe): las dos copias tienen que caber.
         */
        if (Right > (LONG)Source->Width)
            Right = (LONG)Source->Width;
        if (Bottom > (LONG)Source->Height)
            Bottom = (LONG)Source->Height;
        if (Right > (LONG)Context->FrameBufferWidth)
            Right = (LONG)Context->FrameBufferWidth;
        if (Bottom > (LONG)Context->FrameBufferHeight)
            Bottom = (LONG)Context->FrameBufferHeight;

        if (Right <= Left || Bottom <= Top)
            continue;

        for (Y = Top; Y < Bottom; Y++)
        {
            PUCHAR Destination = (PUCHAR)Context->FrameBuffer +
                ((Y * (LONG)Context->FrameBufferWidth) + Left) * (Context->FrameBufferBpp / 8);
            PUCHAR Origin = (PUCHAR)pPresentDisplayOnly->pSource +
                (Y * pPresentDisplayOnly->Pitch) + (Left * (LONG)pPresentDisplayOnly->BytesPerPixel);
            ULONG RowBytes = (ULONG)(Right - Left) * pPresentDisplayOnly->BytesPerPixel;

            RtlCopyMemory(Destination, Origin, RowBytes);
            BytesCopied += RowBytes;
        }
    }

    /* La suma de comprobacion dice si el framebuffer cambio de verdad. */
    for (WordIndex = 0; WordIndex < Context->FrameBufferSize / sizeof(ULONG); WordIndex++)
    {
        Checksum += ((ULONG *)Context->FrameBuffer)[WordIndex];
    }

    Context->FrameBufferChecksum = Checksum;
    Context->PresentCount++;
    Context->PresentBytes += BytesCopied;

    WddmDodReportProgress(hAdapter, pPresentDisplayOnly,
                          DXGK_PRESENT_DISPLAYONLY_PROGRESS_ID_COMPLETE);

    DPRINT1("WddmDod: presentacion %u: %u bytes copiados, suma 0x%lx\n",
            Context->PresentCount, BytesCopied, Checksum);

    return STATUS_SUCCESS;
}

/*
 * DxgkDdiPresentSurface: la presentacion con modelo de buffers (R4a).
 *
 * El kernel no copia los pixeles: entrega la superficie por referencia, con
 * su geometria y los rectangulos de la presentacion. El miniport la registra
 * y nada mas: la superficie es memoria del usuario y escanearla en modo
 * kernel seria un fallo. Quien escanea la superficie es el compositor (E6.11).
 *
 * Lo que se registra es lo que permite observar la llamada de presentacion
 * desde user mode: la direccion de la superficie, su geometria y los
 * rectangulos que se presentan.
 */
static NTSTATUS
APIENTRY
DxgkDdiPresentSurface(
    _In_ const HANDLE hAdapter,
    _In_ const DXGKARG_PRESENT_SURFACE *pPresentSurface)
{
    PWDDM_DOD_CONTEXT Context = (PWDDM_DOD_CONTEXT)hAdapter;

    DPRINT1("WddmDod: DxgkDdiPresentSurface surface=%p source=%u\n",
            pPresentSurface ? pPresentSurface->pSurface : NULL,
            pPresentSurface ? (UINT)pPresentSurface->VidPnSourceId : 0);

    if (!Context || !pPresentSurface)
        return STATUS_INVALID_PARAMETER;

    if (!pPresentSurface->pSurface)
    {
        DPRINT1("WddmDod: presentacion de una superficie sin contenido\n");
        Context->PresentFailures++;
        return STATUS_INVALID_PARAMETER;
    }

    if (!pPresentSurface->BytesPerPixel ||
        pPresentSurface->BytesPerPixel != Context->FrameBufferBpp / 8)
    {
        DPRINT1("WddmDod: superficie con %u bytes por pixel, el display usa %u\n",
                pPresentSurface->BytesPerPixel, Context->FrameBufferBpp / 8);
        Context->PresentFailures++;
        return STATUS_UNSUCCESSFUL;
    }

    if (pPresentSurface->Pitch <= 0 ||
        pPresentSurface->Pitch <
            (LONG)(pPresentSurface->Width * pPresentSurface->BytesPerPixel))
    {
        DPRINT1("WddmDod: superficie con un pitch de %ld para %u pixeles\n",
                pPresentSurface->Pitch, pPresentSurface->Width);
        Context->PresentFailures++;
        return STATUS_INVALID_PARAMETER;
    }

    Context->PresentSurfaceCount++;
    Context->LastSurface = (ULONG_PTR)pPresentSurface->pSurface;
    Context->LastSurfaceWidth = pPresentSurface->Width;
    Context->LastSurfaceHeight = pPresentSurface->Height;
    Context->LastSurfaceBytesPerPixel = pPresentSurface->BytesPerPixel;
    Context->LastSurfacePitch = pPresentSurface->Pitch;
    Context->LastSourceRect = pPresentSurface->SourceRect;
    Context->LastTargetRect = pPresentSurface->TargetRect;
    Context->LastPresentSourceId = pPresentSurface->VidPnSourceId;

    DPRINT1("WddmDod: superficie %u: %ux%u, pitch %ld, origen (%ld,%ld)-(%ld,%ld)\n",
            Context->PresentSurfaceCount,
            Context->LastSurfaceWidth, Context->LastSurfaceHeight,
            Context->LastSurfacePitch,
            Context->LastSourceRect.left, Context->LastSourceRect.top,
            Context->LastSourceRect.right, Context->LastSourceRect.bottom);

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
    InitData.DxgkDdiQueryDisplayConfig = DxgkDdiQueryDisplayConfig;
    InitData.DxgkDdiPresentSurface = DxgkDdiPresentSurface;

    Status = DxgkInitializeDisplayOnlyDriver(DriverObject, RegistryPath, &InitData);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("WddmDod: DxgkInitializeDisplayOnlyDriver fallo 0x%lx\n", Status);
        return Status;
    }

    DPRINT1("WddmDod: registrado con dxgkrnl\n");
    return STATUS_SUCCESS;
}
