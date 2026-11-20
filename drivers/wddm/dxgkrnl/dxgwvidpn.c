/*
 * PROJECT:     ReactOS WDDM - dxgkrnl
 * PURPOSE:     VidPn con el contrato de Windows para un miniport WDDM clasico
 *
 * El VidPn de dxgvidpn.c es el modelo simplificado del miniport propio
 * (RDDM). Un miniport de Windows consulta el VidPn con las interfaces del
 * WDK (DXGK_VIDPN_INTERFACE y las de topologia, modos de fuente, modos de
 * destino y monitor). Este fichero las implementa sobre un VidPn minimo:
 * un solo camino, de la fuente 0 a la salida que tiene el monitor.
 *
 * PRIMER PASO DEL CAMINO B. Tras un DxgkDdiStartDevice correcto se monta
 * el VidPn y se le pide al miniport, por este orden:
 *
 *   1. DxgkDdiIsSupportedVidPn        ¿acepta la topologia?
 *   2. DxgkDdiEnumVidPnCofuncModality  que anada los modos de destino
 *   3. se fija un modo de destino del tamano de la fuente
 *   4. DxgkDdiIsSupportedVidPn        ¿acepta el VidPn ya fijado?
 *   5. DxgkDdiCommitVidPn             que programe el modo
 *
 *   6. DxgkDdiSetVidPnSourceVisibility la fuente, visible
 *
 * Todavia NO hay superficie primaria: el commit va sin ella y no se llama
 * a DxgkDdiSetVidPnSourceAddress. Lo que se busca en este paso es que el
 * monitor recupere la senal y saber que mas pide el miniport.
 *
 * Los argumentos de los DDI se declaran aqui con el layout de Windows x86:
 * los de d3dkmddi.h llevan extensiones del miniport propio.
 */

#include "dxgkrnl.h"

/* La presentacion por GPU (VIA A): ver la funcion WvGpuPresent mas abajo. */
typedef struct _WV_ARG_PRESENT
{
    ULONG ContextCount;
    PVOID Context[16];
    ULONG Flags;
} WV_ARG_PRESENT;

static
NTSTATUS
WvGpuPresent(
    _In_ PVOID Context,
    _In_ PVOID hPrimary,
    _In_ ULONG Width,
    _In_ ULONG Height);

static
NTSTATUS
WvPresent(
    _In_ PVOID Context,
    _In_ WV_ARG_PRESENT *Arg);

static ULONG g_WvNvCopyVariant;
static BOOLEAN g_WvDriverCopyOk;
static VOID WvRealPresentTry(_In_ PVOID Context, _In_ ULONG Variant, _In_ ULONG Width, _In_ ULONG Height);

#include <debug.h>
#include <reactos/rddm/rddm_private.h>

static PULONG g_WvShadow;
/*
 * La presentacion por GPU (VIA A). Desactivada: el Present del driver tumba
 * a win32k y la tabla de la apertura se queda a cero (log del 19 de julio).
 */
static BOOLEAN g_WvGpuPresent = TRUE;   /* solo apaga la parte de GPU; el blit por CPU no depende de el */
static BOOLEAN g_WvGpuPresentReady;
static WV_ARG_PRESENT g_WvPresentArg;
static PVOID g_WvShadowAlloc;
static ULONGLONG g_WvShadowAddress;
static BOOLEAN g_WvGpuUsePresent = FALSE;   /* el Present inventado (WV_ARG_PRESENT) queda apagado */
static PVOID g_WvPrimaryAlloc;
static BOOLEAN g_WvRealPresent = FALSE;      /* experimento con DXGKARG_PRESENT real */
/* Contexto de presentacion (no de sistema), aparte del de paginacion. */
static PVOID g_WvPresentContext;
static PULONG g_WvFront;
static ULONG g_WvShadowWidth;
static ULONG g_WvShadowHeight;
static BOOLEAN g_WvShadowTaken;

/* El experimento de envios a la GPU escribe en la tabla de paginas del
   miniport y no consigue que la GPU ejecute: apagado salvo para depurar */
static BOOLEAN g_WvGpuExperiment = TRUE;    /* 20-nov: reactivado; las pruebas que cuelgan el motor (remap) van al final */

#define WV_TAG 'vwED'

/* Estados "informativos" de Windows que el miniport espera */
#define WV_STATUS_MODE_NOT_PINNED        ((NTSTATUS)0x401E0307L)
#define WV_STATUS_DATASET_IS_EMPTY       ((NTSTATUS)0x401E034BL)
#define WV_STATUS_NO_MORE_ELEMENTS       ((NTSTATUS)0x401E034CL)

C_ASSERT(sizeof(D3DKMDT_VIDPN_SOURCE_MODE) == 40);
C_ASSERT(sizeof(D3DKMDT_VIDEO_SIGNAL_INFO) == 44);
C_ASSERT(sizeof(D3DKMDT_VIDPN_TARGET_MODE) == 52);

#define WV_MAX_SOURCE_MODES   32
#define WV_MAX_TARGET_MODES   128
#define WV_MAX_MONITOR_MODES  8

typedef struct _WV_SOURCE_SET
{
    ULONG Signature;
    BOOLEAN Assigned;
    ULONG Count;
    LONG Pinned;
    D3DKMDT_VIDPN_SOURCE_MODE Modes[WV_MAX_SOURCE_MODES];
} WV_SOURCE_SET, *PWV_SOURCE_SET;

typedef struct _WV_TARGET_SET
{
    ULONG Signature;
    BOOLEAN Assigned;
    ULONG Count;
    LONG Pinned;
    D3DKMDT_VIDPN_TARGET_MODE Modes[WV_MAX_TARGET_MODES];
} WV_TARGET_SET, *PWV_TARGET_SET;

typedef struct _WV_VIDPN
{
    BOOLEAN HasPath;
    D3DKMDT_VIDPN_PRESENT_PATH Path;
    PWV_SOURCE_SET Source;
    PWV_TARGET_SET Target;
} WV_VIDPN, *PWV_VIDPN;

static WV_VIDPN g_WvVidPn;

/* Puntero al VidPn real que se le pasa en el commit. */
static ULONG g_WvNextModeId = 1;
static ULONG g_WvTraceBudget = 400;

static D3DKMDT_MONITOR_SOURCE_MODE g_WvMonitorModes[WV_MAX_MONITOR_MODES];
static ULONG g_WvMonitorModeCount = 0;

/* Las llamadas del miniport se trazan, con tope para no inundar el serie */
#define WV_TRACE(...) \
    do { if (g_WvTraceBudget) { g_WvTraceBudget--; DPRINT1(__VA_ARGS__); } } while (0)

static
VOID
WvSignal(
    _Out_ D3DKMDT_VIDEO_SIGNAL_INFO *Signal,
    _In_ ULONG Width,
    _In_ ULONG Height,
    _In_ ULONG TotalWidth,
    _In_ ULONG TotalHeight,
    _In_ ULONG PixelClock)
{
    RtlZeroMemory(Signal, sizeof(*Signal));
    Signal->VideoStandard = D3DKMDT_VSS_VESA_DMT;
    Signal->TotalSize.cx = TotalWidth;
    Signal->TotalSize.cy = TotalHeight;
    Signal->ActiveSize.cx = Width;
    Signal->ActiveSize.cy = Height;
    Signal->VSyncFreq.Numerator = PixelClock;
    Signal->VSyncFreq.Denominator = TotalWidth * TotalHeight;
    Signal->HSyncFreq.Numerator = PixelClock;
    Signal->HSyncFreq.Denominator = TotalWidth;
    Signal->PixelRate = PixelClock;
    Signal->ScanLineOrdering = D3DDDI_VSSLO_PROGRESSIVE;
}

/*
 * Los modos del monitor. No se lee el EDID todavia: son tres tiempos del
 * estandar VESA DMT que acepta cualquier monitor.
 */
static
VOID
WvBuildMonitorModes(VOID)
{
    static const ULONG Timings[3][5] =
    {
        { 1024, 768, 1344, 806, 65000000 },
        {  800, 600, 1056, 628, 40000000 },
        {  640, 480,  800, 525, 25175000 },
    };
    ULONG Index;

    for (Index = 0; Index < 3; Index++)
    {
        D3DKMDT_MONITOR_SOURCE_MODE *Mode = &g_WvMonitorModes[Index];

        RtlZeroMemory(Mode, sizeof(*Mode));
        Mode->Id = Index + 1;
        WvSignal(&Mode->VideoSignalInfo, Timings[Index][0], Timings[Index][1],
                 Timings[Index][2], Timings[Index][3], Timings[Index][4]);
        Mode->ColorBasis = D3DKMDT_CB_SRGB;
        Mode->ColorCoeffDynamicRanges.FirstChannel = 8;
        Mode->ColorCoeffDynamicRanges.SecondChannel = 8;
        Mode->ColorCoeffDynamicRanges.ThirdChannel = 8;
        Mode->Origin = D3DKMDT_MCO_DEFAULTMONITORPROFILE;
        Mode->Preference = (Index == 0) ? D3DKMDT_MP_PREFERRED : D3DKMDT_MP_NOTPREFERRED;
    }

    g_WvMonitorModeCount = 3;
}

/* ---- Modos de fuente ---------------------------------------------------- */

static
BOOLEAN
WvSourceOwns(
    _In_ PWV_SOURCE_SET Set,
    _In_ const D3DKMDT_VIDPN_SOURCE_MODE *Mode)
{
    return (Mode >= &Set->Modes[0] && Mode < &Set->Modes[WV_MAX_SOURCE_MODES]);
}

static NTSTATUS APIENTRY
WvSrcGetNumModes(
    _In_ const D3DKMDT_HVIDPNSOURCEMODESET hSet,
    _Out_ SIZE_T* const pNum)
{
    *pNum = ((PWV_SOURCE_SET)hSet)->Count;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvSrcAcquireFirst(
    _In_ const D3DKMDT_HVIDPNSOURCEMODESET hSet,
    _Outptr_ const D3DKMDT_VIDPN_SOURCE_MODE** ppMode)
{
    PWV_SOURCE_SET Set = (PWV_SOURCE_SET)hSet;

    *ppMode = Set->Count ? &Set->Modes[0] : NULL;
    return Set->Count ? STATUS_SUCCESS : WV_STATUS_DATASET_IS_EMPTY;
}

static NTSTATUS APIENTRY
WvSrcAcquireNext(
    _In_ const D3DKMDT_HVIDPNSOURCEMODESET hSet,
    _In_ const D3DKMDT_VIDPN_SOURCE_MODE* pMode,
    _Outptr_ const D3DKMDT_VIDPN_SOURCE_MODE** ppNext)
{
    PWV_SOURCE_SET Set = (PWV_SOURCE_SET)hSet;
    ULONG Index;

    *ppNext = NULL;
    if (!WvSourceOwns(Set, pMode))
        return STATUS_INVALID_PARAMETER;

    Index = (ULONG)(pMode - &Set->Modes[0]) + 1;
    if (Index >= Set->Count)
        return WV_STATUS_NO_MORE_ELEMENTS;

    *ppNext = &Set->Modes[Index];
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvSrcAcquirePinned(
    _In_ const D3DKMDT_HVIDPNSOURCEMODESET hSet,
    _Outptr_ const D3DKMDT_VIDPN_SOURCE_MODE** ppMode)
{
    PWV_SOURCE_SET Set = (PWV_SOURCE_SET)hSet;

    if (Set->Pinned < 0)
    {
        *ppMode = NULL;
        return WV_STATUS_MODE_NOT_PINNED;
    }

    *ppMode = &Set->Modes[Set->Pinned];
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvSrcRelease(
    _In_ const D3DKMDT_HVIDPNSOURCEMODESET hSet,
    _In_ const D3DKMDT_VIDPN_SOURCE_MODE* pMode)
{
    /* Los modos del conjunto no se liberan; los recien creados si */
    if (pMode && !WvSourceOwns((PWV_SOURCE_SET)hSet, pMode))
        ExFreePoolWithTag((PVOID)pMode, WV_TAG);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvSrcCreateNew(
    _In_ const D3DKMDT_HVIDPNSOURCEMODESET hSet,
    _Outptr_ D3DKMDT_VIDPN_SOURCE_MODE** ppMode)
{
    D3DKMDT_VIDPN_SOURCE_MODE *Mode;

    UNREFERENCED_PARAMETER(hSet);

    Mode = ExAllocatePoolWithTag(NonPagedPool, sizeof(*Mode), WV_TAG);
    *ppMode = Mode;
    if (!Mode)
        return STATUS_NO_MEMORY;

    RtlZeroMemory(Mode, sizeof(*Mode));
    Mode->Id = g_WvNextModeId++;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvSrcAddMode(
    _In_ D3DKMDT_HVIDPNSOURCEMODESET hSet,
    _In_ D3DKMDT_VIDPN_SOURCE_MODE* pMode)
{
    PWV_SOURCE_SET Set = (PWV_SOURCE_SET)hSet;

    if (!pMode || WvSourceOwns(Set, pMode))
        return STATUS_INVALID_PARAMETER;

    if (Set->Count < WV_MAX_SOURCE_MODES)
    {
        WV_TRACE("DxgKrnl: wvidpn: fuente + modo %lu: %lux%lu formato %lu\n",
                 (ULONG)pMode->Id,
                 (ULONG)pMode->Format.Graphics.PrimSurfSize.cx,
                 (ULONG)pMode->Format.Graphics.PrimSurfSize.cy,
                 (ULONG)pMode->Format.Graphics.PixelFormat);
        Set->Modes[Set->Count++] = *pMode;
    }

    ExFreePoolWithTag(pMode, WV_TAG);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvSrcPinMode(
    _In_ D3DKMDT_HVIDPNSOURCEMODESET hSet,
    _In_ const D3DKMDT_VIDEO_PRESENT_SOURCE_MODE_ID Id)
{
    PWV_SOURCE_SET Set = (PWV_SOURCE_SET)hSet;
    ULONG Index;

    for (Index = 0; Index < Set->Count; Index++)
    {
        if (Set->Modes[Index].Id == Id)
        {
            Set->Pinned = Index;
            return STATUS_SUCCESS;
        }
    }

    return STATUS_INVALID_PARAMETER;
}

static const DXGK_VIDPNSOURCEMODESET_INTERFACE g_WvSourceInterface =
{
    WvSrcGetNumModes,
    WvSrcAcquireFirst,
    WvSrcAcquireNext,
    WvSrcAcquirePinned,
    WvSrcRelease,
    WvSrcCreateNew,
    WvSrcAddMode,
    WvSrcPinMode
};

/* ---- Modos de destino --------------------------------------------------- */

static
BOOLEAN
WvTargetOwns(
    _In_ PWV_TARGET_SET Set,
    _In_ const D3DKMDT_VIDPN_TARGET_MODE *Mode)
{
    return (Mode >= &Set->Modes[0] && Mode < &Set->Modes[WV_MAX_TARGET_MODES]);
}

static NTSTATUS APIENTRY
WvTgtGetNumModes(
    _In_ const D3DKMDT_HVIDPNTARGETMODESET hSet,
    _Out_ SIZE_T* const pNum)
{
    *pNum = ((PWV_TARGET_SET)hSet)->Count;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvTgtAcquireFirst(
    _In_ const D3DKMDT_HVIDPNTARGETMODESET hSet,
    _Outptr_ const D3DKMDT_VIDPN_TARGET_MODE** ppMode)
{
    PWV_TARGET_SET Set = (PWV_TARGET_SET)hSet;

    *ppMode = Set->Count ? &Set->Modes[0] : NULL;
    return Set->Count ? STATUS_SUCCESS : WV_STATUS_DATASET_IS_EMPTY;
}

static NTSTATUS APIENTRY
WvTgtAcquireNext(
    _In_ const D3DKMDT_HVIDPNTARGETMODESET hSet,
    _In_ const D3DKMDT_VIDPN_TARGET_MODE* pMode,
    _Outptr_ const D3DKMDT_VIDPN_TARGET_MODE** ppNext)
{
    PWV_TARGET_SET Set = (PWV_TARGET_SET)hSet;
    ULONG Index;

    *ppNext = NULL;
    if (!WvTargetOwns(Set, pMode))
        return STATUS_INVALID_PARAMETER;

    Index = (ULONG)(pMode - &Set->Modes[0]) + 1;
    if (Index >= Set->Count)
        return WV_STATUS_NO_MORE_ELEMENTS;

    *ppNext = &Set->Modes[Index];
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvTgtAcquirePinned(
    _In_ const D3DKMDT_HVIDPNTARGETMODESET hSet,
    _Outptr_ const D3DKMDT_VIDPN_TARGET_MODE** ppMode)
{
    PWV_TARGET_SET Set = (PWV_TARGET_SET)hSet;

    if (Set->Pinned < 0)
    {
        *ppMode = NULL;
        return WV_STATUS_MODE_NOT_PINNED;
    }

    *ppMode = &Set->Modes[Set->Pinned];
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvTgtRelease(
    _In_ const D3DKMDT_HVIDPNTARGETMODESET hSet,
    _In_ const D3DKMDT_VIDPN_TARGET_MODE* pMode)
{
    if (pMode && !WvTargetOwns((PWV_TARGET_SET)hSet, pMode))
        ExFreePoolWithTag((PVOID)pMode, WV_TAG);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvTgtCreateNew(
    _In_ const D3DKMDT_HVIDPNTARGETMODESET hSet,
    _Outptr_ D3DKMDT_VIDPN_TARGET_MODE** ppMode)
{
    D3DKMDT_VIDPN_TARGET_MODE *Mode;

    UNREFERENCED_PARAMETER(hSet);

    Mode = ExAllocatePoolWithTag(NonPagedPool, sizeof(*Mode), WV_TAG);
    *ppMode = Mode;
    if (!Mode)
        return STATUS_NO_MEMORY;

    RtlZeroMemory(Mode, sizeof(*Mode));
    Mode->Id = g_WvNextModeId++;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvTgtAddMode(
    _In_ D3DKMDT_HVIDPNTARGETMODESET hSet,
    _In_ D3DKMDT_VIDPN_TARGET_MODE* pMode)
{
    PWV_TARGET_SET Set = (PWV_TARGET_SET)hSet;

    if (!pMode || WvTargetOwns(Set, pMode))
        return STATUS_INVALID_PARAMETER;

    if (Set->Count < WV_MAX_TARGET_MODES)
    {
        WV_TRACE("DxgKrnl: wvidpn: destino + modo %lu: %lux%lu total %lux%lu reloj %lu vsync %lu/%lu\n",
                 (ULONG)pMode->Id,
                 (ULONG)pMode->VideoSignalInfo.ActiveSize.cx,
                 (ULONG)pMode->VideoSignalInfo.ActiveSize.cy,
                 (ULONG)pMode->VideoSignalInfo.TotalSize.cx,
                 (ULONG)pMode->VideoSignalInfo.TotalSize.cy,
                 (ULONG)pMode->VideoSignalInfo.PixelRate,
                 (ULONG)pMode->VideoSignalInfo.VSyncFreq.Numerator,
                 (ULONG)pMode->VideoSignalInfo.VSyncFreq.Denominator);
        Set->Modes[Set->Count++] = *pMode;
    }

    ExFreePoolWithTag(pMode, WV_TAG);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvTgtPinMode(
    _In_ D3DKMDT_HVIDPNTARGETMODESET hSet,
    _In_ const D3DKMDT_VIDEO_PRESENT_TARGET_MODE_ID Id)
{
    PWV_TARGET_SET Set = (PWV_TARGET_SET)hSet;
    ULONG Index;

    for (Index = 0; Index < Set->Count; Index++)
    {
        if (Set->Modes[Index].Id == Id)
        {
            Set->Pinned = Index;
            return STATUS_SUCCESS;
        }
    }

    return STATUS_INVALID_PARAMETER;
}

static const DXGK_VIDPNTARGETMODESET_INTERFACE g_WvTargetInterface =
{
    WvTgtGetNumModes,
    WvTgtAcquireFirst,
    WvTgtAcquireNext,
    WvTgtAcquirePinned,
    WvTgtRelease,
    WvTgtCreateNew,
    WvTgtAddMode,
    WvTgtPinMode
};

/* ---- Topologia: un solo camino ----------------------------------------- */

#define WV_PATH_MATCH(V, S, T) \
    ((V)->HasPath && (V)->Path.VidPnSourceId == (S) && (V)->Path.VidPnTargetId == (T))

static NTSTATUS APIENTRY
WvTopoGetNumPaths(
    _In_ const D3DKMDT_HVIDPNTOPOLOGY hTopology,
    _Out_ PSIZE_T pNum)
{
    *pNum = ((PWV_VIDPN)hTopology)->HasPath ? 1 : 0;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvTopoGetNumPathsFromSource(
    _In_ const D3DKMDT_HVIDPNTOPOLOGY hTopology,
    _In_ const D3DDDI_VIDEO_PRESENT_SOURCE_ID SourceId,
    _Out_ PSIZE_T pNum)
{
    PWV_VIDPN VidPn = (PWV_VIDPN)hTopology;

    *pNum = (VidPn->HasPath && VidPn->Path.VidPnSourceId == SourceId) ? 1 : 0;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvTopoEnumPathTargetsFromSource(
    _In_ const D3DKMDT_HVIDPNTOPOLOGY hTopology,
    _In_ const D3DDDI_VIDEO_PRESENT_SOURCE_ID SourceId,
    _In_ const D3DKMDT_VIDPN_PRESENT_PATH_INDEX Index,
    _Out_ D3DDDI_VIDEO_PRESENT_TARGET_ID* pTargetId)
{
    PWV_VIDPN VidPn = (PWV_VIDPN)hTopology;

    if (!VidPn->HasPath || VidPn->Path.VidPnSourceId != SourceId || Index != 0)
        return STATUS_INVALID_PARAMETER;

    *pTargetId = VidPn->Path.VidPnTargetId;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvTopoGetPathSourceFromTarget(
    _In_ const D3DKMDT_HVIDPNTOPOLOGY hTopology,
    _In_ const D3DDDI_VIDEO_PRESENT_TARGET_ID TargetId,
    _Out_ D3DDDI_VIDEO_PRESENT_SOURCE_ID* pSourceId)
{
    PWV_VIDPN VidPn = (PWV_VIDPN)hTopology;

    if (!VidPn->HasPath || VidPn->Path.VidPnTargetId != TargetId)
        return STATUS_INVALID_PARAMETER;

    *pSourceId = VidPn->Path.VidPnSourceId;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvTopoAcquirePathInfo(
    _In_ const D3DKMDT_HVIDPNTOPOLOGY hTopology,
    _In_ const D3DDDI_VIDEO_PRESENT_SOURCE_ID SourceId,
    _In_ const D3DDDI_VIDEO_PRESENT_TARGET_ID TargetId,
    _Outptr_ const D3DKMDT_VIDPN_PRESENT_PATH** ppPath)
{
    PWV_VIDPN VidPn = (PWV_VIDPN)hTopology;

    *ppPath = NULL;
    if (!WV_PATH_MATCH(VidPn, SourceId, TargetId))
        return STATUS_INVALID_PARAMETER;

    *ppPath = &VidPn->Path;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvTopoAcquireFirstPathInfo(
    _In_ const D3DKMDT_HVIDPNTOPOLOGY hTopology,
    _Outptr_ const D3DKMDT_VIDPN_PRESENT_PATH** ppPath)
{
    PWV_VIDPN VidPn = (PWV_VIDPN)hTopology;

    *ppPath = VidPn->HasPath ? &VidPn->Path : NULL;
    return VidPn->HasPath ? STATUS_SUCCESS : WV_STATUS_DATASET_IS_EMPTY;
}

static NTSTATUS APIENTRY
WvTopoAcquireNextPathInfo(
    _In_ const D3DKMDT_HVIDPNTOPOLOGY hTopology,
    _In_ const D3DKMDT_VIDPN_PRESENT_PATH* pPath,
    _Outptr_ const D3DKMDT_VIDPN_PRESENT_PATH** ppNext)
{
    UNREFERENCED_PARAMETER(hTopology);
    UNREFERENCED_PARAMETER(pPath);

    *ppNext = NULL;
    return WV_STATUS_NO_MORE_ELEMENTS;
}

static NTSTATUS APIENTRY
WvTopoUpdatePathSupportInfo(
    _In_ const D3DKMDT_HVIDPNTOPOLOGY hTopology,
    _In_ const D3DKMDT_VIDPN_PRESENT_PATH* pPath)
{
    PWV_VIDPN VidPn = (PWV_VIDPN)hTopology;

    if (!pPath || !WV_PATH_MATCH(VidPn, pPath->VidPnSourceId, pPath->VidPnTargetId))
        return STATUS_INVALID_PARAMETER;

    /* El miniport dice que escalados, rotaciones y protecciones admite */
    VidPn->Path.ContentTransformation.ScalingSupport =
        pPath->ContentTransformation.ScalingSupport;
    VidPn->Path.ContentTransformation.RotationSupport =
        pPath->ContentTransformation.RotationSupport;
    VidPn->Path.CopyProtection.CopyProtectionSupport =
        pPath->CopyProtection.CopyProtectionSupport;

    WV_TRACE("DxgKrnl: wvidpn: el miniport actualiza el soporte del camino (escalado 0x%lx rotacion 0x%lx)\n",
             *(PULONG)&pPath->ContentTransformation.ScalingSupport,
             *(PULONG)&pPath->ContentTransformation.RotationSupport);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvTopoReleasePathInfo(
    _In_ const D3DKMDT_HVIDPNTOPOLOGY hTopology,
    _In_ const D3DKMDT_VIDPN_PRESENT_PATH* pPath)
{
    PWV_VIDPN VidPn = (PWV_VIDPN)hTopology;

    if (pPath && pPath != &VidPn->Path)
        ExFreePoolWithTag((PVOID)pPath, WV_TAG);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvTopoCreateNewPathInfo(
    _In_ const D3DKMDT_HVIDPNTOPOLOGY hTopology,
    _Outptr_ D3DKMDT_VIDPN_PRESENT_PATH** ppPath)
{
    D3DKMDT_VIDPN_PRESENT_PATH *Path;

    UNREFERENCED_PARAMETER(hTopology);

    Path = ExAllocatePoolWithTag(NonPagedPool, sizeof(*Path), WV_TAG);
    *ppPath = Path;
    if (!Path)
        return STATUS_NO_MEMORY;

    RtlZeroMemory(Path, sizeof(*Path));
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvTopoAddPath(
    _In_ D3DKMDT_HVIDPNTOPOLOGY hTopology,
    _In_ D3DKMDT_VIDPN_PRESENT_PATH* pPath)
{
    PWV_VIDPN VidPn = (PWV_VIDPN)hTopology;

    if (!pPath || pPath == &VidPn->Path)
        return STATUS_INVALID_PARAMETER;

    WV_TRACE("DxgKrnl: wvidpn: el miniport anade el camino %lu -> 0x%lx\n",
             (ULONG)pPath->VidPnSourceId, (ULONG)pPath->VidPnTargetId);
    VidPn->Path = *pPath;
    VidPn->HasPath = TRUE;
    ExFreePoolWithTag(pPath, WV_TAG);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvTopoRemovePath(
    _In_ const D3DKMDT_HVIDPNTOPOLOGY hTopology,
    _In_ const D3DDDI_VIDEO_PRESENT_SOURCE_ID SourceId,
    _In_ const D3DDDI_VIDEO_PRESENT_TARGET_ID TargetId)
{
    PWV_VIDPN VidPn = (PWV_VIDPN)hTopology;

    if (!WV_PATH_MATCH(VidPn, SourceId, TargetId))
        return STATUS_INVALID_PARAMETER;

    WV_TRACE("DxgKrnl: wvidpn: el miniport quita el camino %lu -> 0x%lx\n",
             (ULONG)SourceId, (ULONG)TargetId);
    VidPn->HasPath = FALSE;
    return STATUS_SUCCESS;
}

static const DXGK_VIDPNTOPOLOGY_INTERFACE g_WvTopologyInterface =
{
    WvTopoGetNumPaths,
    WvTopoGetNumPathsFromSource,
    WvTopoEnumPathTargetsFromSource,
    WvTopoGetPathSourceFromTarget,
    WvTopoAcquirePathInfo,
    WvTopoAcquireFirstPathInfo,
    WvTopoAcquireNextPathInfo,
    WvTopoUpdatePathSupportInfo,
    WvTopoReleasePathInfo,
    WvTopoCreateNewPathInfo,
    WvTopoAddPath,
    WvTopoRemovePath
};

/* ---- La interfaz del VidPn --------------------------------------------- */

static
PWV_SOURCE_SET
WvNewSourceSet(VOID)
{
    PWV_SOURCE_SET Set = ExAllocatePoolWithTag(NonPagedPool, sizeof(*Set), WV_TAG);

    if (Set)
    {
        RtlZeroMemory(Set, sizeof(*Set));
        Set->Signature = 'SvwD';
        Set->Pinned = -1;
    }
    return Set;
}

static
PWV_TARGET_SET
WvNewTargetSet(VOID)
{
    PWV_TARGET_SET Set = ExAllocatePoolWithTag(NonPagedPool, sizeof(*Set), WV_TAG);

    if (Set)
    {
        RtlZeroMemory(Set, sizeof(*Set));
        Set->Signature = 'TvwD';
        Set->Pinned = -1;
    }
    return Set;
}

static NTSTATUS APIENTRY
WvGetTopology(
    _In_ const D3DKMDT_HVIDPN hVidPn,
    _Out_ D3DKMDT_HVIDPNTOPOLOGY* phTopology,
    _Outptr_ const DXGK_VIDPNTOPOLOGY_INTERFACE** ppInterface)
{
    *phTopology = (D3DKMDT_HVIDPNTOPOLOGY)hVidPn;
    *ppInterface = &g_WvTopologyInterface;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvAcquireSourceModeSet(
    _In_ const D3DKMDT_HVIDPN hVidPn,
    _In_ const D3DDDI_VIDEO_PRESENT_SOURCE_ID SourceId,
    _Out_ D3DKMDT_HVIDPNSOURCEMODESET* phSet,
    _Outptr_ const DXGK_VIDPNSOURCEMODESET_INTERFACE** ppInterface)
{
    PWV_VIDPN VidPn = (PWV_VIDPN)hVidPn;

    if (!VidPn->HasPath || VidPn->Path.VidPnSourceId != SourceId || !VidPn->Source)
    {
        WV_TRACE("DxgKrnl: wvidpn: AcquireSourceModeSet(%lu): esa fuente no esta en el VidPn\n",
                 (ULONG)SourceId);
        *phSet = NULL;
        *ppInterface = NULL;
        return STATUS_INVALID_PARAMETER;
    }

    *phSet = (D3DKMDT_HVIDPNSOURCEMODESET)VidPn->Source;
    *ppInterface = &g_WvSourceInterface;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvReleaseSourceModeSet(
    _In_ const D3DKMDT_HVIDPN hVidPn,
    _In_ const D3DKMDT_HVIDPNSOURCEMODESET hSet)
{
    PWV_SOURCE_SET Set = (PWV_SOURCE_SET)hSet;

    UNREFERENCED_PARAMETER(hVidPn);

    /* Un conjunto nuevo que no se llego a asignar se descarta */
    if (Set && !Set->Assigned)
        ExFreePoolWithTag(Set, WV_TAG);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvCreateNewSourceModeSet(
    _In_ const D3DKMDT_HVIDPN hVidPn,
    _In_ const D3DDDI_VIDEO_PRESENT_SOURCE_ID SourceId,
    _Out_ D3DKMDT_HVIDPNSOURCEMODESET* phSet,
    _Outptr_ const DXGK_VIDPNSOURCEMODESET_INTERFACE** ppInterface)
{
    PWV_SOURCE_SET Set = WvNewSourceSet();

    UNREFERENCED_PARAMETER(hVidPn);
    UNREFERENCED_PARAMETER(SourceId);

    *phSet = (D3DKMDT_HVIDPNSOURCEMODESET)Set;
    *ppInterface = Set ? &g_WvSourceInterface : NULL;
    return Set ? STATUS_SUCCESS : STATUS_NO_MEMORY;
}

static NTSTATUS APIENTRY
WvAssignSourceModeSet(
    _In_ D3DKMDT_HVIDPN hVidPn,
    _In_ const D3DDDI_VIDEO_PRESENT_SOURCE_ID SourceId,
    _In_ const D3DKMDT_HVIDPNSOURCEMODESET hSet)
{
    PWV_VIDPN VidPn = (PWV_VIDPN)hVidPn;
    PWV_SOURCE_SET Set = (PWV_SOURCE_SET)hSet;

    if (!Set || !VidPn->HasPath || VidPn->Path.VidPnSourceId != SourceId)
        return STATUS_INVALID_PARAMETER;

    WV_TRACE("DxgKrnl: wvidpn: el miniport asigna %lu modos de fuente a la fuente %lu\n",
             Set->Count, (ULONG)SourceId);

    if (VidPn->Source && VidPn->Source != Set)
        ExFreePoolWithTag(VidPn->Source, WV_TAG);

    Set->Assigned = TRUE;
    VidPn->Source = Set;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvAssignMultisamplingMethodSet(
    _In_ D3DKMDT_HVIDPN hVidPn,
    _In_ const D3DDDI_VIDEO_PRESENT_SOURCE_ID SourceId,
    _In_ const SIZE_T NumMethods,
    _In_reads_(NumMethods) CONST D3DDDI_MULTISAMPLINGMETHOD* pMethods)
{
    UNREFERENCED_PARAMETER(hVidPn);
    UNREFERENCED_PARAMETER(SourceId);
    UNREFERENCED_PARAMETER(NumMethods);
    UNREFERENCED_PARAMETER(pMethods);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvAcquireTargetModeSet(
    _In_ const D3DKMDT_HVIDPN hVidPn,
    _In_ const D3DDDI_VIDEO_PRESENT_TARGET_ID TargetId,
    _Out_ D3DKMDT_HVIDPNTARGETMODESET* phSet,
    _Outptr_ const DXGK_VIDPNTARGETMODESET_INTERFACE** ppInterface)
{
    PWV_VIDPN VidPn = (PWV_VIDPN)hVidPn;

    if (!VidPn->HasPath || VidPn->Path.VidPnTargetId != TargetId || !VidPn->Target)
    {
        WV_TRACE("DxgKrnl: wvidpn: AcquireTargetModeSet(0x%lx): esa salida no esta en el VidPn\n",
                 (ULONG)TargetId);
        *phSet = NULL;
        *ppInterface = NULL;
        return STATUS_INVALID_PARAMETER;
    }

    *phSet = (D3DKMDT_HVIDPNTARGETMODESET)VidPn->Target;
    *ppInterface = &g_WvTargetInterface;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvReleaseTargetModeSet(
    _In_ const D3DKMDT_HVIDPN hVidPn,
    _In_ const D3DKMDT_HVIDPNTARGETMODESET hSet)
{
    PWV_TARGET_SET Set = (PWV_TARGET_SET)hSet;

    UNREFERENCED_PARAMETER(hVidPn);

    if (Set && !Set->Assigned)
        ExFreePoolWithTag(Set, WV_TAG);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvCreateNewTargetModeSet(
    _In_ const D3DKMDT_HVIDPN hVidPn,
    _In_ const D3DDDI_VIDEO_PRESENT_TARGET_ID TargetId,
    _Out_ D3DKMDT_HVIDPNTARGETMODESET* phSet,
    _Outptr_ const DXGK_VIDPNTARGETMODESET_INTERFACE** ppInterface)
{
    PWV_TARGET_SET Set = WvNewTargetSet();

    UNREFERENCED_PARAMETER(hVidPn);
    UNREFERENCED_PARAMETER(TargetId);

    *phSet = (D3DKMDT_HVIDPNTARGETMODESET)Set;
    *ppInterface = Set ? &g_WvTargetInterface : NULL;
    return Set ? STATUS_SUCCESS : STATUS_NO_MEMORY;
}

static NTSTATUS APIENTRY
WvAssignTargetModeSet(
    _In_ D3DKMDT_HVIDPN hVidPn,
    _In_ const D3DDDI_VIDEO_PRESENT_TARGET_ID TargetId,
    _In_ const D3DKMDT_HVIDPNTARGETMODESET hSet)
{
    PWV_VIDPN VidPn = (PWV_VIDPN)hVidPn;
    PWV_TARGET_SET Set = (PWV_TARGET_SET)hSet;

    if (!Set || !VidPn->HasPath || VidPn->Path.VidPnTargetId != TargetId)
        return STATUS_INVALID_PARAMETER;

    WV_TRACE("DxgKrnl: wvidpn: el miniport asigna %lu modos de destino a la salida 0x%lx\n",
             Set->Count, (ULONG)TargetId);

    if (VidPn->Target && VidPn->Target != Set)
        ExFreePoolWithTag(VidPn->Target, WV_TAG);

    Set->Assigned = TRUE;
    VidPn->Target = Set;
    return STATUS_SUCCESS;
}

static const DXGK_VIDPN_INTERFACE g_WvVidPnInterface =
{
    DXGK_VIDPN_INTERFACE_VERSION_V1,
    WvGetTopology,
    WvAcquireSourceModeSet,
    WvReleaseSourceModeSet,
    WvCreateNewSourceModeSet,
    WvAssignSourceModeSet,
    WvAssignMultisamplingMethodSet,
    WvAcquireTargetModeSet,
    WvReleaseTargetModeSet,
    WvCreateNewTargetModeSet,
    WvAssignTargetModeSet
};

/* DxgkCbQueryVidPnInterface para el miniport de Windows */
NTSTATUS
DxgkIntWvQueryVidPnInterface(
    _In_ const D3DKMDT_HVIDPN hVidPn,
    _In_ const DXGK_VIDPN_INTERFACE_VERSION Version,
    _Outptr_ const DXGK_VIDPN_INTERFACE** ppInterface)
{
    if ((PVOID)hVidPn != (PVOID)&g_WvVidPn)
    {
        WV_TRACE("DxgKrnl: wvidpn: QueryVidPnInterface con un VidPn desconocido %p\n",
                 (PVOID)hVidPn);
        *ppInterface = NULL;
        return STATUS_INVALID_PARAMETER;
    }

    if (Version != DXGK_VIDPN_INTERFACE_VERSION_V1)
        WV_TRACE("DxgKrnl: wvidpn: QueryVidPnInterface version %lu\n", (ULONG)Version);

    *ppInterface = &g_WvVidPnInterface;
    return STATUS_SUCCESS;
}

/* ---- El monitor --------------------------------------------------------- */

static NTSTATUS APIENTRY
WvMonGetNumModes(
    _In_ const D3DKMDT_HMONITORSOURCEMODESET hSet,
    _Out_ const PSIZE_T pNum)
{
    UNREFERENCED_PARAMETER(hSet);
    *pNum = g_WvMonitorModeCount;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvMonAcquirePreferred(
    _In_ const D3DKMDT_HMONITORSOURCEMODESET hSet,
    _Outptr_ const D3DKMDT_MONITOR_SOURCE_MODE** ppMode)
{
    UNREFERENCED_PARAMETER(hSet);
    *ppMode = g_WvMonitorModeCount ? &g_WvMonitorModes[0] : NULL;
    return g_WvMonitorModeCount ? STATUS_SUCCESS : WV_STATUS_DATASET_IS_EMPTY;
}

static NTSTATUS APIENTRY
WvMonAcquireNext(
    _In_ const D3DKMDT_HMONITORSOURCEMODESET hSet,
    _In_ const D3DKMDT_MONITOR_SOURCE_MODE* pMode,
    _Outptr_ const D3DKMDT_MONITOR_SOURCE_MODE** ppNext)
{
    ULONG Index;

    UNREFERENCED_PARAMETER(hSet);

    *ppNext = NULL;
    if (pMode < &g_WvMonitorModes[0] || pMode >= &g_WvMonitorModes[WV_MAX_MONITOR_MODES])
        return STATUS_INVALID_PARAMETER;

    Index = (ULONG)(pMode - &g_WvMonitorModes[0]) + 1;
    if (Index >= g_WvMonitorModeCount)
        return WV_STATUS_NO_MORE_ELEMENTS;

    *ppNext = &g_WvMonitorModes[Index];
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvMonCreateNew(
    _In_ const D3DKMDT_HMONITORSOURCEMODESET hSet,
    _Outptr_ D3DKMDT_MONITOR_SOURCE_MODE** ppMode)
{
    D3DKMDT_MONITOR_SOURCE_MODE *Mode;

    UNREFERENCED_PARAMETER(hSet);

    Mode = ExAllocatePoolWithTag(NonPagedPool, sizeof(*Mode), WV_TAG);
    *ppMode = Mode;
    if (!Mode)
        return STATUS_NO_MEMORY;

    RtlZeroMemory(Mode, sizeof(*Mode));
    Mode->Id = g_WvNextModeId++;
    return STATUS_SUCCESS;
}

static
BOOLEAN
WvMonOwns(
    _In_ const D3DKMDT_MONITOR_SOURCE_MODE *Mode)
{
    return (Mode >= &g_WvMonitorModes[0] && Mode < &g_WvMonitorModes[WV_MAX_MONITOR_MODES]);
}

static NTSTATUS APIENTRY
WvMonAddMode(
    _In_ const D3DKMDT_HMONITORSOURCEMODESET hSet,
    _In_ const D3DKMDT_MONITOR_SOURCE_MODE* pMode)
{
    UNREFERENCED_PARAMETER(hSet);

    if (!pMode || WvMonOwns(pMode))
        return STATUS_INVALID_PARAMETER;

    if (g_WvMonitorModeCount < WV_MAX_MONITOR_MODES)
    {
        WV_TRACE("DxgKrnl: wvidpn: el miniport anade un modo de monitor %lux%lu\n",
                 (ULONG)pMode->VideoSignalInfo.ActiveSize.cx,
                 (ULONG)pMode->VideoSignalInfo.ActiveSize.cy);
        g_WvMonitorModes[g_WvMonitorModeCount++] = *pMode;
    }

    ExFreePoolWithTag((PVOID)pMode, WV_TAG);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvMonRelease(
    _In_ const D3DKMDT_HMONITORSOURCEMODESET hSet,
    _In_ const D3DKMDT_MONITOR_SOURCE_MODE* pMode)
{
    UNREFERENCED_PARAMETER(hSet);

    if (pMode && !WvMonOwns(pMode))
        ExFreePoolWithTag((PVOID)pMode, WV_TAG);
    return STATUS_SUCCESS;
}

static DXGK_MONITORSOURCEMODESET_INTERFACE g_WvMonitorModeInterface =
{
    WvMonGetNumModes,
    WvMonAcquirePreferred,
    WvMonAcquirePreferred,      /* el primero es el preferido */
    WvMonAcquireNext,
    WvMonCreateNew,
    WvMonAddMode,
    WvMonRelease
};

static NTSTATUS APIENTRY
WvMonitorAcquireSourceModeSet(
    _In_ const D3DKMDT_ADAPTER hAdapter,
    _In_ const D3DDDI_VIDEO_PRESENT_TARGET_ID TargetId,
    _Out_ D3DKMDT_HMONITORSOURCEMODESET* phSet,
    _Outptr_ const PDXGK_MONITORSOURCEMODESET_INTERFACE* ppInterface)
{
    UNREFERENCED_PARAMETER(hAdapter);

    WV_TRACE("DxgKrnl: wvidpn: el miniport pide los modos del monitor de la salida 0x%lx\n",
             (ULONG)TargetId);

    *phSet = (D3DKMDT_HMONITORSOURCEMODESET)&g_WvMonitorModes[0];
    *(PDXGK_MONITORSOURCEMODESET_INTERFACE*)ppInterface = &g_WvMonitorModeInterface;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvMonitorReleaseSourceModeSet(
    _In_ const D3DKMDT_ADAPTER hAdapter,
    _In_ const D3DKMDT_HMONITORSOURCEMODESET hSet)
{
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(hSet);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
WvMonitorGetFrequencyRangeSet(
    _In_ const D3DKMDT_ADAPTER hAdapter,
    _In_ const D3DDDI_VIDEO_PRESENT_TARGET_ID TargetId,
    _Out_ D3DKMDT_HMONITORFREQUENCYRANGESET* phSet,
    _Outptr_ const PDXGK_MONITORFREQUENCYRANGESET_INTERFACE* ppInterface)
{
    UNREFERENCED_PARAMETER(hAdapter);

    WV_TRACE("DxgKrnl: wvidpn: el miniport pide los rangos de frecuencia de 0x%lx (no hay)\n",
             (ULONG)TargetId);
    *phSet = NULL;
    *(PDXGK_MONITORFREQUENCYRANGESET_INTERFACE*)ppInterface = NULL;
    return STATUS_NOT_SUPPORTED;
}

static NTSTATUS APIENTRY
WvMonitorGetDescriptorSet(
    _In_ const D3DKMDT_ADAPTER hAdapter,
    _In_ const D3DDDI_VIDEO_PRESENT_TARGET_ID TargetId,
    _Out_ D3DKMDT_HMONITORDESCRIPTORSET* phSet,
    _Outptr_ const PDXGK_MONITORDESCRIPTORSET_INTERFACE* ppInterface)
{
    UNREFERENCED_PARAMETER(hAdapter);

    WV_TRACE("DxgKrnl: wvidpn: el miniport pide los descriptores del monitor de 0x%lx (no hay)\n",
             (ULONG)TargetId);
    *phSet = NULL;
    *(PDXGK_MONITORDESCRIPTORSET_INTERFACE*)ppInterface = NULL;
    return STATUS_NOT_SUPPORTED;
}

static const DXGK_MONITOR_INTERFACE g_WvMonitorInterface =
{
    DXGK_MONITOR_INTERFACE_VERSION_V1,
    WvMonitorAcquireSourceModeSet,
    WvMonitorReleaseSourceModeSet,
    WvMonitorGetFrequencyRangeSet,
    WvMonitorGetDescriptorSet
};

/* DxgkCbQueryMonitorInterface para el miniport de Windows */
NTSTATUS
DxgkIntWvQueryMonitorInterface(
    _Outptr_ const DXGK_MONITOR_INTERFACE** ppInterface)
{
    if (!g_WvMonitorModeCount)
        WvBuildMonitorModes();

    *ppInterface = &g_WvMonitorInterface;
    return STATUS_SUCCESS;
}

/* ---- La secuencia ------------------------------------------------------- */

typedef NTSTATUS (NTAPI *WV_DDI)(PVOID Context, PVOID Argument);

#include <pshpack4.h>
typedef struct _WV_ARG_ISSUPPORTEDVIDPN
{
    PVOID hDesiredVidPn;
    BOOLEAN IsVidPnSupported;
} WV_ARG_ISSUPPORTEDVIDPN;

typedef struct _WV_ARG_ENUMVIDPNCOFUNCMODALITY
{
    PVOID hConstrainingVidPn;
    ULONG EnumPivotType;            /* 5 = sin pivote */
    ULONG PivotSourceId;
    ULONG PivotTargetId;
} WV_ARG_ENUMVIDPNCOFUNCMODALITY;

/*
 * DXGKARG_SETVIDPNSOURCEADDRESS de WDDM 1.3 x86 (WDK 8.1). El
 * PHYSICAL_ADDRESS de Windows es un LARGE_INTEGER con alineacion 8, igual
 * que con el GCC de RosBE: PrimaryAddress va en 0x08.
 */
#define WV_MAX_BROADCAST_CONTEXT              64
#define WV_PRIMARY_SEGMENT                    2
#define WV_SETVIDPNSOURCEADDRESS_MODECHANGE   0x1

typedef struct _WV_ARG_SETVIDPNSOURCEADDRESS
{
    ULONG VidPnSourceId;                                /* 0x00 */
    ULONG PrimarySegment;                               /* 0x04 */
    ULONGLONG PrimaryAddress;                           /* 0x08 */
    PVOID hAllocation;                                  /* 0x10 */
    ULONG ContextCount;                                 /* 0x14 */
    PVOID Context[1 + WV_MAX_BROADCAST_CONTEXT];        /* 0x18 */
    ULONG Flags;                                        /* 0x11C */
    ULONG Duration;                                     /* 0x120 */
} WV_ARG_SETVIDPNSOURCEADDRESS;

typedef struct _WV_ARG_SETVIDPNSOURCEVISIBILITY
{
    ULONG VidPnSourceId;
    BOOLEAN Visible;
} WV_ARG_SETVIDPNSOURCEVISIBILITY;

/*
 * Layout real de WDDM 1.x (DXGKARG_COMMITVIDPN). El miniport recibe el
 * VidPn por el handle hFunctionalVidPn y lo resuelve con
 * DxgkCbGetHandleData; MonitorConnectivityChecks no existe en ese layout
 * (era de WDDM 1.0), asi que no se manda.
 */
/*
 * Layout real de WDDM 1.x, taken del WDK 8.1 (tools/nt6/wdk81/d3dkmddi.h):
 *
 *   hFunctionalVidPn          0x00
 *   AffectedVidPnSourceId     0x04
 *   MonitorConnectivityChecks 0x08
 *   hPrimaryAllocation        0x0C   <- el handle que devuelve CreateAllocation
 *   Flags                     0x10
 *
 * Antes se mandaba un pPath en el sitio de MonitorConnectivityChecks y
 * hPrimaryAllocation a NULL, y el driver leia basura: por eso el commit
 * devolvia STATUS_NO_MEMORY.
 */
typedef struct _WV_ARG_COMMITVIDPN
{
    PVOID hFunctionalVidPn;       /* 0x00 */
    ULONG AffectedVidPnSourceId;   /* 0x04 */
    ULONG MonitorConnectivityChecks;/* 0x08 */
    PVOID hPrimaryAllocation;      /* 0x0C */
    ULONG Flags;                   /* 0x10 */
} WV_ARG_COMMITVIDPN;
#include <poppack.h>

C_ASSERT(FIELD_OFFSET(WV_ARG_SETVIDPNSOURCEADDRESS, PrimaryAddress) == 0x08);
C_ASSERT(FIELD_OFFSET(WV_ARG_SETVIDPNSOURCEADDRESS, hAllocation) == 0x10);
C_ASSERT(FIELD_OFFSET(WV_ARG_SETVIDPNSOURCEADDRESS, Flags) == 0x11C);
C_ASSERT(FIELD_OFFSET(WV_ARG_COMMITVIDPN, hPrimaryAllocation) == 0x0C);

static
BOOLEAN
WvInMiniport(
    _In_opt_ PVOID Routine)
{
    PUCHAR Start;

    if (!Routine || !g_MiniportDriverObject)
        return FALSE;

    Start = (PUCHAR)g_MiniportDriverObject->DriverStart;
    return ((PUCHAR)Routine >= Start &&
            (PUCHAR)Routine < Start + g_MiniportDriverObject->DriverSize);
}

static
VOID
WvFillPrimary(
    _In_ PVOID Context,
    _In_ PVOID hPrimary,
    _In_ ULONG Width,
    _In_ ULONG Height,
    _In_ ULONG Color);

static
BOOLEAN
WvIsSupported(
    _In_ PVOID Context,
    _In_ PCSTR When)
{
    WV_DDI IsSupported = (WV_DDI)g_MiniportInitData.DxgkDdiIsSupportedVidPn;
    WV_ARG_ISSUPPORTEDVIDPN Arg;
    NTSTATUS Status;

    Arg.hDesiredVidPn = &g_WvVidPn;
    Arg.IsVidPnSupported = FALSE;

    Status = IsSupported(Context, &Arg);
    DPRINT1("DxgKrnl: wvidpn: IsSupportedVidPn (%s) -> 0x%lx, soportado %u\n",
            When, (ULONG)Status, (ULONG)Arg.IsVidPnSupported);

    return NT_SUCCESS(Status) && Arg.IsVidPnSupported;
}

/*
 * DxgkIntWvModeset: monta el VidPn de un camino y se lo pide al miniport.
 */
VOID
DxgkIntWvModeset(
    _In_ PVOID Context,
    _In_ ULONG TargetId,
    _In_ ULONG Width,
    _In_ ULONG Height)
{
    WV_DDI EnumCofunc = (WV_DDI)g_MiniportInitData.DxgkDdiEnumVidPnCofuncModality;
    WV_DDI Commit = (WV_DDI)g_MiniportInitData.DxgkDdiCommitVidPn;
    WV_DDI SetSourceAddress =
        (WV_DDI)g_MiniportInitData.DxgkDdiSetVidPnSourceAddress;
    DXGK_ALLOCATIONINFO Allocation;
    WV_ARG_ENUMVIDPNCOFUNCMODALITY EnumArg;
    WV_ARG_COMMITVIDPN CommitArg;
    D3DKMDT_VIDPN_SOURCE_MODE *SourceMode;
    PWV_VIDPN VidPn = &g_WvVidPn;
    NTSTATUS Status;
    ULONG Index;
    LONG Best = -1;

    if (!WvInMiniport(g_MiniportInitData.DxgkDdiIsSupportedVidPn) ||
        !WvInMiniport(EnumCofunc) || !WvInMiniport(Commit))
    {
        DPRINT1("DxgKrnl: wvidpn: el miniport no tiene los DDI de VidPn\n");
        return;
    }

    if (!g_WvMonitorModeCount)
        WvBuildMonitorModes();

    /* El VidPn: fuente 0 -> la salida con monitor, sin transformar */
    RtlZeroMemory(VidPn, sizeof(*VidPn));
    VidPn->Source = WvNewSourceSet();
    VidPn->Target = WvNewTargetSet();
    if (!VidPn->Source || !VidPn->Target)
        return;
    VidPn->Source->Assigned = TRUE;
    VidPn->Target->Assigned = TRUE;

    VidPn->HasPath = TRUE;
    VidPn->Path.VidPnSourceId = 0;
    VidPn->Path.VidPnTargetId = TargetId;
    VidPn->Path.ImportanceOrdinal = D3DKMDT_VPPI_PRIMARY;
    VidPn->Path.ContentTransformation.Scaling = D3DKMDT_VPPS_IDENTITY;
    VidPn->Path.ContentTransformation.ScalingSupport.Identity = 1;
    VidPn->Path.ContentTransformation.Rotation = D3DKMDT_VPPR_IDENTITY;
    VidPn->Path.ContentTransformation.RotationSupport.Identity = 1;
    VidPn->Path.VidPnTargetColorBasis = D3DKMDT_CB_SRGB;
    VidPn->Path.VidPnTargetColorCoeffDynamicRanges.FirstChannel = 8;
    VidPn->Path.VidPnTargetColorCoeffDynamicRanges.SecondChannel = 8;
    VidPn->Path.VidPnTargetColorCoeffDynamicRanges.ThirdChannel = 8;
    VidPn->Path.Content = D3DKMDT_VPPC_GRAPHICS;
    VidPn->Path.CopyProtection.CopyProtectionType = D3DKMDT_VPPMT_NOPROTECTION;
    VidPn->Path.GammaRamp.Type = D3DDDI_GAMMARAMP_DEFAULT;

    /* Un modo de fuente, ya fijado: es el que se quiere */
    SourceMode = &VidPn->Source->Modes[0];
    SourceMode->Id = g_WvNextModeId++;
    SourceMode->Type = D3DKMDT_RMT_GRAPHICS;
    SourceMode->Format.Graphics.PrimSurfSize.cx = Width;
    SourceMode->Format.Graphics.PrimSurfSize.cy = Height;
    SourceMode->Format.Graphics.VisibleRegionSize.cx = Width;
    SourceMode->Format.Graphics.VisibleRegionSize.cy = Height;
    SourceMode->Format.Graphics.Stride = Width * 4;
    SourceMode->Format.Graphics.PixelFormat = D3DDDIFMT_X8R8G8B8;
    SourceMode->Format.Graphics.ColorBasis = D3DKMDT_CB_SRGB;
    SourceMode->Format.Graphics.PixelValueAccessMode = D3DKMDT_PVAM_DIRECT;
    VidPn->Source->Count = 1;
    VidPn->Source->Pinned = 0;

    DPRINT1("DxgKrnl: wvidpn: VidPn %p: fuente 0 (%lux%lu X8R8G8B8) -> salida 0x%lx\n",
            VidPn, Width, Height, TargetId);

    /* 1. La topologia */
    WvIsSupported(Context, "topologia y fuente");

    /* 2. Que el miniport anada los modos de destino */
    EnumArg.hConstrainingVidPn = VidPn;
    EnumArg.EnumPivotType = 5;
    EnumArg.PivotSourceId = 0xFFFFFFFF;
    EnumArg.PivotTargetId = 0xFFFFFFFF;

    Status = EnumCofunc(Context, &EnumArg);
    DPRINT1("DxgKrnl: wvidpn: EnumVidPnCofuncModality -> 0x%lx: %lu modos de fuente (fijado %ld), %lu de destino (fijado %ld)\n",
            (ULONG)Status,
            VidPn->Source ? VidPn->Source->Count : 0,
            VidPn->Source ? VidPn->Source->Pinned : -1,
            VidPn->Target ? VidPn->Target->Count : 0,
            VidPn->Target ? VidPn->Target->Pinned : -1);

    if (!VidPn->HasPath || !VidPn->Source || !VidPn->Target)
    {
        DPRINT1("DxgKrnl: wvidpn: el miniport dejo el VidPn sin camino o sin conjuntos\n");
        return;
    }

    /* 3. Un modo de destino del tamano de la fuente, el mas cercano a 60 Hz */
    if (VidPn->Target->Pinned < 0)
    {
        ULONG BestError = 0xFFFFFFFF;

        for (Index = 0; Index < VidPn->Target->Count; Index++)
        {
            D3DKMDT_VIDEO_SIGNAL_INFO *Signal = &VidPn->Target->Modes[Index].VideoSignalInfo;
            ULONG Hz1000, Error;

            if (Signal->ActiveSize.cx != Width || Signal->ActiveSize.cy != Height ||
                !Signal->VSyncFreq.Denominator)
            {
                continue;
            }

            Hz1000 = (ULONG)(((ULONGLONG)Signal->VSyncFreq.Numerator * 1000) /
                             Signal->VSyncFreq.Denominator);
            Error = (Hz1000 > 60000) ? (Hz1000 - 60000) : (60000 - Hz1000);
            if (Error < BestError)
            {
                BestError = Error;
                Best = Index;
            }
        }

        if (Best < 0)
        {
            DPRINT1("DxgKrnl: wvidpn: el miniport no ofrece ningun modo de destino de %lux%lu\n",
                    Width, Height);
            return;
        }

        VidPn->Target->Pinned = Best;
    }

    {
        D3DKMDT_VIDEO_SIGNAL_INFO *Signal =
            &VidPn->Target->Modes[VidPn->Target->Pinned].VideoSignalInfo;

        DPRINT1("DxgKrnl: wvidpn: modo de destino fijado: %lux%lu total %lux%lu reloj %lu vsync %lu/%lu\n",
                (ULONG)Signal->ActiveSize.cx, (ULONG)Signal->ActiveSize.cy,
                (ULONG)Signal->TotalSize.cx, (ULONG)Signal->TotalSize.cy,
                (ULONG)Signal->PixelRate,
                (ULONG)Signal->VSyncFreq.Numerator, (ULONG)Signal->VSyncFreq.Denominator);
    }

    /* 4. El VidPn ya fijado */
    if (!WvIsSupported(Context, "fuente y destino fijados"))
    {
        DPRINT1("DxgKrnl: wvidpn: el miniport no acepta el VidPn fijado: no se hace commit\n");
        return;
    }

    /*
     * 5. La superficie primaria. La crea el miniport (CreateAllocation con
     * los datos privados de GetStandardAllocationDriverData).
     */
    RtlZeroMemory(&Allocation, sizeof(Allocation));
    DxgkIntProbeCreatePrimarySurface(Context, &Allocation);
    if (!Allocation.hAllocation)
    {
        DPRINT1("DxgKrnl: wvidpn: no hay superficie primaria: no se hace commit\n");
        return;
    }

    /*
     * 6. El commit, en el orden de Windows: primero CommitVidPn (con la
     * primaria en hPrimaryAllocation) y despues SetVidPnSourceAddress.
     *
     * hFunctionalVidPn es un handle opaco: el miniport no lo lee, se lo
     * pasa a DxgkCbQueryVidPnInterface y consulta el VidPn con las
     * interfaces. Tiene que ser el mismo VidPn que acaba de aceptar en
     * IsSupportedVidPn; cualquier otro puntero hace que la consulta falle
     * y el commit devuelva STATUS_NO_MEMORY (log del 15 de noviembre
     * 07:49: "QueryVidPnInterface con un VidPn desconocido").
     */
    CommitArg.hFunctionalVidPn = VidPn;
    CommitArg.AffectedVidPnSourceId = 0;
    CommitArg.MonitorConnectivityChecks = D3DKMDT_MCC_ENFORCE;
    CommitArg.hPrimaryAllocation = Allocation.hAllocation;
    CommitArg.Flags = 0;

    DPRINT1("DxgKrnl: wvidpn: CommitVidPn (primaria %p)...\n", Allocation.hAllocation);
    Status = Commit(Context, &CommitArg);
    DPRINT1("DxgKrnl: wvidpn: CommitVidPn -> 0x%lx\n", (ULONG)Status);
    DxgkIntProbeHardware("tras el commit");
    if (!NT_SUCCESS(Status))
        return;

    /*
     * 7. Donde esta la primaria. Los segmentos, segun QUERYSEGMENT3
     * (descriptores de 48 bytes, WDK 8.1) y numerados desde 1:
     *
     *   1: apertura, 0x8004F000 bytes, flags 0x191. Lleva el paging buffer.
     *   2: memoria de video, 0x7C6AF000 bytes, base 0, flags 0x400
     *      (DirectFlip), sin acceso desde la CPU.
     *
     * Sin gestor de memoria de video la primaria se coloca a mano al
     * principio del segmento 2: la direccion es el offset dentro del
     * segmento. Es un cambio de modo (Flags.ModeChange).
     */
    if (WvInMiniport(SetSourceAddress))
    {
        WV_ARG_SETVIDPNSOURCEADDRESS SourceArg;

        RtlZeroMemory(&SourceArg, sizeof(SourceArg));
        SourceArg.VidPnSourceId = 0;
        SourceArg.PrimarySegment = WV_PRIMARY_SEGMENT;
        SourceArg.PrimaryAddress = 0;
        SourceArg.hAllocation = Allocation.hAllocation;
        SourceArg.ContextCount = 0;
        SourceArg.Flags = WV_SETVIDPNSOURCEADDRESS_MODECHANGE;

        DPRINT1("DxgKrnl: wvidpn: SetVidPnSourceAddress(0, segmento %lu, direccion 0, primaria %p)...\n",
                (ULONG)WV_PRIMARY_SEGMENT, Allocation.hAllocation);
        Status = SetSourceAddress(Context, &SourceArg);
        DPRINT1("DxgKrnl: wvidpn: SetVidPnSourceAddress -> 0x%lx\n", (ULONG)Status);
        DxgkIntProbeHardware("tras el source address");
    }

    /* 8. La fuente, visible */
    if (WvInMiniport(g_MiniportInitData.DxgkDdiSetVidPnSourceVisibility))
    {
        WV_DDI SetVisibility = (WV_DDI)g_MiniportInitData.DxgkDdiSetVidPnSourceVisibility;
        WV_ARG_SETVIDPNSOURCEVISIBILITY VisibilityArg;

        VisibilityArg.VidPnSourceId = 0;
        VisibilityArg.Visible = TRUE;

        DPRINT1("DxgKrnl: wvidpn: SetVidPnSourceVisibility(0, visible)...\n");
        Status = SetVisibility(Context, &VisibilityArg);
        DPRINT1("DxgKrnl: wvidpn: SetVidPnSourceVisibility -> 0x%lx. MIRA EL MONITOR: hay senal?\n",
                (ULONG)Status);
    }

    /* 9. Contenido: la primaria de un color (rojo) a traves de la GPU */
    WvFillPrimary(Context, Allocation.hAllocation, Width, Height, 0x00FF0000);
}

/*
 * Rellenar la primaria a traves del miniport, como hace VidMm en Windows.
 *
 * La primaria esta en el segmento 2 (memoria de video), sin acceso desde
 * la CPU. El contenido se lo pone la GPU: el miniport escribe los comandos
 * en un buffer de paginacion (DxgkDdiBuildPagingBuffer) y se lo manda a
 * la GPU (DxgkDdiSubmitCommand, con Flags.Paging, en el contexto del
 * sistema). El driver pide que el buffer de paginacion este en el
 * segmento 1 (la apertura), asi que primero se mapea ahi.
 *
 * Layouts de WDDM 1.3 x86, del WDK 8.1, con alineacion natural (la de
 * MSVC: LARGE_INTEGER a 8).
 */
/*
 * Las operaciones de DXGK_BUILDPAGINGBUFFER (WDK 8.1, d3dkmddi.h) y las que
 * acepta el driver de NVIDIA (dispatcher en RVA 0x1211AB):
 *   0 = TRANSFER            <-- el Transfer es el 0, NO el 2
 *   1 = FILL
 *   2 = DISCARD_CONTENT
 *   3 = READ_PHYSICAL
 *   4 = WRITE_PHYSICAL
 *   5 = MAP_APERTURE_SEGMENT
 *   6 = UNMAP_APERTURE_SEGMENT
 *   7 = SPECIAL_LOCK_TRANSFER
 *
 * Con el 2 estabamos pidiendo DISCARD_CONTENT, que por eso descartaba la
 * copia (0 bytes) y por eso usaba el destino como puntero (el crash).
 */
#define WV_OP_TRANSFER               0
#define WV_OP_FILL                   1
#define WV_OP_DISCARD_CONTENT        2
#define WV_OP_MAP_APERTURE_SEGMENT   5
#define WV_STATUS_INSUFFICIENT_DMA   ((NTSTATUS)0xC01E0001L)
#define WV_APERTURE_SEGMENT          1
#ifndef WV_ENGINE_AFFINITY
#define WV_ENGINE_AFFINITY         1
#endif
#ifndef WV_PAGING_NODE
#define WV_PAGING_NODE             6
#endif
/*
 * El buffer de paginacion. El MultipassOffset del driver es un numero de
 * PAGINAS de 4096 bytes, y para el Transfer pide la pagina 1545 (6.3 MB),
 * asi que el buffer tiene que ser grande.
 */
#define WV_PAGING_BUFFER_SIZE        (8 * 1024 * 1024)
#define WV_PAGING_PRIVATE_SIZE       4112

typedef struct _WV_ARG_CREATEDEVICE
{
    PVOID hDevice;
    union
    {
        ULONG Flags;            /* bit 0: SystemDevice */
        PVOID pInfo;
    };
} WV_ARG_CREATEDEVICE;

typedef struct _WV_ARG_CREATECONTEXT
{
    PVOID hContext;
    ULONG NodeOrdinal;
    ULONG EngineAffinity;
    ULONG Flags;                /* bit 0: SystemContext */
    PVOID pPrivateDriverData;
    ULONG PrivateDriverDataSize;
    ULONG DmaBufferSize;        /* DXGK_CONTEXTINFO */
    ULONG DmaBufferSegmentSet;
    ULONG DmaBufferPrivateDataSize;
    ULONG AllocationListSize;
    ULONG PatchLocationListSize;
    ULONG DmaBufferAllocationGroup;
} WV_ARG_CREATECONTEXT;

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
         * El Transfer segun lo que lo lee el driver de NVIDIA 365.19
         * (desensamblado):
         *   RVA 0x120759  lee arg[0x20]
         *   RVA 0x1207C1  lee arg[0x24]
         *   RVA 0x1207C6  lee arg[0x28]
         *   RVA 0x121205  compara arg[0x1C], arg[0x20] y arg[0x24] contra
         *                   [hAllocation+0x63], [+0x68] y [+0x6C]
         * O sea: en +0x1C va el SegmentId del ORIGEN, en +0x20/+0x24 la
         * direccion del origen (64 bits) y en +0x28 la direccion del
         * destino. NO hay TransferOffset antes de TransferSize como en el
         * WDK 8.1.
         */
        struct
        {
            PVOID hAllocation;                       /* 0x18 */
            ULONG SourceSegmentId;                   /* 0x1C */
            ULONG SourceSegmentAddressLow;           /* 0x20 */
            ULONG SourceSegmentAddressHigh;          /* 0x24 */
            ULONG DestinationSegmentAddressLow;      /* 0x28 */
            ULONG DestinationSegmentAddressHigh;     /* 0x2C */
            ULONG DestinationSegmentId;              /* 0x30 */
            SIZE_T TransferSize;                     /* 0x30 */
            SIZE_T TransferOffset;                   /* 0x34 */
            ULONG OffsetInPages;                     /* 0x38 */
            ULONG Flags;                             /* 0x3C */
            ULONG MdlOffset;                         /* 0x40 */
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
        ULONG Reserved[64];
    };
    PVOID hSystemContext;               /* 0x118 */
} WV_ARG_BUILDPAGINGBUFFER;

typedef struct _WV_ARG_SUBMITCOMMAND
{
    PVOID hContext;                             /* 0x00 */
    ULONG DmaBufferSegmentId;                   /* 0x04 */
    ULONGLONG DmaBufferPhysicalAddress;         /* 0x08 */
    ULONG DmaBufferSize;                        /* 0x10 */
    ULONG DmaBufferSubmissionStartOffset;       /* 0x14 */
    ULONG DmaBufferSubmissionEndOffset;         /* 0x18 */
    PVOID pDmaBufferPrivateData;                /* 0x1C */
    ULONG DmaBufferPrivateDataSize;             /* 0x20 */
    ULONG DmaBufferPrivateDataSubmissionStartOffset;
    ULONG DmaBufferPrivateDataSubmissionEndOffset;
    ULONG SubmissionFenceId;                    /* 0x2C */
    ULONG VidPnSourceId;
    ULONG FlipInterval;
    ULONG Flags;                                /* 0x38, bit 0: Paging */
    ULONG EngineOrdinal;
    ULONGLONG DmaBufferVirtualAddress;          /* 0x40 */
    ULONG NodeOrdinal;                          /* 0x48 */
} WV_ARG_SUBMITCOMMAND;

C_ASSERT(FIELD_OFFSET(WV_ARG_BUILDPAGINGBUFFER, Fill.Destination.SegmentAddress) == 0x30);
C_ASSERT(FIELD_OFFSET(WV_ARG_BUILDPAGINGBUFFER, MapApertureSegment.MdlOffset) == 0x34);
C_ASSERT(FIELD_OFFSET(WV_ARG_BUILDPAGINGBUFFER, hSystemContext) == 0x118);
C_ASSERT(FIELD_OFFSET(WV_ARG_SUBMITCOMMAND, SubmissionFenceId) == 0x2C);
C_ASSERT(FIELD_OFFSET(WV_ARG_SUBMITCOMMAND, Flags) == 0x38);
C_ASSERT(FIELD_OFFSET(WV_ARG_SUBMITCOMMAND, NodeOrdinal) == 0x48);

typedef struct _WV_PAGING
{
    PVOID hDevice;
    PVOID hContext;
    PUCHAR Buffer;
    PUCHAR Private;
    PMDL Mdl;
    ULONG NextFence;
    ULONG Node;
    ULONG SubmitSegment;
    ULONGLONG SubmitAddress;
    PUCHAR ApertureBuffer;
} WV_PAGING;

static WV_PAGING g_WvPaging;
/* Experimento: enviar con otro contexto (NULL = el de paginacion). */
static PVOID g_WvSubmitCtxOverride;
static ULONG g_WvSubmitNodeOverride;
static PVOID g_WvNodeCtx[8];

/* Manda a la GPU lo que el miniport escribio en [Start, End) del buffer */
static
NTSTATUS
WvSubmitPaging(
    _In_ PVOID Context,
    _In_ ULONG Start,
    _In_ ULONG End,
    _In_ ULONG PrivateEnd,
    _In_ PCSTR What)
{
    WV_DDI Submit = (WV_DDI)g_MiniportInitData.DxgkDdiSubmitCommand;
    WV_ARG_SUBMITCOMMAND Arg;
    LARGE_INTEGER Delay;
    NTSTATUS Status;
    KIRQL OldIrql;

    RtlZeroMemory(&Arg, sizeof(Arg));
    Arg.hContext = g_WvSubmitCtxOverride ? g_WvSubmitCtxOverride : g_WvPaging.hContext;
    Arg.DmaBufferSegmentId = g_WvPaging.SubmitSegment;
    Arg.DmaBufferPhysicalAddress = g_WvPaging.SubmitAddress;
    Arg.DmaBufferSize = WV_PAGING_BUFFER_SIZE;
    Arg.DmaBufferSubmissionStartOffset = Start;
    Arg.DmaBufferSubmissionEndOffset = End;
    Arg.pDmaBufferPrivateData = g_WvPaging.Private;
    Arg.DmaBufferPrivateDataSize = WV_PAGING_PRIVATE_SIZE;
    Arg.DmaBufferPrivateDataSubmissionStartOffset = 0;
    Arg.DmaBufferPrivateDataSubmissionEndOffset = PrivateEnd;
    Arg.SubmissionFenceId = ++g_WvPaging.NextFence;
    Arg.Flags = 1;
    Arg.NodeOrdinal = g_WvSubmitCtxOverride ? g_WvSubmitNodeOverride : g_WvPaging.Node;
    Arg.EngineOrdinal = 0;

    /* El recurso, justo antes de mandarlo. */
    if (g_WvPaging.Private)
    {
        PULONG Pr = (PULONG)g_WvPaging.Private;

        DPRINT1("DxgKrnl: wvidpn:   el recurso antes del envio: %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx\n",
                Pr[0], Pr[1], Pr[2], Pr[3], Pr[4], Pr[5], Pr[6], Pr[7]);
    }

    KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
    Status = Submit(Context, &Arg);
    KeLowerIrql(OldIrql);

    /* Y despues, por si el driver lo cambia. */
    if (g_WvPaging.Private)
    {
        PULONG Pr = (PULONG)g_WvPaging.Private;

        DPRINT1("DxgKrnl: wvidpn:   el recurso despues del envio: %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx\n",
                Pr[0], Pr[1], Pr[2], Pr[3], Pr[4], Pr[5], Pr[6], Pr[7]);
    }

    DPRINT1("DxgKrnl: wvidpn: SubmitCommand %s [0x%lx, 0x%lx) segmento %lu direccion 0x%llx cerca %lu -> 0x%lx\n",
            What, Start, End, Arg.DmaBufferSegmentId, Arg.DmaBufferPhysicalAddress,
            Arg.SubmissionFenceId, (ULONG)Status);

    /*
     * Todos los argumentos del SubmitCommand. El driver lee arg[0x00] como
     * el contexto (en el log del 16 de noviembre dos envios devolvieron
     * STATUS_INVALID_PARAMETER, que es lo que el driver carga en RVA
     * 0xDA1CC cuando arg[0x00] es NULL). Y arg[0x38] son los Flags, de los
     * que el driver exige el bit 0 (Paging) y el bit 6 en ese mismo camino.
     */
    DPRINT1("DxgKrnl: wvidpn:   arg: hContext %p, segmento %lu, fisica 0x%llx, tamano %lu, rango [0x%lx, 0x%lx), privados %p %lu [0x%lx, 0x%lx), cerca %lu, flags 0x%lx, motor %lu, nodo %lu\n",
            Arg.hContext, Arg.DmaBufferSegmentId, Arg.DmaBufferPhysicalAddress,
            Arg.DmaBufferSize, Arg.DmaBufferSubmissionStartOffset,
            Arg.DmaBufferSubmissionEndOffset, Arg.pDmaBufferPrivateData,
            Arg.DmaBufferPrivateDataSize,
            Arg.DmaBufferPrivateDataSubmissionStartOffset,
            Arg.DmaBufferPrivateDataSubmissionEndOffset,
            Arg.SubmissionFenceId, Arg.Flags, Arg.EngineOrdinal, Arg.NodeOrdinal);

    /*
     * El recurso del comando. En el driver, arg[0x1C] (el
     * pDmaBufferPrivateData) es un puntero a una estructura cuyo primer
     * DWORD debe ser 2 (RVA 0xDA225) y cuyo +0xC tiene un vtable que
     * debe ser 0 o 0xBAD00BAD (RVA 0x4BF94). Si no, el comando se acepta
     * pero no se escribe en la GPU.
     */
    if (Arg.pDmaBufferPrivateData)
    {
        PULONG Res = (PULONG)Arg.pDmaBufferPrivateData;

        DPRINT1("DxgKrnl: wvidpn:   el recurso %p: +0x00 %08lx (debe ser 2), +0x04 %08lx, +0x08 %08lx, +0x0c %08lx (vtable), +0x10 %08lx\n",
                Arg.pDmaBufferPrivateData, Res[0], Res[1], Res[2], Res[3], Res[4]);
    }
    else
    {
        DPRINT1("DxgKrnl: wvidpn:   el recurso es NULL\n");
    }

    /*
     * Lo que el driver ha escrito en el buffer de paginacion, y el registro
     * interno del driver, se vuelcan en WvBuildAndSubmit (una vez por
     * pasada), no en cada envio: son decenas de lineas por envio y
     * retrasaban el arranque del escritorio.
     */
    /* Si la GPU tiene que leer este buffer, tiene que estar en la VRAM.
       Con DmaBufferSegmentId = 0 es memoria del sistema y la GPU no la ve. */
    DPRINT1("DxgKrnl: wvidpn: el paging buffer esta en el segmento %lu (0 = memoria del sistema, la GPU no lo ve)\n",
            Arg.DmaBufferSegmentId);

    /* Sin planificador no se espera la cerca: se da tiempo a la GPU */
    Delay.QuadPart = -200000;   /* 200 ms */
    KeDelayExecutionThread(KernelMode, FALSE, &Delay);
    DxgkIntNotifyDump(What);

    /* La ultima cerca que la GPU dio por terminada en el nodo 0 */
    if (WvInMiniport(g_MiniportInitData.DxgkDdiQueryCurrentFence))
    {
        WV_DDI QueryFence = (WV_DDI)g_MiniportInitData.DxgkDdiQueryCurrentFence;
        /*
         * El layout que usa el driver de NVIDIA, que NO es el del WDK 8.1
         * (CurrentFence, NodeOrdinal, EngineOrdinal en 0x00, 0x04, 0x08).
         * El driver lee (desensamblado del DDI, objdump 0x4DABC):
         *   RVA 0x3DACE  push [arg + 0x30]   ; el NodeOrdinal
         *   RVA 0x3DAE0  mov [arg + 0x2C], 0xFFFFFFEE  ; la salida, si no hay cerca
         *   RVA 0x3DAFF  push [ecx + 4]      ; la cerca, en [resultado+4]
         * Con el layout del WDK leeriamos basura y la cerca no se veria nunca.
         */
        ULONG Fence[16];
        NTSTATUS FenceStatus;

        RtlZeroMemory(Fence, sizeof(Fence));
        Fence[0x30 / 4] = g_WvPaging.Node;   /* el NodeOrdinal */
        Fence[0x34 / 4] = 0;                 /* el EngineOrdinal */

        FenceStatus = QueryFence(Context, Fence);

        DPRINT1("DxgKrnl: wvidpn: QueryCurrentFence -> 0x%lx: cerca actual %08lx (enviada %lu)\n",
                (ULONG)FenceStatus, Fence[0x2C / 4], Arg.SubmissionFenceId);

        /*
         * Si la cerca avanzo, el miniport ya dio por terminado lo anterior:
         * se le encola su DPC para que lo recoja. Es el planificador de GPU
         * de WDDM 1.3, aqui sobre la consulta que ya se hacia.
         */
        /*
         * La consulta devuelve 0 aunque la GPU ejecuta. La interrupcion de
         * DMA completado (tipo 1) trae la cerca terminada: se usa esa.
         */
        {
            ULONG Done = DxgkIntDmaCompletedFence();

            DPRINT1("DxgKrnl: wvidpn: cerca por interrupcion: %lu (consulta %08lx)\n",
                    Done, Fence[0x2C / 4]);
            if (Done > Fence[0x2C / 4])
                Fence[0x2C / 4] = Done;
        }

        if (NT_SUCCESS(FenceStatus) && DxgkIntFenceMoved(Fence[0x2C / 4]))
        {
            DxgkIntFenceAdvanced();
        }
    }
    return Status;
}


/* Volcado del comando REAL que se va a enviar (palabras del buffer desde 0x48). */
static
VOID
WvDumpCmd(
    _In_ PCSTR What,
    _In_ const ULONG *W,
    _In_ ULONG N)
{
    ULONG i;

    DPRINT1("DxgKrnl: wvidpn: COMANDO ENVIADO [%s]: %lu palabras (%lu bytes), rango [0x48, 0x%lx)\n",
            What, N, N * 4, 0x48 + N * 4);
    for (i = 0; i < N; i += 8)
    {
        ULONG R = N - i;

        DPRINT1("DxgKrnl: wvidpn:   cmd +%03lx: %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx\n",
                0x48 + i * 4,
                W[i], R > 1 ? W[i + 1] : 0, R > 2 ? W[i + 2] : 0, R > 3 ? W[i + 3] : 0,
                R > 4 ? W[i + 4] : 0, R > 5 ? W[i + 5] : 0, R > 6 ? W[i + 6] : 0, R > 7 ? W[i + 7] : 0);
    }
}

/*
 * REPETICION DEL FILL DEL DRIVER (log del 19-nov 15:36).
 *
 * El unico comando que la GPU ha ejecutado de verdad es el Fill del
 * miniport: un blit 2D del rango [0x48, 0xEC) del buffer. Aqui se copia
 * palabra a palabra, cambiando solo el origen/destino (VA de GPU), el
 * patron y, para copiar en vez de rellenar, quitando el metodo del patron.
 * NO se manda SET_OBJECT aparte: el objeto ya queda ligado por el comando
 * de apertura del driver ([0x4040,0x4050)); mandarlo suelto mato el canario.
 */
/* Componentes del remap del comando del canario: 0x00030004 = DST_X=CONST_A (Fill), 0x00030000 = DST_X=SRC_X (copia). */
static ULONG g_WvFillRemap = 0x00030004;
/* La GPU escribe en la fisica 0x300000.. (variantes E/G del log 20-nov 01:53): se puede mover el scanout alli. */
static BOOLEAN g_WvGpuReachable;
static BOOLEAN g_WvShadowGpuOk;
/* Interruptor: FALSE = el scanout se queda en la fisica 0x0 (comportamiento anterior). */
static BOOLEAN g_WvMoveScanout = FALSE;
static ULONG g_WvGpuRange = 0x10000;   /* bytes de VRAM desde 0x300000 que la GPU alcanza (se amplia con la prueba de rango) */

static
NTSTATUS
WvGpuReplayFillEx(
    _In_ PVOID Context,
    _In_ ULONG SrcVa,
    _In_ ULONG DstVa,
    _In_ ULONG Pattern,
    _In_ BOOLEAN UsePattern,
    _In_ ULONG Pitch,
    _In_ ULONG Width,
    _In_ ULONG Height,
    _In_ ULONG Launch,
    _In_ PCSTR What)
{
    PULONG W;
    ULONG N = 0;

    if (!g_WvPaging.Buffer || !g_WvPaging.hContext)
        return STATUS_UNSUCCESSFUL;

    RtlZeroMemory(g_WvPaging.Buffer, 0x200);
    W = (PULONG)(g_WvPaging.Buffer + 0x48);

    W[N++] = 0x20018014; W[N++] = 0x00000000;
    W[N++] = 0x2001800b; W[N++] = 0x48000001;
    W[N++] = 0x20048100; W[N++] = 0; W[N++] = SrcVa; W[N++] = 0; W[N++] = DstVa;
    if (UsePattern)
    {
        W[N++] = 0x200381c0; W[N++] = Pattern; W[N++] = 0; W[N++] = g_WvFillRemap;
    }
    W[N++] = 0x200181c3; W[N++] = Pitch;
    W[N++] = 0x200381c6; W[N++] = 1; W[N++] = 0; W[N++] = 0;
    W[N++] = 0x200181ca; W[N++] = Pitch;
    W[N++] = 0x200381cd; W[N++] = 1; W[N++] = 0; W[N++] = 0;
    W[N++] = 0x200281c4; W[N++] = Width; W[N++] = Height;
    W[N++] = 0x200281cb; W[N++] = Width; W[N++] = Height;
    W[N++] = 0x20048100; W[N++] = 0; W[N++] = SrcVa; W[N++] = 0; W[N++] = DstVa;
    W[N++] = 0x20028106; W[N++] = Width; W[N++] = Height;
    W[N++] = 0x200180c0; W[N++] = Launch;

    if (g_WvPaging.Private)
        ((PULONG)g_WvPaging.Private)[1] = 0x48 + N * 4;

    DPRINT1("DxgKrnl: wvidpn: ===== GPU: Fill repetido %s: VA 0x%lx -> 0x%lx, patron 0x%08lx (%s), pitch 0x%lx, %lux%lu, %lu palabras =====\n",
            What, SrcVa, DstVa, Pattern, UsePattern ? "si" : "no", Pitch, Width, Height, N);
    WvDumpCmd(What, W, N);

    return WvSubmitPaging(Context, 0x48, 0x48 + N * 4, 0, What);
}

static
NTSTATUS
WvGpuReplayFill(
    _In_ PVOID Context,
    _In_ ULONG SrcVa,
    _In_ ULONG DstVa,
    _In_ ULONG Pattern,
    _In_ BOOLEAN UsePattern,
    _In_ ULONG Pitch,
    _In_ ULONG Width,
    _In_ ULONG Height,
    _In_ PCSTR What)
{
    return WvGpuReplayFillEx(Context, SrcVa, DstVa, Pattern, UsePattern, Pitch, Width, Height, 0x606, What);
}

static BOOLEAN g_WvGpuCopyReady;
static BOOLEAN g_WvGpuFillPrimaryOk;

/*
 * Llama a BuildPagingBuffer desde el principio del buffer y manda lo que
 * escriba el miniport, repitiendo mientras pida mas pasadas.
 */
/* Experimento 20-nov: no interceptar la copia de la tabla (la ejecuta la GPU). */
static BOOLEAN g_WvGpuTableCopy = FALSE;
/* 20-nov (tarea 2): copiar la tabla del driver (RAM) tal cual a la VRAM 0x7FC270C8 por PRAMIN. */
static BOOLEAN g_WvTableToVram = TRUE;

/* Espera para que la GPU termine de escribir antes de leer la VRAM por PRAMIN. */
static
VOID
WvSettle(
    _In_ LONG Milliseconds)
{
    LARGE_INTEGER Interval;

    if (KeGetCurrentIrql() > APC_LEVEL)
        return;
    Interval.QuadPart = -10000LL * Milliseconds;
    KeDelayExecutionThread(KernelMode, FALSE, &Interval);
}

static
NTSTATUS
WvBuildAndSubmit(
    _In_ PVOID Context,
    _Inout_ WV_ARG_BUILDPAGINGBUFFER *Arg,
    _In_ PCSTR What)
{
    WV_DDI Build = (WV_DDI)g_MiniportInitData.DxgkDdiBuildPagingBuffer;
    NTSTATUS Status;
    ULONG Pass;

    Arg->MultipassOffset = 0;

    for (Pass = 0; Pass < 2048; Pass++)
    {
        ULONG Used, PrivateUsed;

        /*
         * Continuar donde el miniport lo pidio. OJO: el MultipassOffset del
         * driver es un NUMERO DE PAGINAS de 4096 bytes, no un offset en
         * bytes: el driver hace "shld ecx, eax, 0xC" (RVA 0x1207D2).
         */
        Arg->pDmaBuffer = (PUCHAR)g_WvPaging.Buffer + (ULONG)Arg->MultipassOffset * PAGE_SIZE;
        Arg->DmaSize = WV_PAGING_BUFFER_SIZE - (ULONG)Arg->MultipassOffset * PAGE_SIZE;
        Arg->pDmaBufferPrivateData = g_WvPaging.Private;
        Arg->DmaBufferPrivateDataSize = WV_PAGING_PRIVATE_SIZE;
        Arg->hSystemContext = g_WvPaging.hContext;

        Status = Build(Context, Arg);
        Used = (ULONG)((PUCHAR)Arg->pDmaBuffer - g_WvPaging.Buffer);
        PrivateUsed = (ULONG)((PUCHAR)Arg->pDmaBufferPrivateData - g_WvPaging.Private);

        DPRINT1("DxgKrnl: wvidpn: BuildPagingBuffer %s pasada %lu -> 0x%lx: %lu bytes de comandos, %lu privados, multipass 0x%lx\n",
                What, Pass, (ULONG)Status, Used, PrivateUsed, Arg->MultipassOffset);

        /*
         * El contenido del buffer privado. Es el "recurso" del comando: el
         * driver lo usa como arg[0x1C] del SubmitCommand y en RVA 0xDA225
         * exige que su primer DWORD sea 2.
         */
        if (g_WvPaging.Private)
        {
            PULONG Pr = (PULONG)g_WvPaging.Private;

            DPRINT1("DxgKrnl: wvidpn:   privado: %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx\n",
                    Pr[0], Pr[1], Pr[2], Pr[3], Pr[4], Pr[5], Pr[6], Pr[7]);
        }

        if (Status != STATUS_SUCCESS && Status != WV_STATUS_INSUFFICIENT_DMA)
            return Status;

        if (Used && Used <= WV_PAGING_BUFFER_SIZE)
        {
            ULONG Dump;

            ULONG Shown = 0;

            for (Dump = 0; Dump < Used / 4 && Shown < 96; Dump += 4)
            {
                PULONG W = (PULONG)g_WvPaging.Buffer + Dump;

                if (Dump >= 128 && !(W[0] | W[1] | W[2] | W[3]))
                    continue;

                Shown++;
                DPRINT1("DxgKrnl: wvidpn:   cmd +%02lx: %08lx %08lx %08lx %08lx\n",
                        Dump * 4, W[0], W[1], W[2], W[3]);
            }

            {
                PULONG W = (PULONG)g_WvPaging.Buffer;
                ULONG Words = Used / 4;
                ULONG Start = 0;
                ULONG Index;

                /*
                 * El miniport pone en el buffer entradas de tabla de paginas
                 * y una copia de esas entradas a una direccion FISICA de la
                 * VRAM (LAUNCH_DMA 0x2186), con origen en la GPU VA del
                 * propio buffer. La GPU no puede leer un buffer que todavia
                 * no esta mapeado: esas copias las hace la CPU por PRAMIN y
                 * a la GPU se le manda lo que sigue.
                 */
                for (Index = 0; Index + 16 <= Words; Index++)
                {
                    if (W[Index] == 0x20028098 && W[Index + 3] == 0x20068102 &&
                        W[Index + 10] == 0x20018101 && W[Index + 12] == 0x20018100 &&
                        W[Index + 14] == 0x200180C0 && W[Index + 15] == 0x00002186)
                    {
                        ULONGLONG Table = ((ULONGLONG)W[Index + 4] << 32) | W[Index + 5];
                        ULONG Bytes = W[Index + 8] * W[Index + 9];
                        ULONG Source = W[Index + 11] - (ULONG)g_WvPaging.SubmitAddress;

                        DPRINT1("DxgKrnl: wvidpn:   copia de tabla en +0x%lx: %lu bytes desde la VA 0x%08lx:%08lx (buffer +0x%lx) a la fisica 0x%llx\n",
                                Index * 4, Bytes, W[Index + 13], W[Index + 11], Source, Table);

                        if (g_WvGpuTableCopy)
                        {
                            /* Se salta solo el relleno de PTEs; la copia la ejecuta la GPU. */
                            DPRINT1("DxgKrnl: wvidpn:   copia de tabla NO interceptada: la ejecuta la GPU\n");
                            Start = Index * 4;
                        }
                        else if (g_WvPaging.SubmitSegment == WV_APERTURE_SEGMENT &&
                            W[Index + 13] == 0 && Bytes && Bytes <= Used && Source <= Used - Bytes)
                        {
                            /*
                             * SET_DST_PHYS_MODE dice donde esta la tabla:
                             * 0 en la VRAM (se escribe por PRAMIN), 1 o 2
                             * en memoria del sistema (se mapea y se escribe).
                             */
                            if (W[Index + 2] == 0)
                            {
                                DxgkIntProbeVramWrite(Table, (PULONG)(g_WvPaging.Buffer + Source), Bytes / 4);
                                DxgkIntProbeVramDump("tabla escrita", Table, 4);
                                Start = (Index + 16) * 4;
                            }
                            else
                            {
                                PHYSICAL_ADDRESS Address;
                                PULONG Mapped;

                                Address.QuadPart = (LONGLONG)Table;
                                Mapped = MmMapIoSpace(Address, Bytes, MmNonCached);
                                if (Mapped)
                                {
                                    DPRINT1("DxgKrnl: wvidpn:   tabla en memoria del sistema 0x%llx (modo %lu), antes: %08lx %08lx %08lx %08lx\n",
                                            Table, W[Index + 2], Mapped[0], Mapped[1], Mapped[2], Mapped[3]);
                                    RtlCopyMemory(Mapped, g_WvPaging.Buffer + Source, Bytes);
                                    if (g_WvTableToVram && Bytes == 0x4000)
                                    {
                                        /*
                                         * TAREA 2: la tabla de la apertura (2048 PTEs) se copia TAL CUAL
                                         * desde la RAM (el contenido que acabamos de dejar en 0xBD1000)
                                         * a la VRAM 0x7FC270C8 por PRAMIN, sin tocar un byte. La cabecera
                                         * de 8 bytes (0x7FC270C0) la escribe la copia de modo 0.
                                         */
                                        DxgkIntProbeVramWrite(0x7FC270C8, Mapped, Bytes / 4);
                                        DPRINT1("DxgKrnl: wvidpn:   TABLA TAL CUAL: %lu bytes de la RAM 0x%llx a la VRAM 0x7FC270C8 por PRAMIN (primeras PTE %08lx %08lx %08lx %08lx)\n",
                                                Bytes, Table, Mapped[0], Mapped[1], Mapped[2], Mapped[3]);
                                        DxgkIntProbeVramDump("cabecera de la apertura", 0x7FC270C0, 4);
                                        DxgkIntProbeVramDump("tabla tal cual", 0x7FC270C8, 4);
                                        DxgkIntProbeVramDump("tabla tal cual (fin)", 0x7FC270C8 + Bytes - 16, 4);
                                    }
                                    DPRINT1("DxgKrnl: wvidpn:   tabla en memoria del sistema, escrita: %08lx %08lx %08lx %08lx\n",
                                            Mapped[0], Mapped[1], Mapped[2], Mapped[3]);
                                    MmUnmapIoSpace(Mapped, Bytes);
                                    Start = (Index + 16) * 4;
                                }
                            }
                        }
                    }
                }

                if (Start < Used)
                    WvSubmitPaging(Context, Start, Used, PrivateUsed, What);
                else
                    DPRINT1("DxgKrnl: wvidpn:   nada que mandar a la GPU tras las copias\n");
            }
        }

        if (Status == STATUS_SUCCESS)
            return STATUS_SUCCESS;
    }

    return WV_STATUS_INSUFFICIENT_DMA;
}


/*
 * EXPERIMENTO DEL FILL DEL DRIVER (19-nov): la CPU escribe 0x11111111 en la
 * fisica 0x300000; el DRIVER construye un Fill (BuildPagingBuffer,
 * WV_OP_FILL) con un patron distinto y se envia con el contexto indicado
 * (NULL = el de paginacion). Devuelve lo que la CPU lee despues.
 */
static UCHAR g_WvDriverFillCopy[164];
static BOOLEAN g_WvDriverFillCopyValid;

static
ULONG
WvDriverFillExperiment(
    _In_ PVOID Context,
    _In_ PVOID hPrimary,
    _In_opt_ PVOID SubmitCtx,
    _In_ ULONG SubmitNode,
    _In_ PCSTR What)
{
    WV_ARG_BUILDPAGINGBUFFER Arg;
    ULONG Probe = 0x11111111, k;

    for (k = 0; k < 16; k++)
        DxgkIntProbeVramWrite(0x300000 + k * 4, &Probe, 1);
    if (DxgkIntProbeVramRead1(0x300000) != Probe)
        DPRINT1("DxgKrnl: wvidpn: [%s] OJO: la CPU no lee 0x11111111 antes del Fill\n", What);

    RtlZeroMemory(g_WvPaging.Buffer, 0x1000);
    RtlZeroMemory(&Arg, sizeof(Arg));
    Arg.Operation = WV_OP_FILL;
    Arg.Fill.hAllocation = hPrimary;
    Arg.Fill.FillSize = 0x10000;
    Arg.Fill.FillPattern = 0x00AA55AA;
    Arg.Fill.Destination.SegmentId = WV_PRIMARY_SEGMENT;
    Arg.Fill.Destination.SegmentAddress = 0x300000;

    g_WvSubmitCtxOverride = SubmitCtx;
    g_WvSubmitNodeOverride = SubmitNode;
    WvBuildAndSubmit(Context, &Arg, What);
    g_WvSubmitCtxOverride = NULL;

    /* Copia de los 164 bytes [0x48, 0xEC) que ha construido el driver. */
    if (g_WvPaging.Buffer)
    {
        RtlCopyMemory(g_WvDriverFillCopy, g_WvPaging.Buffer + 0x48, sizeof(g_WvDriverFillCopy));
        g_WvDriverFillCopyValid = TRUE;
    }

    return DxgkIntProbeVramRead1(0x300000);
}

/*
 * Reenvio A MANO de los mismos 164 bytes del Fill del driver, rango exacto
 * [0x48, 0xEC), cambiando solo el patron (la palabra que sigue a 0x200381c0).
 * Devuelve lo que la CPU lee en la fisica 0x300000.
 */
static
ULONG
WvHandReplayDriverFill(
    _In_ PVOID Context,
    _In_opt_ PVOID SubmitCtx,
    _In_ ULONG SubmitNode,
    _In_ PCSTR What)
{
    ULONG Probe = 0x11111111, k, Words = sizeof(g_WvDriverFillCopy) / 4, Changed = 0;
    PULONG W;

    if (!g_WvDriverFillCopyValid)
        return 0;

    for (k = 0; k < 16; k++)
        DxgkIntProbeVramWrite(0x300000 + k * 4, &Probe, 1);

    RtlZeroMemory(g_WvPaging.Buffer, 0x1000);
    RtlCopyMemory(g_WvPaging.Buffer + 0x48, g_WvDriverFillCopy, sizeof(g_WvDriverFillCopy));
    W = (PULONG)(g_WvPaging.Buffer + 0x48);
    for (k = 0; k + 1 < Words; k++)
    {
        if (W[k] == 0x200381c0)
        {
            W[k + 1] = 0x00BB66BB;
            Changed++;
        }
    }
    if (g_WvPaging.Private)
        ((PULONG)g_WvPaging.Private)[1] = 0xEC;
    WvDumpCmd(What, W, Words);

    DPRINT1("DxgKrnl: wvidpn: ===== GPU: reenvio a mano del Fill del driver (%s): %lu bytes [0x48,0xEC), patron cambiado en %lu sitios =====\n",
            What, (ULONG)sizeof(g_WvDriverFillCopy), Changed);

    g_WvSubmitCtxOverride = SubmitCtx;
    g_WvSubmitNodeOverride = SubmitNode;
    WvSubmitPaging(Context, 0x48, 0xEC, 0, What);
    g_WvSubmitCtxOverride = NULL;

    return DxgkIntProbeVramRead1(0x300000);
}


/*
 * EXPERIMENTO DE LA COPIA (blit 2D con el comando del Fill del driver, sin
 * patron, cambiando origen y destino). SIEMPRE con el contexto de paginacion
 * (nodo 6): el de presentacion (nodo 0) mata nvlddmkm al enviar.
 * El origen en la apertura (0x800000) es un buffer de RAM (SrcRam) que la
 * CPU puede leer/escribir; el VRAM se lee por PRAMIN.
 */
static BOOLEAN g_WvBlitPatternNeeded;
static ULONG g_WvBlitPitch = 0x1040;
static BOOLEAN g_WvBlitStride;      /* el pitch ganador era Width*4 */

static
VOID
WvVramSet(
    _In_ ULONG Phys,
    _In_ ULONG Value,
    _In_ ULONG Words)
{
    ULONG k;

    for (k = 0; k < Words; k++)
        DxgkIntProbeVramWrite(Phys + k * 4, &Value, 1);
}

/*
 * DECODIFICACION DEL FILL DEL DRIVER (log 19-nov 20:32): es el motor de copia
 * Maxwell (DMA_COPY_A). 0x200180c0 = LAUNCH_DMA (0x300), 0x20048100 =
 * OFFSET_IN/OUT (0x400..), 0x20028106 = LINE_LENGTH_IN/LINE_COUNT (0x418),
 * 0x200381c0 = REMAP_CONST_A/B/COMPONENTS (0x700), 0x200181c3 y 0x200181ca =
 * SRC/DST_BLOCK_SIZE (0x70C/0x728): el 0x1040 NO es un pitch, es un tamano
 * de bloque. LAUNCH 0x606 = NON_PIPELINED|FLUSH|MULTI_LINE|REMAP_ENABLE con
 * capas BLOCKLINEAR. COMPONENTS 0x00030004 = tamano 4 bytes, DST_X = CONST_A.
 *
 * Copia real: SIN remap y con capas PITCH: LAUNCH 0x386, PITCH_IN/OUT
 * (0x410/0x414 = metodo 0x104), LINE_LENGTH en BYTES.
 */
static
NTSTATUS
WvGpuRawCopy(
    _In_ PVOID Context,
    _In_ ULONG SrcVa,
    _In_ ULONG DstVa,
    _In_ ULONG Mode,   /* 0 = pitch sin remap, 1 = remap SRC_X blocklinear, 2 = blocklinear sin remap */
    _In_ PCSTR What)
{
    PULONG W;
    ULONG N = 0;

    if (!g_WvPaging.Buffer || !g_WvPaging.hContext)
        return STATUS_UNSUCCESSFUL;

    RtlZeroMemory(g_WvPaging.Buffer, 0x200);
    W = (PULONG)(g_WvPaging.Buffer + 0x48);

    W[N++] = 0x20018014; W[N++] = 0x00000000;
    W[N++] = 0x2001800b; W[N++] = 0x48000001;
    W[N++] = 0x20048100; W[N++] = 0; W[N++] = SrcVa; W[N++] = 0; W[N++] = DstVa;

    if (Mode == 0)
    {
        W[N++] = 0x20028104; W[N++] = 0x40; W[N++] = 0x40;
        W[N++] = 0x20028106; W[N++] = 0x40; W[N++] = 0x10;
        W[N++] = 0x200180c0; W[N++] = 0x00000386;
    }
    else
    {
        if (Mode == 1)
        {
            W[N++] = 0x200381c0; W[N++] = 0; W[N++] = 0; W[N++] = 0x00030000;
        }
        W[N++] = 0x200181c3; W[N++] = 0x1040;
        W[N++] = 0x200381c6; W[N++] = 1; W[N++] = 0; W[N++] = 0;
        W[N++] = 0x200181ca; W[N++] = 0x1040;
        W[N++] = 0x200381cd; W[N++] = 1; W[N++] = 0; W[N++] = 0;
        W[N++] = 0x200281c4; W[N++] = (Mode == 1) ? 0x10 : 0x40; W[N++] = 0x10;
        W[N++] = 0x200281cb; W[N++] = (Mode == 1) ? 0x10 : 0x40; W[N++] = 0x10;
        W[N++] = 0x20048100; W[N++] = 0; W[N++] = SrcVa; W[N++] = 0; W[N++] = DstVa;
        W[N++] = 0x20028106; W[N++] = (Mode == 1) ? 0x10 : 0x40; W[N++] = 0x10;
        W[N++] = 0x200180c0; W[N++] = (Mode == 1) ? 0x00000606 : 0x00000206;
    }

    if (g_WvPaging.Private)
        ((PULONG)g_WvPaging.Private)[1] = 0x48 + N * 4;

    DPRINT1("DxgKrnl: wvidpn: ===== GPU: copia cruda %s modo %lu: VA 0x%lx -> 0x%lx, %lu palabras =====\n",
            What, Mode, SrcVa, DstVa, N);
    WvDumpCmd(What, W, N);

    return WvSubmitPaging(Context, 0x48, 0x48 + N * 4, 0, What);
}


/*
 * LA COPIA DE NVIDIA TAL CUAL (miniport WDDM 1.3, informe seccion 11).
 * Subcanal 4 (cabecera 0x2000nnnn | count<<16 | 4<<13 | registro/4):
 *   1) SET_SRC_PHYS_MODE (0x260), 2 args: TARGET = LOCAL_FB, TARGET_DST
 *   2) OFFSET_OUT_UPPER (0x408), 6 args: dstHi, dstLo, PitchIn, PitchOut,
 *      LINE_LENGTH_IN (palabras), LINE_COUNT
 *   3) SET_REMAP_COMPONENTS (0x708): DST_X=SRC_X DST_Y=SRC_Y DST_Z/W=NO_WRITE
 *      COMPONENT_SIZE=FOUR NUM_SRC=TWO NUM_DST=FOUR = 0x03136610
 *   4) OFFSET_IN_LOWER / OFFSET_IN_UPPER (origen VA)
 *   5) LAUNCH_DMA: NON_PIPELINED|FLUSH|PITCH/PITCH|REMAP|SRC virtual|DST FISICO = 0x2586
 *   6) SET_REFERENCE 0 (0x20018014) y 7) el MEM_OP que usa el Fill (0x2001800b)
 * El DESTINO es una direccion FISICA; el ORIGEN una VA de GPU.
 * Variante: 0 = tal cual; 1 = LINE_LENGTH 128 (8 bytes/elemento); 2 = pitch 1024;
 * 3 = sin remap (0x2186), longitud en bytes; 4 = sin remap, pitch 1024.
 */
static
NTSTATUS
WvGpuNvLinearCopy(
    _In_ PVOID Context,
    _In_ ULONG SrcVa,
    _In_ ULONG DstPhys,
    _In_ ULONG Bytes,
    _In_ ULONG Variant,
    _In_ PCSTR What)
{
    PULONG W;
    ULONG N = 0;
    ULONG Pitch = (Variant == 2 || Variant == 4) ? Bytes : 0xFFFFF000;
    ULONG Len = (Variant == 1) ? Bytes / 8 : (Variant >= 3) ? Bytes : Bytes / 4;
    ULONG Launch = (Variant >= 3) ? 0x00002186 : 0x00002586;

    if (!g_WvPaging.Buffer || !g_WvPaging.hContext)
        return STATUS_UNSUCCESSFUL;

    RtlZeroMemory(g_WvPaging.Buffer, 0x200);
    W = (PULONG)(g_WvPaging.Buffer + 0x48);

    W[N++] = 0x20028098; W[N++] = 0; W[N++] = 0;                 /* SRC/DST_PHYS_MODE = LOCAL_FB */
    W[N++] = 0x20068102; W[N++] = 0; W[N++] = DstPhys;
    W[N++] = Pitch; W[N++] = Pitch; W[N++] = Len; W[N++] = 1;
    W[N++] = 0x200181C2; W[N++] = 0x03136610;                    /* SET_REMAP_COMPONENTS */
    W[N++] = 0x20018101; W[N++] = SrcVa;                         /* OFFSET_IN_LOWER */
    W[N++] = 0x20018100; W[N++] = 0;                             /* OFFSET_IN_UPPER */
    W[N++] = 0x200180c0; W[N++] = Launch;
    W[N++] = 0x20018014; W[N++] = 0x00000000;                    /* SET_REFERENCE */
    W[N++] = 0x2001800b; W[N++] = 0x48000001;                    /* MEM_OP como el Fill */

    if (g_WvPaging.Private)
        ((PULONG)g_WvPaging.Private)[1] = 0x48 + N * 4;

    DPRINT1("DxgKrnl: wvidpn: ===== GPU: copia NVIDIA %s variante %lu: VA 0x%lx -> fisica 0x%lx, %lu bytes (linea %lu), launch %08lx, %lu palabras =====\n",
            What, Variant, SrcVa, DstPhys, Bytes, Len, Launch, N);
    WvDumpCmd(What, W, N);

    return WvSubmitPaging(Context, 0x48, 0x48 + N * 4, 0, What);
}

typedef struct _WV_DCOPY_VARIANT
{
    PCSTR Name;
    ULONG Pattern;      /* SetRemapConstA */
    ULONG LineLen;      /* LINE_LENGTH_IN (palabras) */
    ULONG Width;        /* SetSrcWidth/SetDstWidth */
    ULONG Launch;       /* LAUNCH_DMA */
    BOOLEAN DstPhys;    /* OFFSET_OUT = fisica (sin +0x50000000) */
    ULONG SrcBlk;       /* SetSrcBlockSize (0 = el del Fill) */
    ULONG DstBlk;       /* SetDstBlockSize (0 = el del Fill) */
    ULONG Height;       /* SetSrcHeight/SetDstHeight (0 = 1) */
    ULONG LineCount;    /* LINE_COUNT (0 = 1) */
} WV_DCOPY_VARIANT;

/* Informe seccion 15: A = patron/longitudes, B = destino fisico, C/D = bloques GOB de NVIDIA. */
static const WV_DCOPY_VARIANT g_WvDCopyVariants[] =
{
    { "A patron 00cc77cc, linea 256",       0x00CC77CC, 256, 256,  0x0606, FALSE, 0,      0      },
    { "B destino FISICO, launch 0x2606",    0x00CC77CC, 256, 256,  0x2606, TRUE,  0,      0      },
    { "C bloques GOB (0x1000)",             0x00CC77CC, 256, 256,  0x0606, FALSE, 0x1000, 0x1000 },
    { "D GOB, ancho en bytes (1024)",       0x00CC77CC, 256, 1024, 0x0606, FALSE, 0x1000, 0x1000 },
};

/*
 * COPIA = EL COMANDO DEL FILL DEL DRIVER (41 palabras) con cambiados: origen/destino,
 * patron, componentes, longitudes, launch y tamanos de bloque segun la variante.
 * SrcVa/DstVa son VAs de GPU (VA == fisica + 0x50000000 en el rango mapeado).
 */
static
NTSTATUS
WvGpuDriverCopy(
    _In_ PVOID Context,
    _In_ ULONG SrcVa,
    _In_ ULONG DstVa,
    _In_ ULONG Components,
    _In_ const WV_DCOPY_VARIANT *V,
    _In_ PCSTR What)
{
    ULONG k, Words = sizeof(g_WvDriverFillCopy) / 4, Hits = 0;
    PULONG W;

    if (!g_WvDriverFillCopyValid || !g_WvPaging.Buffer || !g_WvPaging.hContext)
        return STATUS_UNSUCCESSFUL;

    RtlZeroMemory(g_WvPaging.Buffer, 0x1000);
    RtlCopyMemory(g_WvPaging.Buffer + 0x48, g_WvDriverFillCopy, sizeof(g_WvDriverFillCopy));
    W = (PULONG)(g_WvPaging.Buffer + 0x48);

    if (V->DstPhys)
        DstVa &= 0x0FFFFFFF;

    for (k = 0; k + 4 < Words; k++)
    {
        if (W[k] == 0x20048100)          /* InUpper, InLower, OutUpper, OutLower */
        {
            W[k + 1] = 0; W[k + 2] = SrcVa; W[k + 3] = 0; W[k + 4] = DstVa;
            Hits++;
        }
        else if (W[k] == 0x20028106)     /* LineLengthIn, LineCount */
        {
            W[k + 1] = V->LineLen;
            W[k + 2] = V->LineCount ? V->LineCount : 1;
        }
        else if (W[k] == 0x200381c0)     /* RemapConstA, ConstB, Components */
        {
            W[k + 1] = V->Pattern;
            W[k + 3] = Components;
        }
        else if (W[k] == 0x200281c4 || W[k] == 0x200281cb)   /* Dst/SrcWidth, Height */
        {
            W[k + 1] = V->Width;
            W[k + 2] = V->Height ? V->Height : 1;
        }
        else if (W[k] == 0x200181c3 && V->DstBlk)
            W[k + 1] = V->DstBlk;
        else if (W[k] == 0x200181ca && V->SrcBlk)
            W[k + 1] = V->SrcBlk;
        else if (W[k] == 0x200180c0)
            W[k + 1] = V->Launch;
    }

    if (g_WvPaging.Private)
        ((PULONG)g_WvPaging.Private)[1] = 0xEC;
    DPRINT1("DxgKrnl: wvidpn: ===== GPU: copia = Fill del driver, variante %s (%s): VA 0x%lx -> 0x%lx, componentes %08lx, %lu sitios =====\n",
            V->Name, What, SrcVa, DstVa, Components, Hits);
    WvDumpCmd(What, W, Words);

    return WvSubmitPaging(Context, 0x48, 0xEC, 0, What);
}

/* Resultado de la ultima espera de la cerca del canario: TRUE si los "avances" subieron tras el Fill. */
static BOOLEAN g_WvCanaryFenceOk;
static ULONG g_WvCanaryNoFence;

/*
 * El Fill conocido (patron 00CC77CC en la fisica 0x300000): ve si el canal sigue vivo.
 * Tras mandarlo espera (hasta ~3 s) a que el contador "avances" de dxgkrnlcb.c suba; si no sube,
 * la GPU no completo el Fill y el canario NO es valido (no es lo mismo que "canario muerto").
 */
static
ULONG
WvCanary(
    _In_ PVOID Context)
{
    ULONG V = 0x11111111, Waited;
    LONG Before = DxgkIntFenceAdvanceCount();

    DxgkIntProbeVramWrite(0x300000, &V, 1);
    WvGpuReplayFill(Context, 0x50300000, 0x50300000, 0x00CC77CC, TRUE, 0x1040, 0x80, 0x80, "canario");
    g_WvCanaryFenceOk = FALSE;
    for (Waited = 0; Waited < 3000; Waited += 50)
    {
        if (DxgkIntFenceAdvanceCount() > Before)
        {
            g_WvCanaryFenceOk = TRUE;
            break;
        }
        if (KeGetCurrentIrql() > APC_LEVEL)
            break;
        WvSettle(50);
    }
    if (!g_WvCanaryFenceOk)
    {
        g_WvCanaryNoFence++;
        DPRINT1("DxgKrnl: wvidpn: la GPU no completo el Fill: el canario no es valido (avances %ld, antes %ld, esperado %lu ms)\n",
                DxgkIntFenceAdvanceCount(), Before, Waited);
        WvSettle(200);
    }
    return DxgkIntProbeVramRead1(0x300000);
}

/*
 * Valores exactos del codigo de NVIDIA (drivers/common/inc/nvBlockLinear.h y class/cl90b5.h):
 *   NV_FERMI_BLOCK_LINEAR_LOG_GOB_WIDTH 6 -> NV_FERMI_BLOCK_LINEAR_GOB_WIDTH  = 64 bytes
 *   NV_FERMI_BLOCK_LINEAR_LOG_GOB_HEIGHT 3 -> NV_FERMI_BLOCK_LINEAR_GOB_HEIGHT = 8 filas
 *   NV_FERMI_BLOCK_LINEAR_LOG_GOB_DEPTH 0 -> NV_FERMI_BLOCK_LINEAR_GOB_DEPTH  = 1
 *   NV_FERMI_BLOCK_LINEAR_GOB_SIZE = 512 bytes
 *   NV90B5_SET_{SRC,DST}_BLOCK_SIZE: WIDTH 3:0, HEIGHT 7:4, DEPTH 11:8, GOB_HEIGHT 15:12
 *   GOB_HEIGHT_FERMI_8 = 1
 */
#define WV_FERMI_GOB_WIDTH        64U
#define WV_FERMI_GOB_HEIGHT       8U
#define WV_FERMI_GOB_DEPTH        1U
#define WV_FERMI_GOB_SIZE         512U
#define WV_GOB_HEIGHT_FERMI_8     1U
#define WV_BLOCK_SIZE(lx, ly, lz) ((lx) | ((ly) << 4) | ((lz) << 8) | (WV_GOB_HEIGHT_FERMI_8 << 12))
/* El swizzle de la presentacion (dxgprobe.c): bloque de 16 GOBs de alto (128 filas), 1 GOB de ancho = 0x1040. */
#define WV_PROBE_BLOCK_SIZE       WV_BLOCK_SIZE(0U, 4U, 0U)

/* LAUNCH_DMA campo a campo (cl90b5.h) */
#define WV_LD_NON_PIPELINED   0x002U    /* 1:0 = 2 */
#define WV_LD_FLUSH_TRUE      0x004U    /* 2 */
#define WV_LD_SEMAPHORE_NONE  0x000U
#define WV_LD_INTERRUPT_NONE  0x000U
#define WV_LD_SRC_PITCH       0x080U    /* 7 */
#define WV_LD_DST_PITCH       0x100U    /* 8 */
#define WV_LD_MULTI_LINE      0x200U    /* 9 */
#define WV_LD_REMAP           0x400U    /* 10 */
#define WV_MAX_CE_PITCH       0xFFFFF000U

/* La copia que ha funcionado de verdad (para el hito de la presentacion por GPU). */
typedef struct _WV_PROVEN_COPY
{
    ULONG Kind;             /* 0 = ninguna, 1 = comando del Fill, 2 = pipelineLinearTransfer, 3 = GOB, 4 = copia NVIDIA 0x2586/0x2186 */
    ULONG Comps;
    ULONG NvVariant;
    WV_DCOPY_VARIANT V;
} WV_PROVEN_COPY;

static WV_PROVEN_COPY g_WvProven;

/*
 * LaunchDma (clc0b5): bit 2 FLUSH, bits 1:0 NON_PIPELINED(2), bit 7 SRC_MEMORY_LAYOUT (0 = BLOCKLINEAR,
 * 1 = PITCH), bit 8 DST_MEMORY_LAYOUT (idem), bit 9 MULTI_LINE_ENABLE, bit 10 REMAP_ENABLE.
 * OJO: 0x606 = bits 1,2,9,10 => BLOCKLINEAR/BLOCKLINEAR (el bit 8 NO esta), multilinea y REMAP.
 * Para "origen BLOCKLINEAR, destino PITCH" hace falta el bit 8: 0x706 con remap, 0x306 sin remap.
 */
#define WV_LAUNCH_GOB_REMAP     0x0706      /* src BL, dst PITCH, multilinea, REMAP (pipelineSwizzleTransfer) */
#define WV_LAUNCH_GOB_NOREMAP   0x0306      /* igual sin REMAP */
#define WV_LAUNCH_PITCH_NOREMAP 0x0386      /* src PITCH, dst PITCH, multilinea, sin REMAP */

static BOOLEAN WvNvLinearTry(_In_ PVOID Context, _In_ const ULONG *Order, _In_ ULONG Count);

/* Copia con el metodo que haya demostrado funcionar (hito de la presentacion por GPU). */
static
VOID
WvProvenCopy(
    _In_ PVOID Context,
    _In_ ULONG SrcVa,
    _In_ ULONG DstVa,
    _In_ PCSTR What);

/*
 * pipelineLinearTransfer (miniport WDDM 1.3) tal cual. Subcanal 4, una sola cabecera de
 * 8 palabras desde OFFSET_IN_UPPER (0x400): srcHi, srcLo, dstHi, dstLo, PITCH_IN, PITCH_OUT,
 * LINE_LENGTH_IN, LINE_COUNT; y LAUNCH_DMA con DATA_TRANSFER_TYPE=NON_PIPELINED, FLUSH_ENABLE=TRUE,
 * SEMAPHORE_TYPE=NONE, INTERRUPT_TYPE=NONE, REMAP_ENABLE=FALSE, SRC/DST_MEMORY_LAYOUT=PITCH y
 * MULTI_LINE_ENABLE segun LineCount > 1.
 * Dos formas, como en NVIDIA: lineas completas (pitches = MAX_CE_PITCH, LINE_LENGTH = MAX_CE_PITCH:
 * solo para >= 4 GB, aqui no se usa) y el trozo final (pitches = MAX_CE_PITCH, LINE_LENGTH = bytes, 1 linea).
 * Para probar multilinea se usa pitch = LINE_LENGTH = Bytes y LineCount > 1.
 * Nota: 0x606|0x80 = 0x686 llevaria REMAP_ENABLE; la lista de campos de NVIDIA (REMAP_ENABLE=FALSE)
 * da 0x186 (1 linea) o 0x386 (multilinea), que es lo que se manda.
 */
static
NTSTATUS
WvGpuPipelineLinear(
    _In_ PVOID Context,
    _In_ ULONG SrcVa,
    _In_ ULONG DstVa,
    _In_ ULONG LineLength,
    _In_ ULONG LinePitch,       /* WV_MAX_CE_PITCH (trozo final de NVIDIA) o la longitud de linea (multilinea) */
    _In_ ULONG LineCount,
    _In_ PCSTR What)
{
    PULONG W;
    ULONG N = 0, Launch;

    if (!g_WvPaging.Buffer || !g_WvPaging.hContext)
        return STATUS_UNSUCCESSFUL;

    Launch = WV_LD_NON_PIPELINED | WV_LD_FLUSH_TRUE | WV_LD_SEMAPHORE_NONE | WV_LD_INTERRUPT_NONE |
             WV_LD_SRC_PITCH | WV_LD_DST_PITCH | ((LineCount > 1) ? WV_LD_MULTI_LINE : 0);

    RtlZeroMemory(g_WvPaging.Buffer, 0x200);
    W = (PULONG)(g_WvPaging.Buffer + 0x48);

    W[N++] = 0x20018014; W[N++] = 0x00000000;        /* SET_REFERENCE, como el canal que si funciona */
    W[N++] = 0x2001800b; W[N++] = 0x48000001;        /* MEM_OP del Fill */
    W[N++] = 0x20088100;                             /* PACK_CMD_INC_NEW(subch 4, OFFSET_IN_UPPER, 8) */
    W[N++] = 0;           /* NvU64_HI32(srcAddress) */
    W[N++] = SrcVa;       /* NvU64_LO32(srcAddress) */
    W[N++] = 0;           /* NvU64_HI32(dstAddress) */
    W[N++] = DstVa;       /* NvU64_LO32(dstAddress) */
    W[N++] = LinePitch;   /* PITCH_IN */
    W[N++] = LinePitch;   /* PITCH_OUT */
    W[N++] = LineLength;  /* LINE_LENGTH_IN */
    W[N++] = LineCount;   /* LINE_COUNT */
    W[N++] = 0x200180c0; W[N++] = Launch;            /* PACK_CMD_INC_NEW(subch 4, LAUNCH_DMA, 1) */

    if (g_WvPaging.Private)
        ((PULONG)g_WvPaging.Private)[1] = 0x48 + N * 4;

    DPRINT1("DxgKrnl: wvidpn: ===== GPU: pipelineLinearTransfer %s: VA 0x%lx -> 0x%lx, linea %lu, pitch %08lx, lineas %lu, launch %04lx, %lu palabras =====\n",
            What, SrcVa, DstVa, LineLength, LinePitch, LineCount, Launch, N);
    WvDumpCmd(What, W, N);

    return WvSubmitPaging(Context, 0x48, 0x48 + N * 4, 0, What);
}

/* Una prueba de la copia lineal de NVIDIA: canario (Fill del driver) delante y detras. */
static
BOOLEAN
WvLinearOne(
    _In_ PVOID Context,
    _In_ PULONG SrcRam,
    _In_ BOOLEAN FromAperture,
    _In_ ULONG LinePitch,
    _In_ ULONG Lines,
    _In_ PCSTR Name)
{
    ULONG Pre, Res[4], Post, X, Exp = FromAperture ? 0x00123456 : 0x00CC77CC;

    SrcRam[0] = SrcRam[1] = 0x00123456;
    Pre = WvCanary(Context);
    if (Pre != 0x00CC77CC)
        Pre = WvCanary(Context);
    WvVramSet(0x308000, 0x22222222, 16);
    WvGpuPipelineLinear(Context, FromAperture ? 0x800000 : 0x50300000, 0x50308000, 0x40,
                        LinePitch == 0 ? WV_MAX_CE_PITCH : LinePitch, Lines, Name);
    WvSettle(200);
    for (X = 0; X < 4; X++)
        Res[X] = DxgkIntProbeVramRead1(0x308000 + X * 4);
    Post = WvCanary(Context);
    DPRINT1("DxgKrnl: wvidpn: LINEAL NVIDIA [%s]: canario previo %08lx, destino %08lx %08lx %08lx %08lx (esperado %08lx, 22222222 = nada), canario posterior %08lx%s\n",
            Name, Pre, Res[0], Res[1], Res[2], Res[3], Exp, Post, Post != 0x00CC77CC ? " [MATA EL CANAL]" : "");
    if (Res[0] == Exp)
    {
        DPRINT1("DxgKrnl: wvidpn: *** LA COPIA LINEAL DE NVIDIA COPIA [%s] ***\n", Name);
        if (!g_WvProven.Kind)
        {
            g_WvProven.Kind = 2;
            g_WvProven.NvVariant = (LinePitch == 0) ? 0 : 1;
            g_WvProven.V.LineLen = 0x40;
            g_WvProven.V.LineCount = Lines;
            g_WvProven.V.Pattern = LinePitch;
        }
        return TRUE;
    }
    return FALSE;
}

/* Copias SIN remap (no cuelgan el motor): primero a la VRAM, luego leyendo la apertura. */
static
VOID
WvLinearExperiments(
    _In_ PVOID Context,
    _In_ PULONG SrcRam)
{
    BOOLEAN Any = FALSE;

    Any |= WvLinearOne(Context, SrcRam, FALSE, 0, 1, "L1 VRAM->VRAM, trozo final (pitch MAX_CE_PITCH)");
    Any |= WvLinearOne(Context, SrcRam, FALSE, 0x40, 1, "L2 VRAM->VRAM, 1 linea, pitch 0x40");
    Any |= WvLinearOne(Context, SrcRam, FALSE, 0x40, 4, "L3 VRAM->VRAM, multilinea 4x0x40");
    Any |= WvLinearOne(Context, SrcRam, TRUE, 0, 1, "L4 apertura->VRAM, trozo final");
    Any |= WvLinearOne(Context, SrcRam, TRUE, 0x40, 1, "L5 apertura->VRAM, 1 linea, pitch 0x40");
    if (Any)
        g_WvGpuCopyReady = TRUE;
    DPRINT1("DxgKrnl: wvidpn: LINEAL NVIDIA: %s\n", Any ? "ALGUNA VARIANTE COPIA" : "ninguna variante copia");
}

/* Una prueba GOB: canario (Fill del driver) y luego el comando con la fuente en GOB. */
static
VOID
WvGobOne(
    _In_ PVOID Context,
    _In_ ULONG Comps,
    _In_ const WV_DCOPY_VARIANT *V,
    _In_ PCSTR Name)
{
    ULONG X, Pre, Res[4], Post;

    Pre = WvCanary(Context);
    if (Pre != 0x00CC77CC)
        Pre = WvCanary(Context);
    WvVramSet(0x308000, 0x22222222, 16);
    WvGpuDriverCopy(Context, 0x800000, 0x50308000, Comps, V, Name);
    WvSettle(200);
    for (X = 0; X < 4; X++)
        Res[X] = DxgkIntProbeVramRead1(0x308000 + X * 4);
    Post = WvCanary(Context);
    DPRINT1("DxgKrnl: wvidpn: GOB [%s] launch %04lx comps %08lx srcblk %08lx: destino %08lx %08lx %08lx %08lx (esperado 00a00000 00a00001 00a00002 00a00003; 22222222 = nada), canario previo %08lx posterior %08lx%s\n",
            Name, V->Launch, Comps, V->SrcBlk, Res[0], Res[1], Res[2], Res[3], Pre, Post,
            Post != 0x00CC77CC ? " [MATA EL CANAL]" : "");
    if (Res[0] == 0x00A00000 && Res[1] == 0x00A00001 && Res[2] == 0x00A00002 && Res[3] == 0x00A00003)
    {
        DPRINT1("DxgKrnl: wvidpn: *** LA COPIA LEE EL ORIGEN GOB Y LO REORDENA [%s] ***\n", Name);
        if (!g_WvProven.Kind)
            g_WvProven.Kind = 3;
        g_WvGpuCopyReady = TRUE;
    }
    else if (Res[0] == 0x00A00000)
        DPRINT1("DxgKrnl: wvidpn: *** LA COPIA LEE EL ORIGEN GOB [%s] (orden no confirmado) ***\n", Name);
}

/*
 * Origen en formato GOB, en un canal VIVO (Fill del driver = canario antes de cada prueba). La sombra
 * de prueba (VA 0x800000) se reordena con el swizzle de la presentacion (DxgkIntProbeSwizzleIndex =
 * ProbeSwizzleLocal): el pixel (X, Y) vale 0x00A00000 + (Y << 8) + X.
 * SetSrcBlockSize de verdad: WV_BLOCK_SIZE(log2GobsPerBlock.x/y/z) con GOB_HEIGHT_FERMI_8; el bloque
 * de la sombra es de 16 GOBs de alto (log2 y = 4) => WV_PROBE_BLOCK_SIZE = 0x1040. Ancho/alto del
 * destino en BYTES/filas, como pipelineSwizzleTransfer. Lanzamiento: SRC BLOCKLINEAR (bit 7 = 0),
 * DST PITCH (bit 8 = 1), REMAP_ENABLE (bit 10 = 1) = 0x706; SetRemapComponents con DST_X = SRC_X (0x03136610).
 * Remap = Remap TRUE: cuelga el motor y va en WvRemapExperiments, al final de todo.
 */
static
VOID
WvGobExperiments(
    _In_ PVOID Context,
    _In_ PULONG SrcRam,
    _In_ BOOLEAN Remap)
{
    ULONG X, Y;
    WV_DCOPY_VARIANT V;

    for (X = 0; X < 0x4000; X++)
        SrcRam[X] = 0x00DEAD00;
    for (Y = 0; Y < 8; Y++)
        for (X = 0; X < 16; X++)
            SrcRam[DxgkIntProbeSwizzleIndex(X, Y)] = 0x00A00000 + (Y << 8) + X;

    if (!Remap)
    {
        /* G1: GOB -> pitch, SIN remap: LINE_LENGTH en bytes (64 = 16 pixeles). No puede colgar el motor. */
        V = g_WvDCopyVariants[0];
        V.Pattern = 0; V.LineLen = 64; V.Width = 64; V.Height = 8;
        V.Launch = WV_LAUNCH_GOB_NOREMAP; V.SrcBlk = WV_PROBE_BLOCK_SIZE;
        WvGobOne(Context, 0x00030004, &V, "G1 GOB sin remap");

        /* G2: igual con el bloque 0x1000 (log2 = 0). */
        V.SrcBlk = WV_BLOCK_SIZE(0U, 0U, 0U);
        WvGobOne(Context, 0x00030004, &V, "G2 GOB sin remap, bloque 0x1000");
    }
    else
    {
        /* G3: la prueba de NVIDIA (DST_X = SRC_X, launch 0x706, SetSrcBlockSize real): cuelga el motor, va al final. */
        V = g_WvDCopyVariants[0];
        V.Pattern = 0; V.LineLen = 16; V.Width = 64; V.Height = 8;
        V.Launch = WV_LAUNCH_GOB_REMAP; V.SrcBlk = WV_PROBE_BLOCK_SIZE;
        WvGobOne(Context, 0x03136610, &V, "G3 GOB con remap NVIDIA");
    }

    for (X = 0; X < 0x4000; X++)
        SrcRam[X] = 0x00123456;
}

/*
 * Todo lo que usa REMAP_ENABLE con DST_X = SRC_X. Con ese remap el motor de esta GPU se cuelga
 * (no hay interrupcion y el canal no vuelve): por eso va al FINAL de los experimentos.
 */
static
VOID
WvRemapExperiments(
    _In_ PVOID Context,
    _In_ PULONG SrcRam)
{
    const ULONG ApSrc = 0x800000;

    /* G3 (GOB con remap NVIDIA) y las copias NVIDIA con remap: la primera que cuelga invalida las siguientes. */
    WvGobExperiments(Context, SrcRam, TRUE);
    {
        static const ULONG WithRemap[3] = { 0, 1, 2 };

        WvNvLinearTry(Context, WithRemap, 3);
    }

    /*
     * TAREA 2, copia H: la GPU lee el origen de prueba (VA 0x800000, mapeado en la
     * apertura) y lo copia a la fisica 0x308000. Con la tabla del driver copiada tal
     * cual a la VRAM debe salir 00123456. Se hace con un canario antes y otro despues.
     */
    {
        ULONG Pre, Res, Post;

        SrcRam[0] = 0x00123456;
        Pre = WvCanary(Context);
        if (Pre != 0x00CC77CC)
            Pre = WvCanary(Context);
        WvVramSet(0x308000, 0x22222222, 16);
        WvGpuDriverCopy(Context, ApSrc, 0x50308000, 0x00030000, &g_WvDCopyVariants[0], "copia H");
        WvSettle(200);
        Res = DxgkIntProbeVramRead1(0x308000);
        WvSettle(200);
        Post = WvCanary(Context);
        DPRINT1("DxgKrnl: wvidpn: H (GPU lee VA 0x%lx): canario previo %08lx, destino 0x308000 = %08lx (00123456 = LEE LA RAM, 22222222 = nada), canario posterior %08lx\n",
                ApSrc, Pre, Res, Post);
        if (Res == 0x00123456)
        {
            DPRINT1("DxgKrnl: wvidpn: *** H: LA GPU LEE LA RAM POR LA APERTURA ***\n");
            if (!g_WvProven.Kind)
            {
                g_WvProven.Kind = 1;
                g_WvProven.Comps = 0x00030000;
                g_WvProven.V = g_WvDCopyVariants[0];
            }
            g_WvGpuCopyReady = TRUE;
        }
    }


    /*
     * 20-nov (log 03:04, tabla del driver ya en la VRAM): la GPU lee la apertura. Se prueba la
     * copia con el remap de NVIDIA y combinaciones de bits. Cambia SOLO Components, patron,
     * launch y origen respecto al comando del canario (que si funciona). Origen A = VA 0x800000
     * (RAM por la apertura, 00123456); origen B = VA 0x50300000 (canario 00cc77cc en la VRAM).
     * Con patron 0: si el motor lee SRC_X sale el valor del origen; si lee CONST_A, sale 0.
     */
    {
        static const struct { ULONG Comps; PCSTR Name; } Cm[] = {
            { 0x03136610, "NVIDIA 03136610" },
            { 0x00030010, "00030010 (DST_X=SRC_X, DST_Y=SRC_Y)" },
            { 0x00036610, "00036610 (+DST_Z/W=NO_WRITE)" },
            { 0x01036610, "01036610 (NUM_SRC=0, NUM_DST=1)" },
            { 0x00130010, "00130010 (NUM_SRC=1)" },
        };
        static const struct { ULONG Launch; BOOLEAN Phys; PCSTR Name; } Ln[] = {
            { 0x0606, FALSE, "launch 0606, destino VA" },
            { 0x2606, TRUE,  "launch 2606, destino fisico" },
        };
        ULONG ci, li, si, pi;

        for (ci = 0; ci < 5; ci++)
        for (li = 0; li < 2; li++)
        for (si = 0; si < 2; si++)
        for (pi = 0; pi < 2; pi++)
        {
            WV_DCOPY_VARIANT V = g_WvDCopyVariants[0];
            ULONG Src = si ? 0x50300000 : ApSrc, Exp = si ? 0x00CC77CC : 0x00123456;
            ULONG Pre, Res, Post;

            if (si && !pi)
                continue;       /* el origen B solo con patron 0: distingue SRC_X de CONST_A */
            V.Pattern = pi ? 0 : 0x00CC77CC;
            V.Launch = Ln[li].Launch;
            V.DstPhys = Ln[li].Phys;
            SrcRam[0] = 0x00123456;
            Pre = WvCanary(Context);
            if (Pre != 0x00CC77CC)
                Pre = WvCanary(Context);
            WvVramSet(0x308000, 0x22222222, 16);
            WvGpuDriverCopy(Context, Src, 0x50308000, Cm[ci].Comps, &V, "copia remap NVIDIA");
            WvSettle(200);
            Res = DxgkIntProbeVramRead1(0x308000);
            WvSettle(200);
            Post = WvCanary(Context);
            DPRINT1("DxgKrnl: wvidpn: REMAP %s, %s, origen %s, patron %08lx: canario previo %08lx, destino %08lx (origen %08lx, 22222222 = nada), canario posterior %08lx%s\n",
                    Cm[ci].Name, Ln[li].Name, si ? "B VRAM" : "A apertura", V.Pattern, Pre, Res, Exp, Post,
                    Post != 0x00CC77CC ? " [MATA EL CANAL]" : "");
            if (Res == Exp)
            {
                DPRINT1("DxgKrnl: wvidpn: *** REMAP %s COPIA EL ORIGEN (%s) ***\n", Cm[ci].Name, Ln[li].Name);
                if (!g_WvProven.Kind)
                {
                    g_WvProven.Kind = 1;
                    g_WvProven.Comps = Cm[ci].Comps;
                    g_WvProven.V = V;
                }
                g_WvGpuCopyReady = TRUE;
            }
        }
    }

    /* PASO 0a: copia = Fill del driver con direcciones y remap cambiados, tras un Fill (canal preparado). */
    {
        /*
         * 0x03136610 = 2 componentes de origen de 4 B -> 4 de destino: lee 8 B por
         * elemento (128 KB), se sale de la VA mapeada (0x300000-0x320000) y mata el
         * canal (log 20-nov 01:31). La copia 1:1 de 4 B es DST_X=SRC_X, tamano 4 B,
         * 1 componente: 0x00030000 (el Fill es lo mismo con DST_X=CONST_A, 0x00030004).
         */
        static const ULONG Comps[] = { 0x00030000, 0x03136610 };
        ULONG ci, vi, Pre, Res, Can, Won = 0;
        const WV_DCOPY_VARIANT *WonV = NULL;

        for (vi = 0; vi < sizeof(g_WvDCopyVariants) / sizeof(g_WvDCopyVariants[0]) && !Won; vi++)
        for (ci = 0; ci < sizeof(Comps) / sizeof(Comps[0]) && !Won; ci++)
        {
            const WV_DCOPY_VARIANT *V = &g_WvDCopyVariants[vi];

            /* Canario al principio de cada variante: si el canal murio, el Fill lo revive. */
            Pre = WvCanary(Context);
            if (Pre != 0x00CC77CC)
                Pre = WvCanary(Context);
            WvVramSet(0x308000, 0x22222222, 16);
            WvGpuDriverCopy(Context, 0x50300000, 0x50308000, Comps[ci], V, "copia del Fill del driver");
            Res = DxgkIntProbeVramRead1(0x308000);
            Can = WvCanary(Context);
            DPRINT1("DxgKrnl: wvidpn: COPIA DEL FILL DEL DRIVER: variante %s, componentes %08lx, canario previo %08lx, destino fisico 0x308000 = %08lx (copia = 00cc77cc, nada = 22222222), canario despues %08lx\n",
                    V->Name, Comps[ci], Pre, Res, Can);
            if (Res == 0x00CC77CC)
            {
                Won = Comps[ci];
                WonV = V;
                if (!g_WvProven.Kind)
                {
                    g_WvProven.Kind = 1;
                    g_WvProven.Comps = Comps[ci];
                    g_WvProven.V = *V;
                }
            }
            else if (Can != 0x00CC77CC)
                DPRINT1("DxgKrnl: wvidpn: la variante %s (componentes %08lx) mata el canal\n", V->Name, Comps[ci]);
        }

        if (Won)
        {
            DPRINT1("DxgKrnl: wvidpn: *** LA GPU COPIO con el comando del Fill del driver (componentes %08lx) ***\n", Won);
            g_WvGpuCopyReady = TRUE;
            g_WvDriverCopyOk = TRUE;
            if (g_WvShadow)
                g_WvShadow[0] = 0x00123456;
            WvVramSet(0x308000, 0x22222222, 16);
            WvCanary(Context);
            WvGpuDriverCopy(Context, 0x810000, 0x50308000, Won, WonV, "copia de la sombra (Fill del driver)");
            DPRINT1("DxgKrnl: wvidpn: COPIA DE LA SOMBRA (VA 0x810000) con el comando del driver: destino %08lx (copia = 00123456, nada = 22222222)\n",
                    DxgkIntProbeVramRead1(0x308000));
            WvCanary(Context);
        }
    }

}

/* Prueba variantes de WvGpuNvLinearCopy; true y g_WvNvCopyVariant si alguna copia. */
static
BOOLEAN
WvNvLinearTry(
    _In_ PVOID Context,
    _In_ const ULONG *Order,
    _In_ ULONG Count)
{
    ULONG k;

    for (k = 0; k < Count; k++)
    {
        ULONG Res, Can, Pre, Var = Order[k];

        Pre = WvCanary(Context);
        if (Pre != 0x00CC77CC)
            Pre = WvCanary(Context);     /* segundo intento de revivir */
        WvVramSet(0x308000, 0x22222222, 16);
        WvGpuNvLinearCopy(Context, 0x50300000, 0x308000, 1024, Var, "copia NVIDIA");
        Res = DxgkIntProbeVramRead1(0x308000);
        Can = WvCanary(Context);
        DPRINT1("DxgKrnl: wvidpn: COPIA NVIDIA variante %lu: canario previo %08lx, destino fisico 0x308000 = %08lx (copia = 00cc77cc, nada = 22222222), canario despues %08lx\n",
                Var, Pre, Res, Can);
        if (Res == 0x00CC77CC)
        {
            DPRINT1("DxgKrnl: wvidpn: *** LA GPU COPIA con el comando de NVIDIA (variante %lu) ***\n", Var);
            g_WvGpuCopyReady = TRUE;
            g_WvNvCopyVariant = Var;
            if (!g_WvProven.Kind)
            {
                g_WvProven.Kind = 4;
                g_WvProven.NvVariant = Var;
            }
            return TRUE;
        }
        if (Can != 0x00CC77CC)
            DPRINT1("DxgKrnl: wvidpn: la variante %lu mata el canal (se sigue con la siguiente)\n", Var);
    }
    return FALSE;
}

static
VOID
WvProvenCopy(
    _In_ PVOID Context,
    _In_ ULONG SrcVa,
    _In_ ULONG DstVa,
    _In_ PCSTR What)
{
    switch (g_WvProven.Kind)
    {
        case 1:
            WvGpuDriverCopy(Context, SrcVa, DstVa, g_WvProven.Comps, &g_WvProven.V, What);
            break;
        case 2:
            WvGpuPipelineLinear(Context, SrcVa, DstVa, g_WvProven.V.LineLen,
                                g_WvProven.V.Pattern ? g_WvProven.V.Pattern : WV_MAX_CE_PITCH,
                                g_WvProven.V.LineCount, What);
            break;
        case 4:
            WvGpuNvLinearCopy(Context, SrcVa, DstVa & 0x0FFFFFFF, 1024, g_WvProven.NvVariant, What);
            break;
        default:
            break;
    }
}

/*
 * HITO: solo si alguna prueba copio. Mapea la sombra completa en la apertura (VA 0x810000), copia
 * desde ella, mide el rango de la GPU con Fills (+0x80000 .. +0x2F0000 sobre 0x300000) y, si cubre la
 * pantalla (3 MB), activa la presentacion por GPU.
 */
static
VOID
WvGpuMilestone(
    _In_ PVOID Context)
{
    static const ULONG Offs[] = { 0x80000, 0x100000, 0x200000, 0x2F0000 };
    WV_ARG_BUILDPAGINGBUFFER Arg;
    PMDL Mdl;
    ULONG Bytes, o, Res;
    NTSTATUS Status;

    if (!g_WvProven.Kind || g_WvProven.Kind == 3 || !g_WvShadow)
    {
        DPRINT1("DxgKrnl: wvidpn: HITO: sin copia lineal demostrada (tipo %lu): no se activa la presentacion por GPU\n",
                g_WvProven.Kind);
        return;
    }
    if (WvCanary(Context) != 0x00CC77CC && WvCanary(Context) != 0x00CC77CC)
    {
        DPRINT1("DxgKrnl: wvidpn: HITO: el canal esta muerto tras las pruebas: no se activa\n");
        return;
    }

    Bytes = g_WvShadowWidth * g_WvShadowHeight * 4;
    Mdl = IoAllocateMdl(g_WvShadow, Bytes, FALSE, FALSE, NULL);
    if (!Mdl)
        return;
    MmBuildMdlForNonPagedPool(Mdl);
    RtlZeroMemory(&Arg, sizeof(Arg));
    Arg.Operation = WV_OP_MAP_APERTURE_SEGMENT;
    Arg.MapApertureSegment.SegmentId = WV_APERTURE_SEGMENT;
    Arg.MapApertureSegment.OffsetInPages = WV_PAGING_BUFFER_SIZE / PAGE_SIZE + 16;
    Arg.MapApertureSegment.NumberOfPages = Bytes / PAGE_SIZE;
    Arg.MapApertureSegment.pMdl = Mdl;
    Status = WvBuildAndSubmit(Context, &Arg, "hito: mapeo de la sombra completa");
    DPRINT1("DxgKrnl: wvidpn: HITO: mapeo de la sombra (%lu paginas) -> 0x%lx\n", Bytes / PAGE_SIZE, (ULONG)Status);
    if (!NT_SUCCESS(Status))
        return;     /* el MDL se queda: la apertura lo referencia */

    g_WvShadow[0] = 0x00123456;
    WvCanary(Context);
    WvVramSet(0x308000, 0x22222222, 16);
    WvProvenCopy(Context, 0x810000, 0x50308000, "hito: copia de la sombra");
    Res = DxgkIntProbeVramRead1(0x308000);
    DPRINT1("DxgKrnl: wvidpn: HITO: copia desde 0x810000: destino %08lx (00123456 = la GPU lee la sombra)\n", Res);
    if (Res != 0x00123456)
        return;
    g_WvShadowGpuOk = TRUE;

    for (o = 0; o < sizeof(Offs) / sizeof(Offs[0]); o++)
    {
        ULONG Phys = 0x300000 + Offs[o];

        WvVramSet(Phys, 0x22222222, 16);
        WvGpuReplayFill(Context, 0x50000000 + Phys, 0x50000000 + Phys, 0x00CC77CC, TRUE, 0x1040, 0x80, 0x80, "rango");
        Res = DxgkIntProbeVramRead1(Phys);
        DPRINT1("DxgKrnl: wvidpn: RANGO: Fill en la fisica 0x%lx -> %08lx (00cc77cc = alcanza)\n", Phys, Res);
        if (Res != 0x00CC77CC)
            break;
        g_WvGpuRange = Offs[o] + 0x10000;
    }
    if (WvCanary(Context) != 0x00CC77CC)
        WvCanary(Context);
    DPRINT1("DxgKrnl: wvidpn: HITO: rango de la GPU 0x%lx bytes, la pantalla necesita %lu\n", g_WvGpuRange, Bytes);
    if (g_WvGpuRange >= 0x300000 && g_WvGpuRange >= Bytes)
    {
        g_WvGpuFillPrimaryOk = TRUE;
        g_WvGpuPresent = TRUE;
        g_WvMoveScanout = TRUE;
        DPRINT1("DxgKrnl: wvidpn: *** HITO: PRESENTACION POR GPU ACTIVADA (rango %lu >= %lu) ***\n", g_WvGpuRange, Bytes);
    }
}

static
VOID
WvBlitExperiments(
    _In_ PVOID Context,
    _In_ PULONG SrcRam)
{
    const ULONG VSrc = 0x304000, ApSrc = 0x800000;
    ULONG R[8], C[8], Mode, k;
    static const PCSTR Names[3] = { "pitch sin remap (0x386)", "remap SRC_X blocklinear (0x606)", "blocklinear sin remap (0x206)" };

    DPRINT1("DxgKrnl: wvidpn: ===== GPU: EXPERIMENTOS DE COPIA v3 (todo dentro de los 64 KB de la VA 0x50300000) (motor de copia Maxwell, nodo %lu) =====\n",
            g_WvPaging.Node);

    if (g_WvDriverFillCopyValid)
        WvDumpCmd("REFERENCIA: Fill construido por el driver", (const ULONG *)g_WvDriverFillCopy,
                  sizeof(g_WvDriverFillCopy) / 4);

    C[0] = WvCanary(Context);
    DPRINT1("DxgKrnl: wvidpn: avances DESPUES del primer Fill del driver: %ld (cerca %s)\n",
            DxgkIntFenceAdvanceCount(), g_WvCanaryFenceOk ? "completada" : "NO completada");
    DxgkIntNotifyDump("tras el primer Fill del canario");
    DPRINT1("DxgKrnl: wvidpn: CANARIO inicial: %08lx (esperado 00cc77cc)\n", C[0]);
    if (C[0] != 0x00CC77CC)
        C[0] = WvCanary(Context);
    if (C[0] != 0x00CC77CC && !g_WvCanaryFenceOk)
    {
        DPRINT1("DxgKrnl: wvidpn: *** LA GPU NO EJECUTA NADA en este arranque (avances %ld, el Fill no se completo): el canario no es valido y no hay nada que medir. Probable arranque en caliente; con arranque en frio, mirar DxgkIntProbeHardware/DxgkIntProbeSchedule y el nvlog (rechazos del PBDMA) ***\n",
                DxgkIntFenceAdvanceCount());
        return;
    }
    if (C[0] != 0x00CC77CC)
    {
        /* Log 20-nov 03:17: el canal estaba muerto desde el PRIMER Fill del arranque, antes de cualquier remap. */
        DPRINT1("DxgKrnl: wvidpn: *** CANAL MUERTO DESDE EL ARRANQUE (canario %08lx): no se hace ningun experimento. Hace falta un arranque EN FRIO (apagar del todo): un reinicio en caliente deja la GPU colgada por la sesion anterior ***\n",
                C[0]);
        return;
    }


    WvGobExperiments(Context, SrcRam, FALSE);
    WvLinearExperiments(Context, SrcRam);

    /*
     * Extension de la VA mapeada: el Fill que funciona usa VA == fisica +
     * 0x50000000 en 0x300000. Si el origen/destino de las copias (0x310000..)
     * no esta mapeado, la GPU descarta el comando. Fill (src=dst) a distintos
     * desplazamientos.
     */
    {
        /* 0x20000 y mas NO estan mapeados: la falta de pagina mata el canal (log 20-nov 01:21). */
        static const ULONG Offs[] = { 0x1000, 0x10000 };
        ULONG o;

        for (o = 0; o < sizeof(Offs) / sizeof(Offs[0]); o++)
        {
            ULONG Phys = 0x300000 + Offs[o];

            WvVramSet(Phys, 0x22222222, 16);
            WvGpuReplayFill(Context, 0x50000000 + Phys, 0x50000000 + Phys, 0x00CC77CC, TRUE, 0x1040, 0x80, 0x80, "extension VA");
            DPRINT1("DxgKrnl: wvidpn: EXTENSION VA: Fill en la fisica 0x%lx -> %08lx (00cc77cc = mapeado, 22222222 = no)\n",
                    Phys, DxgkIntProbeVramRead1(Phys));
        }
    }

    /*
     * PASO 0: LA COPIA DE NVIDIA (seccion 11): origen = VA 0x50300000 (el
     * canario, que la GPU sabe leer), destino FISICO 0x308000. Se prueban
     * TODAS las variantes aunque una mate el canal: antes de cada una se
     * revive el canal con el Fill del canario (que ademas deja el origen).
     */
    /*
     * Variantes E, F, G (log 20-nov 01:42): el comando del canario EXACTO
     * (remap 0x00030004, patron 00cc77cc, linea 0x80, blocks 0x1040) cambiando
     * UN solo dato. E: OffsetOut=VA 0x50308000. F: OffsetIn=VA 0x50308000.
     * G: Launch=0x2606 (DST_TYPE=PHYSICAL) y OffsetOut=fisica 0x308000.
     * Canario al principio y Fill del driver entre variantes para revivir el canal.
     */
    {
        static const struct { PCSTR Name; ULONG In, Out, Launch; } EFG[3] = {
            { "E (solo OffsetOut=0x50308000)", 0x50300000, 0x50308000, 0x606 },
            { "F (solo OffsetIn=0x50308000)",  0x50308000, 0x50300000, 0x606 },
            { "G (Launch 0x2606, OffsetOut fisica 0x308000)", 0x50300000, 0x00308000, 0x2606 },
        };
        ULONG e;

        for (e = 0; e < 3; e++)
        {
            ULONG Pre, Res, Can, Can2;

            Pre = WvCanary(Context);
            if (Pre != 0x00CC77CC)
                Pre = WvCanary(Context);
            WvVramSet(0x308000, 0x22222222, 16);
            WvVramSet(0x300000, 0x11111111, 1);
            WvGpuReplayFillEx(Context, EFG[e].In, EFG[e].Out, 0x00CC77CC, TRUE, 0x1040, 0x80, 0x80, EFG[e].Launch, "variante canario EFG");
            Res = DxgkIntProbeVramRead1(0x308000);
            Can = DxgkIntProbeVramRead1(0x300000);
            Can2 = Can;
            DPRINT1("DxgKrnl: wvidpn: VARIANTE CANARIO %s: canario previo %08lx, fisica 0x308000 = %08lx, fisica 0x300000 = %08lx (00cc77cc = escrito, 22222222/11111111 = nada)\n",
                    EFG[e].Name, Pre, Res, Can);
            Can = WvCanary(Context);
            DPRINT1("DxgKrnl: wvidpn: VARIANTE CANARIO %s: canal despues del canario: %08lx (00cc77cc = vivo)\n",
                    EFG[e].Name, Can);
            if (Res == 0x00CC77CC)
            {
                DPRINT1("DxgKrnl: wvidpn: *** VARIANTE %s ESCRIBE EN 0x308000 ***\n", EFG[e].Name);
                /* F no cuenta: tambien escribio en 0x300000 (ambigua). E y G son limpias. */
                if (e != 1 && Can2 == 0x11111111)
                    g_WvGpuReachable = TRUE;
            }
        }

    }

    /* Variantes de la copia NVIDIA SIN remap (3, 4): no cuelgan. Las 0-2 llevan remap y van al final. */
    {
        static const ULONG NoRemap[2] = { 3, 4 };

        WvNvLinearTry(Context, NoRemap, 2);
    }

    /* Es la primaria (fisica 0x0) alcanzable por la GPU? Fill a la VA 0x50000000. */
    {
        ULONG P;

        WvVramSet(0x0, 0x11111111, 16);
        WvGpuReplayFill(Context, 0x50000000, 0x50000000, 0x00CC77CC, TRUE, 0x1040, 0x80, 0x80, "primaria");
        P = DxgkIntProbeVramRead1(0x0);
        DPRINT1("DxgKrnl: wvidpn: PRIMARIA FISICA 0x0 via Fill VA 0x50000000: %08lx (00cc77cc = MAPEADA, 11111111 = NO mapeada: hay que mover el scanout al rango 0x300000)\n", P);
        WvCanary(Context);
    }

    if (g_WvGpuCopyReady)
    {
        /* Origen = la sombra/apertura (VA 0x810000) -> fisica 0x308000. */
        if (g_WvShadow)
            g_WvShadow[0] = 0x00123456;
        WvVramSet(0x308000, 0x22222222, 16);
        WvGpuNvLinearCopy(Context, 0x810000, 0x308000, 1024, g_WvNvCopyVariant, "copia NVIDIA sombra");
        DPRINT1("DxgKrnl: wvidpn: COPIA NVIDIA DE LA SOMBRA (VA 0x810000): destino %08lx (copia = 00123456, nada = 22222222)\n",
                DxgkIntProbeVramRead1(0x308000));
        WvCanary(Context);
    }

    /*
     * PASO 1: copia dentro del rango mapeado (0x300000-0x310000).
     * Origen fisica 0x300000, destino fisica 0x308000.
     */
    for (k = 0; k < 2; k++)
    {
        static const ULONG Order[2] = { 0, 2 };     /* el modo 1 (remap) cuelga el motor: no se prueba aqui */

        Mode = Order[k];
        WvVramSet(0x300000, 0x31313131, 16);
        WvVramSet(0x308000, 0x22222222, 16);
        WvGpuRawCopy(Context, 0x50300000, 0x50308000, Mode, "copia dentro del rango");
        R[k] = DxgkIntProbeVramRead1(0x308000);
        C[k + 1] = WvCanary(Context);
        DPRINT1("DxgKrnl: wvidpn: COPIA DENTRO DEL RANGO: modo %lu -> destino %08lx (origen %08lx) [%s] canario %08lx\n",
                Mode, R[k], 0x31313131, Names[Mode], C[k + 1]);
        if (R[k] == 0x31313131 || R[k] == 0x00CC77CC)
            DPRINT1("DxgKrnl: wvidpn: *** LA GPU COPIA DENTRO DEL RANGO con el modo %lu ***\n", Mode);
        if (C[k + 1] != 0x00CC77CC)
        {
            /* Un canal muerto invalida el resto de modos: se para (se prueba el siguiente en otro arranque). */
            DPRINT1("DxgKrnl: wvidpn: *** EL CANAL MUERE con la copia modo %lu (canario %08lx): se paran los experimentos ***\n",
                    Mode, C[k + 1]);
            return;
        }
    }

    /*
     * PASO 2: apertura -> fisica 0x300000 (VA 0x50300000). Origen: la
     * apertura 0x800000 (SrcRam) y la sombra en 0x810000.
     */
    SrcRam[0] = 0x00123456;
    if (g_WvShadow)
        g_WvShadow[0] = 0x00123456;
    for (k = 0; k < 4; k++)
    {
        static const ULONG Order[2] = { 0, 2 };
        ULONG Src = (k < 2) ? ApSrc : 0x810000;

        Mode = Order[k % 2];
        WvVramSet(0x300000, 0x22222222, 16);
        WvGpuRawCopy(Context, Src, 0x50300000, Mode, "copia apertura->0x300000");
        R[3 + (k % 2)] = DxgkIntProbeVramRead1(0x300000);
        C[4 + (k % 2)] = WvCanary(Context);
        DPRINT1("DxgKrnl: wvidpn: COPIA DE LA APERTURA A 0x300000: modo %lu (origen VA 0x%lx) -> %08lx [%s]\n",
                Mode, Src, R[3 + (k % 2)], Names[Mode]);
        if (R[3 + (k % 2)] == 0x00123456)
            DPRINT1("DxgKrnl: wvidpn: *** LA GPU LEE LA APERTURA (VA 0x%lx, modo %lu) ***\n", Src, Mode);
        if (C[4 + (k % 2)] != 0x00CC77CC)
        {
            DPRINT1("DxgKrnl: wvidpn: *** EL CANAL MUERE con la copia de la apertura modo %lu: se paran los experimentos ***\n", Mode);
            return;
        }
    }

    /* VRAM -> apertura */
    SrcRam[0] = SrcRam[1] = 0x44444444;
    WvGpuRawCopy(Context, 0x50000000 + VSrc, ApSrc, 0, "copia VRAM->apertura");
    R[6] = SrcRam[0];
    DPRINT1("DxgKrnl: wvidpn: COPIA VRAM->APERTURA pitch: %08lx (copia=31313131, nada=44444444)\n", R[6]);

    if (R[3] == 0x00123456 || R[4] == 0x00123456 || R[5] == 0x00123456)
    {
        g_WvGpuFillPrimaryOk = TRUE;
        DPRINT1("DxgKrnl: wvidpn: LA GPU COPIA DE LA APERTURA A LA VRAM (R3 %08lx R4 %08lx R5 %08lx)\n",
                R[3], R[4], R[5]);
    }
    else
        DPRINT1("DxgKrnl: wvidpn: la GPU NO copia de la apertura a la VRAM con estas variantes\n");

    /* ---- AL FINAL: todo lo que usa REMAP_ENABLE con DST_X=SRC_X (cuelga el motor, log 20-nov 03:17) ---- */
    WvRemapExperiments(Context, SrcRam);

    /* El hito va despues de todo: si el remap colgo el motor, el canario lo detecta y no se activa nada. */
    WvGpuMilestone(Context);
}


/*
 * TAREA 3: secuencia SIN NINGUN COMANDO A MANO. Solo los que genera el driver
 * (mapeo de la apertura, relleno Fill, mapeo del origen) y con la copia de la
 * tabla ejecutada por la GPU. Hasta el final no se manda el canario (que si es
 * un comando nuestro). Si el canario sobrevive, la copia de la tabla por la GPU
 * no cuelga el canal. Despues el flujo normal repite los mapeos con la CPU.
 */
static
VOID
WvNoHandPhase(
    _In_ PVOID Context,
    _In_ PVOID hPrimary)
{
    WV_ARG_BUILDPAGINGBUFFER Arg;
    BOOLEAN SavedGpu = g_WvGpuTableCopy, SavedVram = g_WvTableToVram;
    PUCHAR Src;
    PMDL SrcMdl;
    ULONG Fill, Pre, Can, i;
    NTSTATUS Status;

    DPRINT1("DxgKrnl: wvidpn: ===== TAREA 3: SIN COMANDOS A MANO (copia de tabla por la GPU) =====\n");
    g_WvGpuTableCopy = TRUE;
    g_WvTableToVram = FALSE;

    RtlZeroMemory(g_WvPaging.Buffer, WV_PAGING_BUFFER_SIZE);
    RtlZeroMemory(&Arg, sizeof(Arg));
    Arg.Operation = WV_OP_MAP_APERTURE_SEGMENT;
    Arg.MapApertureSegment.SegmentId = WV_APERTURE_SEGMENT;
    Arg.MapApertureSegment.OffsetInPages = 0;
    Arg.MapApertureSegment.NumberOfPages = WV_PAGING_BUFFER_SIZE / PAGE_SIZE;
    Arg.MapApertureSegment.pMdl = g_WvPaging.Mdl;
    Status = WvBuildAndSubmit(Context, &Arg, "T3 mapeo de la apertura");
    DPRINT1("DxgKrnl: wvidpn: T3: mapeo de la apertura -> 0x%lx\n", (ULONG)Status);

    if (NT_SUCCESS(Status))
    {
        ULONG Probe0 = 0x11111111;

        RtlZeroMemory(g_WvPaging.Buffer, WV_PAGING_BUFFER_SIZE);
        RtlZeroMemory(&Arg, sizeof(Arg));
        Arg.Operation = WV_OP_FILL;
        Arg.Fill.hAllocation = hPrimary;
        Arg.Fill.FillSize = 0x10000;
        Arg.Fill.FillPattern = 0x00ABCDEF;
        Arg.Fill.Destination.SegmentId = WV_PRIMARY_SEGMENT;
        Arg.Fill.Destination.SegmentAddress = 0x300000;
        DxgkIntProbeVramWrite(0x300000, &Probe0, 1);
        Status = WvBuildAndSubmit(Context, &Arg, "T3 relleno");
        Fill = DxgkIntProbeVramRead1(0x300000);
        DPRINT1("DxgKrnl: wvidpn: T3: Fill del driver -> 0x%lx, fisica 0x300000 = %08lx (00abcdef = llego, 11111111 = no)\n",
                (ULONG)Status, Fill);

        Src = ExAllocatePoolWithTag(NonPagedPool, 0x10000, WV_TAG);
        SrcMdl = Src ? IoAllocateMdl(Src, 0x10000, FALSE, FALSE, NULL) : NULL;
        if (SrcMdl)
        {
            for (i = 0; i < 0x4000; i++)
                ((PULONG)Src)[i] = 0x00123456;
            MmBuildMdlForNonPagedPool(SrcMdl);
            RtlZeroMemory(g_WvPaging.Buffer, WV_PAGING_BUFFER_SIZE);
            RtlZeroMemory(&Arg, sizeof(Arg));
            Arg.Operation = WV_OP_MAP_APERTURE_SEGMENT;
            Arg.MapApertureSegment.SegmentId = WV_APERTURE_SEGMENT;
            Arg.MapApertureSegment.OffsetInPages = WV_PAGING_BUFFER_SIZE / PAGE_SIZE;
            Arg.MapApertureSegment.NumberOfPages = 0x10000 / PAGE_SIZE;
            Arg.MapApertureSegment.pMdl = SrcMdl;
            Status = WvBuildAndSubmit(Context, &Arg, "T3 mapeo del origen");
            DPRINT1("DxgKrnl: wvidpn: T3: mapeo del origen -> 0x%lx\n", (ULONG)Status);
        }

        /* Primer comando a mano de toda la secuencia: el canario, con lectura retrasada. */
        WvSettle(300);
        Pre = DxgkIntProbeVramRead1(0x300000);
        Can = WvCanary(Context);
        if (Can != 0x00CC77CC)
        {
            ULONG Can2 = WvCanary(Context);

            DPRINT1("DxgKrnl: wvidpn: T3: canario %08lx (previo %08lx), segundo intento %08lx\n", Can, Pre, Can2);
            Can = Can2;
        }
        DPRINT1("DxgKrnl: wvidpn: T3 RESULTADO: canario %08lx (00cc77cc = el Fill llega; 11111111 = el Fill NO llega ni sin comandos a mano)\n",
                Can);

        if (SrcMdl)
            IoFreeMdl(SrcMdl);
        if (Src)
            ExFreePoolWithTag(Src, WV_TAG);
    }

    g_WvGpuTableCopy = SavedGpu;
    g_WvTableToVram = SavedVram;
    DPRINT1("DxgKrnl: wvidpn: ===== TAREA 3: fin =====\n");
}

static
VOID
WvFillPrimary(
    _In_ PVOID Context,
    _In_ PVOID hPrimary,
    _In_ ULONG Width,
    _In_ ULONG Height,
    _In_ ULONG Color)
{
    WV_DDI CreateDevice = (WV_DDI)g_MiniportInitData.DxgkDdiCreateDevice;
    WV_DDI CreateContext = (WV_DDI)g_MiniportInitData.DxgkDdiCreateContext;
    WV_ARG_BUILDPAGINGBUFFER Arg;
    NTSTATUS Status;

    if (!WvInMiniport(CreateDevice) || !WvInMiniport(CreateContext) ||
        !WvInMiniport(g_MiniportInitData.DxgkDdiBuildPagingBuffer) ||
        !WvInMiniport(g_MiniportInitData.DxgkDdiSubmitCommand))
    {
        DPRINT1("DxgKrnl: wvidpn: el miniport no tiene los DDI de paginacion\n");
        return;
    }

    DxgkIntNotifyDump("antes del relleno");
    DxgkIntProbeDisplayDump("antes del relleno");
    DxgkIntProbeVramDump("primaria antes", 0, 16);

    /*
     * Que DDIs de presentacion tiene el miniport. El driver de NVIDIA los
     * resuelve por la API de Windows (no hay nombres en el binario), asi que
     * se mira la tabla que nos paso.
     */
    DPRINT1("DxgKrnl: wvidpn: DDIs de presentacion: SetVidPnSourceAddress %p, Present %p, PresentSurface %p, SetVidPnSourceVisibility %p, CommitVidPn %p\n",
            g_MiniportInitData.DxgkDdiSetVidPnSourceAddress,
            g_MiniportInitData.DxgkDdiPresent,
            g_MiniportInitData.DxgkDdiPresentSurface,
            g_MiniportInitData.DxgkDdiSetVidPnSourceVisibility,
            g_MiniportInitData.DxgkDdiCommitVidPn);
    DPRINT1("DxgKrnl: wvidpn: DDIs de memoria: CreateAllocation %p, CreateAllocation2 %p, DestroyAllocation %p, OpenAllocation %p, GetStandardAllocationDriverData %p, QueryAdapterInfo %p\n",
            g_MiniportInitData.DxgkDdiCreateAllocation,
            g_MiniportInitData.DxgkDdiCreateAllocation2,
            g_MiniportInitData.DxgkDdiDestroyAllocation,
            g_MiniportInitData.DxgkDdiOpenAllocation,
            g_MiniportInitData.DxgkDdiGetStandardAllocationDriverData,
            g_MiniportInitData.DxgkDdiQueryAdapterInfo);

    /* 1. El dispositivo del sistema */
    if (!g_WvPaging.hDevice)
    {
        WV_ARG_CREATEDEVICE DeviceArg;

        RtlZeroMemory(&DeviceArg, sizeof(DeviceArg));
        DeviceArg.hDevice = &g_WvPaging;
        DeviceArg.Flags = 1;
        Status = CreateDevice(Context, &DeviceArg);
        DPRINT1("DxgKrnl: wvidpn: CreateDevice(sistema) -> 0x%lx, dispositivo %p\n",
                (ULONG)Status, DeviceArg.hDevice);
        if (!NT_SUCCESS(Status))
            return;
        g_WvPaging.hDevice = DeviceArg.hDevice;
    }

    /*
     * El contexto del sistema, con UN solo motor.
     *
     * Se probaron cinco mascaras (1, 2, 4, 3, 0xF) y el resultado fue: la
     * mascara 1 (un solo motor) va bien, la 3 y la 0xF tambien, y la 2 y la
     * 4 devuelven STATUS_NO_MEMORY (esos motores no existen en la tarjeta).
     * O sea que **EngineAffinity = 1 no era el problema** del envio que no
     * llega: el driver tiene el motor vivo.
     *
     * Y probing varios motores **rompia el escritorio**: con cinco contextos
     * el driver se queda en un estado en el que win32k no pide la sombra, y
     * el escritorio no llega. Por eso esto va con un solo contexto.
     */
    /*
     * Un contexto de sistema por nodo, en orden 0..WV_PAGING_NODE, como el
     * dxgkrnl de Windows: el nodo de paginacion no puede ser el primero
     * (cae en el miniport). Se queda el contexto del nodo de paginacion.
     */
    if (!g_WvPaging.hContext)
    {
        WV_ARG_CREATECONTEXT ContextArg;
        ULONG Node;
        PVOID Good = NULL;
        PVOID Fallback = NULL;

        for (Node = 0; Node <= WV_PAGING_NODE; Node++)
        {
            PVOID Created = NULL;

            RtlZeroMemory(&ContextArg, sizeof(ContextArg));
            ContextArg.hContext = &Created;
            ContextArg.NodeOrdinal = Node;
            ContextArg.EngineAffinity = WV_ENGINE_AFFINITY;
            ContextArg.Flags = 1;
            Status = CreateContext(g_WvPaging.hDevice, &ContextArg);
            DPRINT1("DxgKrnl: wvidpn: CreateContext(nodo %lu afinidad 0x%lx) -> 0x%lx, contexto %p, DMA %lu bytes segmentos 0x%lx privados %lu\n",
                    Node, ContextArg.EngineAffinity, (ULONG)Status, ContextArg.hContext,
                    ContextArg.DmaBufferSize, ContextArg.DmaBufferSegmentSet,
                    ContextArg.DmaBufferPrivateDataSize);

            if (NT_SUCCESS(Status))
            {
                if (Node < RTL_NUMBER_OF(g_WvNodeCtx))
                    g_WvNodeCtx[Node] = ContextArg.hContext;
                if (Node == WV_PAGING_NODE)
                    Good = ContextArg.hContext;
                else if (!Fallback)
                    Fallback = ContextArg.hContext;
            }
        }

        if (Good)
        {
            g_WvPaging.Node = WV_PAGING_NODE;
            g_WvPaging.hContext = Good;
        }
        else if (Fallback)
        {
            DPRINT1("DxgKrnl: wvidpn: el nodo %lu no salio: se usa el de otro nodo\n", (ULONG)WV_PAGING_NODE);
            g_WvPaging.hContext = Fallback;
        }
        else
            return;
    }

    /*
     * Contexto de PRESENTACION: CreateContext normal (Flags = 0, no de
     * sistema), nodo 0, afinidad 1. Va aparte del de paginacion.
     */
    if (!g_WvPresentContext)
    {
        static const ULONG Tries[][2] = { {0, 1}, {0, 2}, {0, 0}, {1, 1}, {3, 1}, {3, 8} };
        WV_ARG_CREATECONTEXT PArg;
        ULONG i;

        for (i = 0; i < RTL_NUMBER_OF(Tries); i++)
        {
            PVOID Created = NULL;

            RtlZeroMemory(&PArg, sizeof(PArg));
            PArg.hContext = &Created;
            PArg.NodeOrdinal = Tries[i][0];
            PArg.EngineAffinity = Tries[i][1];
            PArg.Flags = 0;
            Status = CreateContext(g_WvPaging.hDevice, &PArg);
            DPRINT1("DxgKrnl: wvidpn: CreateContext PRESENTACION(nodo %lu afinidad 0x%lx, Flags 0) -> 0x%lx, contexto %p\n",
                    PArg.NodeOrdinal, PArg.EngineAffinity, (ULONG)Status, PArg.hContext);
            if (NT_SUCCESS(Status) && PArg.hContext)
            {
                g_WvPresentContext = PArg.hContext;
                g_WvPresentArg.ContextCount = 1;
                g_WvPresentArg.Context[0] = g_WvPresentContext;
                break;
            }
        }
    }

    /*
     * 2. Experimento: el buffer de paginacion en la apertura (segmento 1,
     * direccion 0). Su mapeo y el de cada destino los escribe la CPU en la
     * tabla de paginas de la GPU; a la GPU se le manda el resto. Si la cerca
     * avanza o el destino cambia, la GPU ejecuta nuestros envios.
     */
    if (g_WvGpuExperiment && !g_WvPaging.Mdl)
    {
        PHYSICAL_ADDRESS Physical;
        g_WvPaging.Buffer = ExAllocatePoolWithTag(NonPagedPool, WV_PAGING_BUFFER_SIZE, WV_TAG);
        g_WvPaging.Private = ExAllocatePoolWithTag(NonPagedPool, WV_PAGING_PRIVATE_SIZE, WV_TAG);

        if (g_WvPaging.Buffer && g_WvPaging.Private)
        {
            RtlZeroMemory(g_WvPaging.Buffer, WV_PAGING_BUFFER_SIZE);
            RtlZeroMemory(g_WvPaging.Private, WV_PAGING_PRIVATE_SIZE);
            /*
             * El primer DWORD del private data es la etiqueta de tipo del
             * recurso. El driver lo comprueba en RVA 0xDA225 y exige que sea
             * 2 (o 0xBAD00BAD).
             */
            ((PULONG)g_WvPaging.Private)[0] = 2;
            g_WvPaging.Mdl = IoAllocateMdl(g_WvPaging.Buffer, WV_PAGING_BUFFER_SIZE,
                                           FALSE, FALSE, NULL);
        }

        if (g_WvPaging.Mdl)
        {
            MmBuildMdlForNonPagedPool(g_WvPaging.Mdl);
            g_WvPaging.SubmitSegment = WV_APERTURE_SEGMENT;
            g_WvPaging.SubmitAddress = 0;

            RtlZeroMemory(&Arg, sizeof(Arg));
            Arg.Operation = WV_OP_MAP_APERTURE_SEGMENT;
            Arg.MapApertureSegment.hDevice = NULL;
            Arg.MapApertureSegment.hAllocation = NULL;
            Arg.MapApertureSegment.SegmentId = WV_APERTURE_SEGMENT;
            Arg.MapApertureSegment.OffsetInPages = 0;
            Arg.MapApertureSegment.NumberOfPages = WV_PAGING_BUFFER_SIZE / PAGE_SIZE;
            Arg.MapApertureSegment.pMdl = g_WvPaging.Mdl;
            Arg.MapApertureSegment.Flags = 0;
            Arg.MapApertureSegment.MdlOffset = 0;

            WvNoHandPhase(Context, hPrimary);

            DPRINT1("DxgKrnl: wvidpn: ===== GPU: mapeo del buffer de paginacion en la apertura =====\n");
            Status = WvBuildAndSubmit(Context, &Arg, "mapeo de la apertura");


            if (NT_SUCCESS(Status))
            {
                ULONG Try;
                ULONG Probe0 = 0x11111111;

                /*
                 * 20-nov: las copias de tabla (PDE a la VRAM) ya NO las hace la
                 * CPU: llegan a la GPU tal cual las construye el driver. Si el
                 * primer Fill falla con ese modo, se repite con la CPU.
                 */
                /* 20-nov 02:20: con la GPU el Fill no llega y E deja de funcionar: CPU. */
                g_WvGpuTableCopy = FALSE;
                for (Try = 0; Try < 2; Try++)
                {
                    RtlZeroMemory(g_WvPaging.Buffer, WV_PAGING_BUFFER_SIZE);
                    RtlZeroMemory(&Arg, sizeof(Arg));
                    Arg.Operation = WV_OP_FILL;
                    Arg.Fill.hAllocation = hPrimary;
                    Arg.Fill.FillSize = 0x10000;
                    Arg.Fill.FillPattern = 0x00ABCDEF;
                    Arg.Fill.Destination.SegmentId = WV_PRIMARY_SEGMENT;
                    Arg.Fill.Destination.SegmentAddress = 0x300000;

                    DxgkIntProbeVramWrite(0x300000, &Probe0, 1);
                    DPRINT1("DxgKrnl: wvidpn: ===== GPU: relleno de 64 KB con 0x00ABCDEF en la VRAM fisica 0x300000 (copia de tabla por %s) =====\n",
                            g_WvGpuTableCopy ? "la GPU" : "la CPU");
                    DxgkIntProbeVramDump("destino antes", 0x300000, 4);
                    Status = WvBuildAndSubmit(Context, &Arg, "relleno por la GPU");
                    if (DxgkIntProbeVramRead1(0x300000) == 0x00ABCDEF || !g_WvGpuTableCopy)
                        break;
                    DPRINT1("DxgKrnl: wvidpn: *** el Fill no llego con la copia de tabla por la GPU: se vuelve a la CPU ***\n");
                    g_WvGpuTableCopy = FALSE;
                }
                DxgkIntProbeVramDump("destino despues", 0x300000, 4);
                DxgkIntProbeVramDump("destino despues", 0x30FFF0, 4);

                /* Como ha quedado la tabla de la apertura en la VRAM. */
                DxgkIntProbeVramDump("tabla de la apertura", 0x7FC270C8, 8);

                /*
                 * Copia por la GPU: 64 KB de memoria del sistema (mapeados
                 * en la apertura, desde 0x20000) a la primaria 0x310000.
                 */
                {
                    PUCHAR Src = ExAllocatePoolWithTag(NonPagedPool, 0x10000, WV_TAG);
                    PMDL SrcMdl = Src ? IoAllocateMdl(Src, 0x10000, FALSE, FALSE, NULL) : NULL;
                    ULONG i;

                    if (SrcMdl)
                    {
                        for (i = 0; i < 0x4000; i++)
                            ((PULONG)Src)[i] = 0x00123456;
                        MmBuildMdlForNonPagedPool(SrcMdl);

                        RtlZeroMemory(&Arg, sizeof(Arg));
                        Arg.Operation = WV_OP_MAP_APERTURE_SEGMENT;
                        Arg.MapApertureSegment.SegmentId = WV_APERTURE_SEGMENT;
                        Arg.MapApertureSegment.OffsetInPages = WV_PAGING_BUFFER_SIZE / PAGE_SIZE;
                        Arg.MapApertureSegment.NumberOfPages = 0x10000 / PAGE_SIZE;
                        Arg.MapApertureSegment.pMdl = SrcMdl;
                        DPRINT1("DxgKrnl: wvidpn: ===== GPU: mapeo del origen de la copia en la apertura 0x%lx =====\n",
                                (ULONG)WV_PAGING_BUFFER_SIZE);
                        Status = WvBuildAndSubmit(Context, &Arg, "mapeo del origen");

                        if (NT_SUCCESS(Status))
                        {
                            RtlZeroMemory(g_WvPaging.Buffer, WV_PAGING_BUFFER_SIZE);
                            RtlZeroMemory(&Arg, sizeof(Arg));
                            Arg.Operation = WV_OP_TRANSFER;
                            Arg.Transfer.hAllocation = hPrimary;
                            Arg.Transfer.TransferSize = 0x10000;
                            Arg.Transfer.SourceSegmentId = WV_APERTURE_SEGMENT;
                            Arg.Transfer.SourceSegmentAddressLow = WV_PAGING_BUFFER_SIZE;
                            Arg.Transfer.SourceSegmentAddressHigh = 0;
                            Arg.Transfer.DestinationSegmentId = WV_PRIMARY_SEGMENT;
                            Arg.Transfer.DestinationSegmentAddressLow = 0x310000;
                            Arg.Transfer.DestinationSegmentAddressHigh = 0;

                            /*
                             * NO SE PIDE LA COPIA: el driver usa el
                             * DestinationSegmentAddress como puntero de
                             * memoria del kernel y peta dentro (RVA 0x1DAC2).
                             * El Transfer copia entre allocations de memoria
                             * del SISTEMA; para escribir en la VRAM hace
                             * falta la primitiva de ESCALA/PLOT.
                             */
                            DPRINT1("DxgKrnl: wvidpn: ===== GPU: la copia a la VRAM se omite: el Transfer no sirve para VRAM =====\n");

                            /*
                             * Variante: el origen en el segmento 0 (memoria
                             * del sistema) con su MDL, destino 0x320000.
                             */
                            RtlZeroMemory(g_WvPaging.Buffer, WV_PAGING_BUFFER_SIZE);
                            RtlZeroMemory(&Arg, sizeof(Arg));
                            Arg.Operation = WV_OP_TRANSFER;
                            Arg.Transfer.hAllocation = hPrimary;
                            Arg.Transfer.TransferSize = 0x10000;
                            Arg.Transfer.SourceSegmentId = 0;
                            Arg.Transfer.SourceSegmentAddressLow = (ULONG)(ULONG_PTR)SrcMdl;
                            Arg.Transfer.SourceSegmentAddressHigh = 0;
                            Arg.Transfer.DestinationSegmentId = WV_PRIMARY_SEGMENT;
                            Arg.Transfer.DestinationSegmentAddressLow = 0x320000;
                            Arg.Transfer.DestinationSegmentAddressHigh = 0;

                            DPRINT1("DxgKrnl: wvidpn: ===== GPU: la copia con MDL a la VRAM se omite tambien =====\n");

                            /*
                             * EXPERIMENTO DEL FILL DEL DRIVER: el Fill lo
                             * construye el driver (patron 0x00AA55AA) y se
                             * envia con todos los contextos disponibles. Sin
                             * comandos a mano.
                             */
                            {
                                ULONG Res;
                                BOOLEAN Any = FALSE;

                                Res = WvDriverFillExperiment(Context, hPrimary, NULL, 0, "fill del driver (paginacion)");
                                DPRINT1("DxgKrnl: wvidpn: EL FILL DEL DRIVER: la fisica 0x300000 vale %08lx (contexto de paginacion %p, nodo %lu)\n",
                                        Res, g_WvPaging.hContext, g_WvPaging.Node);
                                Any |= (Res == 0x00AA55AA);

                                /*
                                 * Los envios van SOLO con el contexto de
                                 * paginacion (nodo 6): el nodo 0 (presentacion)
                                 * y el 2 matan nvlddmkm (log del 19-nov 20:05).
                                 */
                                Res = WvHandReplayDriverFill(Context, NULL, 0, "fill del driver a mano (paginacion)");
                                DPRINT1("DxgKrnl: wvidpn: FILL A MANO CON EL RANGO DEL DRIVER: la fisica 0x300000 vale %08lx (esperado 00bb66bb, paginacion)\n", Res);

                                WvBlitExperiments(Context, (PULONG)Src);

                                DPRINT1("DxgKrnl: wvidpn: CONCLUSION: %s\n", Any ?
                                        "EL DRIVER EJECUTA su Fill: el problema es NUESTRO comando" :
                                        "NI EL DRIVER EJECUTA: problema de motor/canal");
                                DxgkIntProbeHardware("tras el experimento del Fill del driver");
                                DxgkIntProbeSchedule();
                                DxgkIntNvLogDump();
                                if (!Any || !g_WvGpuFillPrimaryOk)
                                    g_WvGpuPresent = FALSE;
                            }
                            g_WvGpuCopyReady = TRUE;
                        }
                    }
                }

                DPRINT1("DxgKrnl: wvidpn: ===== GPU: registro interno del miniport tras los envios =====\n");
                DxgkIntNvLogDump();
                DPRINT1("DxgKrnl: wvidpn: ===== GPU: fin del registro interno =====\n");
            }

            /*
             * EXPERIMENTO: el mismo relleno, pero con el buffer de paginacion
             * en el SEGMENTO 0 (memoria del sistema) y su direccion fisica
             * real, en vez de en la apertura con la direccion 0.
             *
             * El driver calcula la direccion final del comando como
             * DmaBufferPhysicalAddress + DmaBufferSubmissionStartOffset (RVA
             * 0xDA5A5), y con la direccion 0 el comando queda en la fisica
             * 0x140, que no es donde esta. En Windows, cuando el miniport
             * pide el buffer en el segmento 0, el kernel le pasa la direccion
             * fisica de la memoria del sistema y el driver lo traduce.
             */
            {
                Physical = MmGetPhysicalAddress(g_WvPaging.Buffer);

                DPRINT1("DxgKrnl: wvidpn: ===== GPU: relleno con el buffer en el segmento 0 (memoria del sistema) =====\n");
                DPRINT1("DxgKrnl: wvidpn: ===== GPU: el buffer esta en la fisica 0x%llx =====\n",
                        (ULONGLONG)Physical.QuadPart);

                g_WvPaging.SubmitSegment = 0;
                g_WvPaging.SubmitAddress = Physical.QuadPart;

                RtlZeroMemory(g_WvPaging.Buffer, WV_PAGING_BUFFER_SIZE);
                RtlZeroMemory(&Arg, sizeof(Arg));
                Arg.Operation = WV_OP_FILL;
                Arg.Fill.hAllocation = hPrimary;
                Arg.Fill.FillSize = 0x10000;
                Arg.Fill.FillPattern = 0x00ABCDEF;
                Arg.Fill.Destination.SegmentId = WV_PRIMARY_SEGMENT;
                Arg.Fill.Destination.SegmentAddress = 0x300000;

                DxgkIntProbeVramDump("destino antes", 0x300000, 4);
                Status = WvBuildAndSubmit(Context, &Arg, "relleno con el buffer en el sistema");
                DxgkIntProbeVramDump("destino despues", 0x300000, 4);
                DxgkIntProbeVramDump("destino despues", 0x30FFF0, 4);

                /* Y la cerca, a ver si el driver la ha movido. */
                {
                    WV_DDI QueryFence = (WV_DDI)g_MiniportInitData.DxgkDdiQueryCurrentFence;
                    ULONG Fence[16];

                    RtlZeroMemory(Fence, sizeof(Fence));

                    if (QueryFence)
                        Status = QueryFence(Context, Fence);

                    DPRINT1("DxgKrnl: wvidpn: ===== GPU: la cerca tras el envio con el buffer en el sistema: 0x%08lx (enviada %lu) =====\n",
                            Fence[0x2C / 4], g_WvPaging.NextFence);
                }

                /* Se vuelve a la apertura para el resto del experimento. */
                g_WvPaging.SubmitSegment = WV_APERTURE_SEGMENT;
                g_WvPaging.SubmitAddress = 0;
            }

        }
    }

    /*
     * Prueba directa: presentacion por GPU blit usando el contexto de paginacion (nodo 6).
     * Si la GPU ejecuta, la cerca debe avanzar y el destino debe cambiar.
     */
    if (g_WvShadow && g_WvFront && g_WvPaging.hContext)
    {
        ULONG Tick = 0;
        ULONG Total = 0;
        ULONGLONG ScanBase = 0;

        /*
         * Scanout en la fisica 0x300000 (el rango que la GPU escribe: variantes
         * E/G del log 20-nov 01:53). Si SetVidPnSourceAddress falla, se queda en
         * 0x0 y el blit por CPU sigue como antes.
         */
        if (g_WvMoveScanout && g_WvGpuReachable && hPrimary && WvInMiniport(g_MiniportInitData.DxgkDdiSetVidPnSourceAddress))
        {
            WV_ARG_SETVIDPNSOURCEADDRESS Move;
            NTSTATUS MoveStatus;

            RtlZeroMemory(&Move, sizeof(Move));
            Move.VidPnSourceId = 0;
            Move.PrimarySegment = WV_PRIMARY_SEGMENT;
            Move.PrimaryAddress = 0x300000;
            Move.hAllocation = hPrimary;
            Move.Flags = WV_SETVIDPNSOURCEADDRESS_MODECHANGE;
            MoveStatus = ((WV_DDI)g_MiniportInitData.DxgkDdiSetVidPnSourceAddress)(Context, &Move);
            DPRINT1("DxgKrnl: wvidpn: SCANOUT movido a la fisica 0x300000 (segmento %lu): SetVidPnSourceAddress -> 0x%lx\n",
                    (ULONG)WV_PRIMARY_SEGMENT, (ULONG)MoveStatus);
            if (NT_SUCCESS(MoveStatus))
            {
                ScanBase = 0x300000;
                /* La cache del frente ya no vale: se vuelca todo a la nueva base. */
                RtlFillMemory(g_WvFront, (SIZE_T)Width * Height * 4, 0xA5);
            }
        }

        DPRINT1("DxgKrnl: wvidpn: ===== PRESENTACION: la sombra %p (%lux%lu) se vuelca a la primaria por CPU (PRAMIN) =====\n",
                g_WvShadow, Width, Height);

        for (;;)
        {
            LARGE_INTEGER Pause;
            ULONG Written;

            /*
             * La presentacion por GPU (VIA A) queda desactivada: el
             * Present del driver tumba a win32k (GDIDESTROY en el log del
             * 19 de julio) y la tabla de la apertura se queda a cero, o sea
             * que la GPU no puede leer el origen mapeado.
             *
             * El codigo de la VIA A (WvGpuPresent) se queda aqui, a
             * proposito, para el siguiente intento: hay que llamar al
             * SetVidPnSourceAddress DESPUES del CommitVidPn, con la
             * allocation de la sombra, y hay que conseguir que la tabla de
             * la apertura se rellene.
             */
            /*
             * 1) SIEMPRE: el blit por CPU (PRAMIN). Es lo que dibuja el
             *    escritorio y NO depende de que la GPU funcione.
             */
            Written = DxgkIntProbeVramBlit(ScanBase, g_WvShadow, g_WvFront, Width, Height, Width);

            /*
             * 2) ENCIMA, solo si la GPU ha demostrado que copia
             *    (g_WvGpuFillPrimaryOk) y no se ha desactivado: la
             *    presentacion por GPU. Cualquier fallo de la GPU solo apaga
             *    esta parte, nunca el blit de arriba.
             */
            /*
             * Fallback automatico (plan B): la GPU solo presenta si lee la RAM
             * (g_WvShadowGpuOk) y alcanza toda la pantalla; si no, el blit por
             * CPU a 0x300000 de arriba es lo que dibuja.
             */
            if (g_WvGpuPresent && g_WvGpuFillPrimaryOk && g_WvShadowGpuOk &&
                g_WvGpuRange >= Width * Height * 4)
            {
                if (!g_WvGpuPresentReady)
                {
                    Status = WvGpuPresent(Context, hPrimary, Width, Height);
                    g_WvGpuPresentReady = NT_SUCCESS(Status);
                    DPRINT1("DxgKrnl: wvidpn: presentacion: la GPU presento -> 0x%lx\n", (ULONG)Status);
                    if (!g_WvGpuPresentReady)
                        g_WvGpuPresent = FALSE;
                }
                else
                {
                    /* Cada pasada: SetVidPnSourceAddress sobre la sombra (el PLOT). */
                    WV_ARG_SETVIDPNSOURCEADDRESS Again;
                    NTSTATUS PresentStatus = STATUS_NOT_SUPPORTED;

                    RtlZeroMemory(&Again, sizeof(Again));
                    Again.VidPnSourceId = 0;
                    Again.PrimarySegment = WV_APERTURE_SEGMENT;
                    Again.PrimaryAddress = g_WvShadowAddress;
                    Again.hAllocation = g_WvShadowAlloc;
                    if (g_WvPresentContext)
                    {
                        Again.ContextCount = 1;
                        Again.Context[0] = g_WvPresentContext;
                    }

                    Status = ((WV_DDI)g_MiniportInitData.DxgkDdiSetVidPnSourceAddress)(Context, &Again);
                    if (g_WvGpuUsePresent)
                        PresentStatus = WvPresent(Context, &g_WvPresentArg);

                    if (g_WvRealPresent && (Tick == 2 || Tick == 8 || Tick == 14))
                        WvRealPresentTry(Context, (Tick - 2) / 6, Width, Height);

                    if (Tick == 1 || Tick == 3 || Tick == 50 || (Tick % 512) == 0)
                    {
                        DPRINT1("DxgKrnl: wvidpn: presentacion GPU: pasada %lu, SetVidPnSourceAddress -> 0x%lx, Present -> 0x%lx\n",
                                Tick, (ULONG)Status, (ULONG)PresentStatus);
                        DxgkIntProbeVramDump("primaria en la pasada de presentacion", 0, 4);
                    }
                }
            }
            Total += Written;

            if (Tick < 4 || (Tick % 512) == 0)
            {
                DPRINT1("DxgKrnl: wvidpn: presentacion: pasada %lu, %lu bloques ahora, %lu en total, win32k %s\n",
                        Tick, Written, Total, g_WvShadowTaken ? "dibuja en la sombra" : "no ha pedido la sombra");
            }
            Tick++;

            Pause.QuadPart = -300000;   /* 30 ms */
            KeDelayExecutionThread(KernelMode, FALSE, &Pause);
        }
    }

    return;

}


static
NTSTATUS
WvPresent(
    _In_ PVOID Context,
    _In_ WV_ARG_PRESENT *Arg)
{
    WV_DDI Present = (WV_DDI)g_MiniportInitData.DxgkDdiPresent;
    NTSTATUS Status;

    if (!WvInMiniport(Present))
        return STATUS_NOT_SUPPORTED;

    Status = Present(Context, Arg);
    return Status;
}



/* Layout del WDK 8.1 (tools/nt6/wdk81/d3dkmddi.h), x86, DXGKDDI >= WIN7. */
typedef struct _WV_ALLOCLIST
{
    PVOID hDeviceSpecificAllocation;
    ULONG Bits;                         /* bit 0 WriteOperation, bits 1-5 SegmentId */
    ULONGLONG PhysicalAddress;
} WV_ALLOCLIST;

typedef struct _WV_DXGKARG_PRESENT
{
    PVOID pDmaBuffer;                   /* 0x00 */
    ULONG DmaSize;                      /* 0x04 */
    PVOID pDmaBufferPrivateData;        /* 0x08 */
    ULONG DmaBufferPrivateDataSize;     /* 0x0C */
    PVOID pAllocationList;              /* 0x10 */
    PVOID pPatchLocationListOut;        /* 0x14 */
    ULONG PatchLocationListOutSize;     /* 0x18 */
    ULONG MultipassOffset;              /* 0x1C */
    ULONG Color;                        /* 0x20 */
    LONG DstRect[4];                    /* 0x24 */
    LONG SrcRect[4];                    /* 0x34 */
    ULONG SubRectCnt;                   /* 0x44 */
    PVOID pDstSubRects;                 /* 0x48 */
    ULONG FlipInterval;                 /* 0x4C */
    ULONG Flags;                        /* 0x50: 1 Blt, 2 ColorFill, 4 Flip */
    ULONG DmaBufferSegmentId;           /* 0x54 */
    ULONGLONG DmaBufferPhysicalAddress; /* 0x58 */
    ULONG Reserved;
} WV_DXGKARG_PRESENT;
C_ASSERT(FIELD_OFFSET(WV_DXGKARG_PRESENT, Flags) == 0x50);
C_ASSERT(FIELD_OFFSET(WV_DXGKARG_PRESENT, DmaBufferSegmentId) == 0x54);

/*
 * Present REAL (DXGKARG_PRESENT del WDK 8.1). En WDDM el Present no hace nada
 * por si solo: ESCRIBE comandos en pDmaBuffer, y luego hay que enviarlos con
 * SubmitCommand. El primer argumento es el handle del CONTEXTO (no el del
 * adaptador). Variantes: 0 = ColorFill, 1 = Blt sombra->primaria, 2 = Flip.
 */
#define WV_PRESENT_DMA_OFFSET   (4 * 1024 * 1024)   /* dentro del buffer de paginacion, ya mapeado en la apertura */

static
VOID
WvRealPresentTry(
    _In_ PVOID Context,
    _In_ ULONG Variant,
    _In_ ULONG Width,
    _In_ ULONG Height)
{
    WV_DDI Present = (WV_DDI)g_MiniportInitData.DxgkDdiPresent;
    static const PCSTR Names[] = { "ColorFill", "Blt", "Flip" };
    WV_DXGKARG_PRESENT Arg;
    WV_ALLOCLIST List[2];
    PUCHAR Dma;
    PUCHAR Private;
    PUCHAR DmaStart;
    NTSTATUS Status;
    ULONG Used, i;

    if (!WvInMiniport(Present) || !g_WvPresentContext || !g_WvPaging.Buffer ||
        !g_WvShadowAlloc || !g_WvPrimaryAlloc)
    {
        DPRINT1("DxgKrnl: wvidpn: present real %s: faltan datos (ctx %p buf %p sombra %p primaria %p)\n",
                Names[Variant], g_WvPresentContext, g_WvPaging.Buffer, g_WvShadowAlloc, g_WvPrimaryAlloc);
        return;
    }

    Dma = g_WvPaging.Buffer + WV_PRESENT_DMA_OFFSET;
    RtlZeroMemory(Dma, 0x1000);
    Private = ExAllocatePoolWithTag(NonPagedPool, WV_PAGING_PRIVATE_SIZE, WV_TAG);
    if (!Private)
        return;
    RtlZeroMemory(Private, WV_PAGING_PRIVATE_SIZE);

    /* Lista de allocations: [0] origen (sombra, apertura), [1] destino (primaria, VRAM). */
    RtlZeroMemory(List, sizeof(List));
    List[0].hDeviceSpecificAllocation = g_WvShadowAlloc;
    List[0].Bits = WV_APERTURE_SEGMENT << 1;
    List[0].PhysicalAddress = g_WvShadowAddress;
    List[1].hDeviceSpecificAllocation = g_WvPrimaryAlloc;
    List[1].Bits = 1 | (2 << 1);
    List[1].PhysicalAddress = 0;

    RtlZeroMemory(&Arg, sizeof(Arg));
    Arg.pDmaBuffer = Dma;
    Arg.DmaSize = 0x1000;
    Arg.pDmaBufferPrivateData = Private;
    Arg.DmaBufferPrivateDataSize = WV_PAGING_PRIVATE_SIZE;
    Arg.pAllocationList = List;
    Arg.Color = 0x00ff0000;
    Arg.DstRect[2] = Width; Arg.DstRect[3] = Height;
    Arg.SrcRect[2] = Width; Arg.SrcRect[3] = Height;
    Arg.DmaBufferSegmentId = WV_APERTURE_SEGMENT;
    Arg.DmaBufferPhysicalAddress = WV_PRESENT_DMA_OFFSET;
    Arg.Flags = (Variant == 0) ? 2 : (Variant == 1) ? 1 : 4;

    DmaStart = Dma;
    DPRINT1("DxgKrnl: wvidpn: ===== present real %s: hContext %p, dma %p, lista %p (sizeof ARG %lu, Flags 0x%lx) =====\n",
            Names[Variant], g_WvPresentContext, Dma, List, (ULONG)sizeof(Arg), Arg.Flags);

    Status = Present(g_WvPresentContext, &Arg);
    Used = (ULONG)((PUCHAR)Arg.pDmaBuffer - DmaStart);
    DPRINT1("DxgKrnl: wvidpn: present real %s -> 0x%lx, usado %lu bytes, DmaSize %lu, privados %lu\n",
            Names[Variant], (ULONG)Status, Used, Arg.DmaSize,
            (ULONG)((PUCHAR)Arg.pDmaBufferPrivateData - Private));

    for (i = 0; i < 16 && (i * 16) < (Used ? Used + 16 : 64); i++)
    {
        PULONG W = (PULONG)(Dma + i * 16);

        DPRINT1("DxgKrnl: wvidpn:   dma +%03lx: %08lx %08lx %08lx %08lx\n", i * 16, W[0], W[1], W[2], W[3]);
    }

    if (NT_SUCCESS(Status) && Used && Used <= 0x1000)
    {
        WV_DDI Submit = (WV_DDI)g_MiniportInitData.DxgkDdiSubmitCommand;
        WV_ARG_SUBMITCOMMAND Sub;
        KIRQL OldIrql;
        LARGE_INTEGER Delay;

        RtlZeroMemory(&Sub, sizeof(Sub));
        Sub.hContext = g_WvPresentContext;
        Sub.DmaBufferSegmentId = WV_APERTURE_SEGMENT;
        Sub.DmaBufferPhysicalAddress = WV_PRESENT_DMA_OFFSET;
        Sub.DmaBufferSize = 0x1000;
        Sub.DmaBufferSubmissionStartOffset = 0;
        Sub.DmaBufferSubmissionEndOffset = Used;
        Sub.pDmaBufferPrivateData = Private;
        Sub.DmaBufferPrivateDataSize = WV_PAGING_PRIVATE_SIZE;
        Sub.DmaBufferPrivateDataSubmissionEndOffset = (ULONG)((PUCHAR)Arg.pDmaBufferPrivateData - Private);
        Sub.SubmissionFenceId = ++g_WvPaging.NextFence;
        Sub.Flags = 0;
        Sub.NodeOrdinal = 0;

        KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
        Status = Submit(Context, &Sub);
        KeLowerIrql(OldIrql);
        DPRINT1("DxgKrnl: wvidpn: present real %s: SubmitCommand cerca %lu -> 0x%lx\n",
                Names[Variant], Sub.SubmissionFenceId, (ULONG)Status);

        Delay.QuadPart = -2000000;   /* 200 ms */
        KeDelayExecutionThread(KernelMode, FALSE, &Delay);
        DxgkIntNotifyDump("present real");
    }

    DxgkIntProbeVramDump("primaria tras el present real", 0, 4);
    DxgkIntProbeVramDump("primaria tras el present real", 0x100000, 2);
    ExFreePoolWithTag(Private, WV_TAG);
}

/*
 * VIA A: PRESENTAR POR GPU.
 *
 * El driver de NVIDIA tiene una primitiva de escalado (la "PLOT", en la
 * vtable de .rdata 0x4F8FE8, slot 0x7C = RVA 0x127BA2) que es la que
 * copia una imagen de la source allocation a la primaria. Se llega a ella
 * por el camino de WDDM:
 *
 *   1. CreateAllocation           -> la allocation de la sombra
 *   2. MapApertureSegment         -> la sombra (que esta en RAM) se
 *                                     mapea en la apertura, para que la
 *                                     GPU la pueda leer
 *   3. SetVidPnSourceAddress      -> el driver escala con su PLOT
 *   4. Present                    -> el driver hace el flip
 *
 * La sombra la creamos nosotros (g_WvShadow), asi que su MDL es facil.
 */
/* Los datos de la superficie compartida (los que pide GetStandardAllocationDriverData). */
typedef struct _WV_SHAREDPRIMARY
{
    ULONG Width;
    ULONG Height;
    ULONG Format;
    ULONG RefreshNumerator;
    ULONG RefreshDenominator;
    ULONG VidPnSourceId;
} WV_SHAREDPRIMARY;

typedef struct _WV_ARG_GETSTANDARDALLOCATION
{
    ULONG StandardAllocationType;   /* 1 = primaria compartida */
    PVOID pData;
    PVOID pAllocationPrivateDriverData;
    ULONG AllocationPrivateDriverDataSize;
    PVOID pResourcePrivateDriverData;
    ULONG ResourcePrivateDriverDataSize;
} WV_ARG_GETSTANDARDALLOCATION;

static
NTSTATUS
WvGpuPresent(
    _In_ PVOID Context,
    _In_ PVOID hPrimary,
    _In_ ULONG Width,
    _In_ ULONG Height)
{
    WV_DDI CreateAllocation = (WV_DDI)g_MiniportInitData.DxgkDdiCreateAllocation;
    WV_DDI SetSourceAddress = (WV_DDI)g_MiniportInitData.DxgkDdiSetVidPnSourceAddress;
    WV_DDI Present = (WV_DDI)g_MiniportInitData.DxgkDdiPresent;
    WV_DDI GetStandard = (WV_DDI)g_MiniportInitData.DxgkDdiGetStandardAllocationDriverData;
    WV_ARG_SETVIDPNSOURCEADDRESS SourceArg;
    WV_ARG_PRESENT PresentArg;
    WV_ARG_BUILDPAGINGBUFFER Arg;
    DXGK_ALLOCATIONINFO Info;
    NTSTATUS Status;
    PMDL ShadowMdl = NULL;
    PUCHAR PrivateData = NULL;
    ULONG PrivateSize = 0;
    ULONG ResourceSize = 0;
    ULONG Bytes = Width * Height * 4;

    g_WvPrimaryAlloc = hPrimary;

    if (!WvInMiniport(CreateAllocation) || !WvInMiniport(SetSourceAddress) ||
        !WvInMiniport(Present) || !g_WvShadow)
    {
        DPRINT1("DxgKrnl: wvidpn: gpu present: faltan los DDIs\n");
        return STATUS_NOT_SUPPORTED;
    }

    /* 1. Los datos privados de la allocation, como los pide el driver. */
    {
        WV_ARG_GETSTANDARDALLOCATION StdArg;
        WV_SHAREDPRIMARY Primary;

        RtlZeroMemory(&Primary, sizeof(Primary));
        Primary.Width = Width;
        Primary.Height = Height;
        Primary.Format = 22;            /* X8R8G8B8 */
        Primary.RefreshNumerator = 60;
        Primary.RefreshDenominator = 1;
        Primary.VidPnSourceId = 0;

        RtlZeroMemory(&StdArg, sizeof(StdArg));
        StdArg.StandardAllocationType = 1;
        StdArg.pData = &Primary;

        Status = GetStandard(Context, &StdArg);
        if (!NT_SUCCESS(Status))
        {
            DPRINT1("DxgKrnl: wvidpn: gpu present: GetStandardAllocationDriverData -> 0x%lx\n",
                    (ULONG)Status);
            return Status;
        }
        PrivateSize = StdArg.AllocationPrivateDriverDataSize;
        ResourceSize = StdArg.ResourcePrivateDriverDataSize;
        DPRINT1("DxgKrnl: wvidpn: gpu present: datos privados %lu bytes (recurso %lu)\n",
                PrivateSize, ResourceSize);

        if (!PrivateSize || PrivateSize > 0x800)
            return STATUS_INVALID_PARAMETER;

        PrivateData = ExAllocatePoolWithTag(NonPagedPool, 0x2000, WV_TAG);
        if (!PrivateData)
            return STATUS_INSUFFICIENT_RESOURCES;
        RtlZeroMemory(PrivateData, 0x2000);

        StdArg.pAllocationPrivateDriverData = PrivateData;
        StdArg.AllocationPrivateDriverDataSize = PrivateSize;
        StdArg.pResourcePrivateDriverData = ResourceSize ? (PrivateData + 0x1000) : NULL;
        StdArg.ResourcePrivateDriverDataSize = ResourceSize;

        Status = GetStandard(Context, &StdArg);
        if (!NT_SUCCESS(Status))
        {
            DPRINT1("DxgKrnl: wvidpn: gpu present: GetStandard (datos) -> 0x%lx\n",
                    (ULONG)Status);
            ExFreePoolWithTag(PrivateData, WV_TAG);
            return Status;
        }
    }

    /* 2. La allocation de la sombra, en el segmento de la apertura. */
    {
        DXGKARG_CREATEALLOCATION CreateArg;

        RtlZeroMemory(&CreateArg, sizeof(CreateArg));
        RtlZeroMemory(&Info, sizeof(Info));

        CreateArg.pPrivateDriverData = PrivateData;
        CreateArg.PrivateDriverDataSize = PrivateSize;
        CreateArg.NumAllocations = 1;
        CreateArg.pAllocationInfo = &Info;
        CreateArg.hResource = NULL;
        CreateArg.Flags.Value = 0;

        Info.pPrivateDriverData = PrivateData;
        Info.PrivateDriverDataSize = PrivateSize;
        Info.Alignment = 512;
        Info.Size = Bytes;
        Info.PreferredSegment.SegmentId0 = WV_APERTURE_SEGMENT;
        Info.PreferredSegment.Direction0 = 0;
        Info.SupportedReadSegmentSet = 1;
        Info.SupportedWriteSegmentSet = 1;
        Info.EvictionSegmentSet = 1;
        Info.Flags.Value = 0;

        Status = CreateAllocation(Context, &CreateArg);
        DPRINT1("DxgKrnl: wvidpn: gpu present: CreateAllocation -> 0x%lx, handle %p\n",
                (ULONG)Status, Info.hAllocation);
        if (!NT_SUCCESS(Status))
        {
            ExFreePoolWithTag(PrivateData, WV_TAG);
            return Status;
        }
    }

    /* 3. Mapear la sombra en la apertura para que la GPU la pueda leer. */
    ShadowMdl = IoAllocateMdl(g_WvShadow, Bytes, FALSE, FALSE, NULL);
    if (!ShadowMdl)
    {
        ExFreePoolWithTag(PrivateData, WV_TAG);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    MmBuildMdlForNonPagedPool(ShadowMdl);

    RtlZeroMemory(&Arg, sizeof(Arg));
    Arg.Operation = WV_OP_MAP_APERTURE_SEGMENT;
    Arg.MapApertureSegment.SegmentId = WV_APERTURE_SEGMENT;
    /*
     * NO en el offset 0: ahi esta mapeado el propio buffer de paginacion
     * (2048 paginas) y el mapeo de la sombra pisaria sus entradas (el log
     * del 19-nov muestra "antes: 0009ea81..." -> "escrita: 000b04e1...").
     * A la GPU se le leerian los comandos de la sombra. Despues del buffer
     * (2048 paginas) y del origen de prueba (16 paginas).
     */
    Arg.MapApertureSegment.OffsetInPages = WV_PAGING_BUFFER_SIZE / PAGE_SIZE + 16;
    Arg.MapApertureSegment.NumberOfPages = Bytes / PAGE_SIZE;
    Arg.MapApertureSegment.pMdl = ShadowMdl;
    Status = WvBuildAndSubmit(Context, &Arg, "gpu present: mapeo de la sombra");
    DPRINT1("DxgKrnl: wvidpn: gpu present: mapeo de la sombra -> 0x%lx\n", (ULONG)Status);
    if (!NT_SUCCESS(Status))
    {
        IoFreeMdl(ShadowMdl);
        ExFreePoolWithTag(PrivateData, WV_TAG);
        return Status;
    }

    /*
     * 4. El driver escala la sombra a la primaria.
     *
     * CreateAllocation NO devuelve ninguna direccion: la direccion de una
     * allocation la asigna el gestor de memoria de video (nosotros). La
     * unica direccion que le llega al miniport es la de este
     * SetVidPnSourceAddress (PrimarySegment + PrimaryAddress). Antes se
     * mandaba segmento 2 / direccion 0, es decir la propia primaria, y el
     * driver "presentaba" la primaria sobre si misma. Ahora: el segmento de
     * la apertura y la direccion donde se mapeo la sombra.
     *
     * Sin contexto (ContextCount = 0), como el paso 7 de DxgkIntWvModeset,
     * que ya funciona; el contexto de paginacion tumbaba a win32k.
     */
    g_WvShadowAlloc = Info.hAllocation;
    g_WvShadowAddress = (ULONGLONG)Arg.MapApertureSegment.OffsetInPages * PAGE_SIZE;
    DPRINT1("DxgKrnl: wvidpn: gpu present: la sombra esta mapeada en el segmento %lu, direccion 0x%llx; allocation %p\n",
            (ULONG)WV_APERTURE_SEGMENT, g_WvShadowAddress, g_WvShadowAlloc);

    RtlZeroMemory(&SourceArg, sizeof(SourceArg));
    SourceArg.VidPnSourceId = 0;
    SourceArg.PrimarySegment = WV_APERTURE_SEGMENT;
    SourceArg.PrimaryAddress = g_WvShadowAddress;
    SourceArg.hAllocation = Info.hAllocation;
    if (g_WvPresentContext)
    {
        SourceArg.ContextCount = 1;
        SourceArg.Context[0] = g_WvPresentContext;
    }
    else
        SourceArg.ContextCount = 0;
    SourceArg.Flags = 0;

    Status = SetSourceAddress(Context, &SourceArg);
    DPRINT1("DxgKrnl: wvidpn: gpu present: SetVidPnSourceAddress -> 0x%lx\n", (ULONG)Status);
    DxgkIntProbeVramDump("primaria tras el source address de la sombra", 0, 4);
    if (!NT_SUCCESS(Status))
    {
        IoFreeMdl(ShadowMdl);
        ExFreePoolWithTag(PrivateData, WV_TAG);
        return Status;
    }

    /* La GPU copia la sombra (apertura) a la primaria (VRAM fisica 0). */
    if (g_WvGpuCopyReady && g_WvGpuFillPrimaryOk)
    {
        /* PASO 2: el Fill convertido en copia (sin patron), pitch 4096. */
        DxgkIntProbeVramDump("primaria antes de la copia", 0x1000, 4);
        Status = WvGpuReplayFill(Context, (ULONG)g_WvShadowAddress, 0x50000000,
                                 0x00CC77CC, g_WvBlitPatternNeeded,
                                 g_WvBlitStride ? Width * 4 : g_WvBlitPitch,
                                 Width, Height, "sombra a primaria");
        DxgkIntProbeVramDump("primaria despues de la copia", 0x1000, 4);
        DxgkIntProbeVramDump("primaria despues de la copia", 0, 4);
        Status = STATUS_SUCCESS;
    }

    /* El Present queda fuera (g_WvGpuUsePresent): primero el source address. */
    (void)PresentArg;
    (void)Present;

    return Status;
}

/*
 * El modo se pide desde un hilo propio y no desde el START de PnP: ese
 * corre en un hilo de trabajo del sistema, y si el miniport encola trabajo
 * y lo espera dentro del commit se bloquea a si mismo (el kernel avisa con
 * "EX: Work Queue Deadlock" y la espera del miniport vence).
 */
typedef struct _WV_MODESET_REQUEST
{
    PVOID Context;
    ULONG TargetId;
    ULONG Width;
    ULONG Height;
} WV_MODESET_REQUEST;

static WV_MODESET_REQUEST g_WvRequest;

static
VOID
NTAPI
WvModesetThread(
    _In_ PVOID Parameter)
{
    LARGE_INTEGER Delay;

    UNREFERENCED_PARAMETER(Parameter);

    /* Que termine el START del adaptador y se asiente el PnP */
    Delay.QuadPart = -5LL * 10000000LL;
    KeDelayExecutionThread(KernelMode, FALSE, &Delay);

    DxgkIntWvModeset(g_WvRequest.Context, g_WvRequest.TargetId,
                     g_WvRequest.Width, g_WvRequest.Height);
    DxgkIntProbeHardware("al terminar");
    DxgkIntNvLogDump();
    DPRINT1("DxgKrnl: wvidpn: secuencia terminada\n");

    PsTerminateSystemThread(STATUS_SUCCESS);
}

VOID
DxgkIntWvScheduleModeset(
    _In_ PVOID Context,
    _In_ ULONG TargetId,
    _In_ ULONG Width,
    _In_ ULONG Height)
{
    HANDLE Thread;
    NTSTATUS Status;

    if (!g_WvShadow)
    {
        ULONG Pixels = Width * Height;
        PULONG Shadow = ExAllocatePoolWithTag(NonPagedPool, Pixels * 4, WV_TAG);
        PULONG Front = ExAllocatePoolWithTag(NonPagedPool, Pixels * 4, WV_TAG);

        if (Shadow && Front)
        {
            ULONG Index;

            for (Index = 0; Index < Pixels; Index++)
            {
                Shadow[Index] = 0x00203060;
                Front[Index] = 0xFFFFFFFF;
            }

            g_WvShadowWidth = Width;
            g_WvShadowHeight = Height;
            g_WvFront = Front;
            g_WvShadow = Shadow;
        }
    }

    g_WvRequest.Context = Context;
    g_WvRequest.TargetId = TargetId;
    g_WvRequest.Width = Width;
    g_WvRequest.Height = Height;

    Status = PsCreateSystemThread(&Thread, THREAD_ALL_ACCESS, NULL, NULL, NULL,
                                  WvModesetThread, NULL);
    DPRINT1("DxgKrnl: wvidpn: el modo se pedira en 5 segundos desde un hilo propio (0x%lx)\n",
            (ULONG)Status);
    if (NT_SUCCESS(Status))
        ZwClose(Thread);
}

NTSTATUS
DxgkIntWvGetShadow(
    _Out_ struct _DXGKRNL_SHADOW_PRIMARY *Shadow)
{
    if (!g_WvShadow)
        return STATUS_DEVICE_NOT_READY;

    Shadow->Size = sizeof(*Shadow);
    Shadow->Bits = g_WvShadow;
    Shadow->Width = g_WvShadowWidth;
    Shadow->Height = g_WvShadowHeight;
    Shadow->Pitch = g_WvShadowWidth * 4;
    Shadow->BitsPerPixel = 32;
    Shadow->Frequency = 60;
    g_WvShadowTaken = TRUE;

    DPRINT1("DxgKrnl: wvidpn: win32k recibe la sombra %p (%lux%lu)\n",
            g_WvShadow, g_WvShadowWidth, g_WvShadowHeight);
    return STATUS_SUCCESS;
}
